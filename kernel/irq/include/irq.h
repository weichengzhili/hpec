/*
 * irq —— 中断与下半部接口
 * 对应文档: ../中断与下半部.md
 * 职责: 中断注册/释放/控制、共享中断分发、softirq、tasklet、统计与风暴检测。
 *
 * 设计约束：
 * 1. 中断表、softirq 表、tasklet 环均由 kernel/lock 保护。
 * 2. 上半部只做短操作；线程化下半部通过平台钩子唤醒。
 * 3. 中断控制器操作由平台强符号覆盖，未安装时显式返回 ENOSYS。
 * 4. 中断风暴按阈值回调平台降级钩子，不静默丢弃中断。
 */
#ifndef KERNEL_IRQ_H
#define KERNEL_IRQ_H

#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

#include "lock.h"
#include "hpec_status.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- 错误码：统一别名到 hpec_status_t ---- */
typedef hpec_status_t hpec_irq_status_t;
#define HPEC_IRQ_OK HPEC_OK
#define HPEC_IRQ_EINVAL HPEC_EINVAL
#define HPEC_IRQ_EBUSY HPEC_EBUSY
#define HPEC_IRQ_ENOENT HPEC_ENOENT
#define HPEC_IRQ_ENOSYS HPEC_ENOSYS
#define HPEC_IRQ_EIO HPEC_EIO
#define HPEC_IRQ_ESTATE HPEC_ESTATE
#define HPEC_IRQ_EFULL HPEC_EFULL

/* ---- 规模上限（静态池，无动态分配） ---- */
#define HPEC_IRQ_MAX 256u
#define HPEC_IRQ_ACTIONS 4u
#define HPEC_IRQ_SOFTIRQ_MAX 64u
#define HPEC_IRQ_TASKLET_MAX 64u

/* ---- 注册 flags ---- */
#define HPEC_IRQ_FLAG_SHARED 1u
#define HPEC_IRQ_FLAG_NO_AUTOEN 2u
#define HPEC_IRQ_FLAG_THREADED 4u

/* ---- handler 返回值 ---- */
#define HPEC_IRQ_NONE 0u
#define HPEC_IRQ_HANDLED 1u

/* ---- 中断处理函数 ---- */
typedef uint32_t (*irq_handler_t)(uint32_t irq, void *dev_id);
typedef uint32_t (*irq_thread_fn_t)(uint32_t irq, void *dev_id);
typedef void (*softirq_fn_t)(void *softirq_arg);
typedef void (*tasklet_fn_t)(uintptr_t tasklet_data);

/* ---- 平台适配钩子（弱实现，生产平台必须覆盖） ---- */
bool hpec_irq_controller_ready(void);
int hpec_irq_controller_enable(uint32_t irq);
int hpec_irq_controller_disable(uint32_t irq);
int hpec_irq_controller_set_affinity(uint32_t irq, uint64_t cpu_mask);
void hpec_irq_thread_wake(uint32_t irq, void *dev_id);
void hpec_irq_softirq_wake(void);
void hpec_irq_tasklet_wake(void);
void hpec_irq_storm_notify(uint32_t irq, uint64_t count);
void hpec_irq_fatal(const char *reason);

/* ---- 生命周期 ---- */
void irq_init(void);

/* ---- 中断注册 ---- */
int irq_request(uint32_t irq, irq_handler_t handler, uint32_t flags,
                const char *name, void *dev_id);
int irq_request_threaded(uint32_t irq, irq_handler_t handler,
                         irq_thread_fn_t thread_fn, uint32_t flags,
                         const char *name, void *dev_id);
int irq_free(uint32_t irq, void *dev_id);

/* 运行期切换线程化模式：置位要求已注册 thread_fn，否则返回 ENOSYS。 */
int irq_set_threaded(uint32_t irq, bool threaded);

/* ---- 中断控制 ---- */
int irq_enable(uint32_t irq);
int irq_disable(uint32_t irq);
int irq_set_affinity(uint32_t irq, uint64_t cpu_mask);

/* ---- 平台中断入口 / 线程化下半部入口 ---- */
int irq_dispatch(uint32_t irq);
int irq_thread_dispatch(uint32_t irq, void *dev_id);

/* ---- softirq ---- */
int softirq_register(uint32_t nr, softirq_fn_t fn, void *softirq_arg);
int softirq_unregister(uint32_t nr);
int softirq_raise(uint32_t softirq);
int softirq_run(uint32_t budget);

/* ---- tasklet ---- */
int tasklet_schedule(tasklet_fn_t fn, uintptr_t tasklet_data);
int tasklet_run(uint32_t budget);

/* ---- 统计与风暴控制 ---- */
uint64_t irq_count(uint32_t irq);
void irq_set_storm_limit(uint32_t limit);
uint32_t irq_get_storm_limit(void);

#ifdef __cplusplus
}
#endif

#endif /* KERNEL_IRQ_H */
