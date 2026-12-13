/*
 * test_l0_api.c —— kernel/lock 接口契约测试
 * 覆盖 ticket 自旋锁、irqsave、互斥量、读写锁、RCU、原子操作、完成量。
 */

#include <stdint.h>
#include <string.h>

#include "test_harness.h"
#include "../include/lock.h"

static char g_task_a;
static char g_task_b;
static void *g_current_task = &g_task_a;
static uint32_t g_irq_saves;
static uint32_t g_irq_restores;
static uint32_t g_bad_restores;
static uint32_t g_completion_wakes;
static uint32_t g_fatal_count;

bool hpec_lock_arch_ready(void)
{
    return true;
}

void *hpec_lock_current_task(void)
{
    return g_current_task;
}

uint64_t hpec_lock_irq_save(void)
{
    g_irq_saves++;
    return 0x5A5A5A5Au;
}

void hpec_lock_irq_restore(uint64_t flags)
{
    g_irq_restores++;
    if (flags != 0x5A5A5A5Au) {
        g_bad_restores++;
    }
}

void hpec_lock_completion_wake(void *completion)
{
    (void)completion;
    g_completion_wakes++;
}

void hpec_lock_fatal(const char *reason)
{
    (void)reason;
    g_fatal_count++;
}

static void test_spinlock_and_irqsave(void)
{
    spinlock_t lock;
    uint64_t flags = 0u;

    spin_lock_init(&lock);
    spin_lock(&lock);
    spin_unlock(&lock);
    spin_lock_irqsave(&lock, &flags);
    TEST_ASSERT_EQ(flags, 0x5A5A5A5Au, "irq flags");
    spin_unlock_irqrestore(&lock, flags);
    TEST_ASSERT_EQ(g_irq_saves, 1u, "irq save count");
    TEST_ASSERT_EQ(g_irq_restores, 1u, "irq restore count");
    TEST_ASSERT_EQ(g_bad_restores, 0u, "irq restore flags");
}

static void test_mutex_ownership(void)
{
    mutex_t m;

    mutex_init(&m);
    g_current_task = &g_task_a;
    TEST_ASSERT(mutex_trylock(&m), "trylock A");
    g_current_task = &g_task_b;
    TEST_ASSERT(!mutex_trylock(&m), "trylock B rejected");
    g_current_task = &g_task_a;
    mutex_unlock(&m);
    g_current_task = &g_task_b;
    TEST_ASSERT(mutex_trylock(&m), "trylock B after unlock");
    mutex_unlock(&m);
    g_current_task = &g_task_a;
    mutex_lock(&m);
    mutex_unlock(&m);
    TEST_ASSERT_EQ(g_fatal_count, 0u, "mutex no fatal");
}

static void test_rwlock_basic(void)
{
    rwlock_t lock;

    rwlock_init(&lock);
    read_lock(&lock);
    read_unlock(&lock);
    write_lock(&lock);
    write_unlock(&lock);
    TEST_ASSERT_EQ(g_fatal_count, 0u, "rwlock no fatal");
}

static void test_atomic_ops(void)
{
    int32_t value = 1;

    TEST_ASSERT_EQ(atomic_add(&value, 4), 5, "atomic add");
    TEST_ASSERT_EQ(atomic_read(&value), 5, "atomic read");
    TEST_ASSERT_EQ(atomic_cmpxchg(&value, 5, 9), 5, "cmpxchg old");
    TEST_ASSERT_EQ(atomic_read(&value), 9, "cmpxchg new");
    TEST_ASSERT_EQ(atomic_cmpxchg(&value, 5, 11), 9, "cmpxchg fail old");
}

static void test_completion(void)
{
    completion_t c;

    completion_init(&c);
    TEST_ASSERT(!completion_done(&c), "completion initial");
    completion_complete(&c);
    TEST_ASSERT(completion_done(&c), "completion done");
    completion_wait(&c);
    TEST_ASSERT_EQ(g_completion_wakes, 1u, "completion wake");
}

static void test_rcu_basic(void)
{
    void *slot = NULL;
    int value = 7;

    rcu_init();
    rcu_assign_pointer(&slot, &value);
    TEST_ASSERT(rcu_dereference(&slot) == &value, "rcu pointer");
    rcu_read_lock();
    TEST_ASSERT(rcu_dereference(&slot) == &value, "rcu read");
    rcu_read_unlock();
    synchronize_rcu();
    TEST_ASSERT_EQ(g_fatal_count, 0u, "rcu no fatal");
}

int main(void)
{
    TEST_RUN("spinlock_irqsave", test_spinlock_and_irqsave);
    TEST_RUN("mutex_ownership", test_mutex_ownership);
    TEST_RUN("rwlock_basic", test_rwlock_basic);
    TEST_RUN("atomic_ops", test_atomic_ops);
    TEST_RUN("completion", test_completion);
    TEST_RUN("rcu_basic", test_rcu_basic);
    TEST_SUMMARY();
    return th_fail == 0 ? 0 : 1;
}
