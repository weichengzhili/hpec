/*
 * mm.c —— 内核内存管理实现
 * 职责: buddy 页分配/合并、size-class slab、vmalloc、映射/回收平台钩子。
 */

#include "mm.h"

#include <stdint.h>
#include <string.h>

#if defined(__GNUC__) || defined(__clang__)
#define HPEC_MM_WEAK __attribute__((weak))
#else
#define HPEC_MM_WEAK
#endif

#define HPEC_MM_MAX_PAGES 8192u
#define HPEC_MM_HDR_MAGIC 0x4D4D4D4Du
#define HPEC_MM_KIND_SLAB 1u
#define HPEC_MM_KIND_PAGES 2u
#define HPEC_MM_KIND_VMALLOC 3u

typedef struct {
    uint32_t magic;
    uint32_t kind;
    uint32_t order;
    uint32_t cache;
} mm_blk_hdr_t;

typedef struct mm_page {
    uint32_t order;
    uint32_t free;
    struct mm_page *next;
} mm_page_t;

typedef struct {
    size_t obj_size;
    size_t slot_size;
    void *freelist;
} mm_cache_t;

static uint8_t g_default_arena[HPEC_MM_DEFAULT_PAGES << HPEC_MM_PAGE_SHIFT];
static uint8_t *g_arena;
static uint64_t g_total_pages;
static uint64_t g_free_count;
static uint32_t g_max_order;
static uint64_t g_watermark;
static bool g_inited;

static mm_page_t g_pages[HPEC_MM_MAX_PAGES];
static mm_page_t *g_free_lists[HPEC_MM_MAX_ORDER + 1u];
static spinlock_t g_lock;

static const size_t g_cache_sizes[] = { 16u, 32u, 64u, 128u, 256u,
                                        512u, 1024u, 2048u, 4096u };
#define HPEC_MM_NR_CACHES (sizeof(g_cache_sizes) / sizeof(g_cache_sizes[0]))
static mm_cache_t g_caches[HPEC_MM_NR_CACHES];
static spinlock_t g_slab_lock;

static size_t align16(size_t n)
{
    return (n + 15u) & ~(size_t)15u;
}

static uint32_t order_for(uint64_t n)
{
    uint32_t order = 0u;

    while ((((uint64_t)1u << order) < n) && order < HPEC_MM_MAX_ORDER) {
        order++;
    }
    return order;
}

/* ---- 平台弱实现：生产平台必须覆盖 ---- */
HPEC_MM_WEAK void *hpec_mm_map_phys(uintptr_t phys, size_t size)
{
    (void)phys;
    (void)size;
    return NULL;
}

HPEC_MM_WEAK void hpec_mm_unmap_phys(void *virt, size_t size)
{
    (void)virt;
    (void)size;
}

HPEC_MM_WEAK void hpec_mm_reclaim(void)
{
}

HPEC_MM_WEAK void hpec_mm_oom_notify(uint32_t reason)
{
    (void)reason;
}

HPEC_MM_WEAK void hpec_mm_fatal(const char *reason)
{
    (void)reason;
#if defined(__GNUC__) || defined(__clang__)
    __builtin_trap();
#else
    for (;;) {
    }
#endif
}

void mm_init(void *arena, uint64_t pages)
{
    uint64_t usable;
    uint32_t i;

    if (g_inited) {
        return;
    }
    usable = 1u;
    while ((usable << 1) <= pages && usable <= ((uint64_t)1u << HPEC_MM_MAX_ORDER)) {
        usable <<= 1;
    }
    if (usable > HPEC_MM_MAX_PAGES) {
        hpec_mm_fatal("mm_init: too many pages");
        return;
    }
    if (arena == NULL) {
        arena = g_default_arena;
        usable = HPEC_MM_DEFAULT_PAGES;
    }

    g_arena = (uint8_t *)arena;
    g_total_pages = usable;
    g_free_count = usable;
    g_max_order = order_for(usable);
    g_watermark = 0u;

    for (i = 0u; i < HPEC_MM_MAX_PAGES; i++) {
        g_pages[i].order = 0u;
        g_pages[i].free = 0u;
        g_pages[i].next = NULL;
    }
    for (i = 0u; i <= HPEC_MM_MAX_ORDER; i++) {
        g_free_lists[i] = NULL;
    }
    g_pages[0].order = g_max_order;
    g_pages[0].free = 1u;
    g_free_lists[g_max_order] = &g_pages[0];

    for (i = 0u; i < HPEC_MM_NR_CACHES; i++) {
        g_caches[i].obj_size = g_cache_sizes[i];
        g_caches[i].slot_size = align16(sizeof(mm_blk_hdr_t) + g_cache_sizes[i]);
        g_caches[i].freelist = NULL;
    }

    spin_lock_init(&g_lock);
    spin_lock_init(&g_slab_lock);
    g_inited = true;
}

void *mm_alloc_pages(uint32_t order)
{
    mm_page_t *block;
    uint64_t idx;
    uint64_t buddy_idx;
    uint32_t o;

    if (!g_inited || order > g_max_order) {
        return NULL;
    }
    spin_lock(&g_lock);
    o = order;
    while (o <= g_max_order && g_free_lists[o] == NULL) {
        o++;
    }
    if (o > g_max_order) {
        spin_unlock(&g_lock);
        return NULL;
    }
    while (o > order) {
        o--;
        block = g_free_lists[o + 1u];
        g_free_lists[o + 1u] = block->next;
        idx = (uint64_t)(block - g_pages);
        buddy_idx = idx + (1ull << o);
        block->order = o;
        block->free = 1u;
        block->next = g_free_lists[o];
        g_free_lists[o] = block;
        g_pages[buddy_idx].order = o;
        g_pages[buddy_idx].free = 1u;
        g_pages[buddy_idx].next = g_free_lists[o];
        g_free_lists[o] = &g_pages[buddy_idx];
    }
    block = g_free_lists[order];
    g_free_lists[order] = block->next;
    block->free = 0u;
    g_free_count -= (1ull << order);
    idx = (uint64_t)(block - g_pages);
    spin_unlock(&g_lock);
    return g_arena + (idx << HPEC_MM_PAGE_SHIFT);
}

void mm_free_pages(void *page_base, uint32_t order)
{
    mm_page_t *page;
    mm_page_t **cursor;
    uint64_t idx;
    uint64_t buddy_idx;
    uint64_t merged_idx;
    uint32_t o;

    if (!g_inited || page_base == NULL || order > g_max_order) {
        return;
    }
    idx = (uint64_t)((uintptr_t)page_base - (uintptr_t)g_arena) >> HPEC_MM_PAGE_SHIFT;
    if ((uintptr_t)page_base < (uintptr_t)g_arena || idx >= g_total_pages ||
        ((uintptr_t)page_base - (uintptr_t)g_arena) % HPEC_MM_PAGE_SIZE != 0u) {
        return;
    }

    spin_lock(&g_lock);
    page = &g_pages[idx];
    if (page->free == 1u) {
        spin_unlock(&g_lock);
        hpec_mm_fatal("mm_free_pages: double free");
        return;
    }
    page->free = 1u;
    page->order = order;
    g_free_count += (1ull << order);

    merged_idx = idx;
    o = order;
    while (o < g_max_order) {
        buddy_idx = merged_idx ^ (1ull << o);
        if (buddy_idx >= g_total_pages) {
            break;
        }
        page = &g_pages[buddy_idx];
        if (page->free != 1u || page->order != o) {
            break;
        }
        cursor = &g_free_lists[o];
        while (*cursor != NULL && *cursor != page) {
            cursor = &(*cursor)->next;
        }
        if (*cursor == page) {
            *cursor = page->next;
        }
        page->free = 0u;
        merged_idx &= buddy_idx;
        o++;
    }
    page = &g_pages[merged_idx];
    page->order = o;
    page->free = 1u;
    page->next = g_free_lists[o];
    g_free_lists[o] = page;
    spin_unlock(&g_lock);
}

uint64_t mm_total_pages(void)
{
    return g_inited ? g_total_pages : 0u;
}

uint64_t mm_free_page_count(void)
{
    uint64_t count;

    if (!g_inited) {
        return 0u;
    }
    spin_lock(&g_lock);
    count = g_free_count;
    spin_unlock(&g_lock);
    return count;
}

static void slab_refill(mm_cache_t *cache, uint32_t cache_id)
{
    uint8_t *page;
    uint32_t count;
    uint32_t i;

    page = (uint8_t *)mm_alloc_pages(0u);
    if (page == NULL) {
        return;
    }
    count = (uint32_t)(HPEC_MM_PAGE_SIZE / cache->slot_size);
    spin_lock(&g_slab_lock);
    for (i = 0u; i < count; i++) {
        uint8_t *obj = page + i * cache->slot_size;
        mm_blk_hdr_t *hdr = (mm_blk_hdr_t *)obj;
        hdr->magic = HPEC_MM_HDR_MAGIC;
        hdr->kind = HPEC_MM_KIND_SLAB;
        hdr->order = 0u;
        hdr->cache = cache_id;
        memcpy(obj + sizeof(mm_blk_hdr_t), &cache->freelist, sizeof(void *));
        cache->freelist = obj + sizeof(mm_blk_hdr_t);
    }
    spin_unlock(&g_slab_lock);
}

void *mm_kmalloc(size_t size)
{
    mm_cache_t *cache = NULL;
    uint32_t cache_id = 0u;
    void *obj;
    uint32_t i;
    uint32_t order;
    uint64_t pages;
    mm_blk_hdr_t *hdr;

    if (!g_inited || size == 0u) {
        return NULL;
    }
    for (i = 0u; i < HPEC_MM_NR_CACHES; i++) {
        if (size <= g_caches[i].obj_size) {
            cache = &g_caches[i];
            cache_id = i;
            break;
        }
    }
    if (cache != NULL) {
        spin_lock(&g_slab_lock);
        obj = cache->freelist;
        if (obj != NULL) {
            memcpy(&cache->freelist, obj, sizeof(void *));
        }
        spin_unlock(&g_slab_lock);
        if (obj == NULL) {
            slab_refill(cache, cache_id);
            spin_lock(&g_slab_lock);
            obj = cache->freelist;
            if (obj != NULL) {
                memcpy(&cache->freelist, obj, sizeof(void *));
            }
            spin_unlock(&g_slab_lock);
        }
        return obj;
    }

    pages = (size + sizeof(mm_blk_hdr_t) + HPEC_MM_PAGE_SIZE - 1u) /
            HPEC_MM_PAGE_SIZE;
    order = order_for(pages);
    obj = mm_alloc_pages(order);
    if (obj == NULL) {
        return NULL;
    }
    hdr = (mm_blk_hdr_t *)obj;
    hdr->magic = HPEC_MM_HDR_MAGIC;
    hdr->kind = HPEC_MM_KIND_PAGES;
    hdr->order = order;
    hdr->cache = 0u;
    return (uint8_t *)obj + sizeof(mm_blk_hdr_t);
}

void *mm_kzalloc(size_t size)
{
    void *page_base = mm_kmalloc(size);

    if (page_base != NULL) {
        memset(page_base, 0, size);
    }
    return page_base;
}

void mm_kfree(void *page_base)
{
    mm_blk_hdr_t *hdr;
    mm_cache_t *cache;

    if (page_base == NULL) {
        return;
    }
    hdr = (mm_blk_hdr_t *)((uint8_t *)page_base - sizeof(mm_blk_hdr_t));
    if (hdr->magic != HPEC_MM_HDR_MAGIC) {
        hpec_mm_fatal("mm_kfree: bad magic");
        return;
    }
    if (hdr->kind == HPEC_MM_KIND_SLAB) {
        if (hdr->cache >= HPEC_MM_NR_CACHES) {
            hpec_mm_fatal("mm_kfree: bad cache");
            return;
        }
        cache = &g_caches[hdr->cache];
        spin_lock(&g_slab_lock);
        memcpy(page_base, &cache->freelist, sizeof(void *));
        cache->freelist = page_base;
        spin_unlock(&g_slab_lock);
        return;
    }
    if (hdr->kind == HPEC_MM_KIND_PAGES || hdr->kind == HPEC_MM_KIND_VMALLOC) {
        mm_free_pages(hdr, hdr->order);
        return;
    }
    hpec_mm_fatal("mm_kfree: bad kind");
}

void *mm_vmalloc(size_t size)
{
    uint64_t pages;
    uint32_t order;
    void *page_base;
    mm_blk_hdr_t *hdr;

    if (!g_inited || size == 0u) {
        return NULL;
    }
    pages = (size + sizeof(mm_blk_hdr_t) + HPEC_MM_PAGE_SIZE - 1u) /
            HPEC_MM_PAGE_SIZE;
    order = order_for(pages);
    page_base = mm_alloc_pages(order);
    if (page_base == NULL) {
        return NULL;
    }
    hdr = (mm_blk_hdr_t *)page_base;
    hdr->magic = HPEC_MM_HDR_MAGIC;
    hdr->kind = HPEC_MM_KIND_VMALLOC;
    hdr->order = order;
    hdr->cache = 0u;
    return (uint8_t *)page_base + sizeof(mm_blk_hdr_t);
}

void mm_vfree(void *page_base)
{
    if (page_base == NULL) {
        return;
    }
    mm_kfree(page_base);
}

hpec_mm_status_t mm_mmap(void *vma, uintptr_t phys, size_t size)
{
    (void)vma;
    if (size == 0u || phys == 0u) {
        return HPEC_EINVAL;
    }
    return hpec_mm_map_phys(phys, size) != NULL ? HPEC_OK : HPEC_EIO;
}

hpec_mm_status_t mm_munmap(void *vma, size_t size)
{
    if (vma == NULL || size == 0u) {
        return HPEC_EINVAL;
    }
    hpec_mm_unmap_phys(vma, size);
    return HPEC_OK;
}

void mm_set_watermark(uint64_t pages)
{
    spin_lock(&g_lock);
    g_watermark = pages;
    spin_unlock(&g_lock);
}

hpec_mm_status_t mm_watermark_check(bool *below)
{
    uint64_t free_count;
    uint64_t watermark;

    if (below == NULL) {
        return HPEC_EINVAL;
    }
    *below = false;
    if (!g_inited) {
        return HPEC_ESTATE;
    }
    spin_lock(&g_lock);
    free_count = g_free_count;
    watermark = g_watermark;
    spin_unlock(&g_lock);
    *below = watermark != 0u && free_count < watermark;
    return HPEC_OK;
}

void mm_reclaim(void)
{
    hpec_mm_reclaim();
}

void mm_oom_notify(uint32_t reason)
{
    hpec_mm_oom_notify(reason);
}
