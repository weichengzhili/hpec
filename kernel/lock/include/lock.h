/*
 * lock —— 内核锁与同步接口
 * 对应文档: ../内核锁与同步.md
 * 职责: 自旋锁、互斥量、读写锁、RCU、原子操作、完成量。
 *
 * 设计约束：
 * 1. 自旋锁采用 ticket 机制，保证 FIFO 公平，避免写者/读者饿死。
 * 2. 互斥量/完成量的睡眠唤醒通过平台钩子注入，不在通用层假设调度器。
 * 3. irqsave/irqrestore、当前任务、CPU id 由平台强符号覆盖。
 * 4. RCU 使用全局 epoch + 每 CPU reader slot，生产环境必须提供稳定 cpu_id。
 * 5. 错误路径通过 hpec_lock_fatal 终止，禁止静默继续。
 */
#ifndef KERNEL_LOCK_H
#define KERNEL_LOCK_H

#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- 平台适配钩子（弱实现，生产平台必须覆盖） ---- */
bool hpec_lock_arch_ready(void);
uint64_t hpec_lock_irq_save(void);
void hpec_lock_irq_restore(uint64_t irq_flags);
void hpec_lock_cpu_relax(void);
void *hpec_lock_current_task(void);
uint32_t hpec_lock_cpu_id(void);
void hpec_lock_fatal(const char *reason);

/* 互斥量/完成量的睡眠与唤醒由调度器实现覆盖。 */
void hpec_lock_mutex_wait(void *mutex);
void hpec_lock_mutex_wake(void *mutex);
void hpec_lock_completion_wait(void *completion);
void hpec_lock_completion_wake(void *completion);

/* ---- 自旋锁：ticket lock ---- */
typedef struct spinlock {
    _Atomic uint32_t next;
    _Atomic uint32_t owner;
} spinlock_t;

void spin_lock_init(spinlock_t *lock);
void spin_lock(spinlock_t *lock);
void spin_unlock(spinlock_t *lock);
void spin_lock_irqsave(spinlock_t *lock, uint64_t *irq_flags);
void spin_unlock_irqrestore(spinlock_t *lock, uint64_t irq_flags);

/* ---- 互斥量 ---- */
typedef struct mutex {
    _Atomic(void *) owner;
} mutex_t;

void mutex_init(mutex_t *m);
void mutex_lock(mutex_t *m);
bool mutex_trylock(mutex_t *m);
void mutex_unlock(mutex_t *m);

/* ---- 读写锁：写者优先，避免写者饿死 ---- */
typedef struct rwlock {
    _Atomic uint32_t readers;
    _Atomic uint32_t writer;
    _Atomic uint32_t writers_waiting;
} rwlock_t;

void rwlock_init(rwlock_t *lock);
void read_lock(rwlock_t *lock);
void read_unlock(rwlock_t *lock);
void write_lock(rwlock_t *lock);
void write_unlock(rwlock_t *lock);

/* ---- RCU：epoch + 每 CPU reader slot ---- */
#define HPEC_LOCK_MAX_CPUS 64u

void rcu_init(void);
void rcu_read_lock(void);
void rcu_read_unlock(void);
void synchronize_rcu(void);
void rcu_assign_pointer(void **p, void *v);
void *rcu_dereference(void **p);

/* ---- 原子操作：返回语义与 Linux 风格对齐 ---- */
int32_t atomic_add(int32_t *p, int32_t v);       /* 返回新值 */
int32_t atomic_cmpxchg(int32_t *p, int32_t expect, int32_t desired); /* 返回旧值 */
int32_t atomic_read(const int32_t *p);

/* ---- 完成量 ---- */
typedef struct completion {
    _Atomic uint32_t done;
} completion_t;

void completion_init(completion_t *c);
void completion_complete(completion_t *c);
void completion_wait(completion_t *c);
bool completion_done(const completion_t *c);

#ifdef __cplusplus
}
#endif

#endif /* KERNEL_LOCK_H */
