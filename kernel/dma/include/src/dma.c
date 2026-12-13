/*
 * dma.c —— DMA 与缓存一致性实现
 * 职责: 通过 hpec_dma_ops 分派一致性/流式/sg/IOMMU，默认 ops 复用 kernel/mm。
 */

#include "dma.h"

#include <stdint.h>

#include "mm.h"

#if defined(__GNUC__) || defined(__clang__)
#define HPEC_DMA_WEAK __attribute__((weak))
#else
#define HPEC_DMA_WEAK
#endif

static const hpec_dma_ops_t *g_ops;

static uint32_t order_for(uint64_t n)
{
    uint32_t order = 0u;

    while ((((uint64_t)1u << order) < n) && order < HPEC_MM_MAX_ORDER) {
        order++;
    }
    return order;
}

static void sync_dir(void *addr, size_t size, dma_dir_t dir)
{
    switch (dir) {
    case DMA_TO_DEVICE:
        hpec_dma_cache_clean_range(addr, size);
        break;
    case DMA_FROM_DEVICE:
        hpec_dma_cache_invalidate_range(addr, size);
        break;
    case DMA_BIDIRECTIONAL:
        hpec_dma_cache_flush_range(addr, size);
        break;
    }
}

/* ---- 平台 cache 弱实现：生产平台必须覆盖 ---- */
HPEC_DMA_WEAK void hpec_dma_cache_clean_range(void *addr, size_t size)
{
    (void)addr;
    (void)size;
}

HPEC_DMA_WEAK void hpec_dma_cache_invalidate_range(void *addr, size_t size)
{
    (void)addr;
    (void)size;
}

HPEC_DMA_WEAK void hpec_dma_cache_flush_range(void *addr, size_t size)
{
    (void)addr;
    (void)size;
}

/* ---- 默认 ops：基于 kernel/mm 的一致性与流式映射 ---- */
static void *default_alloc_coherent(void *dev, size_t size, uintptr_t *handle)
{
    uint64_t pages;
    uint32_t order;
    void *ptr;

    (void)dev;
    if (size == 0u || handle == NULL) {
        return NULL;
    }
    pages = (size + HPEC_MM_PAGE_SIZE - 1u) / HPEC_MM_PAGE_SIZE;
    order = order_for(pages);
    ptr = mm_alloc_pages(order);
    if (ptr == NULL) {
        return NULL;
    }
    *handle = (uintptr_t)ptr;
    hpec_dma_cache_flush_range(ptr, size);
    return ptr;
}

static void default_free_coherent(void *dev, size_t size, void *cpu_addr,
                                  uintptr_t handle)
{
    uint64_t pages;
    uint32_t order;

    (void)dev;
    (void)handle;
    if (cpu_addr == NULL || size == 0u) {
        return;
    }
    pages = (size + HPEC_MM_PAGE_SIZE - 1u) / HPEC_MM_PAGE_SIZE;
    order = order_for(pages);
    mm_free_pages(cpu_addr, order);
}

static uintptr_t default_map_single(void *dev, void *cpu_addr, size_t size,
                                    dma_dir_t dir)
{
    (void)dev;
    if (cpu_addr == NULL || size == 0u) {
        return 0u;
    }
    sync_dir(cpu_addr, size, dir);
    return (uintptr_t)cpu_addr;
}

static void default_unmap_single(void *dev, uintptr_t handle, size_t size,
                                 dma_dir_t dir)
{
    (void)dev;
    if (handle == 0u || size == 0u) {
        return;
    }
    sync_dir((void *)handle, size, dir);
}

static void default_sync_for_cpu(void *dev, uintptr_t handle, size_t size,
                                 dma_dir_t dir)
{
    (void)dev;
    if (handle == 0u || size == 0u) {
        return;
    }
    if (dir != DMA_TO_DEVICE) {
        hpec_dma_cache_invalidate_range((void *)handle, size);
    }
}

static void default_sync_for_device(void *dev, uintptr_t handle, size_t size,
                                    dma_dir_t dir)
{
    (void)dev;
    if (handle == 0u || size == 0u) {
        return;
    }
    if (dir == DMA_FROM_DEVICE) {
        hpec_dma_cache_invalidate_range((void *)handle, size);
    } else {
        hpec_dma_cache_clean_range((void *)handle, size);
    }
}

static hpec_dma_status_t default_map_sg(void *dev, dma_sg_t *sg, int nents,
                                        dma_dir_t dir, int *mapped)
{
    int i;

    (void)dev;
    if (mapped == NULL) {
        return HPEC_EINVAL;
    }
    *mapped = 0;
    if (sg == NULL || nents <= 0) {
        return HPEC_EINVAL;
    }
    for (i = 0; i < nents; i++) {
        if (sg[i].addr == 0u || sg[i].len == 0u) {
            return HPEC_EINVAL;
        }
        sg[i].addr = default_map_single(dev, (void *)sg[i].addr, sg[i].len,
                                        dir);
        if (sg[i].addr == 0u) {
            return HPEC_EIO;
        }
        (*mapped)++;
    }
    return HPEC_OK;
}

static void default_unmap_sg(void *dev, dma_sg_t *sg, int nents, dma_dir_t dir)
{
    int i;

    (void)dev;
    if (sg == NULL || nents <= 0) {
        return;
    }
    for (i = 0; i < nents; i++) {
        default_unmap_single(dev, sg[i].addr, sg[i].len, dir);
    }
}

static hpec_dma_status_t default_iommu_attach(void *iommu, void *dev)
{
    (void)iommu;
    (void)dev;
    return HPEC_ENOSYS;
}

static hpec_dma_status_t default_iommu_detach(void *iommu, void *dev)
{
    (void)iommu;
    (void)dev;
    return HPEC_ENOSYS;
}

static hpec_dma_status_t default_iommu_map(void *iommu, uintptr_t iova,
                                           uintptr_t phys, size_t size)
{
    (void)iommu;
    (void)iova;
    (void)phys;
    (void)size;
    return HPEC_ENOSYS;
}

static hpec_dma_status_t default_iommu_unmap(void *iommu, uintptr_t iova,
                                             size_t size)
{
    (void)iommu;
    (void)iova;
    (void)size;
    return HPEC_ENOSYS;
}

static const hpec_dma_ops_t g_default_ops = {
    default_alloc_coherent,
    default_free_coherent,
    default_map_single,
    default_unmap_single,
    default_sync_for_cpu,
    default_sync_for_device,
    default_map_sg,
    default_unmap_sg,
    default_iommu_attach,
    default_iommu_detach,
    default_iommu_map,
    default_iommu_unmap
};

void dma_init(void)
{
    if (g_ops == NULL) {
        g_ops = &g_default_ops;
    }
}

hpec_dma_status_t hpec_dma_ops_install(const hpec_dma_ops_t *ops)
{
    if (ops == NULL) {
        return HPEC_EINVAL;
    }
    g_ops = ops;
    return HPEC_OK;
}

bool hpec_dma_ready(void)
{
    return g_ops != NULL;
}

void *dma_alloc_coherent(void *dev, size_t size, uintptr_t *handle)
{
    if (g_ops == NULL || g_ops->alloc_coherent == NULL) {
        return NULL;
    }
    return g_ops->alloc_coherent(dev, size, handle);
}

void dma_free_coherent(void *dev, size_t size, void *cpu_addr, uintptr_t handle)
{
    if (g_ops == NULL || g_ops->free_coherent == NULL) {
        return;
    }
    g_ops->free_coherent(dev, size, cpu_addr, handle);
}

uintptr_t dma_map_single(void *dev, void *cpu_addr, size_t size, dma_dir_t dir)
{
    if (g_ops == NULL || g_ops->map_single == NULL) {
        return 0u;
    }
    return g_ops->map_single(dev, cpu_addr, size, dir);
}

void dma_unmap_single(void *dev, uintptr_t handle, size_t size, dma_dir_t dir)
{
    if (g_ops == NULL || g_ops->unmap_single == NULL) {
        return;
    }
    g_ops->unmap_single(dev, handle, size, dir);
}

void dma_sync_for_cpu(void *dev, uintptr_t handle, size_t size, dma_dir_t dir)
{
    if (g_ops == NULL || g_ops->sync_for_cpu == NULL) {
        return;
    }
    g_ops->sync_for_cpu(dev, handle, size, dir);
}

void dma_sync_for_device(void *dev, uintptr_t handle, size_t size, dma_dir_t dir)
{
    if (g_ops == NULL || g_ops->sync_for_device == NULL) {
        return;
    }
    g_ops->sync_for_device(dev, handle, size, dir);
}

hpec_dma_status_t dma_map_sg(void *dev, dma_sg_t *sg, int nents,
                             dma_dir_t dir, int *mapped)
{
    if (mapped == NULL) {
        return HPEC_EINVAL;
    }
    *mapped = 0;
    if (g_ops == NULL || g_ops->map_sg == NULL) {
        return HPEC_ENOSYS;
    }
    return g_ops->map_sg(dev, sg, nents, dir, mapped);
}

void dma_unmap_sg(void *dev, dma_sg_t *sg, int nents, dma_dir_t dir)
{
    if (g_ops == NULL || g_ops->unmap_sg == NULL) {
        return;
    }
    g_ops->unmap_sg(dev, sg, nents, dir);
}

hpec_dma_status_t iommu_attach_device(void *iommu, void *dev)
{
    if (g_ops == NULL || g_ops->iommu_attach == NULL) {
        return HPEC_ENOSYS;
    }
    return g_ops->iommu_attach(iommu, dev);
}

hpec_dma_status_t iommu_detach_device(void *iommu, void *dev)
{
    if (g_ops == NULL || g_ops->iommu_detach == NULL) {
        return HPEC_ENOSYS;
    }
    return g_ops->iommu_detach(iommu, dev);
}

hpec_dma_status_t iommu_map(void *iommu, uintptr_t iova, uintptr_t phys,
                            size_t size)
{
    if (g_ops == NULL || g_ops->iommu_map == NULL) {
        return HPEC_ENOSYS;
    }
    return g_ops->iommu_map(iommu, iova, phys, size);
}

hpec_dma_status_t iommu_unmap(void *iommu, uintptr_t iova, size_t size)
{
    if (g_ops == NULL || g_ops->iommu_unmap == NULL) {
        return HPEC_ENOSYS;
    }
    return g_ops->iommu_unmap(iommu, iova, size);
}
