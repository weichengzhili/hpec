/*
 * dma-engine —— RK3588 DMA 引擎接口
 * 对应文档: ../04-rk3588/rk3588-06-DMA引擎.md
 * 职责: DMA 通道、描述符、传输接口；DMA API 见 kernel/dma.h。
 */
#ifndef RK3588_DMA_H
#define RK3588_DMA_H

#include <stdint.h>
#include <stddef.h>

#include "dma.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- 传输描述符（scatter-gather，控制器视角） ---- */
typedef struct {
    uintptr_t src;
    uintptr_t dst;
    size_t len;
} dma_sg_entry_t;

/* ---- 传输接口 ---- */
typedef void (*dma_complete_cb_t)(void *arg);
int dma_transfer(uint32_t channel, const dma_sg_entry_t *sg, size_t sg_count,
                 dma_complete_cb_t cb, void *arg);
int dma_wait_complete(uint32_t channel, uint32_t timeout_ms);

#ifdef __cplusplus
}
#endif

#endif /* RK3588_DMA_H */
