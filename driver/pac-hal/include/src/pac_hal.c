/*
 * pac_hal.c —— PAC 寄存器/字段访问实现
 * 职责: 地址校验、访问属性分派、alias 优化、RMW 临界区保护。
 */

#include "pac_hal.h"

#include <stdint.h>

static hpec_hal_status_t pac_mmio_read32(void *ctx, uintptr_t addr,
                                         uint32_t *value)
{
    (void)ctx;
    if (value == NULL) {
        return HPEC_HAL_ERR_INVALID;
    }
    *value = *(volatile uint32_t *)(void *)addr;
    return HPEC_HAL_OK;
}

static hpec_hal_status_t pac_mmio_write32(void *ctx, uintptr_t addr,
                                         uint32_t value)
{
    (void)ctx;
    *(volatile uint32_t *)(void *)addr = value;
    return HPEC_HAL_OK;
}

static hpec_hal_status_t pac_addr(const hpec_pac_bus_t *bus,
                                  const hpec_pac_reg32_t *reg,
                                  uintptr_t *addr)
{
    uintptr_t result;

    if (bus == NULL || reg == NULL || addr == NULL) {
        return HPEC_HAL_ERR_INVALID;
    }
    result = bus->base + reg->offset;
    if (result < bus->base) {
        return HPEC_HAL_ERR_OVERFLOW;
    }
    *addr = result;
    return HPEC_HAL_OK;
}

hpec_hal_status_t hpec_pac_bus_init(hpec_pac_bus_t *bus, uintptr_t base,
                                    hpec_hal_status_t (*read32)(
                                        void *ctx, uintptr_t addr,
                                        uint32_t *value),
                                    hpec_hal_status_t (*write32)(
                                        void *ctx, uintptr_t addr,
                                        uint32_t value),
                                    void (*lock)(void *ctx),
                                    void (*unlock)(void *ctx), void *ctx)
{
    if (bus == NULL || read32 == NULL || write32 == NULL) {
        return HPEC_HAL_ERR_INVALID;
    }
    if ((lock == NULL) != (unlock == NULL)) {
        return HPEC_HAL_ERR_INVALID;
    }

    bus->base = base;
    bus->ctx = ctx;
    bus->read32 = read32;
    bus->write32 = write32;
    bus->lock = lock;
    bus->unlock = unlock;
    return HPEC_HAL_OK;
}

hpec_hal_status_t hpec_pac_bus_init_mmio(hpec_pac_bus_t *bus, uintptr_t base)
{
    return hpec_pac_bus_init(bus, base, pac_mmio_read32, pac_mmio_write32,
                             NULL, NULL, NULL);
}

hpec_hal_status_t hpec_pac_reg_read(const hpec_pac_bus_t *bus,
                                    const hpec_pac_reg32_t *reg,
                                    uint32_t *value)
{
    uintptr_t addr;
    hpec_hal_status_t status;

    if (value == NULL) {
        return HPEC_HAL_ERR_INVALID;
    }
    status = pac_addr(bus, reg, &addr);
    if (status != HPEC_HAL_OK) {
        return status;
    }
    if (bus->read32 == NULL) {
        return HPEC_HAL_ERR_NOSYS;
    }
    return bus->read32(bus->ctx, addr, value);
}

hpec_hal_status_t hpec_pac_reg_write(const hpec_pac_bus_t *bus,
                                     const hpec_pac_reg32_t *reg,
                                     uint32_t value)
{
    uintptr_t addr;
    hpec_hal_status_t status;

    status = pac_addr(bus, reg, &addr);
    if (status != HPEC_HAL_OK) {
        return status;
    }
    if (bus->write32 == NULL) {
        return HPEC_HAL_ERR_NOSYS;
    }
    return bus->write32(bus->ctx, addr, value);
}

hpec_hal_status_t hpec_pac_field_validate(const hpec_pac_field_t *field)
{
    if (field == NULL) {
        return HPEC_HAL_ERR_INVALID;
    }
    if (field->width == 0u || field->width > 32u) {
        return HPEC_HAL_ERR_RANGE;
    }
    if (field->shift >= 32u ||
        (uint32_t)field->shift + (uint32_t)field->width > 32u) {
        return HPEC_HAL_ERR_RANGE;
    }
    if (field->access != HPEC_PAC_ACCESS_RO &&
        field->access != HPEC_PAC_ACCESS_WO &&
        field->access != HPEC_PAC_ACCESS_RW &&
        field->access != HPEC_PAC_ACCESS_W1C) {
        return HPEC_HAL_ERR_INVALID;
    }
    return HPEC_HAL_OK;
}

uint32_t hpec_pac_field_mask(const hpec_pac_field_t *field)
{
    if (hpec_pac_field_validate(field) != HPEC_HAL_OK) {
        return 0u;
    }
    if (field->width == 32u) {
        return 0xFFFFFFFFu;
    }
    return (1u << field->width) - 1u;
}

hpec_hal_status_t hpec_pac_field_read(const hpec_pac_bus_t *bus,
                                      const hpec_pac_field_t *field,
                                      uint32_t *value)
{
    uint32_t raw;
    uint32_t mask;
    hpec_hal_status_t status;

    if (value == NULL) {
        return HPEC_HAL_ERR_INVALID;
    }
    status = hpec_pac_field_validate(field);
    if (status != HPEC_HAL_OK) {
        return status;
    }
    if (field->access == HPEC_PAC_ACCESS_WO) {
        return HPEC_HAL_ERR_ACCESS;
    }

    status = hpec_pac_reg_read(bus, &field->reg, &raw);
    if (status != HPEC_HAL_OK) {
        return status;
    }
    mask = hpec_pac_field_mask(field);
    *value = (raw >> field->shift) & mask;
    return HPEC_HAL_OK;
}

hpec_hal_status_t hpec_pac_field_write(const hpec_pac_bus_t *bus,
                                       const hpec_pac_field_t *field,
                                       uint32_t value)
{
    uint32_t mask;
    uint32_t shifted_mask;
    uint32_t raw;
    uint32_t desired;
    hpec_pac_reg32_t alias;
    hpec_hal_status_t status;

    status = hpec_pac_field_validate(field);
    if (status != HPEC_HAL_OK) {
        return status;
    }
    mask = hpec_pac_field_mask(field);
    if ((value & ~mask) != 0u) {
        return HPEC_HAL_ERR_RANGE;
    }
    if (field->access == HPEC_PAC_ACCESS_RO) {
        return HPEC_HAL_ERR_ACCESS;
    }

    shifted_mask = mask << field->shift;

    /* WO/W1C 只写目标位，严禁回读。 */
    if (field->access == HPEC_PAC_ACCESS_WO ||
        field->access == HPEC_PAC_ACCESS_W1C) {
        return hpec_pac_reg_write(bus, &field->reg,
                                  (value & mask) << field->shift);
    }

    /* 单 bit RW：优先走硬件 set/clr alias，完全避免 RMW。 */
    if (field->width == 1u) {
        if (value != 0u && field->set_alias_off != 0u) {
            alias = field->reg;
            alias.offset = field->set_alias_off;
            return hpec_pac_reg_write(bus, &alias, 1u << field->shift);
        }
        if (value == 0u && field->clr_alias_off != 0u) {
            alias = field->reg;
            alias.offset = field->clr_alias_off;
            return hpec_pac_reg_write(bus, &alias, 1u << field->shift);
        }
    }

    /* RW：读-改-写，临界区覆盖整个 RMW。 */
    if (bus == NULL || bus->read32 == NULL || bus->write32 == NULL) {
        return HPEC_HAL_ERR_NOSYS;
    }
    if (bus->lock != NULL) {
        bus->lock(bus->ctx);
    }
    status = hpec_pac_reg_read(bus, &field->reg, &raw);
    if (status == HPEC_HAL_OK) {
        desired = (raw & ~shifted_mask) |
                  ((value & mask) << field->shift);
        status = hpec_pac_reg_write(bus, &field->reg, desired);
    }
    if (bus->unlock != NULL) {
        bus->unlock(bus->ctx);
    }
    return status;
}
