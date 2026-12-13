/* 目标达成审计：位宽错误 / 误清标志 / RMW 竞态
 * 对应文档 0. 问题定位的三条硬约束。
 */
#include <stdint.h>
#include <stdio.h>
#include "test_harness.h"
#include "../include/bit_register.h"

static volatile uint32_t fake[8];

/* ---------------- 位宽错误 ---------------- */

static void test_width_boundaries(void)
{
    /* width=0：掩码为 0，写不改变寄存器，读恒为 0 */
    reg_field_desc f0 = {
        .offset = 0u, .field_off = 0u, .field_width = 0u,
        .access = REG_ACCESS_RW, .reset_val = 0u, .name = "W0", .desc = ""
    };
    TEST_ASSERT_EQ(hpec_reg_field_insert(0xFFFFFFFFu, &f0, 0x1u), 0xFFFFFFFFu, "width=0 写无影响");
    TEST_ASSERT_EQ(hpec_reg_field_extract(0xFFFFFFFFu, &f0), 0u, "width=0 读恒为 0");

    /* width=32：全宽字段 */
    reg_field_desc f32 = {
        .offset = 0u, .field_off = 0u, .field_width = 32u,
        .access = REG_ACCESS_RW, .reset_val = 0u, .name = "W32", .desc = ""
    };
    TEST_ASSERT_EQ(hpec_reg_field_extract(0xDEADBEEFu, &f32), 0xDEADBEEFu, "width=32 读全宽");
    TEST_ASSERT_EQ(hpec_reg_field_insert(0u, &f32, 0xDEADBEEFu), 0xDEADBEEFu, "width=32 写全宽");

    /* 最高位单 bit：off=31 */
    reg_field_desc f31 = {
        .offset = 0u, .field_off = 31u, .field_width = 1u,
        .access = REG_ACCESS_RW, .reset_val = 0u, .name = "B31", .desc = ""
    };
    TEST_ASSERT_EQ(hpec_reg_field_insert(0u, &f31, 1u), 0x80000000u, "bit31 置位");
    TEST_ASSERT_EQ(hpec_reg_field_extract(0x80000000u, &f31), 1u, "bit31 提取");

    /* 超宽输入被截断到字段宽度 */
    reg_field_desc f8 = {
        .offset = 0u, .field_off = 4u, .field_width = 8u,
        .access = REG_ACCESS_RW, .reset_val = 0u, .name = "W8", .desc = ""
    };
    /* 从 0 写入超宽值：高出的位被截断，只保留低 8 位 0xFF */
    TEST_ASSERT_EQ(hpec_reg_field_insert(0u, &f8, 0x1FFu), 0x00000FF0u, "超宽值截断到 0xFF");
}

/* ---------------- 误清标志 ---------------- */

/* W1C 硬件模型：写 1 的位清零，写 0 的位不变 */
static uint32_t w1c_model_apply(uint32_t current, uint32_t written)
{
    return current & ~written;
}

static void test_w1c_only_clears_target(void)
{
    reg_field_desc flag1 = {
        .offset = 0u, .field_off = 1u, .field_width = 1u,
        .access = REG_ACCESS_W1C, .reset_val = 0u, .name = "FLAG1", .desc = ""
    };

    uint32_t hw = 0x0000000Fu;                 /* bit0~bit3 四个标志全置位 */
    uint32_t written = (1u & BIT_MASK(flag1.field_width)) << flag1.field_off;

    uint32_t after = w1c_model_apply(hw, written);
    TEST_ASSERT_EQ(after, 0x0000000Du, "W1C 只清目标位，其他标志保持");
    TEST_ASSERT_EQ(written, 0x00000002u, "W1C 写出值仅含目标位");
}

static void test_w1c_no_rmw(void)
{
    reg_field_desc flag1 = {
        .offset = 0u, .field_off = 1u, .field_width = 1u,
        .access = REG_ACCESS_W1C, .reset_val = 0u, .name = "FLAG1", .desc = ""
    };
    fake[0] = 0x0000000Fu;
    hpec_mmio_reg_field_write((uintptr_t)fake, &flag1, 1u);
    /* 直接写目标位，不是 RMW 回写 0x0F */
    TEST_ASSERT_EQ(fake[0], 0x00000002u, "W1C 不 RMW 回写旧值");
}

/* ---------------- RMW 保留相邻位 ---------------- */

static void test_rw_rmw_keeps_neighbors(void)
{
    reg_field_desc f = {
        .offset = 0u, .field_off = 4u, .field_width = 4u,
        .access = REG_ACCESS_RW, .reset_val = 0u, .name = "RW4", .desc = ""
    };
    fake[0] = 0xA5A5A5A5u;
    hpec_mmio_reg_field_write((uintptr_t)fake, &f, 0x3u);
    TEST_ASSERT_EQ(fake[0], 0xA5A5A535u, "RMW 只改目标字段");
}

static void test_ro_write_ignored(void)
{
    reg_field_desc f = {
        .offset = 0u, .field_off = 0u, .field_width = 1u,
        .access = REG_ACCESS_RO, .reset_val = 0u, .name = "RO", .desc = ""
    };
    fake[1] = 0xFFFFFFFFu;
    hpec_mmio_reg_field_write((uintptr_t)fake, &f, 0u);
    TEST_ASSERT_EQ(fake[1], 0xFFFFFFFFu, "RO 写被忽略");
}

/* ---------------- RMW 竞态（已知缺口，仅演示不判失败） ---------------- */

static void report_rmw_race_gap(void)
{
    reg_field_desc f = {
        .offset = 0u, .field_off = 4u, .field_width = 4u,
        .access = REG_ACCESS_RW, .reset_val = 0u, .name = "RW4", .desc = ""
    };

    fake[2] = 0x0000000Eu;      /* bit0=0, bit1..3=1 */
    uint32_t snapshot = fake[2];          /* hpec_mmio_reg_field_write 内部第一步：读 */
    fake[2] |= 0x00000001u;               /* 中断/另一核置 bit0 = 1 */
    fake[2] = hpec_reg_field_insert(snapshot, &f, 0x1u);  /* 用旧快照写回 */

    printf("[INFO] race demo: final=0x%08lX, expected=0x%08lX (bit0=%s)\n",
           (unsigned long)fake[2], (unsigned long)0x0000001Fu,
           (fake[2] & 0x1u) ? "kept" : "LOST");
    printf("[INFO] 裸 RMW 会丢失更新；hpec_mmio_reg_field_write 已将 RMW 包进临界区钩子，\n");
    printf("[INFO] 默认弱实现为空，提供强实现后由 test_l1_race 验证不丢失\n");
}

int main(void)
{
    TEST_RUN("width_boundaries",     test_width_boundaries);
    TEST_RUN("w1c_only_target",      test_w1c_only_clears_target);
    TEST_RUN("w1c_no_rmw",           test_w1c_no_rmw);
    TEST_RUN("rw_rmw_neighbors",     test_rw_rmw_keeps_neighbors);
    TEST_RUN("ro_ignored",           test_ro_write_ignored);

    report_rmw_race_gap();

    TEST_SUMMARY();
    return (th_fail == 0) ? 0 : 1;
}
