/*
 * mm —— 内核内存管理接口
 * 对应文档: ../内存管理.md
 * 职责: buddy 页分配、slab 小对象、vmalloc、映射、统计、水位与回收。
 *
 * 设计约束：
 * 1. buddy 分配/合并必须正确，释放的页可被再次分配。
 * 2. 小对象走固定 size-class 的 slab，块头保存归属，kfree 无泄漏。
 * 3. 物理映射、回收、OOM 由平台强符号覆盖，通用层不假设 MMU。
 * 4. 所有共享状态由 kernel/lock 保护。
 */
#ifndef KERNEL_MM_H
#define KERNEL_MM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "lock.h"
#include "hpec_status.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- 错误码：统一别名到 hpec_status_t ---- */
typedef hpec_status_t hpec_mm_status_t;

#define HPEC_MM_PAGE_SHIFT 12u
#define HPEC_MM_PAGE_SIZE 4096u
#define HPEC_MM_MAX_ORDER 12u
#define HPEC_MM_DEFAULT_PAGES 256u

/* ---- 生命周期：传入物理 arena；NULL 时使用默认静态 arena ---- */
void mm_init(void *arena, uint64_t pages);

/* ---- 页分配（buddy） ---- */
void *mm_alloc_pages(uint32_t order);
void mm_free_pages(void *page_base, uint32_t order);

/* ---- slab 小对象 / 大块 kmalloc ---- */
void *mm_kmalloc(size_t size);
void *mm_kzalloc(size_t size);
void mm_kfree(void *page_base);

/* ---- 虚拟连续 ---- */
void *mm_vmalloc(size_t size);
void mm_vfree(void *page_base);

/* ---- 内存映射（用户态/DMA，平台 MMU 钩子） ---- */
hpec_mm_status_t mm_mmap(void *vma, uintptr_t phys, size_t size);
hpec_mm_status_t mm_munmap(void *vma, size_t size);

/* ---- 统计 / 水位 / 回收 / OOM ---- */
uint64_t mm_total_pages(void);
uint64_t mm_free_page_count(void);
void mm_set_watermark(uint64_t pages);
/* 状态经返回值，是否低于水位经 *below 输出；未初始化返回 ESTATE。 */
hpec_mm_status_t mm_watermark_check(bool *below);
void mm_reclaim(void);
void mm_oom_notify(uint32_t reason);

/* ---- 平台适配钩子（弱实现，生产平台必须覆盖） ---- */
void *hpec_mm_map_phys(uintptr_t phys, size_t size);
void hpec_mm_unmap_phys(void *virt, size_t size);
void hpec_mm_reclaim(void);
void hpec_mm_oom_notify(uint32_t reason);
void hpec_mm_fatal(const char *reason);

#ifdef __cplusplus
}
#endif

#endif /* KERNEL_MM_H */
