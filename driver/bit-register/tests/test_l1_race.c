/* L1 RMW 临界区测试：验证读改写竞态已被钩子保护
 * 本文件提供强符号 hpec_reg_lock/unlock，覆盖 bit_register.c 中的弱默认实现。
 */
#include <stdint.h>
#include "test_harness.h"
#include "../include/bit_register.h"

static volatile uint32_t fake[4];

static int lock_count;
static int unlock_count;
static int in_critical;

/* 模拟“中断被临界区挡住，unlock 时才执行” */
static int      interrupt_pending;
static uint32_t interrupt_or_mask;

/* 强符号：覆盖默认弱实现 */
void hpec_reg_lock(void)
{
    lock_count++;
    in_critical = 1;
}

void hpec_reg_unlock(void)
{
    unlock_count++;
    in_critical = 0;

    if (interrupt_pending != 0) {
        interrupt_pending = 0;
        fake[0] |= interrupt_or_mask;
    }
}

static void reset_counters(void)
{
    lock_count = 0;
    unlock_count = 0;
    in_critical = 0;
    interrupt_pending = 0;
    interrupt_or_mask = 0u;
}

#if !HPEC_RMW_EFFECTIVE_ATOMIC
static void test_rw_uses_critical_section(void)
{
    reg_field_desc f = {
        .offset = 0u, .field_off = 4u, .field_width = 4u,
        .access = REG_ACCESS_RW, .reset_val = 0u, .name = "RW4", .desc = ""
    };

    reset_counters();
    fake[0] = 0x00000000u;
    hpec_mmio_reg_field_write((uintptr_t)fake, &f, 0x3u);

    TEST_ASSERT_EQ(lock_count, 1, "RW 进入临界区一次");
    TEST_ASSERT_EQ(unlock_count, 1, "RW 退出临界区一次");
    TEST_ASSERT_EQ(in_critical, 0, "退出后不在临界区");
    TEST_ASSERT_EQ(fake[0], 0x00000030u, "RW 写入结果");
}
#endif

static void test_w1c_skips_critical_section(void)
{
    reg_field_desc f = {
        .offset = 0u, .field_off = 0u, .field_width = 1u,
        .access = REG_ACCESS_W1C, .reset_val = 0u, .name = "W1C", .desc = ""
    };

    reset_counters();
    fake[0] = 0x00000001u;
    hpec_mmio_reg_field_write((uintptr_t)fake, &f, 0x1u);

    TEST_ASSERT_EQ(lock_count, 0, "W1C 是单次写，不进入临界区");
    TEST_ASSERT_EQ(unlock_count, 0, "W1C 不进入临界区");
    TEST_ASSERT_EQ(fake[0], 0x00000001u, "W1C 直接写目标位");
}

static void test_ro_skips_critical_section(void)
{
    reg_field_desc f = {
        .offset = 0u, .field_off = 0u, .field_width = 1u,
        .access = REG_ACCESS_RO, .reset_val = 0u, .name = "RO", .desc = ""
    };

    reset_counters();
    fake[0] = 0x00000001u;
    hpec_mmio_reg_field_write((uintptr_t)fake, &f, 0x0u);

    TEST_ASSERT_EQ(lock_count, 0, "RO 写忽略，不进入临界区");
    TEST_ASSERT_EQ(unlock_count, 0, "RO 不进入临界区");
    TEST_ASSERT_EQ(fake[0], 0x00000001u, "RO 不变");
}

#if !HPEC_RMW_EFFECTIVE_ATOMIC
static void test_no_lost_update_under_critical_section(void)
{
    reg_field_desc f = {
        .offset = 0u, .field_off = 4u, .field_width = 4u,
        .access = REG_ACCESS_RW, .reset_val = 0u, .name = "RW4", .desc = ""
    };

    reset_counters();
    fake[0] = 0x0000000Eu;          /* bit0 = 0 */

    /* 中断准备在临界区期间置 bit0，被锁延迟到 unlock */
    interrupt_pending = 1;
    interrupt_or_mask = 0x00000001u;

    hpec_mmio_reg_field_write((uintptr_t)fake, &f, 0x1u);   /* 只改 bit[7:4] */

    TEST_ASSERT_EQ(fake[0], 0x0000001Fu, "中断修改未丢失");
    TEST_ASSERT_EQ(lock_count, 1, "临界区一次");
    TEST_ASSERT_EQ(unlock_count, 1, "临界区一次");
}
#endif

#if HPEC_RMW_STRATEGY >= HPEC_RMW_HW
static void test_hw_alias_register(void)
{
    reg_field_desc f = {
        .offset = 0u, .field_off = 3u, .field_width = 1u,
        .access = REG_ACCESS_RW, .reset_val = 0u, .name = "HW1", .desc = "",
        .set_alias_off = 4u, .clr_alias_off = 8u
    };

    fake[0] = 0u;
    fake[1] = 0u;
    fake[2] = 0u;

    hpec_mmio_reg_field_write((uintptr_t)fake, &f, 1u);
    TEST_ASSERT_EQ(fake[1], 0x8u, "硬件置位别名写入 BIT(3)");
    TEST_ASSERT_EQ(fake[0], 0u, "原寄存器未被读写");

    hpec_mmio_reg_field_write((uintptr_t)fake, &f, 0u);
    TEST_ASSERT_EQ(fake[2], 0x8u, "硬件清零别名写入 BIT(3)");
    TEST_ASSERT_EQ(fake[0], 0u, "原寄存器仍未被读写");
}
#endif

#if HPEC_RMW_EFFECTIVE_ATOMIC
static void test_atomic_rmw_basic(void)
{
    reg_field_desc f = {
        .offset = 0u, .field_off = 4u, .field_width = 4u,
        .access = REG_ACCESS_RW, .reset_val = 0u, .name = "RW4", .desc = ""
    };

    fake[0] = 0xA5A5A5A5u;
    hpec_mmio_reg_field_write((uintptr_t)fake, &f, 0x3u);
    TEST_ASSERT_EQ(fake[0], 0xA5A5A535u, "原子 CAS RMW 保留相邻位");
}
#endif

int main(void)
{
    TEST_RUN("w1c_skip_critical", test_w1c_skips_critical_section);
    TEST_RUN("ro_skip_critical",  test_ro_skips_critical_section);

#if HPEC_RMW_STRATEGY >= HPEC_RMW_HW
    TEST_RUN("hw_alias",            test_hw_alias_register);
#endif

#if HPEC_RMW_EFFECTIVE_ATOMIC
    TEST_RUN("atomic_rmw",          test_atomic_rmw_basic);
#else
    TEST_RUN("rw_critical_section", test_rw_uses_critical_section);
    TEST_RUN("no_lost_update",      test_no_lost_update_under_critical_section);
#endif

    TEST_SUMMARY();
    return (th_fail == 0) ? 0 : 1;
}
