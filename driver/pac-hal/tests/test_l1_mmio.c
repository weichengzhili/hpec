/*
 * test_l1_mmio.c —— PAC-HAL 寄存器访问与字段语义测试
 * 使用 fake MMIO 总线验证 RO/WO/W1C/RW、alias、RMW 锁与边界校验。
 */

#include <stdint.h>
#include <string.h>

#include "test_harness.h"
#include "../include/pac_hal.h"

static uint32_t g_regs[16];
static uint32_t g_reads;
static uint32_t g_writes;
static uint32_t g_locks;
static uint32_t g_unlocks;
static int g_fail_read;

static hpec_hal_status_t fake_read32(void *ctx, uintptr_t addr,
                                     uint32_t *value)
{
    (void)ctx;
    if (g_fail_read != 0) {
        return HPEC_HAL_ERR_IO;
    }
    if (addr > (uintptr_t)(sizeof(g_regs) - sizeof(g_regs[0]))) {
        return HPEC_HAL_ERR_RANGE;
    }
    g_reads++;
    *value = g_regs[addr / 4u];
    return HPEC_HAL_OK;
}

static hpec_hal_status_t fake_write32(void *ctx, uintptr_t addr,
                                      uint32_t value)
{
    (void)ctx;
    if (addr > (uintptr_t)(sizeof(g_regs) - sizeof(g_regs[0]))) {
        return HPEC_HAL_ERR_RANGE;
    }
    g_writes++;
    g_regs[addr / 4u] = value;
    return HPEC_HAL_OK;
}

static void fake_lock(void *ctx)
{
    (void)ctx;
    g_locks++;
}

static void fake_unlock(void *ctx)
{
    (void)ctx;
    g_unlocks++;
}

static void reset_fake(void)
{
    memset(g_regs, 0, sizeof(g_regs));
    g_reads = 0u;
    g_writes = 0u;
    g_locks = 0u;
    g_unlocks = 0u;
    g_fail_read = 0;
}

static hpec_pac_bus_t make_bus(void)
{
    hpec_pac_bus_t bus;

    (void)hpec_pac_bus_init(&bus, 0u, fake_read32, fake_write32,
                            fake_lock, fake_unlock, NULL);
    return bus;
}

static hpec_pac_field_t make_field(uint32_t offset, uint8_t shift,
                                   uint8_t width, hpec_pac_access_t access)
{
    hpec_pac_field_t field;

    field.reg.offset = offset;
    field.reg.reset_value = 0u;
    field.reg.name = "fake";
    field.shift = shift;
    field.width = width;
    field.access = access;
    field.set_alias_off = 0u;
    field.clr_alias_off = 0u;
    field.name = "field";
    return field;
}

static void test_bus_init_validation(void)
{
    hpec_pac_bus_t bus;

    TEST_ASSERT_EQ(hpec_pac_bus_init(NULL, 0u, fake_read32, fake_write32,
                                     NULL, NULL, NULL),
                   HPEC_HAL_ERR_INVALID, "bus null");
    TEST_ASSERT_EQ(hpec_pac_bus_init(&bus, 0u, NULL, fake_write32,
                                     NULL, NULL, NULL),
                   HPEC_HAL_ERR_INVALID, "bus null read");
    TEST_ASSERT_EQ(hpec_pac_bus_init(&bus, 0u, fake_read32, NULL,
                                     NULL, NULL, NULL),
                   HPEC_HAL_ERR_INVALID, "bus null write");
    TEST_ASSERT_EQ(hpec_pac_bus_init(&bus, 0u, fake_read32, fake_write32,
                                     fake_lock, NULL, NULL),
                   HPEC_HAL_ERR_INVALID, "bus half lock");
}

static void test_raw_reg_access(void)
{
    hpec_pac_bus_t bus = make_bus();
    hpec_pac_reg32_t reg = { 4u, 0u, "reg" };
    uint32_t value = 0u;

    g_regs[1] = 0x11223344u;
    TEST_ASSERT_EQ(hpec_pac_reg_read(&bus, &reg, &value), HPEC_HAL_OK,
                   "reg read");
    TEST_ASSERT_EQ(value, 0x11223344u, "reg read value");
    TEST_ASSERT_EQ(hpec_pac_reg_write(&bus, &reg, 0xA5A55A5Au), HPEC_HAL_OK,
                   "reg write");
    TEST_ASSERT_EQ(g_regs[1], 0xA5A55A5Au, "reg write value");
}

static void test_rw_preserves_reserved_bits(void)
{
    hpec_pac_bus_t bus = make_bus();
    hpec_pac_field_t field = make_field(0u, 0u, 8u, HPEC_PAC_ACCESS_RW);
    uint32_t value = 0u;

    reset_fake();
    g_regs[0] = 0xA5A50000u;
    TEST_ASSERT_EQ(hpec_pac_field_write(&bus, &field, 0x12u), HPEC_HAL_OK,
                   "rw write");
    TEST_ASSERT_EQ(g_regs[0], 0xA5A50012u, "rw preserve");
    TEST_ASSERT_EQ(g_locks, 1u, "rw lock");
    TEST_ASSERT_EQ(g_unlocks, 1u, "rw unlock");
    TEST_ASSERT_EQ(hpec_pac_field_read(&bus, &field, &value), HPEC_HAL_OK,
                   "rw read");
    TEST_ASSERT_EQ(value, 0x12u, "rw read value");
}

static void test_access_semantics(void)
{
    hpec_pac_bus_t bus = make_bus();
    hpec_pac_field_t ro = make_field(0u, 0u, 8u, HPEC_PAC_ACCESS_RO);
    hpec_pac_field_t wo = make_field(4u, 0u, 8u, HPEC_PAC_ACCESS_WO);
    hpec_pac_field_t w1c = make_field(8u, 0u, 8u, HPEC_PAC_ACCESS_W1C);

    reset_fake();
    g_regs[0] = 0xAAu;
    TEST_ASSERT_EQ(hpec_pac_field_write(&bus, &ro, 0x55u),
                   HPEC_HAL_ERR_ACCESS, "ro write rejected");
    TEST_ASSERT_EQ(g_regs[0], 0xAAu, "ro unchanged");
    TEST_ASSERT_EQ(hpec_pac_field_write(&bus, &wo, 0x33u), HPEC_HAL_OK,
                   "wo write");
    TEST_ASSERT_EQ(g_regs[1], 0x33u, "wo value");
    TEST_ASSERT_EQ(g_reads, 0u, "wo no read");
    g_regs[2] = 0xFFFFFFFFu;
    TEST_ASSERT_EQ(hpec_pac_field_write(&bus, &w1c, 0x01u), HPEC_HAL_OK,
                   "w1c write");
    /* fake bus 只存储写入值；真实 W1C 硬件会把该位清零。 */
    TEST_ASSERT_EQ(g_regs[2], 0x01u, "w1c writes target bit");
    TEST_ASSERT_EQ(g_reads, 0u, "w1c no read");
}

static void test_single_bit_alias(void)
{
    hpec_pac_bus_t bus = make_bus();
    hpec_pac_field_t field = make_field(0u, 3u, 1u, HPEC_PAC_ACCESS_RW);

    reset_fake();
    field.set_alias_off = 4u;
    field.clr_alias_off = 8u;
    TEST_ASSERT_EQ(hpec_pac_field_write(&bus, &field, 1u), HPEC_HAL_OK,
                   "alias set");
    TEST_ASSERT_EQ(g_regs[1], 1u << 3, "alias set bit");
    TEST_ASSERT_EQ(g_regs[0], 0u, "alias no raw set");
    TEST_ASSERT_EQ(hpec_pac_field_write(&bus, &field, 0u), HPEC_HAL_OK,
                   "alias clear");
    TEST_ASSERT_EQ(g_regs[2], 1u << 3, "alias clear bit");
    TEST_ASSERT_EQ(g_reads, 0u, "alias no read");
    TEST_ASSERT_EQ(g_locks, 0u, "alias no lock");
}

static void test_field_validation(void)
{
    hpec_pac_field_t field = make_field(0u, 31u, 2u, HPEC_PAC_ACCESS_RW);

    TEST_ASSERT_EQ(hpec_pac_field_validate(NULL), HPEC_HAL_ERR_INVALID,
                   "field null");
    TEST_ASSERT_EQ(hpec_pac_field_validate(&field), HPEC_HAL_ERR_RANGE,
                   "shift overflow");
    field = make_field(0u, 0u, 0u, HPEC_PAC_ACCESS_RW);
    TEST_ASSERT_EQ(hpec_pac_field_validate(&field), HPEC_HAL_ERR_RANGE,
                   "width zero");
    field = make_field(0u, 0u, 32u, HPEC_PAC_ACCESS_RW);
    TEST_ASSERT_EQ(hpec_pac_field_validate(&field), HPEC_HAL_OK,
                   "width 32");
    TEST_ASSERT_EQ(hpec_pac_field_mask(&field), 0xFFFFFFFFu, "mask 32");
    field = make_field(0u, 4u, 4u, HPEC_PAC_ACCESS_RW);
    TEST_ASSERT_EQ(hpec_pac_field_mask(&field), 0x0Fu, "mask 4");
}

static void test_value_range(void)
{
    hpec_pac_bus_t bus = make_bus();
    hpec_pac_field_t field = make_field(0u, 4u, 4u, HPEC_PAC_ACCESS_RW);

    TEST_ASSERT_EQ(hpec_pac_field_write(&bus, &field, 0x10u),
                   HPEC_HAL_ERR_RANGE, "field value overflow");
}

static void test_read_failure_unlocks(void)
{
    hpec_pac_bus_t bus = make_bus();
    hpec_pac_field_t field = make_field(0u, 0u, 8u, HPEC_PAC_ACCESS_RW);

    reset_fake();
    g_fail_read = 1;
    TEST_ASSERT_EQ(hpec_pac_field_write(&bus, &field, 1u), HPEC_HAL_ERR_IO,
                   "rw read failure");
    TEST_ASSERT_EQ(g_locks, 1u, "rw failure lock");
    TEST_ASSERT_EQ(g_unlocks, 1u, "rw failure unlock");
}

int main(void)
{
    TEST_RUN("bus_init_validation", test_bus_init_validation);
    TEST_RUN("raw_reg_access", test_raw_reg_access);
    TEST_RUN("rw_preserve", test_rw_preserves_reserved_bits);
    TEST_RUN("access_semantics", test_access_semantics);
    TEST_RUN("single_bit_alias", test_single_bit_alias);
    TEST_RUN("field_validation", test_field_validation);
    TEST_RUN("value_range", test_value_range);
    TEST_RUN("read_failure_unlock", test_read_failure_unlocks);
    TEST_SUMMARY();
    return th_fail == 0 ? 0 : 1;
}
