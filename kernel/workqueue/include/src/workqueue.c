/*
 * workqueue.c —— 工作队列与内核线程实现
 * 职责: 系统/专用工作队列、延迟工作、flush/cancel、平台 worker 执行。
 */

#include "workqueue.h"

#if defined(__GNUC__) || defined(__clang__)
#define HPEC_WQ_WEAK __attribute__((weak))
#else
#define HPEC_WQ_WEAK
#endif

struct workqueue {
    spinlock_t lock;
    work_struct_t *head;
    work_struct_t *tail;
    work_struct_t *delayed_head;
    work_struct_t *delayed_tail;
    uint32_t pending_count;
    uint32_t delayed_count;
    uint32_t irq_flags;
    int32_t nice;
    char name[HPEC_WQ_NAME_MAX];
    bool active;
};

static struct workqueue g_workqueues[HPEC_WQ_MAX];
static struct workqueue g_system_wq;
static spinlock_t g_registry_lock;
static _Atomic uint64_t g_tick_ms;
static bool g_initialized;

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
HPEC_WQ_WEAK void hpec_wq_wake(workqueue_t *wq)
{
    (void)wq;
}

HPEC_WQ_WEAK void hpec_wq_wait(work_struct_t *work)
{
    (void)work;
    hpec_lock_cpu_relax();
}

HPEC_WQ_WEAK void hpec_wq_fatal(const char *reason)
{
    (void)reason;
#if defined(__GNUC__) || defined(__clang__)
    __builtin_trap();
#else
    for (;;) {
    }
#endif
}

HPEC_WQ_WEAK void *hpec_kthread_create(thread_fn_t work_fn, void *work_ctx,
                                       const char *name)
{
    (void)work_fn;
    (void)work_ctx;
    (void)name;
    return NULL;
}

HPEC_WQ_WEAK int hpec_kthread_stop(void *thread)
{
    (void)thread;
    return HPEC_WQ_ENOSYS;
}

HPEC_WQ_WEAK bool hpec_kthread_should_stop(void)
{
    return false;
}

static void wq_init_object(struct workqueue *wq, const char *name,
                           uint32_t irq_flags, int32_t nice)
{
    spin_lock_init(&wq->lock);
    wq->head = NULL;
    wq->tail = NULL;
    wq->delayed_head = NULL;
    wq->delayed_tail = NULL;
    wq->pending_count = 0u;
    wq->delayed_count = 0u;
    wq->irq_flags = irq_flags;
    wq->nice = nice;
    copy_name(wq->name, sizeof(wq->name), name);
    wq->active = true;
}

void work_init(work_struct_t *work, work_fn_t work_fn, void *work_ctx)
{
    if (work == NULL) {
        hpec_wq_fatal("work_init: null");
        return;
    }
    work->work_fn = work_fn;
    work->work_ctx = work_ctx;
    work->next = NULL;
    work->wq = NULL;
    work->delay_ms = 0u;
    work->due_ms = 0u;
    atomic_init(&work->state, HPEC_WORK_IDLE);
}

void workqueue_init(void)
{
    uint32_t i;

    if (g_initialized) {
        return;
    }
    spin_lock_init(&g_registry_lock);
    atomic_init(&g_tick_ms, 0u);
    wq_init_object(&g_system_wq, "system", 0u, 0);
    for (i = 0u; i < HPEC_WQ_MAX; i++) {
        g_workqueues[i].active = false;
        g_workqueues[i].head = NULL;
        g_workqueues[i].tail = NULL;
        g_workqueues[i].delayed_head = NULL;
        g_workqueues[i].delayed_tail = NULL;
        g_workqueues[i].pending_count = 0u;
        g_workqueues[i].delayed_count = 0u;
        g_workqueues[i].irq_flags = 0u;
        g_workqueues[i].nice = 0;
        g_workqueues[i].name[0] = '\0';
        spin_lock_init(&g_workqueues[i].lock);
    }
    g_initialized = true;
}

static bool append_pending_locked(struct workqueue *wq, work_struct_t *work)
{
    work->next = NULL;
    work->wq = wq;
    if (wq->tail == NULL) {
        wq->head = work;
        wq->tail = work;
    } else {
        wq->tail->next = work;
        wq->tail = work;
    }
    wq->pending_count++;
    atomic_store_explicit(&work->state, HPEC_WORK_QUEUED,
                          memory_order_release);
    return true;
}

static bool append_delayed_locked(struct workqueue *wq, work_struct_t *work)
{
    work->next = NULL;
    work->wq = wq;
    if (wq->delayed_tail == NULL) {
        wq->delayed_head = work;
        wq->delayed_tail = work;
    } else {
        wq->delayed_tail->next = work;
        wq->delayed_tail = work;
    }
    wq->delayed_count++;
    atomic_store_explicit(&work->state, HPEC_WORK_DELAYED,
                          memory_order_release);
    return true;
}

static bool remove_from_list(work_struct_t **head, work_struct_t **tail,
                             work_struct_t *work)
{
    work_struct_t **cursor = head;
    work_struct_t *prev = NULL;

    while (*cursor != NULL) {
        if (*cursor == work) {
            *cursor = work->next;
            if (*tail == work) {
                *tail = prev;
            }
            work->next = NULL;
            return true;
        }
        prev = *cursor;
        cursor = &(*cursor)->next;
    }
    return false;
}

static int queue_work_locked(struct workqueue *wq, work_struct_t *work,
                             uint32_t delay_ms)
{
    uint64_t now;

    if (work == NULL || work->work_fn == NULL || wq == NULL || !wq->active) {
        return HPEC_WQ_EINVAL;
    }
    if (atomic_load_explicit(&work->state, memory_order_acquire) !=
        HPEC_WORK_IDLE) {
        return HPEC_WQ_EBUSY;
    }
    if (delay_ms == 0u) {
        (void)append_pending_locked(wq, work);
        return HPEC_WQ_OK;
    }
    now = atomic_load_explicit(&g_tick_ms, memory_order_relaxed);
    work->delay_ms = delay_ms;
    work->due_ms = now + (uint64_t)delay_ms;
    (void)append_delayed_locked(wq, work);
    return HPEC_WQ_OK;
}

int queue_work(workqueue_t *wq, work_struct_t *work)
{
    uint64_t irq_flags;
    int ret;

    if (wq == NULL || work == NULL || work->work_fn == NULL) {
        return HPEC_WQ_EINVAL;
    }
    spin_lock_irqsave(&wq->lock, &irq_flags);
    ret = queue_work_locked(wq, work, 0u);
    spin_unlock_irqrestore(&wq->lock, irq_flags);
    if (ret == HPEC_WQ_OK) {
        hpec_wq_wake(wq);
    }
    return ret;
}

static int queue_delayed_work(workqueue_t *wq, work_struct_t *work,
                              uint32_t delay_ms)
{
    uint64_t irq_flags;
    int ret;

    if (wq == NULL || work == NULL || work->work_fn == NULL) {
        return HPEC_WQ_EINVAL;
    }
    spin_lock_irqsave(&wq->lock, &irq_flags);
    ret = queue_work_locked(wq, work, delay_ms);
    spin_unlock_irqrestore(&wq->lock, irq_flags);
    if (ret == HPEC_WQ_OK) {
        hpec_wq_wake(wq);
    }
    return ret;
}

int schedule_work(work_struct_t *work)
{
    if (!g_initialized) {
        return HPEC_WQ_ENOSYS;
    }
    return queue_work(&g_system_wq, work);
}

int schedule_delayed_work(work_struct_t *work, uint32_t delay_ms)
{
    if (!g_initialized) {
        return HPEC_WQ_ENOSYS;
    }
    return queue_delayed_work(&g_system_wq, work, delay_ms);
}

bool flush_work(work_struct_t *work)
{
    if (work == NULL) {
        return false;
    }
    while (atomic_load_explicit(&work->state, memory_order_acquire) !=
           HPEC_WORK_IDLE) {
        hpec_wq_wait(work);
    }
    return true;
}

bool cancel_work(work_struct_t *work)
{
    struct workqueue *wq;
    uint64_t irq_flags;
    uint32_t state;
    bool removed = false;

    if (work == NULL) {
        return false;
    }
    wq = (struct workqueue *)work->wq;
    if (wq == NULL) {
        return atomic_load_explicit(&work->state, memory_order_acquire) ==
               HPEC_WORK_IDLE;
    }

    spin_lock_irqsave(&wq->lock, &irq_flags);
    state = atomic_load_explicit(&work->state, memory_order_acquire);
    if (state == HPEC_WORK_QUEUED) {
        removed = remove_from_list(&wq->head, &wq->tail, work);
        if (removed) {
            wq->pending_count--;
        }
    } else if (state == HPEC_WORK_DELAYED) {
        removed = remove_from_list(&wq->delayed_head, &wq->delayed_tail, work);
        if (removed) {
            wq->delayed_count--;
        }
    } else if (state == HPEC_WORK_RUNNING) {
        removed = false;
    } else {
        removed = true;
    }
    if (removed) {
        work->wq = NULL;
        atomic_store_explicit(&work->state, HPEC_WORK_IDLE,
                              memory_order_release);
    }
    spin_unlock_irqrestore(&wq->lock, irq_flags);
    return removed;
}

static void move_delayed_locked(struct workqueue *wq, uint64_t now)
{
    uint64_t irq_flags;
    work_struct_t *work;
    work_struct_t *next;

    spin_lock_irqsave(&wq->lock, &irq_flags);
    work = wq->delayed_head;
    while (work != NULL) {
        next = work->next;
        if (work->due_ms <= now) {
            (void)remove_from_list(&wq->delayed_head, &wq->delayed_tail, work);
            wq->delayed_count--;
            (void)append_pending_locked(wq, work);
        }
        work = next;
    }
    spin_unlock_irqrestore(&wq->lock, irq_flags);
}

void workqueue_tick(uint32_t elapsed_ms)
{
    uint64_t irq_flags;
    uint64_t now;
    uint32_t i;

    if (!g_initialized) {
        return;
    }
    now = atomic_fetch_add_explicit(&g_tick_ms, elapsed_ms,
                                    memory_order_relaxed) + elapsed_ms;
    spin_lock_irqsave(&g_registry_lock, &irq_flags);
    move_delayed_locked(&g_system_wq, now);
    for (i = 0u; i < HPEC_WQ_MAX; i++) {
        if (g_workqueues[i].active) {
            move_delayed_locked(&g_workqueues[i], now);
        }
    }
    spin_unlock_irqrestore(&g_registry_lock, irq_flags);
}

int workqueue_run(workqueue_t *wq, uint32_t budget)
{
    uint64_t irq_flags;
    work_struct_t *work;
    uint32_t done = 0u;

    if (wq == NULL) {
        return HPEC_WQ_EINVAL;
    }
    while (done < budget) {
        spin_lock_irqsave(&wq->lock, &irq_flags);
        work = wq->head;
        if (work == NULL) {
            spin_unlock_irqrestore(&wq->lock, irq_flags);
            break;
        }
        wq->head = work->next;
        if (wq->head == NULL) {
            wq->tail = NULL;
        }
        wq->pending_count--;
        atomic_store_explicit(&work->state, HPEC_WORK_RUNNING,
                              memory_order_release);
        spin_unlock_irqrestore(&wq->lock, irq_flags);

        work->work_fn(work->work_ctx);

        spin_lock_irqsave(&wq->lock, &irq_flags);
        work->wq = NULL;
        atomic_store_explicit(&work->state, HPEC_WORK_IDLE,
                              memory_order_release);
        spin_unlock_irqrestore(&wq->lock, irq_flags);
        hpec_wq_wake(wq);
        done++;
    }
    return (int)done;
}

int workqueue_run_system(uint32_t budget)
{
    if (!g_initialized) {
        return HPEC_WQ_ENOSYS;
    }
    return workqueue_run(&g_system_wq, budget);
}

workqueue_t *alloc_workqueue(const char *name, uint32_t irq_flags, int32_t nice)
{
    uint64_t lock_flags;
    uint32_t i;
    struct workqueue *result = NULL;

    if (!g_initialized) {
        return NULL;
    }
    spin_lock_irqsave(&g_registry_lock, &lock_flags);
    for (i = 0u; i < HPEC_WQ_MAX; i++) {
        if (!g_workqueues[i].active) {
            wq_init_object(&g_workqueues[i], name, irq_flags, nice);
            result = &g_workqueues[i];
            break;
        }
    }
    spin_unlock_irqrestore(&g_registry_lock, lock_flags);
    return result;
}

void destroy_workqueue(workqueue_t *wq)
{
    uint64_t irq_flags;
    uint64_t registry_flags;
    work_struct_t *work;
    work_struct_t *next;

    if (wq == NULL) {
        return;
    }
    spin_lock_irqsave(&g_registry_lock, &registry_flags);
    spin_lock_irqsave(&wq->lock, &irq_flags);
    work = wq->head;
    while (work != NULL) {
        next = work->next;
        work->next = NULL;
        work->wq = NULL;
        atomic_store_explicit(&work->state, HPEC_WORK_IDLE,
                              memory_order_release);
        work = next;
    }
    work = wq->delayed_head;
    while (work != NULL) {
        next = work->next;
        work->next = NULL;
        work->wq = NULL;
        atomic_store_explicit(&work->state, HPEC_WORK_IDLE,
                              memory_order_release);
        work = next;
    }
    wq->head = NULL;
    wq->tail = NULL;
    wq->delayed_head = NULL;
    wq->delayed_tail = NULL;
    wq->pending_count = 0u;
    wq->delayed_count = 0u;
    wq->active = false;
    spin_unlock_irqrestore(&wq->lock, irq_flags);
    spin_unlock_irqrestore(&g_registry_lock, registry_flags);
}

void *kthread_run(thread_fn_t work_fn, void *work_ctx, const char *name)
{
    if (work_fn == NULL) {
        return NULL;
    }
    return hpec_kthread_create(work_fn, work_ctx, name);
}

int kthread_stop(void *thread)
{
    if (thread == NULL) {
        return HPEC_WQ_EINVAL;
    }
    return hpec_kthread_stop(thread);
}

bool kthread_should_stop(void)
{
    return hpec_kthread_should_stop();
}
