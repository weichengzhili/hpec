/*
 * lock.c —— 内核锁与同步实现
 * 职责: ticket 自旋锁、原子互斥量、写者优先读写锁、epoch RCU、完成量。
 */

#include "lock.h"

#include <stdatomic.h>
#include <stdint.h>

#if defined(__GNUC__) || defined(__clang__)
#define HPEC_LOCK_WEAK __attribute__((weak))
#else
#define HPEC_LOCK_WEAK
#endif

typedef struct {
    _Atomic uint32_t nesting;
    _Atomic uint32_t epoch;
} hpec_rcu_slot_t;

static hpec_rcu_slot_t g_rcu_slots[HPEC_LOCK_MAX_CPUS];
static _Atomic uint32_t g_rcu_epoch;
static spinlock_t g_rcu_sync_lock;
static char g_dummy_current_token;

/* ---- 平台弱实现：生产平台必须覆盖 ---- */
HPEC_LOCK_WEAK bool hpec_lock_arch_ready(void)
{
    return false;
}

HPEC_LOCK_WEAK uint64_t hpec_lock_irq_save(void)
{
    return 0u;
}

HPEC_LOCK_WEAK void hpec_lock_irq_restore(uint64_t irq_flags)
{
    (void)irq_flags;
}

HPEC_LOCK_WEAK void hpec_lock_cpu_relax(void)
{
    atomic_signal_fence(memory_order_seq_cst);
}

HPEC_LOCK_WEAK void *hpec_lock_current_task(void)
{
    return (void *)&g_dummy_current_token;
}

HPEC_LOCK_WEAK uint32_t hpec_lock_cpu_id(void)
{
    return 0u;
}

HPEC_LOCK_WEAK void hpec_lock_fatal(const char *reason)
{
    (void)reason;
#if defined(__GNUC__) || defined(__clang__)
    __builtin_trap();
#else
    for (;;) {
    }
#endif
}

HPEC_LOCK_WEAK void hpec_lock_mutex_wait(void *mutex)
{
    (void)mutex;
    hpec_lock_cpu_relax();
}

HPEC_LOCK_WEAK void hpec_lock_mutex_wake(void *mutex)
{
    (void)mutex;
}

HPEC_LOCK_WEAK void hpec_lock_completion_wait(void *completion)
{
    (void)completion;
    hpec_lock_cpu_relax();
}

HPEC_LOCK_WEAK void hpec_lock_completion_wake(void *completion)
{
    (void)completion;
}

/* ---- ticket 自旋锁 ---- */
void spin_lock_init(spinlock_t *lock)
{
    if (lock == NULL) {
        hpec_lock_fatal("spin_lock_init: null");
        return;
    }
    atomic_init(&lock->next, 0u);
    atomic_init(&lock->owner, 0u);
}

void spin_lock(spinlock_t *lock)
{
    uint32_t ticket;

    if (lock == NULL) {
        hpec_lock_fatal("spin_lock: null");
        return;
    }
    ticket = atomic_fetch_add_explicit(&lock->next, 1u,
                                       memory_order_relaxed);
    while (atomic_load_explicit(&lock->owner, memory_order_acquire) != ticket) {
        hpec_lock_cpu_relax();
    }
}

void spin_unlock(spinlock_t *lock)
{
    if (lock == NULL) {
        hpec_lock_fatal("spin_unlock: null");
        return;
    }
    (void)atomic_fetch_add_explicit(&lock->owner, 1u,
                                    memory_order_release);
}

void spin_lock_irqsave(spinlock_t *lock, uint64_t *irq_flags)
{
    if (lock == NULL || irq_flags == NULL) {
        hpec_lock_fatal("spin_lock_irqsave: null");
        return;
    }
    if (!hpec_lock_arch_ready()) {
        hpec_lock_fatal("spin_lock_irqsave: arch hooks not ready");
        return;
    }
    *irq_flags = hpec_lock_irq_save();
    spin_lock(lock);
}

void spin_unlock_irqrestore(spinlock_t *lock, uint64_t irq_flags)
{
    if (lock == NULL) {
        hpec_lock_fatal("spin_unlock_irqrestore: null");
        return;
    }
    spin_unlock(lock);
    hpec_lock_irq_restore(irq_flags);
}

/* ---- 互斥量 ---- */
void mutex_init(mutex_t *m)
{
    if (m == NULL) {
        hpec_lock_fatal("mutex_init: null");
        return;
    }
    atomic_init(&m->owner, NULL);
}

void mutex_lock(mutex_t *m)
{
    void *self;

    if (m == NULL) {
        hpec_lock_fatal("mutex_lock: null");
        return;
    }
    self = hpec_lock_current_task();
    if (self == NULL) {
        hpec_lock_fatal("mutex_lock: null task");
        return;
    }
    if (atomic_load_explicit(&m->owner, memory_order_relaxed) == self) {
        hpec_lock_fatal("mutex_lock: recursive");
        return;
    }

    for (;;) {
        void *expected = NULL;
        if (atomic_compare_exchange_weak_explicit(
                &m->owner, &expected, self,
                memory_order_acquire, memory_order_relaxed)) {
            return;
        }
        hpec_lock_mutex_wait(m);
    }
}

bool mutex_trylock(mutex_t *m)
{
    void *self;
    void *expected = NULL;

    if (m == NULL) {
        hpec_lock_fatal("mutex_trylock: null");
        return false;
    }
    self = hpec_lock_current_task();
    if (self == NULL) {
        hpec_lock_fatal("mutex_trylock: null task");
        return false;
    }
    if (atomic_load_explicit(&m->owner, memory_order_relaxed) == self) {
        return false;
    }
    return atomic_compare_exchange_strong_explicit(
        &m->owner, &expected, self,
        memory_order_acquire, memory_order_relaxed);
}

void mutex_unlock(mutex_t *m)
{
    void *self;

    if (m == NULL) {
        hpec_lock_fatal("mutex_unlock: null");
        return;
    }
    self = hpec_lock_current_task();
    if (self == NULL ||
        atomic_load_explicit(&m->owner, memory_order_relaxed) != self) {
        hpec_lock_fatal("mutex_unlock: not owner");
        return;
    }
    atomic_store_explicit(&m->owner, NULL, memory_order_release);
    hpec_lock_mutex_wake(m);
}

/* ---- 读写锁：写者优先 ---- */
void rwlock_init(rwlock_t *lock)
{
    if (lock == NULL) {
        hpec_lock_fatal("rwlock_init: null");
        return;
    }
    atomic_init(&lock->readers, 0u);
    atomic_init(&lock->writer, 0u);
    atomic_init(&lock->writers_waiting, 0u);
}

void read_lock(rwlock_t *lock)
{
    if (lock == NULL) {
        hpec_lock_fatal("read_lock: null");
        return;
    }
    for (;;) {
        while (atomic_load_explicit(&lock->writer, memory_order_acquire) != 0u ||
               atomic_load_explicit(&lock->writers_waiting,
                                    memory_order_acquire) != 0u) {
            hpec_lock_cpu_relax();
        }
        (void)atomic_fetch_add_explicit(&lock->readers, 1u,
                                        memory_order_acquire);
        if (atomic_load_explicit(&lock->writer, memory_order_acquire) == 0u &&
            atomic_load_explicit(&lock->writers_waiting,
                                 memory_order_acquire) == 0u) {
            return;
        }
        (void)atomic_fetch_sub_explicit(&lock->readers, 1u,
                                        memory_order_release);
    }
}

void read_unlock(rwlock_t *lock)
{
    uint32_t old;

    if (lock == NULL) {
        hpec_lock_fatal("read_unlock: null");
        return;
    }
    old = atomic_fetch_sub_explicit(&lock->readers, 1u,
                                    memory_order_release);
    if (old == 0u) {
        hpec_lock_fatal("read_unlock: underflow");
    }
}

void write_lock(rwlock_t *lock)
{
    uint32_t expected;

    if (lock == NULL) {
        hpec_lock_fatal("write_lock: null");
        return;
    }
    (void)atomic_fetch_add_explicit(&lock->writers_waiting, 1u,
                                    memory_order_acquire);
    for (;;) {
        expected = 0u;
        if (atomic_compare_exchange_weak_explicit(
                &lock->writer, &expected, 1u,
                memory_order_acquire, memory_order_relaxed)) {
            break;
        }
        hpec_lock_cpu_relax();
    }
    while (atomic_load_explicit(&lock->readers, memory_order_acquire) != 0u) {
        hpec_lock_cpu_relax();
    }
}

void write_unlock(rwlock_t *lock)
{
    if (lock == NULL) {
        hpec_lock_fatal("write_unlock: null");
        return;
    }
    if (atomic_load_explicit(&lock->writer, memory_order_relaxed) != 1u) {
        hpec_lock_fatal("write_unlock: not writer");
        return;
    }
    atomic_store_explicit(&lock->writer, 0u, memory_order_release);
    (void)atomic_fetch_sub_explicit(&lock->writers_waiting, 1u,
                                    memory_order_release);
}

/* ---- RCU：epoch + 每 CPU reader slot ---- */
void rcu_init(void)
{
    uint32_t i;

    atomic_init(&g_rcu_epoch, 0u);
    spin_lock_init(&g_rcu_sync_lock);
    for (i = 0u; i < HPEC_LOCK_MAX_CPUS; i++) {
        atomic_init(&g_rcu_slots[i].nesting, 0u);
        atomic_init(&g_rcu_slots[i].epoch, 0u);
    }
}

static hpec_rcu_slot_t *rcu_current_slot(void)
{
    uint32_t cpu = hpec_lock_cpu_id();

    if (cpu >= HPEC_LOCK_MAX_CPUS) {
        hpec_lock_fatal("rcu: cpu id out of range");
        return &g_rcu_slots[0];
    }
    return &g_rcu_slots[cpu];
}

void rcu_read_lock(void)
{
    hpec_rcu_slot_t *slot = rcu_current_slot();

    (void)atomic_fetch_add_explicit(&slot->nesting, 1u,
                                    memory_order_acquire);
    atomic_store_explicit(&slot->epoch,
                          atomic_load_explicit(&g_rcu_epoch,
                                               memory_order_relaxed),
                          memory_order_relaxed);
}

void rcu_read_unlock(void)
{
    hpec_rcu_slot_t *slot = rcu_current_slot();
    uint32_t old = atomic_fetch_sub_explicit(&slot->nesting, 1u,
                                             memory_order_release);

    if (old == 0u) {
        hpec_lock_fatal("rcu_read_unlock: underflow");
    }
}

void synchronize_rcu(void)
{
    uint32_t old_epoch;
    uint32_t i;

    spin_lock(&g_rcu_sync_lock);
    old_epoch = atomic_fetch_add_explicit(&g_rcu_epoch, 1u,
                                          memory_order_acq_rel);
    for (i = 0u; i < HPEC_LOCK_MAX_CPUS; i++) {
        while (atomic_load_explicit(&g_rcu_slots[i].nesting,
                                    memory_order_acquire) != 0u &&
               atomic_load_explicit(&g_rcu_slots[i].epoch,
                                    memory_order_relaxed) <= old_epoch) {
            hpec_lock_cpu_relax();
        }
    }
    spin_unlock(&g_rcu_sync_lock);
}

void rcu_assign_pointer(void **p, void *v)
{
    if (p == NULL) {
        hpec_lock_fatal("rcu_assign_pointer: null");
        return;
    }
    __atomic_store_n(p, v, __ATOMIC_RELEASE);
}

void *rcu_dereference(void **p)
{
    if (p == NULL) {
        hpec_lock_fatal("rcu_dereference: null");
        return NULL;
    }
    return __atomic_load_n(p, __ATOMIC_ACQUIRE);
}

/* ---- 原子操作 ---- */
int32_t atomic_add(int32_t *p, int32_t v)
{
    if (p == NULL) {
        hpec_lock_fatal("atomic_add: null");
        return 0;
    }
    return __atomic_add_fetch(p, v, __ATOMIC_SEQ_CST);
}

int32_t atomic_cmpxchg(int32_t *p, int32_t expect, int32_t desired)
{
    if (p == NULL) {
        hpec_lock_fatal("atomic_cmpxchg: null");
        return 0;
    }
    (void)__atomic_compare_exchange_n(p, &expect, desired, 0,
                                      __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    return expect;
}

int32_t atomic_read(const int32_t *p)
{
    if (p == NULL) {
        hpec_lock_fatal("atomic_read: null");
        return 0;
    }
    return __atomic_load_n(p, __ATOMIC_SEQ_CST);
}

/* ---- 完成量 ---- */
void completion_init(completion_t *c)
{
    if (c == NULL) {
        hpec_lock_fatal("completion_init: null");
        return;
    }
    atomic_init(&c->done, 0u);
}

void completion_complete(completion_t *c)
{
    if (c == NULL) {
        hpec_lock_fatal("completion_complete: null");
        return;
    }
    atomic_store_explicit(&c->done, 1u, memory_order_release);
    hpec_lock_completion_wake(c);
}

void completion_wait(completion_t *c)
{
    if (c == NULL) {
        hpec_lock_fatal("completion_wait: null");
        return;
    }
    while (atomic_load_explicit(&c->done, memory_order_acquire) == 0u) {
        hpec_lock_completion_wait(c);
    }
}

bool completion_done(const completion_t *c)
{
    if (c == NULL) {
        hpec_lock_fatal("completion_done: null");
        return false;
    }
    return atomic_load_explicit(&c->done, memory_order_acquire) != 0u;
}
