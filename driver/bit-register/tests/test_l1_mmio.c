/* L1 MMIO 仿真单测：用数组模拟寄存器，验证访问语义 */
#include <stdint.h>
#include "test_harness.h"
#include "../include/bit_register.h"

MMIO_FAKE_BASE(8);

static void test_rw_rmw_preserves_neighbors(void)
{
    reg_field_desc f = {
        .offset      = 0u,
        .field_off   = 4u,
        .field_width = 4u,
        .access      = REG_ACCESS_RW,
        .reset_val   = 0u,
        .name        = "RW4",
        .desc        = "RW 4-bit field"
    };
    th_fake_mmio[0] = 0xA5A5A5A5u;
    hpec_mmio_reg_field_write((uintptr_t)th_fake_mmio, &f, 0x3u);
    TEST_ASSERT_EQ(th_fake_mmio[0], 0xA5A5A535u, "RW RMW 不破坏相邻位");
}

static void test_w1c_direct_write_no_rmw(void)
{
    reg_field_desc f = {
        .offset      = 4u,
        .field_off   = 0u,
        .field_width = 3u,
        .access      = REG_ACCESS_W1C,
        .reset_val   = 0u,
        .name        = "W1C3",
        .desc        = "W1C 3-bit flags"
    };
    th_fake_mmio[1] = 0x00000007u;
    hpec_mmio_reg_field_write((uintptr_t)th_fake_mmio, &f, 0x2u);
    TEST_ASSERT_EQ(th_fake_mmio[1], 0x00000002u, "W1C 直接写，不回写旧值");
}

static void test_ro_write_ignored(void)
{
    reg_field_desc f = {
        .offset      = 8u,
        .field_off   = 0u,
        .field_width = 1u,
        .access      = REG_ACCESS_RO,
        .reset_val   = 0u,
        .name        = "RO1",
        .desc        = "read only"
    };
    th_fake_mmio[2] = 0xFFFFFFFFu;
    hpec_mmio_reg_field_write((uintptr_t)th_fake_mmio, &f, 0u);
    TEST_ASSERT_EQ(th_fake_mmio[2], 0xFFFFFFFFu, "RO 写被忽略");
}

static void test_field_extract_boundaries(void)
{
    reg_field_desc f = {
        .offset      = 12u,
        .field_off   = 8u,
        .field_width = 8u,
        .access      = REG_ACCESS_RW,
        .reset_val   = 0u,
        .name        = "BYTE1",
        .desc        = "middle byte"
    };
    th_fake_mmio[3] = 0x0000AB00u;
    TEST_ASSERT_EQ(hpec_mmio_reg_field_read((uintptr_t)th_fake_mmio, &f), 0xABu, "指定字节提取");
}

int main(void)
{
    TEST_RUN("rw_rmw",  test_rw_rmw_preserves_neighbors);
    TEST_RUN("w1c",     test_w1c_direct_write_no_rmw);
    TEST_RUN("ro",      test_ro_write_ignored);
    TEST_RUN("extract", test_field_extract_boundaries);

    TEST_SUMMARY();
    return (th_fail == 0) ? 0 : 1;
}
