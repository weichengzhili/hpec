/*
 * workqueue —— 工作队列与内核线程接口
 * 对应文档: ../工作队列与内核线程.md
 * 职责: 系统/专用 workqueue、延迟工作、flush/cancel、kthread 适配。
 *
 * 设计约束：
 * 1. 工作项使用静态队列，不在中断上下文分配内存。
 * 2. 队列状态由 kernel/lock 的 ticket 自旋锁保护。
 * 3. 工作函数在队列锁外执行，允许睡眠。
 * 4. 延迟工作由 workqueue_tick 推进，平台定时器负责调用。
 * 5. kthread 由平台强符号提供，通用层不伪造线程。
 */
#ifndef KERNEL_WORKQUEUE_H
#define KERNEL_WORKQUEUE_H

#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

#include "lock.h"
#include "hpec_status.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- 错误码：统一别名到 hpec_status_t，保持旧符号名 ---- */
typedef hpec_status_t hpec_wq_status_t;
#define HPEC_WQ_OK HPEC_OK
#define HPEC_WQ_EINVAL HPEC_EINVAL
#define HPEC_WQ_EBUSY HPEC_EBUSY
#define HPEC_WQ_ENOMEM HPEC_ENOMEM
#define HPEC_WQ_ENOSYS HPEC_ENOSYS
#define HPEC_WQ_ESTATE HPEC_ESTATE
#define HPEC_WQ_EFULL HPEC_EFULL

/* ---- 规模上限 ---- */
#define HPEC_WQ_MAX 8u
#define HPEC_WQ_NAME_MAX 32u

/* ---- 工作项状态 ---- */
#define HPEC_WORK_IDLE 0u
#define HPEC_WORK_QUEUED 1u
#define HPEC_WORK_RUNNING 2u
#define HPEC_WORK_DELAYED 3u

typedef void (*work_fn_t)(void *work_ctx);

typedef struct work_struct {
    work_fn_t work_fn;
    void *work_ctx;
    _Atomic uint32_t state;
    struct work_struct *next;
    void *wq;
    uint32_t delay_ms;
    uint64_t due_ms;
} work_struct_t;

/* ---- 生命周期 ---- */
void work_init(work_struct_t *work, work_fn_t work_fn, void *work_ctx);
void workqueue_init(void);
void workqueue_tick(uint32_t elapsed_ms);

/* ---- 系统 workqueue ---- */
int schedule_work(work_struct_t *work);
int schedule_delayed_work(work_struct_t *work, uint32_t delay_ms);
bool flush_work(work_struct_t *work);
bool cancel_work(work_struct_t *work);

/* ---- 专用 workqueue ---- */
typedef struct workqueue workqueue_t;
workqueue_t *alloc_workqueue(const char *name, uint32_t wq_flags, int32_t nice);
int queue_work(workqueue_t *wq, work_struct_t *work);
void destroy_workqueue(workqueue_t *wq);

/* 平台 worker 线程调用：最多执行 budget 个工作项。 */
int workqueue_run(workqueue_t *wq, uint32_t budget);
int workqueue_run_system(uint32_t budget);

/* ---- 内核线程：平台强符号实现 ---- */
typedef int (*thread_fn_t)(void *thread_ctx);
void *kthread_run(thread_fn_t thread_fn, void *thread_ctx, const char *name);
int kthread_stop(void *thread);
bool kthread_should_stop(void);

/* ---- 平台适配钩子（弱实现，生产平台必须覆盖） ---- */
void hpec_wq_wake(workqueue_t *wq);
void hpec_wq_wait(work_struct_t *work);
void hpec_wq_fatal(const char *reason);
void *hpec_kthread_create(thread_fn_t work_fn, void *work_ctx, const char *name);
int hpec_kthread_stop(void *thread);
bool hpec_kthread_should_stop(void);

#ifdef __cplusplus
}
#endif

#endif /* KERNEL_WORKQUEUE_H */
