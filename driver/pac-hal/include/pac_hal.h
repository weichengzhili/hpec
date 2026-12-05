/*
 * pac-hal —— PAC 寄存器访问与 HAL 适配
 * 对应文档: ../PAC与HAL.md
 * 职责: 类型安全寄存器/字段访问、MMIO 总线注入、RMW 策略与临界区钩子。
 *
 * 分层：
 *   上层驱动 -> hpec_pac_field_* -> hpec_pac_bus_t -> 具体 MMIO 实现
 *
 * 设计约束：
 * 1. 所有寄存器偏移/位宽在运行时校验，越界返回 HPEC_HAL_ERR_RANGE。
 * 2. RO/WO/W1C 语义显式处理，禁止对 W1C 做 RMW。
 * 3. RW 的 RMW 必须经过 bus lock/unlock，避免多核/中断重入丢失更新。
 * 4. 单 bit 字段优先使用硬件 set/clr alias，避免 RMW。
 */
#ifndef HPEC_DRIVER_PAC_HAL_H
#define HPEC_DRIVER_PAC_HAL_H

#include <stdint.h>

#include "hal.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- 寄存器访问属性 ---- */
typedef enum {
    HPEC_PAC_ACCESS_RO = 0,
    HPEC_PAC_ACCESS_WO = 1,
    HPEC_PAC_ACCESS_RW = 2,
    HPEC_PAC_ACCESS_W1C = 3
} hpec_pac_access_t;

/* ---- MMIO 总线：base + 可注入 read/write/lock ---- */
typedef struct {
    uintptr_t base;
    void *ctx;
    hpec_hal_status_t (*read32)(void *ctx, uintptr_t addr, uint32_t *value);
    hpec_hal_status_t (*write32)(void *ctx, uintptr_t addr, uint32_t value);
    void (*lock)(void *ctx);
    void (*unlock)(void *ctx);
} hpec_pac_bus_t;

/* ---- 32 位寄存器描述（由 SVD/IP-XACT 生成或静态描述表提供） ---- */
typedef struct {
    uint32_t offset;
    uint32_t reset_value;
    const char *name;
} hpec_pac_reg32_t;

/* ---- 字段描述 ---- */
typedef struct {
    hpec_pac_reg32_t reg;
    uint8_t shift;
    uint8_t width;
    hpec_pac_access_t access;
    uint32_t set_alias_off;   /* 0 = 无硬件置位别名 */
    uint32_t clr_alias_off;   /* 0 = 无硬件清零别名 */
    const char *name;
} hpec_pac_field_t;

/* 初始化总线：read32/write32 必填，lock/unlock 可为 NULL。 */
hpec_hal_status_t hpec_pac_bus_init(hpec_pac_bus_t *bus, uintptr_t base,
                                    hpec_hal_status_t (*read32)(
                                        void *ctx, uintptr_t addr,
                                        uint32_t *value),
                                    hpec_hal_status_t (*write32)(
                                        void *ctx, uintptr_t addr,
                                        uint32_t value),
                                    void (*lock)(void *ctx),
                                    void (*unlock)(void *ctx), void *ctx);

/* 初始化默认 MMIO 总线；仅用于直接映射寄存器，主机测试应注入 fake bus。 */
hpec_hal_status_t hpec_pac_bus_init_mmio(hpec_pac_bus_t *bus, uintptr_t base);

/* 原始 32 位寄存器访问。 */
hpec_hal_status_t hpec_pac_reg_read(const hpec_pac_bus_t *bus,
                                    const hpec_pac_reg32_t *reg,
                                    uint32_t *value);
hpec_hal_status_t hpec_pac_reg_write(const hpec_pac_bus_t *bus,
                                     const hpec_pac_reg32_t *reg,
                                     uint32_t value);

/* 字段访问：自动应用 shift/width/access/alias/RMW。 */
hpec_hal_status_t hpec_pac_field_read(const hpec_pac_bus_t *bus,
                                      const hpec_pac_field_t *field,
                                      uint32_t *value);
hpec_hal_status_t hpec_pac_field_write(const hpec_pac_bus_t *bus,
                                       const hpec_pac_field_t *field,
                                       uint32_t value);

/* 字段掩码（未移位）；非法描述返回 0。 */
uint32_t hpec_pac_field_mask(const hpec_pac_field_t *field);

/* 校验字段描述：shift+width <= 32，access 合法。 */
hpec_hal_status_t hpec_pac_field_validate(const hpec_pac_field_t *field);

#ifdef __cplusplus
}
#endif

#endif /* HPEC_DRIVER_PAC_HAL_H */
