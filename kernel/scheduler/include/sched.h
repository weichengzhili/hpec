/*
 * scheduler —— 进程调度接口
 * 对应文档: ../进程调度.md
 * 职责: 调度策略/参数校验、CPU 亲和性、核心隔离、优先级天花板、deadline 统计。
 *
 * 设计约束：
 * 1. 策略参数按 CFS/FIFO/RR/DEADLINE 分别校验，非法组合直接拒绝。
 * 2. 任务状态保存在静态表；真实上下文切换由平台 hpec_sched_apply 落地。
 * 3. 亲和性不得包含未上线或已隔离的 CPU，隔离核心只服务显式绑定任务。
 * 4. deadline 超期必须可检测并上报，不允许静默丢弃。
 */
#ifndef KERNEL_SCHED_H
#define KERNEL_SCHED_H

#include <stdbool.h>
#include <stdint.h>

#include "hpec_status.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- 错误码：统一别名到 hpec_status_t ---- */
typedef hpec_status_t hpec_sched_status_t;
#define HPEC_SCHED_OK HPEC_OK
#define HPEC_SCHED_EINVAL HPEC_EINVAL
#define HPEC_SCHED_ENOMEM HPEC_ENOMEM
#define HPEC_SCHED_ENOENT HPEC_ENOENT
#define HPEC_SCHED_EBUSY HPEC_EBUSY
#define HPEC_SCHED_EPERM HPEC_EPERM
#define HPEC_SCHED_ENOSYS HPEC_ENOSYS

/* ---- 规模与参数范围 ---- */
#define HPEC_SCHED_MAX_TASKS 64u
#define HPEC_SCHED_MAX_CPUS 64u
#define HPEC_SCHED_PRIO_MIN 1
#define HPEC_SCHED_PRIO_MAX 99
#define HPEC_SCHED_NICE_MIN (-20)
#define HPEC_SCHED_NICE_MAX 19
#define HPEC_SCHED_MAX_CEILINGS 32u

/* ---- 调度策略：HPEC_ 规范名；旧名保留为兼容别名 ---- */
typedef enum {
    HPEC_SCHED_NORMAL = 0,     /* CFS */
    HPEC_SCHED_FIFO,           /* 实时 FIFO */
    HPEC_SCHED_RR,             /* 实时轮转 */
    HPEC_SCHED_DEADLINE,       /* 截止时间调度 */
} sched_policy_t;

#define SCHED_NORMAL    HPEC_SCHED_NORMAL
#define SCHED_FIFO      HPEC_SCHED_FIFO
#define SCHED_RR        HPEC_SCHED_RR
#define SCHED_DEADLINE  HPEC_SCHED_DEADLINE

/* ---- 调度参数 ---- */
typedef struct {
    sched_policy_t policy;
    int32_t priority;      /* 实时优先级 1-99；非实时必须为 0 */
    int32_t nice;          /* CFS nice 值 -20..19；实时必须为 0 */
    uint64_t runtime_ns;   /* deadline 运行时间 */
    uint64_t deadline_ns;
    uint64_t period_ns;
} sched_param_t;

/* ---- 平台适配钩子（弱实现，生产平台必须覆盖） ---- */
int hpec_sched_apply(uint32_t tid, const sched_param_t *param);
int hpec_sched_apply_affinity(uint32_t tid, uint64_t cpu_mask);
uint64_t hpec_sched_online_mask(void);
void hpec_sched_deadline_miss(uint32_t tid, uint64_t runtime_ns,
                              uint64_t deadline_ns);
void hpec_sched_fatal(const char *reason);

/* ---- 生命周期 ---- */
void sched_init(void);

/* ---- 策略 ---- */
int sched_set_policy(uint32_t tid, const sched_param_t *param);
int sched_get_policy(uint32_t tid, sched_param_t *param);
int sched_task_release(uint32_t tid);
uint32_t sched_task_count(void);

/* ---- CPU 亲和性 ---- */
int sched_set_affinity(uint32_t tid, uint64_t cpu_mask);
uint64_t sched_get_affinity(uint32_t tid);

/* ---- 实时任务隔离（isolcpus/cpuset） ---- */
int sched_isolate_cpu(uint32_t cpu);
int sched_release_cpu(uint32_t cpu);
bool sched_cpu_isolated(uint32_t cpu);
uint64_t sched_isolated_mask(void);

/* ---- 优先级反转防护（优先级天花板） ---- */
int sched_priority_ceil(uint32_t mutex_id, int32_t ceiling);
int32_t sched_get_priority_ceil(uint32_t mutex_id);

/* ---- deadline 统计：状态经返回值，是否超期经 *missed 输出 ---- */
hpec_sched_status_t sched_account_deadline(uint32_t tid, uint64_t runtime_ns,
                                           bool *missed);
uint64_t sched_deadline_misses(void);

#ifdef __cplusplus
}
#endif

#endif /* KERNEL_SCHED_H */
