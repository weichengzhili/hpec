/*
 * sched.c —— 调度策略管理层实现
 * 职责: 任务策略表、参数校验、亲和性/隔离、优先级天花板、deadline 统计。
 *
 * 说明：真实上下文切换、运行队列与负载均衡由平台钩子实现；本层负责
 *       策略合法性、状态一致性与可审计的错误返回。
 */

#include "sched.h"
#include "lock.h"

#include <stdatomic.h>

#if defined(__GNUC__) || defined(__clang__)
#define HPEC_SCHED_WEAK __attribute__((weak))
#else
#define HPEC_SCHED_WEAK
#endif

typedef struct {
    uint32_t tid;
    bool used;
    sched_param_t param;
    uint64_t cpu_mask;
} sched_task_t;

static sched_task_t g_tasks[HPEC_SCHED_MAX_TASKS];
static int32_t g_ceilings[HPEC_SCHED_MAX_CEILINGS];
static uint64_t g_isolated_mask;
static spinlock_t g_sched_lock;
static _Atomic uint64_t g_deadline_misses;
static bool g_sched_inited;

HPEC_SCHED_WEAK int hpec_sched_apply(uint32_t tid, const sched_param_t *param)
{
    (void)tid;
    (void)param;
    return HPEC_SCHED_ENOSYS;
}

HPEC_SCHED_WEAK int hpec_sched_apply_affinity(uint32_t tid, uint64_t cpu_mask)
{
    (void)tid;
    (void)cpu_mask;
    return HPEC_SCHED_ENOSYS;
}

HPEC_SCHED_WEAK uint64_t hpec_sched_online_mask(void)
{
    return 0u;
}

HPEC_SCHED_WEAK void hpec_sched_deadline_miss(uint32_t tid, uint64_t runtime_ns,
                                              uint64_t deadline_ns)
{
    (void)tid;
    (void)runtime_ns;
    (void)deadline_ns;
}

HPEC_SCHED_WEAK void hpec_sched_fatal(const char *reason)
{
    (void)reason;
#if defined(__GNUC__) || defined(__clang__)
    __builtin_trap();
#else
    for (;;) {
    }
#endif
}

void sched_init(void)
{
    uint32_t i;

    if (g_sched_inited) {
        return;
    }
    spin_lock_init(&g_sched_lock);
    for (i = 0u; i < HPEC_SCHED_MAX_TASKS; i++) {
        g_tasks[i].tid = 0u;
        g_tasks[i].used = false;
        g_tasks[i].param.policy = SCHED_NORMAL;
        g_tasks[i].param.priority = 0;
        g_tasks[i].param.nice = 0;
        g_tasks[i].param.runtime_ns = 0u;
        g_tasks[i].param.deadline_ns = 0u;
        g_tasks[i].param.period_ns = 0u;
        g_tasks[i].cpu_mask = 0u;
    }
    for (i = 0u; i < HPEC_SCHED_MAX_CEILINGS; i++) {
        g_ceilings[i] = -1;
    }
    g_isolated_mask = 0u;
    atomic_init(&g_deadline_misses, 0u);
    g_sched_inited = true;
}

static int validate_param(const sched_param_t *param)
{
    if (param == NULL) {
        return HPEC_SCHED_EINVAL;
    }
    switch (param->policy) {
    case SCHED_NORMAL:
        if (param->priority != 0) {
            return HPEC_SCHED_EINVAL;
        }
        if (param->nice < HPEC_SCHED_NICE_MIN ||
            param->nice > HPEC_SCHED_NICE_MAX) {
            return HPEC_SCHED_EINVAL;
        }
        if (param->runtime_ns != 0u || param->deadline_ns != 0u ||
            param->period_ns != 0u) {
            return HPEC_SCHED_EINVAL;
        }
        break;
    case SCHED_FIFO:
    case SCHED_RR:
        if (param->priority < HPEC_SCHED_PRIO_MIN ||
            param->priority > HPEC_SCHED_PRIO_MAX) {
            return HPEC_SCHED_EINVAL;
        }
        if (param->nice != 0) {
            return HPEC_SCHED_EINVAL;
        }
        if (param->runtime_ns != 0u || param->deadline_ns != 0u ||
            param->period_ns != 0u) {
            return HPEC_SCHED_EINVAL;
        }
        break;
    case SCHED_DEADLINE:
        if (param->priority != 0 || param->nice != 0) {
            return HPEC_SCHED_EINVAL;
        }
        if (param->runtime_ns == 0u || param->deadline_ns == 0u ||
            param->period_ns == 0u) {
            return HPEC_SCHED_EINVAL;
        }
        if (param->runtime_ns > param->deadline_ns) {
            return HPEC_SCHED_EINVAL;
        }
        if (param->deadline_ns > param->period_ns) {
            return HPEC_SCHED_EINVAL;
        }
        break;
    default:
        return HPEC_SCHED_EINVAL;
    }
    return HPEC_SCHED_OK;
}

static sched_task_t *sched_lookup_task_locked(uint32_t tid)
{
    uint32_t i;

    for (i = 0u; i < HPEC_SCHED_MAX_TASKS; i++) {
        if (g_tasks[i].used && g_tasks[i].tid == tid) {
            return &g_tasks[i];
        }
    }
    return NULL;
}

static sched_task_t *sched_alloc_task_slot(uint32_t tid, uint64_t online_mask)
{
    uint32_t i;

    for (i = 0u; i < HPEC_SCHED_MAX_TASKS; i++) {
        if (g_tasks[i].used) {
            continue;
        }
        g_tasks[i].used = true;
        g_tasks[i].tid = tid;
        g_tasks[i].param.policy = SCHED_NORMAL;
        g_tasks[i].param.priority = 0;
        g_tasks[i].param.nice = 0;
        g_tasks[i].param.runtime_ns = 0u;
        g_tasks[i].param.deadline_ns = 0u;
        g_tasks[i].param.period_ns = 0u;
        g_tasks[i].cpu_mask = online_mask;
        return &g_tasks[i];
    }
    return NULL;
}

int sched_set_policy(uint32_t tid, const sched_param_t *param)
{
    uint64_t irq_flags;
    uint64_t online;
    sched_task_t *task;
    sched_param_t old_param;
    bool had_old = false;
    int ret;

    ret = validate_param(param);
    if (ret != HPEC_SCHED_OK) {
        return ret;
    }
    online = hpec_sched_online_mask();

    spin_lock_irqsave(&g_sched_lock, &irq_flags);
    task = sched_lookup_task_locked(tid);
    if (task == NULL) {
        task = sched_alloc_task_slot(tid, online);
        if (task == NULL) {
            spin_unlock_irqrestore(&g_sched_lock, irq_flags);
            return HPEC_SCHED_ENOMEM;
        }
    } else {
        old_param = task->param;
        had_old = true;
    }
    task->param = *param;
    spin_unlock_irqrestore(&g_sched_lock, irq_flags);

    ret = hpec_sched_apply(tid, param);
    if (ret == HPEC_SCHED_OK) {
        return HPEC_SCHED_OK;
    }

    /* 回滚时按 tid 重新定位，避免使用可能已被回收的槽位指针。 */
    spin_lock_irqsave(&g_sched_lock, &irq_flags);
    task = sched_lookup_task_locked(tid);
    if (task != NULL) {
        if (had_old) {
            task->param = old_param;
        } else {
            task->used = false;
            task->tid = 0u;
        }
    }
    spin_unlock_irqrestore(&g_sched_lock, irq_flags);
    return ret;
}

int sched_get_policy(uint32_t tid, sched_param_t *param)
{
    uint64_t irq_flags;
    sched_task_t *task;

    if (param == NULL) {
        return HPEC_SCHED_EINVAL;
    }
    spin_lock_irqsave(&g_sched_lock, &irq_flags);
    task = sched_lookup_task_locked(tid);
    if (task == NULL) {
        spin_unlock_irqrestore(&g_sched_lock, irq_flags);
        return HPEC_SCHED_ENOENT;
    }
    *param = task->param;
    spin_unlock_irqrestore(&g_sched_lock, irq_flags);
    return HPEC_SCHED_OK;
}

int sched_task_release(uint32_t tid)
{
    uint64_t irq_flags;
    sched_task_t *task;

    spin_lock_irqsave(&g_sched_lock, &irq_flags);
    task = sched_lookup_task_locked(tid);
    if (task == NULL) {
        spin_unlock_irqrestore(&g_sched_lock, irq_flags);
        return HPEC_SCHED_ENOENT;
    }
    task->used = false;
    task->tid = 0u;
    task->cpu_mask = 0u;
    spin_unlock_irqrestore(&g_sched_lock, irq_flags);
    return HPEC_SCHED_OK;
}

uint32_t sched_task_count(void)
{
    uint64_t irq_flags;
    uint32_t i;
    uint32_t count = 0u;

    spin_lock_irqsave(&g_sched_lock, &irq_flags);
    for (i = 0u; i < HPEC_SCHED_MAX_TASKS; i++) {
        if (g_tasks[i].used) {
            count++;
        }
    }
    spin_unlock_irqrestore(&g_sched_lock, irq_flags);
    return count;
}

int sched_set_affinity(uint32_t tid, uint64_t cpu_mask)
{
    uint64_t irq_flags;
    uint64_t online;
    uint64_t isolated;
    uint64_t old_mask = 0u;
    sched_task_t *task;
    bool created = false;
    int ret;

    if (cpu_mask == 0u) {
        return HPEC_SCHED_EINVAL;
    }
    online = hpec_sched_online_mask();
    if (online == 0u) {
        return HPEC_SCHED_ENOSYS;
    }
    if ((cpu_mask & ~online) != 0u) {
        return HPEC_SCHED_EINVAL;
    }

    spin_lock_irqsave(&g_sched_lock, &irq_flags);
    isolated = g_isolated_mask;
    spin_unlock_irqrestore(&g_sched_lock, irq_flags);
    if ((cpu_mask & isolated) != 0u) {
        return HPEC_SCHED_EBUSY;
    }

    spin_lock_irqsave(&g_sched_lock, &irq_flags);
    task = sched_lookup_task_locked(tid);
    if (task == NULL) {
        task = sched_alloc_task_slot(tid, online);
        if (task == NULL) {
            spin_unlock_irqrestore(&g_sched_lock, irq_flags);
            return HPEC_SCHED_ENOMEM;
        }
        created = true;
    }
    old_mask = task->cpu_mask;
    task->cpu_mask = cpu_mask;
    spin_unlock_irqrestore(&g_sched_lock, irq_flags);

    ret = hpec_sched_apply_affinity(tid, cpu_mask);
    if (ret == HPEC_SCHED_OK) {
        return HPEC_SCHED_OK;
    }

    /* 回滚时按 tid 重新定位，避免使用可能已被回收的槽位指针。 */
    spin_lock_irqsave(&g_sched_lock, &irq_flags);
    task = sched_lookup_task_locked(tid);
    if (task != NULL) {
        if (created) {
            task->used = false;
            task->tid = 0u;
            task->cpu_mask = 0u;
        } else {
            task->cpu_mask = old_mask;
        }
    }
    spin_unlock_irqrestore(&g_sched_lock, irq_flags);
    return ret;
}

uint64_t sched_get_affinity(uint32_t tid)
{
    uint64_t irq_flags;
    sched_task_t *task;
    uint64_t mask;

    spin_lock_irqsave(&g_sched_lock, &irq_flags);
    task = sched_lookup_task_locked(tid);
    mask = task != NULL ? task->cpu_mask : 0u;
    spin_unlock_irqrestore(&g_sched_lock, irq_flags);
    return mask;
}

int sched_isolate_cpu(uint32_t cpu)
{
    uint64_t irq_flags;
    uint64_t online;
    uint32_t i;
    uint32_t online_count = 0u;
    uint32_t isolated_count = 0u;
    uint64_t bit;

    if (cpu >= HPEC_SCHED_MAX_CPUS) {
        return HPEC_SCHED_EINVAL;
    }
    online = hpec_sched_online_mask();
    if (online == 0u) {
        return HPEC_SCHED_ENOSYS;
    }
    bit = (uint64_t)1u << cpu;
    if ((online & bit) == 0u) {
        return HPEC_SCHED_ENOENT;
    }
    if (cpu == 0u) {
        /* 引导 CPU 必须保持可调度，隔离它会破坏系统前进性。 */
        return HPEC_SCHED_EPERM;
    }

    spin_lock_irqsave(&g_sched_lock, &irq_flags);
    if ((g_isolated_mask & bit) != 0u) {
        spin_unlock_irqrestore(&g_sched_lock, irq_flags);
        return HPEC_SCHED_EBUSY;
    }
    for (i = 0u; i < HPEC_SCHED_MAX_CPUS; i++) {
        uint64_t probe = (uint64_t)1u << i;
        if ((online & probe) != 0u) {
            online_count++;
        }
        if ((g_isolated_mask & probe) != 0u) {
            isolated_count++;
        }
    }
    if (isolated_count + 1u >= online_count) {
        spin_unlock_irqrestore(&g_sched_lock, irq_flags);
        return HPEC_SCHED_EBUSY;
    }
    g_isolated_mask |= bit;
    spin_unlock_irqrestore(&g_sched_lock, irq_flags);
    return HPEC_SCHED_OK;
}

int sched_release_cpu(uint32_t cpu)
{
    uint64_t irq_flags;
    uint64_t bit;

    if (cpu >= HPEC_SCHED_MAX_CPUS) {
        return HPEC_SCHED_EINVAL;
    }
    bit = (uint64_t)1u << cpu;
    spin_lock_irqsave(&g_sched_lock, &irq_flags);
    if ((g_isolated_mask & bit) == 0u) {
        spin_unlock_irqrestore(&g_sched_lock, irq_flags);
        return HPEC_SCHED_ENOENT;
    }
    g_isolated_mask &= ~bit;
    spin_unlock_irqrestore(&g_sched_lock, irq_flags);
    return HPEC_SCHED_OK;
}

bool sched_cpu_isolated(uint32_t cpu)
{
    uint64_t irq_flags;
    bool isolated;

    if (cpu >= HPEC_SCHED_MAX_CPUS) {
        return false;
    }
    spin_lock_irqsave(&g_sched_lock, &irq_flags);
    isolated = (g_isolated_mask & ((uint64_t)1u << cpu)) != 0u;
    spin_unlock_irqrestore(&g_sched_lock, irq_flags);
    return isolated;
}

uint64_t sched_isolated_mask(void)
{
    uint64_t irq_flags;
    uint64_t mask;

    spin_lock_irqsave(&g_sched_lock, &irq_flags);
    mask = g_isolated_mask;
    spin_unlock_irqrestore(&g_sched_lock, irq_flags);
    return mask;
}

int sched_priority_ceil(uint32_t mutex_id, int32_t ceiling)
{
    uint64_t irq_flags;

    if (mutex_id >= HPEC_SCHED_MAX_CEILINGS) {
        return HPEC_SCHED_EINVAL;
    }
    if (ceiling < 0 || ceiling > HPEC_SCHED_PRIO_MAX) {
        return HPEC_SCHED_EINVAL;
    }
    spin_lock_irqsave(&g_sched_lock, &irq_flags);
    g_ceilings[mutex_id] = ceiling;
    spin_unlock_irqrestore(&g_sched_lock, irq_flags);
    return HPEC_SCHED_OK;
}

int32_t sched_get_priority_ceil(uint32_t mutex_id)
{
    uint64_t irq_flags;
    int32_t ceiling;

    if (mutex_id >= HPEC_SCHED_MAX_CEILINGS) {
        return -1;
    }
    spin_lock_irqsave(&g_sched_lock, &irq_flags);
    ceiling = g_ceilings[mutex_id];
    spin_unlock_irqrestore(&g_sched_lock, irq_flags);
    return ceiling;
}

hpec_sched_status_t sched_account_deadline(uint32_t tid, uint64_t runtime_ns,
                                           bool *missed)
{
    uint64_t irq_flags;
    sched_task_t *task;
    uint64_t deadline;

    if (missed == NULL) {
        return HPEC_SCHED_EINVAL;
    }
    *missed = false;
    spin_lock_irqsave(&g_sched_lock, &irq_flags);
    task = sched_lookup_task_locked(tid);
    if (task == NULL) {
        spin_unlock_irqrestore(&g_sched_lock, irq_flags);
        return HPEC_SCHED_ENOENT;
    }
    if (task->param.policy != SCHED_DEADLINE) {
        spin_unlock_irqrestore(&g_sched_lock, irq_flags);
        return HPEC_SCHED_EINVAL;
    }
    deadline = task->param.deadline_ns;
    spin_unlock_irqrestore(&g_sched_lock, irq_flags);

    if (runtime_ns <= deadline) {
        return HPEC_SCHED_OK;
    }
    *missed = true;
    (void)atomic_fetch_add_explicit(&g_deadline_misses, 1u,
                                    memory_order_relaxed);
    hpec_sched_deadline_miss(tid, runtime_ns, deadline);
    return HPEC_SCHED_OK;
}

uint64_t sched_deadline_misses(void)
{
    return atomic_load_explicit(&g_deadline_misses, memory_order_relaxed);
}
