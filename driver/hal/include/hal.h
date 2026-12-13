/*
 * hal —— 硬件抽象层 C ABI
 * 对应文档: ../硬件抽象层设计.md
 * 职责: 统一错误码、设备操作表、依赖注入与可测试 HAL 接口。
 *
 * 设计约束：
 * 1. 上层只持有设备句柄与操作表，不直接访问 MMIO 地址。
 * 2. 所有操作显式返回 hpec_hal_status_t，禁止隐式失败。
 * 3. 设备实现通过 ops + opaque ctx 注入，主机测试可替换为 fake。
 * 4. C++/Rust 绑定只包一层，不改变本 ABI。
 */
#ifndef HPEC_DRIVER_HAL_H
#define HPEC_DRIVER_HAL_H

#include <stddef.h>
#include <stdint.h>

#include "hpec_status.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- 统一状态码：统一别名到 hpec_status_t（保持旧符号名） ---- */
typedef hpec_status_t hpec_hal_status_t;
#define HPEC_HAL_OK HPEC_OK
#define HPEC_HAL_ERR_INVALID HPEC_EINVAL
#define HPEC_HAL_ERR_NOSYS HPEC_ENOSYS
#define HPEC_HAL_ERR_IO HPEC_EIO
#define HPEC_HAL_ERR_BUSY HPEC_EBUSY
#define HPEC_HAL_ERR_TIMEOUT HPEC_ETIMEDOUT
#define HPEC_HAL_ERR_UNSUPPORTED HPEC_EUNSUP
#define HPEC_HAL_ERR_RANGE HPEC_ERANGE
#define HPEC_HAL_ERR_ACCESS HPEC_EACCES
#define HPEC_HAL_ERR_STATE HPEC_ESTATE
#define HPEC_HAL_ERR_OVERFLOW HPEC_EOVERFLOW

const char *hpec_hal_strerror(hpec_hal_status_t status);

/* ---- GPIO ---- */
typedef enum {
    HPEC_HAL_GPIO_INPUT = 0,
    HPEC_HAL_GPIO_OUTPUT = 1
} hpec_hal_gpio_dir_t;

typedef enum {
    HPEC_HAL_GPIO_LOW = 0,
    HPEC_HAL_GPIO_HIGH = 1
} hpec_hal_gpio_level_t;

typedef enum {
    HPEC_HAL_GPIO_PULL_NONE = 0,
    HPEC_HAL_GPIO_PULL_UP = 1,
    HPEC_HAL_GPIO_PULL_DOWN = 2
} hpec_hal_gpio_pull_t;

typedef enum {
    HPEC_HAL_GPIO_IRQ_NONE = 0,
    HPEC_HAL_GPIO_IRQ_RISING = 1,
    HPEC_HAL_GPIO_IRQ_FALLING = 2,
    HPEC_HAL_GPIO_IRQ_BOTH = 3,
    HPEC_HAL_GPIO_IRQ_HIGH = 4,
    HPEC_HAL_GPIO_IRQ_LOW = 5
} hpec_hal_gpio_irq_t;

typedef void (*hpec_hal_gpio_irq_fn)(void *arg, uint32_t pin);

typedef struct {
    hpec_hal_status_t (*set_direction)(void *ctx, uint32_t pin,
                                       hpec_hal_gpio_dir_t dir);
    hpec_hal_status_t (*set_level)(void *ctx, uint32_t pin,
                                   hpec_hal_gpio_level_t level);
    hpec_hal_status_t (*get_level)(void *ctx, uint32_t pin,
                                   hpec_hal_gpio_level_t *level);
    hpec_hal_status_t (*set_pull)(void *ctx, uint32_t pin,
                                  hpec_hal_gpio_pull_t pull);
    hpec_hal_status_t (*set_drive)(void *ctx, uint32_t pin,
                                   uint32_t strength_ua);
    hpec_hal_status_t (*irq_enable)(void *ctx, uint32_t pin,
                                    hpec_hal_gpio_irq_t trigger,
                                    hpec_hal_gpio_irq_fn handler, void *arg);
    hpec_hal_status_t (*irq_disable)(void *ctx, uint32_t pin);
} hpec_hal_gpio_ops_t;

typedef struct {
    const hpec_hal_gpio_ops_t *ops;
    void *ctx;
} hpec_hal_gpio_t;

hpec_hal_status_t hpec_hal_gpio_init(hpec_hal_gpio_t *dev,
                                     const hpec_hal_gpio_ops_t *ops,
                                     void *ctx);
hpec_hal_status_t hpec_hal_gpio_set_direction(hpec_hal_gpio_t *dev,
                                              uint32_t pin,
                                              hpec_hal_gpio_dir_t dir);
hpec_hal_status_t hpec_hal_gpio_set_level(hpec_hal_gpio_t *dev, uint32_t pin,
                                          hpec_hal_gpio_level_t level);
hpec_hal_status_t hpec_hal_gpio_get_level(hpec_hal_gpio_t *dev, uint32_t pin,
                                          hpec_hal_gpio_level_t *level);
hpec_hal_status_t hpec_hal_gpio_set_pull(hpec_hal_gpio_t *dev, uint32_t pin,
                                         hpec_hal_gpio_pull_t pull);
hpec_hal_status_t hpec_hal_gpio_set_drive(hpec_hal_gpio_t *dev, uint32_t pin,
                                          uint32_t strength_ua);
hpec_hal_status_t hpec_hal_gpio_irq_enable(hpec_hal_gpio_t *dev, uint32_t pin,
                                           hpec_hal_gpio_irq_t trigger,
                                           hpec_hal_gpio_irq_fn handler,
                                           void *arg);
hpec_hal_status_t hpec_hal_gpio_irq_disable(hpec_hal_gpio_t *dev,
                                            uint32_t pin);

/* ---- UART ---- */
typedef struct {
    hpec_hal_status_t (*write)(void *ctx, const uint8_t *buf, size_t len,
                               size_t *written);
    hpec_hal_status_t (*read)(void *ctx, uint8_t *buf, size_t len,
                              size_t *read);
    hpec_hal_status_t (*flush)(void *ctx);
} hpec_hal_uart_ops_t;

typedef struct {
    const hpec_hal_uart_ops_t *ops;
    void *ctx;
} hpec_hal_uart_t;

hpec_hal_status_t hpec_hal_uart_init(hpec_hal_uart_t *dev,
                                     const hpec_hal_uart_ops_t *ops,
                                     void *ctx);
hpec_hal_status_t hpec_hal_uart_write(hpec_hal_uart_t *dev,
                                      const uint8_t *buf, size_t len,
                                      size_t *written);
hpec_hal_status_t hpec_hal_uart_read(hpec_hal_uart_t *dev, uint8_t *buf,
                                     size_t len, size_t *read);
hpec_hal_status_t hpec_hal_uart_flush(hpec_hal_uart_t *dev);

/* ---- SPI ---- */
typedef struct {
    hpec_hal_status_t (*transfer)(void *ctx, const uint8_t *tx, uint8_t *rx,
                                  size_t len);
} hpec_hal_spi_ops_t;

typedef struct {
    const hpec_hal_spi_ops_t *ops;
    void *ctx;
} hpec_hal_spi_t;

hpec_hal_status_t hpec_hal_spi_init(hpec_hal_spi_t *dev,
                                    const hpec_hal_spi_ops_t *ops,
                                    void *ctx);
hpec_hal_status_t hpec_hal_spi_transfer(hpec_hal_spi_t *dev,
                                        const uint8_t *tx, uint8_t *rx,
                                        size_t len);

/* ---- I2C ---- */
typedef struct {
    hpec_hal_status_t (*write)(void *ctx, uint8_t addr, const uint8_t *buf,
                               size_t len);
    hpec_hal_status_t (*read)(void *ctx, uint8_t addr, uint8_t *buf,
                              size_t len);
} hpec_hal_i2c_ops_t;

typedef struct {
    const hpec_hal_i2c_ops_t *ops;
    void *ctx;
} hpec_hal_i2c_t;

hpec_hal_status_t hpec_hal_i2c_init(hpec_hal_i2c_t *dev,
                                    const hpec_hal_i2c_ops_t *ops,
                                    void *ctx);
hpec_hal_status_t hpec_hal_i2c_write(hpec_hal_i2c_t *dev, uint8_t addr,
                                     const uint8_t *buf, size_t len);
hpec_hal_status_t hpec_hal_i2c_read(hpec_hal_i2c_t *dev, uint8_t addr,
                                    uint8_t *buf, size_t len);

/* ---- ADC ---- */
typedef struct {
    hpec_hal_status_t (*read_channel)(void *ctx, uint32_t channel,
                                      uint32_t *value);
} hpec_hal_adc_ops_t;

typedef struct {
    const hpec_hal_adc_ops_t *ops;
    void *ctx;
} hpec_hal_adc_t;

hpec_hal_status_t hpec_hal_adc_init(hpec_hal_adc_t *dev,
                                    const hpec_hal_adc_ops_t *ops,
                                    void *ctx);
hpec_hal_status_t hpec_hal_adc_read(hpec_hal_adc_t *dev, uint32_t channel,
                                    uint32_t *value);

#ifdef __cplusplus
}
#endif

#endif /* HPEC_DRIVER_HAL_H */
