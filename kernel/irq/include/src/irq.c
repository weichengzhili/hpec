/*
 * irq.c —— 中断与下半部实现
 * 职责: 静态中断表、共享中断分发、线程化唤醒、softirq、tasklet、统计与风暴检测。
 */

#include "irq.h"

#if defined(__GNUC__) || defined(__clang__)
#define HPEC_IRQ_WEAK __attribute__((weak))
#else
#define HPEC_IRQ_WEAK
#endif

typedef struct {
    irq_handler_t handler;
    irq_thread_fn_t thread_fn;
    void *dev_id;
    char name[32];
    uint32_t flags;
    _Atomic uint32_t active; /* 0=free, 1=active, 2=retiring */
    _Atomic uint32_t refs;
} irq_action_t;

typedef struct {
    softirq_fn_t fn;
    void *arg;
    _Atomic uint32_t active;
    _Atomic uint32_t refs;
} softirq_action_t;

typedef struct {
    tasklet_fn_t fn;
    uintptr_t data;
} tasklet_item_t;

static irq_action_t g_irq_actions[HPEC_IRQ_MAX][HPEC_IRQ_ACTIONS];
static spinlock_t g_irq_lock;
static _Atomic uint64_t g_irq_counts[HPEC_IRQ_MAX];
static _Atomic uint32_t g_irq_enabled[HPEC_IRQ_MAX];
static _Atomic uint32_t g_irq_storm_limit;

static softirq_action_t g_softirq[HPEC_IRQ_SOFTIRQ_MAX];
static _Atomic uint64_t g_softirq_pending;
static spinlock_t g_softirq_lock;

static tasklet_item_t g_tasklets[HPEC_IRQ_TASKLET_MAX];
static uint32_t g_tasklet_head;
static uint32_t g_tasklet_tail;
static uint32_t g_tasklet_count;
static spinlock_t g_tasklet_lock;

static void copy_name(char *dst, size_t size, const char *src)
{
    size_t i = 0u;

    if (dst == NULL || size == 0u) {
        return;
    }
    if (src != NULL) {
        while (i + 1u < size && src[i] != '\0') {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = '\0';
}

/* ---- 平台弱实现：生产平台必须覆盖 ---- */
HPEC_IRQ_WEAK bool hpec_irq_controller_ready(void)
{
    return false;
}

HPEC_IRQ_WEAK int hpec_irq_controller_enable(uint32_t irq)
{
    (void)irq;
    return HPEC_IRQ_ENOSYS;
}

HPEC_IRQ_WEAK int hpec_irq_controller_disable(uint32_t irq)
{
    (void)irq;
    return HPEC_IRQ_ENOSYS;
}

HPEC_IRQ_WEAK int hpec_irq_controller_set_affinity(uint32_t irq,
                                                   uint64_t cpu_mask)
{
    (void)irq;
    (void)cpu_mask;
    return HPEC_IRQ_ENOSYS;
}

HPEC_IRQ_WEAK void hpec_irq_thread_wake(uint32_t irq, void *dev_id)
{
    (void)irq;
    (void)dev_id;
}

HPEC_IRQ_WEAK void hpec_irq_softirq_wake(void)
{
}

HPEC_IRQ_WEAK void hpec_irq_tasklet_wake(void)
{
}

HPEC_IRQ_WEAK void hpec_irq_storm_notify(uint32_t irq, uint64_t count)
{
    (void)irq;
    (void)count;
}

HPEC_IRQ_WEAK void hpec_irq_fatal(const char *reason)
{
    (void)reason;
#if defined(__GNUC__) || defined(__clang__)
    __builtin_trap();
#else
    for (;;) {
    }
#endif
}

static int irq_check(uint32_t irq)
{
    return irq < HPEC_IRQ_MAX ? HPEC_IRQ_OK : HPEC_IRQ_EINVAL;
}

static irq_action_t *irq_lookup_action_locked(uint32_t irq, void *dev_id)
{
    uint32_t i;

    for (i = 0u; i < HPEC_IRQ_ACTIONS; i++) {
        irq_action_t *action = &g_irq_actions[irq][i];
        if (atomic_load_explicit(&action->active, memory_order_acquire) == 1u &&
            action->dev_id == dev_id) {
            return action;
        }
    }
    return NULL;
}

void irq_init(void)
{
    uint32_t irq;
    uint32_t i;

    spin_lock_init(&g_irq_lock);
    spin_lock_init(&g_softirq_lock);
    spin_lock_init(&g_tasklet_lock);
    atomic_init(&g_softirq_pending, 0u);
    atomic_init(&g_irq_storm_limit, 0u);
    g_tasklet_head = 0u;
    g_tasklet_tail = 0u;
    g_tasklet_count = 0u;

    for (irq = 0u; irq < HPEC_IRQ_MAX; irq++) {
        atomic_init(&g_irq_counts[irq], 0u);
        atomic_init(&g_irq_enabled[irq], 0u);
        for (i = 0u; i < HPEC_IRQ_ACTIONS; i++) {
            irq_action_t *action = &g_irq_actions[irq][i];
            action->handler = NULL;
            action->thread_fn = NULL;
            action->dev_id = NULL;
            action->name[0] = '\0';
            action->flags = 0u;
            atomic_init(&action->active, 0u);
            atomic_init(&action->refs, 0u);
        }
    }
    for (i = 0u; i < HPEC_IRQ_SOFTIRQ_MAX; i++) {
        g_softirq[i].fn = NULL;
        g_softirq[i].arg = NULL;
        atomic_init(&g_softirq[i].active, 0u);
        atomic_init(&g_softirq[i].refs, 0u);
    }
}

static int irq_request_locked(uint32_t irq, irq_handler_t handler,
                                irq_thread_fn_t thread_fn, uint32_t flags,
                                const char *name, void *dev_id)
{
    uint64_t lock_flags;
    irq_action_t *slot = NULL;
    uint32_t i;
    int status;

    if (irq_check(irq) != HPEC_IRQ_OK || handler == NULL || name == NULL) {
        return HPEC_IRQ_EINVAL;
    }
    if ((flags & HPEC_IRQ_FLAG_THREADED) != 0u && thread_fn == NULL) {
        return HPEC_IRQ_EINVAL;
    }
    if (!hpec_irq_controller_ready()) {
        return HPEC_IRQ_ENOSYS;
    }

    spin_lock_irqsave(&g_irq_lock, &lock_flags);
    for (i = 0u; i < HPEC_IRQ_ACTIONS; i++) {
        irq_action_t *action = &g_irq_actions[irq][i];
        if (atomic_load_explicit(&action->active, memory_order_acquire) == 1u) {
            if (action->dev_id == dev_id) {
                spin_unlock_irqrestore(&g_irq_lock, lock_flags);
                return HPEC_IRQ_EBUSY;
            }
            if ((flags & HPEC_IRQ_FLAG_SHARED) == 0u ||
                (action->flags & HPEC_IRQ_FLAG_SHARED) == 0u) {
                spin_unlock_irqrestore(&g_irq_lock, lock_flags);
                return HPEC_IRQ_EBUSY;
            }
        }
    }
    for (i = 0u; i < HPEC_IRQ_ACTIONS; i++) {
        irq_action_t *action = &g_irq_actions[irq][i];
        if (atomic_load_explicit(&action->active, memory_order_acquire) == 0u &&
            atomic_load_explicit(&action->refs, memory_order_acquire) == 0u) {
            slot = action;
            break;
        }
    }
    if (slot == NULL) {
        spin_unlock_irqrestore(&g_irq_lock, lock_flags);
        return HPEC_IRQ_EFULL;
    }
    slot->handler = handler;
    slot->thread_fn = thread_fn;
    slot->dev_id = dev_id;
    slot->flags = flags;
    copy_name(slot->name, sizeof(slot->name), name);
    atomic_store_explicit(&slot->refs, 0u, memory_order_relaxed);
    atomic_store_explicit(&slot->active, 1u, memory_order_release);
    spin_unlock_irqrestore(&g_irq_lock, lock_flags);

    if ((flags & HPEC_IRQ_FLAG_NO_AUTOEN) == 0u) {
        status = irq_enable(irq);
        if (status != HPEC_IRQ_OK) {
            spin_lock_irqsave(&g_irq_lock, &lock_flags);
            atomic_store_explicit(&slot->active, 0u, memory_order_release);
            slot->handler = NULL;
            slot->thread_fn = NULL;
            slot->dev_id = NULL;
            spin_unlock_irqrestore(&g_irq_lock, lock_flags);
            return status;
        }
    }
    return HPEC_IRQ_OK;
}

int irq_request(uint32_t irq, irq_handler_t handler, uint32_t flags,
                const char *name, void *dev_id)
{
    return irq_request_locked(irq, handler, NULL, flags, name, dev_id);
}

int irq_request_threaded(uint32_t irq, irq_handler_t handler,
                         irq_thread_fn_t thread_fn, uint32_t flags,
                         const char *name, void *dev_id)
{
    return irq_request_locked(irq, handler, thread_fn,
                                flags | HPEC_IRQ_FLAG_THREADED,
                                name, dev_id);
}

int irq_set_threaded(uint32_t irq, bool threaded)
{
    uint64_t lock_flags;
    uint32_t i;
    uint32_t found = 0u;

    if (irq_check(irq) != HPEC_IRQ_OK) {
        return HPEC_IRQ_EINVAL;
    }
    spin_lock_irqsave(&g_irq_lock, &lock_flags);
    /* 先全量校验：共享中断全部具备 thread_fn 才允许开启线程化，避免半切换。 */
    for (i = 0u; i < HPEC_IRQ_ACTIONS; i++) {
        irq_action_t *action = &g_irq_actions[irq][i];
        if (atomic_load_explicit(&action->active, memory_order_acquire) != 1u) {
            continue;
        }
        found++;
        if (threaded && action->thread_fn == NULL) {
            spin_unlock_irqrestore(&g_irq_lock, lock_flags);
            return HPEC_IRQ_ENOSYS;
        }
    }
    if (found == 0u) {
        spin_unlock_irqrestore(&g_irq_lock, lock_flags);
        return HPEC_IRQ_ENOENT;
    }
    for (i = 0u; i < HPEC_IRQ_ACTIONS; i++) {
        irq_action_t *action = &g_irq_actions[irq][i];
        if (atomic_load_explicit(&action->active, memory_order_acquire) != 1u) {
            continue;
        }
        if (threaded) {
            action->flags |= HPEC_IRQ_FLAG_THREADED;
        } else {
            action->flags &= ~HPEC_IRQ_FLAG_THREADED;
        }
    }
    spin_unlock_irqrestore(&g_irq_lock, lock_flags);
    return HPEC_IRQ_OK;
}

int irq_free(uint32_t irq, void *dev_id)
{
    uint64_t lock_flags;
    irq_action_t *action;
    uint32_t active_count = 0u;
    uint32_t i;
    int disable_status = HPEC_IRQ_OK;

    if (irq_check(irq) != HPEC_IRQ_OK) {
        return HPEC_IRQ_EINVAL;
    }
    spin_lock_irqsave(&g_irq_lock, &lock_flags);
    action = irq_lookup_action_locked(irq, dev_id);
    if (action == NULL) {
        spin_unlock_irqrestore(&g_irq_lock, lock_flags);
        return HPEC_IRQ_ENOENT;
    }
    atomic_store_explicit(&action->active, 2u, memory_order_release);
    spin_unlock_irqrestore(&g_irq_lock, lock_flags);

    while (atomic_load_explicit(&action->refs, memory_order_acquire) != 0u) {
        hpec_lock_cpu_relax();
    }

    spin_lock_irqsave(&g_irq_lock, &lock_flags);
    action->handler = NULL;
    action->thread_fn = NULL;
    action->dev_id = NULL;
    action->flags = 0u;
    action->name[0] = '\0';
    atomic_store_explicit(&action->active, 0u, memory_order_release);
    for (i = 0u; i < HPEC_IRQ_ACTIONS; i++) {
        if (atomic_load_explicit(&g_irq_actions[irq][i].active,
                                 memory_order_acquire) == 1u) {
            active_count++;
        }
    }
    spin_unlock_irqrestore(&g_irq_lock, lock_flags);

    if (active_count == 0u) {
        disable_status = irq_disable(irq);
    }
    return disable_status;
}

int irq_enable(uint32_t irq)
{
    int status;

    if (irq_check(irq) != HPEC_IRQ_OK) {
        return HPEC_IRQ_EINVAL;
    }
    if (!hpec_irq_controller_ready()) {
        return HPEC_IRQ_ENOSYS;
    }
    status = hpec_irq_controller_enable(irq);
    if (status != HPEC_IRQ_OK) {
        return status < 0 ? status : HPEC_IRQ_EIO;
    }
    atomic_store_explicit(&g_irq_enabled[irq], 1u, memory_order_release);
    return HPEC_IRQ_OK;
}

int irq_disable(uint32_t irq)
{
    int status;

    if (irq_check(irq) != HPEC_IRQ_OK) {
        return HPEC_IRQ_EINVAL;
    }
    if (!hpec_irq_controller_ready()) {
        return HPEC_IRQ_ENOSYS;
    }
    status = hpec_irq_controller_disable(irq);
    if (status != HPEC_IRQ_OK) {
        return status < 0 ? status : HPEC_IRQ_EIO;
    }
    atomic_store_explicit(&g_irq_enabled[irq], 0u, memory_order_release);
    return HPEC_IRQ_OK;
}

int irq_set_affinity(uint32_t irq, uint64_t cpu_mask)
{
    if (irq_check(irq) != HPEC_IRQ_OK || cpu_mask == 0u) {
        return HPEC_IRQ_EINVAL;
    }
    if (!hpec_irq_controller_ready()) {
        return HPEC_IRQ_ENOSYS;
    }
    return hpec_irq_controller_set_affinity(irq, cpu_mask);
}

int irq_dispatch(uint32_t irq)
{
    uint64_t lock_flags;
    irq_action_t *snapshot[HPEC_IRQ_ACTIONS];
    uint32_t count = 0u;
    uint32_t i;
    uint64_t total;
    uint32_t limit;

    if (irq_check(irq) != HPEC_IRQ_OK) {
        return HPEC_IRQ_EINVAL;
    }

    total = atomic_fetch_add_explicit(&g_irq_counts[irq], 1u,
                                      memory_order_relaxed) + 1u;
    limit = atomic_load_explicit(&g_irq_storm_limit, memory_order_relaxed);
    if (limit != 0u && (total % (uint64_t)limit) == 0u) {
        hpec_irq_storm_notify(irq, total);
    }

    spin_lock_irqsave(&g_irq_lock, &lock_flags);
    for (i = 0u; i < HPEC_IRQ_ACTIONS; i++) {
        irq_action_t *action = &g_irq_actions[irq][i];
        if (atomic_load_explicit(&action->active, memory_order_acquire) == 1u) {
            (void)atomic_fetch_add_explicit(&action->refs, 1u,
                                            memory_order_acquire);
            snapshot[count++] = action;
        }
    }
    spin_unlock_irqrestore(&g_irq_lock, lock_flags);

    for (i = 0u; i < count; i++) {
        irq_action_t *action = snapshot[i];
        if (action->handler != NULL) {
            (void)action->handler(irq, action->dev_id);
        }
        if ((action->flags & HPEC_IRQ_FLAG_THREADED) != 0u &&
            action->thread_fn != NULL) {
            hpec_irq_thread_wake(irq, action->dev_id);
        }
        (void)atomic_fetch_sub_explicit(&action->refs, 1u,
                                        memory_order_release);
    }
    return HPEC_IRQ_OK;
}

int irq_thread_dispatch(uint32_t irq, void *dev_id)
{
    uint64_t lock_flags;
    irq_action_t *action;
    irq_thread_fn_t thread_fn;

    if (irq_check(irq) != HPEC_IRQ_OK || dev_id == NULL) {
        return HPEC_IRQ_EINVAL;
    }
    spin_lock_irqsave(&g_irq_lock, &lock_flags);
    action = irq_lookup_action_locked(irq, dev_id);
    if (action == NULL || action->thread_fn == NULL) {
        spin_unlock_irqrestore(&g_irq_lock, lock_flags);
        return HPEC_IRQ_ENOENT;
    }
    (void)atomic_fetch_add_explicit(&action->refs, 1u, memory_order_acquire);
    thread_fn = action->thread_fn;
    spin_unlock_irqrestore(&g_irq_lock, lock_flags);

    (void)thread_fn(irq, dev_id);
    (void)atomic_fetch_sub_explicit(&action->refs, 1u, memory_order_release);
    return HPEC_IRQ_OK;
}

/* ---- softirq ---- */
int softirq_register(uint32_t nr, softirq_fn_t fn, void *arg)
{
    uint64_t lock_flags;

    if (nr >= HPEC_IRQ_SOFTIRQ_MAX || fn == NULL) {
        return HPEC_IRQ_EINVAL;
    }
    spin_lock_irqsave(&g_softirq_lock, &lock_flags);
    if (atomic_load_explicit(&g_softirq[nr].active,
                             memory_order_acquire) != 0u ||
        atomic_load_explicit(&g_softirq[nr].refs,
                             memory_order_acquire) != 0u) {
        spin_unlock_irqrestore(&g_softirq_lock, lock_flags);
        return HPEC_IRQ_EBUSY;
    }
    g_softirq[nr].fn = fn;
    g_softirq[nr].arg = arg;
    atomic_store_explicit(&g_softirq[nr].active, 1u, memory_order_release);
    spin_unlock_irqrestore(&g_softirq_lock, lock_flags);
    return HPEC_IRQ_OK;
}

int softirq_unregister(uint32_t nr)
{
    uint64_t lock_flags;

    if (nr >= HPEC_IRQ_SOFTIRQ_MAX) {
        return HPEC_IRQ_EINVAL;
    }
    spin_lock_irqsave(&g_softirq_lock, &lock_flags);
    if (atomic_load_explicit(&g_softirq[nr].active,
                             memory_order_acquire) == 0u) {
        spin_unlock_irqrestore(&g_softirq_lock, lock_flags);
        return HPEC_IRQ_ENOENT;
    }
    atomic_store_explicit(&g_softirq[nr].active, 0u, memory_order_release);
    spin_unlock_irqrestore(&g_softirq_lock, lock_flags);

    while (atomic_load_explicit(&g_softirq[nr].refs,
                                memory_order_acquire) != 0u) {
        hpec_lock_cpu_relax();
    }

    spin_lock_irqsave(&g_softirq_lock, &lock_flags);
    g_softirq[nr].fn = NULL;
    g_softirq[nr].arg = NULL;
    spin_unlock_irqrestore(&g_softirq_lock, lock_flags);
    return HPEC_IRQ_OK;
}

int softirq_raise(uint32_t softirq)
{
    uint64_t bit;

    if (softirq >= HPEC_IRQ_SOFTIRQ_MAX) {
        return HPEC_IRQ_EINVAL;
    }
    bit = 1ull << softirq;
    (void)atomic_fetch_or_explicit(&g_softirq_pending, bit,
                                   memory_order_release);
    hpec_irq_softirq_wake();
    return HPEC_IRQ_OK;
}

int softirq_run(uint32_t budget)
{
    uint64_t lock_flags;
    uint64_t pending;
    uint32_t nr;
    uint32_t done = 0u;
    softirq_fn_t fn;
    void *arg;
    softirq_action_t *action;

    while (done < budget) {
        pending = atomic_load_explicit(&g_softirq_pending,
                                       memory_order_acquire);
        if (pending == 0u) {
            break;
        }
        for (nr = 0u; nr < HPEC_IRQ_SOFTIRQ_MAX && done < budget; nr++) {
            if ((pending & (1ull << nr)) == 0u) {
                continue;
            }
            (void)atomic_fetch_and_explicit(&g_softirq_pending,
                                            ~(1ull << nr),
                                            memory_order_acq_rel);
            spin_lock_irqsave(&g_softirq_lock, &lock_flags);
            action = &g_softirq[nr];
            if (atomic_load_explicit(&action->active,
                                     memory_order_acquire) == 0u) {
                spin_unlock_irqrestore(&g_softirq_lock, lock_flags);
                continue;
            }
            (void)atomic_fetch_add_explicit(&action->refs, 1u,
                                            memory_order_acquire);
            fn = action->fn;
            arg = action->arg;
            spin_unlock_irqrestore(&g_softirq_lock, lock_flags);
            fn(arg);
            (void)atomic_fetch_sub_explicit(&action->refs, 1u,
                                            memory_order_release);
            done++;
        }
    }
    return (int)done;
}

/* ---- tasklet ---- */
int tasklet_schedule(tasklet_fn_t fn, uintptr_t data)
{
    uint64_t lock_flags;

    if (fn == NULL) {
        return HPEC_IRQ_EINVAL;
    }
    spin_lock_irqsave(&g_tasklet_lock, &lock_flags);
    if (g_tasklet_count >= HPEC_IRQ_TASKLET_MAX) {
        spin_unlock_irqrestore(&g_tasklet_lock, lock_flags);
        return HPEC_IRQ_EFULL;
    }
    g_tasklets[g_tasklet_tail].fn = fn;
    g_tasklets[g_tasklet_tail].data = data;
    g_tasklet_tail = (g_tasklet_tail + 1u) % HPEC_IRQ_TASKLET_MAX;
    g_tasklet_count++;
    spin_unlock_irqrestore(&g_tasklet_lock, lock_flags);
    hpec_irq_tasklet_wake();
    return HPEC_IRQ_OK;
}

int tasklet_run(uint32_t budget)
{
    uint64_t lock_flags;
    tasklet_item_t item;
    uint32_t done = 0u;

    while (done < budget) {
        spin_lock_irqsave(&g_tasklet_lock, &lock_flags);
        if (g_tasklet_count == 0u) {
            spin_unlock_irqrestore(&g_tasklet_lock, lock_flags);
            break;
        }
        item = g_tasklets[g_tasklet_head];
        g_tasklet_head = (g_tasklet_head + 1u) % HPEC_IRQ_TASKLET_MAX;
        g_tasklet_count--;
        spin_unlock_irqrestore(&g_tasklet_lock, lock_flags);
        item.fn(item.data);
        done++;
    }
    return (int)done;
}

uint64_t irq_count(uint32_t irq)
{
    if (irq_check(irq) != HPEC_IRQ_OK) {
        return 0u;
    }
    return atomic_load_explicit(&g_irq_counts[irq], memory_order_relaxed);
}

void irq_set_storm_limit(uint32_t limit)
{
    atomic_store_explicit(&g_irq_storm_limit, limit, memory_order_release);
}

uint32_t irq_get_storm_limit(void)
{
    return atomic_load_explicit(&g_irq_storm_limit, memory_order_acquire);
}
