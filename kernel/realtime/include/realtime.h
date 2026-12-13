/*
 * realtime —— 实时内核与 PREEMPT_RT 接口
 * 对应文档: ../实时内核与PREEMPT_RT.md
 * 职责: 抢占模型切换、中断线程化、实时核隔离、hrtimer、延迟测量。
 *
 * 设计约束：
 * 1. 抢占模型切换必须由平台确认内核支持，否则返回 ENOSYS，不假装生效。
 * 2. hrtimer 由平台时钟钩子落地，重复/未激活取消显式报错。
 * 3. 延迟测量为单实例，嵌套启动计为错误而非静默覆盖。
 * 4. 延迟超过预算必须计数并上报平台，不允许静默丢弃。
 */
#ifndef KERNEL_REALTIME_H
#define KERNEL_REALTIME_H

#include <stdbool.h>
#include <stdint.h>

#include "hpec_status.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- 错误码：统一别名到 hpec_status_t ---- */
typedef hpec_status_t hpec_rt_status_t;
#define HPEC_RT_OK HPEC_OK
#define HPEC_RT_EINVAL HPEC_EINVAL
#define HPEC_RT_EBUSY HPEC_EBUSY
#define HPEC_RT_ENOENT HPEC_ENOENT
#define HPEC_RT_ENOSYS HPEC_ENOSYS
#define HPEC_RT_ESTATE HPEC_ESTATE

#define HPEC_RT_MAX_TIMERS 32u

/* ---- 抢占模型：HPEC_ 规范名；旧名保留为兼容别名 ---- */
typedef enum {
    HPEC_PREEMPT_NONE = 0,
    HPEC_PREEMPT_VOLUNTARY,
    HPEC_PREEMPT_FULL,          /* 完全抢占 */
    HPEC_PREEMPT_RT,            /* 实时补丁 */
} preempt_model_t;

#define PREEMPT_NONE      HPEC_PREEMPT_NONE
#define PREEMPT_VOLUNTARY HPEC_PREEMPT_VOLUNTARY
#define PREEMPT_FULL      HPEC_PREEMPT_FULL
#define PREEMPT_RT        HPEC_PREEMPT_RT

/* ---- 平台适配钩子（弱实现，生产平台必须覆盖） ---- */
bool hpec_rt_kernel_supports_rt(void);
uint64_t hpec_rt_now_ns(void);
int hpec_rt_hrtimer_program(uint64_t *timer, uint64_t expires_ns);
int hpec_rt_hrtimer_cancel(uint64_t *timer);
void hpec_rt_latency_violation(uint64_t observed_ns, uint64_t budget_ns);
void hpec_rt_fatal(const char *reason);

/* ---- 生命周期 ---- */
void realtime_init(void);

/* ---- 抢占模型 ---- */
preempt_model_t preempt_get_model(void);
int preempt_enable_rt(void);
int preempt_disable_rt(void);

/* ---- 中断线程化（实时补丁特性） ---- */
int irq_force_threaded(uint32_t irq, bool threaded);

/* ---- 核心隔离（isolcpus/nohz），委托 scheduler ---- */
int rt_isolate_cpu(uint32_t cpu);
int rt_unisolate_cpu(uint32_t cpu);

/* ---- 高精度时钟（hrtimer） ---- */
int hrtimer_start(uint64_t *timer, uint64_t expires_ns);
int hrtimer_cancel(uint64_t *timer);
bool hrtimer_active(const uint64_t *timer);

/* ---- 延迟测量 ---- */
void latency_measure_start(void);
uint64_t latency_measure_stop_ns(void);
int rt_set_latency_budget(uint64_t budget_ns);
uint64_t rt_latency_max_ns(void);
uint32_t rt_latency_violations(void);
uint32_t rt_measure_errors(void);

#ifdef __cplusplus
}
#endif

#endif /* KERNEL_REALTIME_H */
