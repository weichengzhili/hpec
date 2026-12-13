/*
 * realtime.c —— 实时能力实现
 * 职责: 抢占模型状态、hrtimer 注册表、核心隔离委托、延迟测量与预算告警。
 */

#include "realtime.h"
#include "sched.h"
#include "irq.h"
#include "lock.h"

#include <stdatomic.h>

#if defined(__GNUC__) || defined(__clang__)
#define HPEC_RT_WEAK __attribute__((weak))
#else
#define HPEC_RT_WEAK
#endif

typedef struct {
    uint64_t *timer;
    bool active;
    bool busy;      /* 正在调用平台钩子，阻止并发 start/cancel 争用同一槽位 */
} rt_timer_slot_t;

static rt_timer_slot_t g_timers[HPEC_RT_MAX_TIMERS];
static spinlock_t g_rt_lock;
static spinlock_t g_latency_lock;
static preempt_model_t g_model;
static uint64_t g_latency_budget_ns;
static uint64_t g_latency_max_ns;
static uint64_t g_measure_start_ns;
static _Atomic uint32_t g_latency_violations;
static _Atomic uint32_t g_measure_errors;
static bool g_measuring;
static bool g_rt_inited;

HPEC_RT_WEAK bool hpec_rt_kernel_supports_rt(void)
{
    return false;
}

HPEC_RT_WEAK uint64_t hpec_rt_now_ns(void)
{
    return 0u;
}

HPEC_RT_WEAK int hpec_rt_hrtimer_program(uint64_t *timer, uint64_t expires_ns)
{
    (void)timer;
    (void)expires_ns;
    return HPEC_RT_ENOSYS;
}

HPEC_RT_WEAK int hpec_rt_hrtimer_cancel(uint64_t *timer)
{
    (void)timer;
    return HPEC_RT_ENOSYS;
}

HPEC_RT_WEAK void hpec_rt_latency_violation(uint64_t observed_ns,
                                            uint64_t budget_ns)
{
    (void)observed_ns;
    (void)budget_ns;
}

HPEC_RT_WEAK void hpec_rt_fatal(const char *reason)
{
    (void)reason;
#if defined(__GNUC__) || defined(__clang__)
    __builtin_trap();
#else
    for (;;) {
    }
#endif
}

void realtime_init(void)
{
    uint32_t i;

    if (g_rt_inited) {
        return;
    }
    spin_lock_init(&g_rt_lock);
    spin_lock_init(&g_latency_lock);
    for (i = 0u; i < HPEC_RT_MAX_TIMERS; i++) {
        g_timers[i].timer = NULL;
        g_timers[i].active = false;
        g_timers[i].busy = false;
    }
    g_model = PREEMPT_NONE;
    g_latency_budget_ns = 0u;
    g_latency_max_ns = 0u;
    g_measure_start_ns = 0u;
    atomic_init(&g_latency_violations, 0u);
    atomic_init(&g_measure_errors, 0u);
    g_measuring = false;
    g_rt_inited = true;
}

preempt_model_t preempt_get_model(void)
{
    return g_model;
}

int preempt_enable_rt(void)
{
    if (g_model == PREEMPT_RT) {
        return HPEC_RT_OK;
    }
    if (!hpec_rt_kernel_supports_rt()) {
        return HPEC_RT_ENOSYS;
    }
    g_model = PREEMPT_RT;
    return HPEC_RT_OK;
}

int preempt_disable_rt(void)
{
    if (g_model == PREEMPT_NONE) {
        return HPEC_RT_OK;
    }
    g_model = PREEMPT_NONE;
    return HPEC_RT_OK;
}

int irq_force_threaded(uint32_t irq, bool threaded)
{
    int ret = irq_set_threaded(irq, threaded);

    switch (ret) {
    case HPEC_IRQ_OK:
        return HPEC_RT_OK;
    case HPEC_IRQ_EINVAL:
        return HPEC_RT_EINVAL;
    case HPEC_IRQ_ENOENT:
        return HPEC_RT_ENOENT;
    case HPEC_IRQ_ENOSYS:
        return HPEC_RT_ENOSYS;
    case HPEC_IRQ_EBUSY:
        return HPEC_RT_EBUSY;
    default:
        return HPEC_RT_ESTATE;
    }
}

int rt_isolate_cpu(uint32_t cpu)
{
    int ret = sched_isolate_cpu(cpu);

    switch (ret) {
    case HPEC_SCHED_OK:
        return HPEC_RT_OK;
    case HPEC_SCHED_EINVAL:
        return HPEC_RT_EINVAL;
    case HPEC_SCHED_ENOENT:
        return HPEC_RT_ENOENT;
    case HPEC_SCHED_EBUSY:
        return HPEC_RT_EBUSY;
    case HPEC_SCHED_ENOSYS:
        return HPEC_RT_ENOSYS;
    default:
        return HPEC_RT_ESTATE;
    }
}

int rt_unisolate_cpu(uint32_t cpu)
{
    int ret = sched_release_cpu(cpu);

    switch (ret) {
    case HPEC_SCHED_OK:
        return HPEC_RT_OK;
    case HPEC_SCHED_EINVAL:
        return HPEC_RT_EINVAL;
    case HPEC_SCHED_ENOENT:
        return HPEC_RT_ENOENT;
    case HPEC_SCHED_EBUSY:
        return HPEC_RT_EBUSY;
    default:
        return HPEC_RT_ESTATE;
    }
}

static rt_timer_slot_t *rt_lookup_timer_locked(const uint64_t *timer)
{
    uint32_t i;

    for (i = 0u; i < HPEC_RT_MAX_TIMERS; i++) {
        if (g_timers[i].timer == timer) {
            return &g_timers[i];
        }
    }
    return NULL;
}

int hrtimer_start(uint64_t *timer, uint64_t expires_ns)
{
    uint64_t irq_flags;
    uint64_t now;
    rt_timer_slot_t *slot;
    uint32_t i;
    bool created = false;
    bool was_active = false;
    int ret;

    if (timer == NULL || expires_ns == 0u) {
        return HPEC_RT_EINVAL;
    }
    now = hpec_rt_now_ns();
    if (now != 0u && expires_ns <= now) {
        /* 过期时间已过：属于调用方的时序缺陷，必须显式失败。 */
        (void)atomic_fetch_add_explicit(&g_measure_errors, 1u,
                                        memory_order_relaxed);
        return HPEC_RT_EINVAL;
    }

    spin_lock_irqsave(&g_rt_lock, &irq_flags);
    slot = rt_lookup_timer_locked(timer);
    if (slot == NULL) {
        for (i = 0u; i < HPEC_RT_MAX_TIMERS; i++) {
            if (g_timers[i].timer == NULL) {
                slot = &g_timers[i];
                break;
            }
        }
        if (slot == NULL) {
            spin_unlock_irqrestore(&g_rt_lock, irq_flags);
            return HPEC_RT_EBUSY;
        }
        slot->timer = timer;
        slot->busy = false;
        created = true;
    }
    if (slot->busy) {
        spin_unlock_irqrestore(&g_rt_lock, irq_flags);
        return HPEC_RT_EBUSY;
    }
    was_active = slot->active;
    slot->busy = true;
    slot->active = true;
    spin_unlock_irqrestore(&g_rt_lock, irq_flags);

    ret = hpec_rt_hrtimer_program(timer, expires_ns);

    spin_lock_irqsave(&g_rt_lock, &irq_flags);
    slot = rt_lookup_timer_locked(timer);
    if (slot != NULL) {
        slot->busy = false;
        if (ret != HPEC_RT_OK) {
            /* 重武装失败：恢复原有激活状态，不错误停用既有定时器。 */
            slot->active = was_active;
            if (created) {
                slot->timer = NULL;
            }
        }
    }
    spin_unlock_irqrestore(&g_rt_lock, irq_flags);
    return ret;
}

int hrtimer_cancel(uint64_t *timer)
{
    uint64_t irq_flags;
    rt_timer_slot_t *slot;
    int ret;

    if (timer == NULL) {
        return HPEC_RT_EINVAL;
    }
    spin_lock_irqsave(&g_rt_lock, &irq_flags);
    slot = rt_lookup_timer_locked(timer);
    if (slot == NULL || !slot->active) {
        spin_unlock_irqrestore(&g_rt_lock, irq_flags);
        return HPEC_RT_ENOENT;
    }
    if (slot->busy) {
        spin_unlock_irqrestore(&g_rt_lock, irq_flags);
        return HPEC_RT_EBUSY;
    }
    slot->busy = true;
    spin_unlock_irqrestore(&g_rt_lock, irq_flags);

    ret = hpec_rt_hrtimer_cancel(timer);

    spin_lock_irqsave(&g_rt_lock, &irq_flags);
    slot = rt_lookup_timer_locked(timer);
    if (slot != NULL) {
        slot->busy = false;
        if (ret == HPEC_RT_OK) {
            slot->active = false;
            slot->timer = NULL;
        }
    }
    spin_unlock_irqrestore(&g_rt_lock, irq_flags);
    return ret;
}

bool hrtimer_active(const uint64_t *timer)
{
    uint64_t irq_flags;
    rt_timer_slot_t *slot;
    bool active;

    if (timer == NULL) {
        return false;
    }
    spin_lock_irqsave(&g_rt_lock, &irq_flags);
    slot = rt_lookup_timer_locked(timer);
    active = slot != NULL && slot->active;
    spin_unlock_irqrestore(&g_rt_lock, irq_flags);
    return active;
}

void latency_measure_start(void)
{
    uint64_t irq_flags;
    uint64_t now;

    spin_lock_irqsave(&g_latency_lock, &irq_flags);
    if (g_measuring) {
        (void)atomic_fetch_add_explicit(&g_measure_errors, 1u,
                                        memory_order_relaxed);
        spin_unlock_irqrestore(&g_latency_lock, irq_flags);
        return;
    }
    now = hpec_rt_now_ns();
    if (now == 0u) {
        (void)atomic_fetch_add_explicit(&g_measure_errors, 1u,
                                        memory_order_relaxed);
        spin_unlock_irqrestore(&g_latency_lock, irq_flags);
        return;
    }
    g_measure_start_ns = now;
    g_measuring = true;
    spin_unlock_irqrestore(&g_latency_lock, irq_flags);
}

uint64_t latency_measure_stop_ns(void)
{
    uint64_t irq_flags;
    uint64_t now;
    uint64_t delta;
    uint64_t budget;

    spin_lock_irqsave(&g_latency_lock, &irq_flags);
    if (!g_measuring) {
        spin_unlock_irqrestore(&g_latency_lock, irq_flags);
        return 0u;
    }
    now = hpec_rt_now_ns();
    g_measuring = false;
    if (now < g_measure_start_ns) {
        /* 时钟回退：测量结果不可信，计数并丢弃。 */
        (void)atomic_fetch_add_explicit(&g_measure_errors, 1u,
                                        memory_order_relaxed);
        spin_unlock_irqrestore(&g_latency_lock, irq_flags);
        return 0u;
    }
    delta = now - g_measure_start_ns;
    if (delta > g_latency_max_ns) {
        g_latency_max_ns = delta;
    }
    budget = g_latency_budget_ns;
    spin_unlock_irqrestore(&g_latency_lock, irq_flags);

    if (budget != 0u && delta > budget) {
        (void)atomic_fetch_add_explicit(&g_latency_violations, 1u,
                                        memory_order_relaxed);
        hpec_rt_latency_violation(delta, budget);
    }
    return delta;
}

int rt_set_latency_budget(uint64_t budget_ns)
{
    uint64_t irq_flags;

    spin_lock_irqsave(&g_latency_lock, &irq_flags);
    g_latency_budget_ns = budget_ns;
    spin_unlock_irqrestore(&g_latency_lock, irq_flags);
    return HPEC_RT_OK;
}

uint64_t rt_latency_max_ns(void)
{
    uint64_t irq_flags;
    uint64_t max;

    spin_lock_irqsave(&g_latency_lock, &irq_flags);
    max = g_latency_max_ns;
    spin_unlock_irqrestore(&g_latency_lock, irq_flags);
    return max;
}

uint32_t rt_latency_violations(void)
{
    return atomic_load_explicit(&g_latency_violations, memory_order_relaxed);
}

uint32_t rt_measure_errors(void)
{
    return atomic_load_explicit(&g_measure_errors, memory_order_relaxed);
}
