/*
 * dma —— DMA 与缓存一致性接口
 * 对应文档: ../DMA与缓存一致性.md
 * 职责: DMA API（一致性/流式/scatter-gather）、cache 同步、IOMMU 适配。
 *
 * 设计约束：
 * 1. 所有 DMA 操作经 hpec_dma_ops 分派，禁止裸物理地址。
 * 2. 流式映射的方向与 cache 操作严格一致。
 * 3. IOMMU 未安装时返回错误，不允许设备越权访问内存。
 */
#ifndef KERNEL_DMA_H
#define KERNEL_DMA_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "hpec_status.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- 错误码：统一别名到 hpec_status_t ---- */
typedef hpec_status_t hpec_dma_status_t;

/* ---- DMA 方向：HPEC_ 规范名；旧名保留为兼容别名 ---- */
typedef enum {
    HPEC_DMA_TO_DEVICE = 0,
    HPEC_DMA_FROM_DEVICE,
    HPEC_DMA_BIDIRECTIONAL
} dma_dir_t;

#define DMA_TO_DEVICE      HPEC_DMA_TO_DEVICE
#define DMA_FROM_DEVICE    HPEC_DMA_FROM_DEVICE
#define DMA_BIDIRECTIONAL  HPEC_DMA_BIDIRECTIONAL

/* ---- scatter-gather ---- */
typedef struct dma_sg {
    uintptr_t addr;
    size_t len;
} dma_sg_t;

/* ---- DMA 操作集（平台实现注入） ---- */
typedef struct hpec_dma_ops {
    void *(*alloc_coherent)(void *dev, size_t size, uintptr_t *handle);
    void (*free_coherent)(void *dev, size_t size, void *cpu_addr,
                          uintptr_t handle);
    uintptr_t (*map_single)(void *dev, void *cpu_addr, size_t size,
                            dma_dir_t dir);
    void (*unmap_single)(void *dev, uintptr_t handle, size_t size,
                         dma_dir_t dir);
    void (*sync_for_cpu)(void *dev, uintptr_t handle, size_t size,
                         dma_dir_t dir);
    void (*sync_for_device)(void *dev, uintptr_t handle, size_t size,
                            dma_dir_t dir);
    hpec_dma_status_t (*map_sg)(void *dev, dma_sg_t *sg, int nents,
                                dma_dir_t dir, int *mapped);
    void (*unmap_sg)(void *dev, dma_sg_t *sg, int nents, dma_dir_t dir);
    hpec_dma_status_t (*iommu_attach)(void *iommu, void *dev);
    hpec_dma_status_t (*iommu_detach)(void *iommu, void *dev);
    hpec_dma_status_t (*iommu_map)(void *iommu, uintptr_t iova, uintptr_t phys,
                                   size_t size);
    hpec_dma_status_t (*iommu_unmap)(void *iommu, uintptr_t iova, size_t size);
} hpec_dma_ops_t;

/* ---- 生命周期与操作集注入 ---- */
void dma_init(void);
hpec_dma_status_t hpec_dma_ops_install(const hpec_dma_ops_t *ops);
bool hpec_dma_ready(void);

/* ---- 一致性映射 ---- */
void *dma_alloc_coherent(void *dev, size_t size, uintptr_t *handle);
void dma_free_coherent(void *dev, size_t size, void *cpu_addr, uintptr_t handle);

/* ---- 流式映射 ---- */
uintptr_t dma_map_single(void *dev, void *cpu_addr, size_t size, dma_dir_t dir);
void dma_unmap_single(void *dev, uintptr_t handle, size_t size, dma_dir_t dir);
void dma_sync_for_cpu(void *dev, uintptr_t handle, size_t size, dma_dir_t dir);
void dma_sync_for_device(void *dev, uintptr_t handle, size_t size, dma_dir_t dir);

/* ---- scatter-gather：状态经返回值，映射条目数经 *mapped 输出 ---- */
hpec_dma_status_t dma_map_sg(void *dev, dma_sg_t *sg, int nents,
                             dma_dir_t dir, int *mapped);
void dma_unmap_sg(void *dev, dma_sg_t *sg, int nents, dma_dir_t dir);

/* ---- IOMMU/SMMU ---- */
hpec_dma_status_t iommu_attach_device(void *iommu, void *dev);
hpec_dma_status_t iommu_detach_device(void *iommu, void *dev);
hpec_dma_status_t iommu_map(void *iommu, uintptr_t iova, uintptr_t phys,
                            size_t size);
hpec_dma_status_t iommu_unmap(void *iommu, uintptr_t iova, size_t size);

/* ---- 平台 cache 钩子（默认 ops 使用，生产平台覆盖） ---- */
void hpec_dma_cache_clean_range(void *addr, size_t size);
void hpec_dma_cache_invalidate_range(void *addr, size_t size);
void hpec_dma_cache_flush_range(void *addr, size_t size);

#ifdef __cplusplus
}
#endif

#endif /* KERNEL_DMA_H */
