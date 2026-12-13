/* L0 纯逻辑单测：字段提取/写入 + MMIO 语义
 * 使用 test_harness，避免 Release 下 NDEBUG 把 assert 编译掉。
 */
#include <stdint.h>
#include "test_harness.h"
#include "../include/bit_register.h"

static volatile uint32_t fake_reg[4];

static void test_field_extract(void)
{
    reg_field_desc f = {
        .offset      = 0u,
        .field_off   = 4u,
        .field_width = 8u,
        .access      = REG_ACCESS_RW,
        .reset_val   = 0u,
        .name        = "TEST_FIELD",
        .desc        = "L0 test field"
    };
    TEST_ASSERT_EQ(hpec_reg_field_extract(0x00000AB0u, &f), 0xABu, "extract bit[11:4]");
}

static void test_field_set_preserves_others(void)
{
    reg_field_desc f = {
        .offset      = 0u,
        .field_off   = 4u,
        .field_width = 8u,
        .access      = REG_ACCESS_RW,
        .reset_val   = 0u,
        .name        = "TEST_FIELD",
        .desc        = "L0 test field"
    };
    TEST_ASSERT_EQ(hpec_reg_field_insert(0xFFFFFFFFu, &f, 0x12u), 0xFFFFF12Fu, "set keeps others");
    TEST_ASSERT_EQ(hpec_reg_field_insert(0u, &f, 0xFFu), 0x00000FF0u, "set from zero");
}

static void test_field_set_truncates_overwide(void)
{
    reg_field_desc f = {
        .offset      = 0u,
        .field_off   = 4u,
        .field_width = 8u,
        .access      = REG_ACCESS_RW,
        .reset_val   = 0u,
        .name        = "TEST_FIELD",
        .desc        = "L0 test field"
    };
    TEST_ASSERT_EQ(hpec_reg_field_insert(0xFFFFFFFFu, &f, 0x100u), 0xFFFFF00Fu, "truncate 0x100");
}

static void test_mmio_read_write(void)
{
    reg_field_desc f = {
        .offset      = 0u,
        .field_off   = 4u,
        .field_width = 8u,
        .access      = REG_ACCESS_RW,
        .reset_val   = 0u,
        .name        = "TEST_FIELD",
        .desc        = "L0 test field"
    };
    fake_reg[0] = 0x00000AB0u;
    TEST_ASSERT_EQ(hpec_mmio_reg_field_read((uintptr_t)fake_reg, &f), 0xABu, "mmio read");

    fake_reg[0] = 0xFFFFFFFFu;
    hpec_mmio_reg_field_write((uintptr_t)fake_reg, &f, 0x12u);
    TEST_ASSERT_EQ(fake_reg[0], 0xFFFFF12Fu, "mmio rmw write");
}

static void test_w1c_semantics(void)
{
    reg_field_desc w1c = {
        .offset      = 4u,
        .field_off   = 2u,
        .field_width = 3u,
        .access      = REG_ACCESS_W1C,
        .reset_val   = 0u,
        .name        = "W1C_FLAG",
        .desc        = "write-1-to-clear"
    };
    fake_reg[1] = 0xFFFFFFFFu;
    hpec_mmio_reg_field_write((uintptr_t)fake_reg, &w1c, 0x1u);
    TEST_ASSERT_EQ(fake_reg[1], 0x4u, "w1c direct write");
}

static void test_ro_ignored(void)
{
    reg_field_desc ro = {
        .offset      = 8u,
        .field_off   = 0u,
        .field_width = 1u,
        .access      = REG_ACCESS_RO,
        .reset_val   = 0u,
        .name        = "RO_BIT",
        .desc        = "read only"
    };
    fake_reg[2] = 0x1u;
    hpec_mmio_reg_field_write((uintptr_t)fake_reg, &ro, 0u);
    TEST_ASSERT_EQ(fake_reg[2], 0x1u, "ro write ignored");
}

int main(void)
{
    TEST_RUN("field_extract",      test_field_extract);
    TEST_RUN("field_set",          test_field_set_preserves_others);
    TEST_RUN("field_truncate",     test_field_set_truncates_overwide);
    TEST_RUN("mmio_rw",            test_mmio_read_write);
    TEST_RUN("w1c",                test_w1c_semantics);
    TEST_RUN("ro",                 test_ro_ignored);

    TEST_SUMMARY();
    return (th_fail == 0) ? 0 : 1;
}
