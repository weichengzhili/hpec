/*
 * hal.c —— 硬件抽象层 C ABI 实现
 * 职责: 参数校验、操作表分派、统一错误码。
 */

#include "hal.h"

static int gpio_ops_valid(const hpec_hal_gpio_ops_t *ops)
{
    return ops != NULL && ops->set_direction != NULL &&
           ops->set_level != NULL && ops->get_level != NULL;
}

static int uart_ops_valid(const hpec_hal_uart_ops_t *ops)
{
    return ops != NULL && ops->write != NULL && ops->read != NULL;
}

static int spi_ops_valid(const hpec_hal_spi_ops_t *ops)
{
    return ops != NULL && ops->transfer != NULL;
}

static int i2c_ops_valid(const hpec_hal_i2c_ops_t *ops)
{
    return ops != NULL && ops->write != NULL && ops->read != NULL;
}

static int adc_ops_valid(const hpec_hal_adc_ops_t *ops)
{
    return ops != NULL && ops->read_channel != NULL;
}

const char *hpec_hal_strerror(hpec_hal_status_t status)
{
    switch (status) {
    case HPEC_HAL_OK:
        return "ok";
    case HPEC_HAL_ERR_INVALID:
        return "invalid argument";
    case HPEC_HAL_ERR_NOSYS:
        return "not implemented";
    case HPEC_HAL_ERR_IO:
        return "io error";
    case HPEC_HAL_ERR_BUSY:
        return "busy";
    case HPEC_HAL_ERR_TIMEOUT:
        return "timeout";
    case HPEC_HAL_ERR_UNSUPPORTED:
        return "unsupported";
    case HPEC_HAL_ERR_RANGE:
        return "out of range";
    case HPEC_HAL_ERR_ACCESS:
        return "access denied";
    case HPEC_HAL_ERR_STATE:
        return "invalid state";
    case HPEC_HAL_ERR_OVERFLOW:
        return "overflow";
    default:
        return "unknown";
    }
}

/* ---- GPIO ---- */
hpec_hal_status_t hpec_hal_gpio_init(hpec_hal_gpio_t *dev,
                                     const hpec_hal_gpio_ops_t *ops,
                                     void *ctx)
{
    if (dev == NULL || !gpio_ops_valid(ops)) {
        return HPEC_HAL_ERR_INVALID;
    }
    dev->ops = ops;
    dev->ctx = ctx;
    return HPEC_HAL_OK;
}

hpec_hal_status_t hpec_hal_gpio_set_direction(hpec_hal_gpio_t *dev,
                                              uint32_t pin,
                                              hpec_hal_gpio_dir_t dir)
{
    if (dev == NULL || dev->ops == NULL || dev->ops->set_direction == NULL) {
        return HPEC_HAL_ERR_INVALID;
    }
    if (dir != HPEC_HAL_GPIO_INPUT && dir != HPEC_HAL_GPIO_OUTPUT) {
        return HPEC_HAL_ERR_RANGE;
    }
    return dev->ops->set_direction(dev->ctx, pin, dir);
}

hpec_hal_status_t hpec_hal_gpio_set_level(hpec_hal_gpio_t *dev, uint32_t pin,
                                          hpec_hal_gpio_level_t level)
{
    if (dev == NULL || dev->ops == NULL || dev->ops->set_level == NULL) {
        return HPEC_HAL_ERR_INVALID;
    }
    if (level != HPEC_HAL_GPIO_LOW && level != HPEC_HAL_GPIO_HIGH) {
        return HPEC_HAL_ERR_RANGE;
    }
    return dev->ops->set_level(dev->ctx, pin, level);
}

hpec_hal_status_t hpec_hal_gpio_get_level(hpec_hal_gpio_t *dev, uint32_t pin,
                                          hpec_hal_gpio_level_t *level)
{
    if (dev == NULL || dev->ops == NULL || dev->ops->get_level == NULL ||
        level == NULL) {
        return HPEC_HAL_ERR_INVALID;
    }
    return dev->ops->get_level(dev->ctx, pin, level);
}

hpec_hal_status_t hpec_hal_gpio_set_pull(hpec_hal_gpio_t *dev, uint32_t pin,
                                         hpec_hal_gpio_pull_t pull)
{
    if (dev == NULL || dev->ops == NULL) {
        return HPEC_HAL_ERR_INVALID;
    }
    if (dev->ops->set_pull == NULL) {
        return HPEC_HAL_ERR_UNSUPPORTED;
    }
    if (pull != HPEC_HAL_GPIO_PULL_NONE && pull != HPEC_HAL_GPIO_PULL_UP &&
        pull != HPEC_HAL_GPIO_PULL_DOWN) {
        return HPEC_HAL_ERR_RANGE;
    }
    return dev->ops->set_pull(dev->ctx, pin, pull);
}

hpec_hal_status_t hpec_hal_gpio_set_drive(hpec_hal_gpio_t *dev, uint32_t pin,
                                          uint32_t strength_ua)
{
    if (dev == NULL || dev->ops == NULL) {
        return HPEC_HAL_ERR_INVALID;
    }
    if (dev->ops->set_drive == NULL) {
        return HPEC_HAL_ERR_UNSUPPORTED;
    }
    return dev->ops->set_drive(dev->ctx, pin, strength_ua);
}

hpec_hal_status_t hpec_hal_gpio_irq_enable(hpec_hal_gpio_t *dev, uint32_t pin,
                                           hpec_hal_gpio_irq_t trigger,
                                           hpec_hal_gpio_irq_fn handler,
                                           void *arg)
{
    if (dev == NULL || dev->ops == NULL) {
        return HPEC_HAL_ERR_INVALID;
    }
    if (dev->ops->irq_enable == NULL) {
        return HPEC_HAL_ERR_UNSUPPORTED;
    }
    if (handler == NULL || trigger == HPEC_HAL_GPIO_IRQ_NONE) {
        return HPEC_HAL_ERR_INVALID;
    }
    return dev->ops->irq_enable(dev->ctx, pin, trigger, handler, arg);
}

hpec_hal_status_t hpec_hal_gpio_irq_disable(hpec_hal_gpio_t *dev,
                                            uint32_t pin)
{
    if (dev == NULL || dev->ops == NULL) {
        return HPEC_HAL_ERR_INVALID;
    }
    if (dev->ops->irq_disable == NULL) {
        return HPEC_HAL_ERR_UNSUPPORTED;
    }
    return dev->ops->irq_disable(dev->ctx, pin);
}

/* ---- UART ---- */
hpec_hal_status_t hpec_hal_uart_init(hpec_hal_uart_t *dev,
                                     const hpec_hal_uart_ops_t *ops,
                                     void *ctx)
{
    if (dev == NULL || !uart_ops_valid(ops)) {
        return HPEC_HAL_ERR_INVALID;
    }
    dev->ops = ops;
    dev->ctx = ctx;
    return HPEC_HAL_OK;
}

hpec_hal_status_t hpec_hal_uart_write(hpec_hal_uart_t *dev,
                                      const uint8_t *buf, size_t len,
                                      size_t *written)
{
    if (dev == NULL || dev->ops == NULL || dev->ops->write == NULL ||
        (buf == NULL && len != 0u) || written == NULL) {
        return HPEC_HAL_ERR_INVALID;
    }
    *written = 0u;
    return dev->ops->write(dev->ctx, buf, len, written);
}

hpec_hal_status_t hpec_hal_uart_read(hpec_hal_uart_t *dev, uint8_t *buf,
                                     size_t len, size_t *read)
{
    if (dev == NULL || dev->ops == NULL || dev->ops->read == NULL ||
        (buf == NULL && len != 0u) || read == NULL) {
        return HPEC_HAL_ERR_INVALID;
    }
    *read = 0u;
    return dev->ops->read(dev->ctx, buf, len, read);
}

hpec_hal_status_t hpec_hal_uart_flush(hpec_hal_uart_t *dev)
{
    if (dev == NULL || dev->ops == NULL) {
        return HPEC_HAL_ERR_INVALID;
    }
    if (dev->ops->flush == NULL) {
        return HPEC_HAL_ERR_UNSUPPORTED;
    }
    return dev->ops->flush(dev->ctx);
}

/* ---- SPI ---- */
hpec_hal_status_t hpec_hal_spi_init(hpec_hal_spi_t *dev,
                                    const hpec_hal_spi_ops_t *ops,
                                    void *ctx)
{
    if (dev == NULL || !spi_ops_valid(ops)) {
        return HPEC_HAL_ERR_INVALID;
    }
    dev->ops = ops;
    dev->ctx = ctx;
    return HPEC_HAL_OK;
}

hpec_hal_status_t hpec_hal_spi_transfer(hpec_hal_spi_t *dev,
                                        const uint8_t *tx, uint8_t *rx,
                                        size_t len)
{
    if (dev == NULL || dev->ops == NULL || dev->ops->transfer == NULL ||
        (tx == NULL && rx == NULL && len != 0u)) {
        return HPEC_HAL_ERR_INVALID;
    }
    return dev->ops->transfer(dev->ctx, tx, rx, len);
}

/* ---- I2C ---- */
hpec_hal_status_t hpec_hal_i2c_init(hpec_hal_i2c_t *dev,
                                    const hpec_hal_i2c_ops_t *ops,
                                    void *ctx)
{
    if (dev == NULL || !i2c_ops_valid(ops)) {
        return HPEC_HAL_ERR_INVALID;
    }
    dev->ops = ops;
    dev->ctx = ctx;
    return HPEC_HAL_OK;
}

hpec_hal_status_t hpec_hal_i2c_write(hpec_hal_i2c_t *dev, uint8_t addr,
                                     const uint8_t *buf, size_t len)
{
    if (dev == NULL || dev->ops == NULL || dev->ops->write == NULL ||
        (buf == NULL && len != 0u)) {
        return HPEC_HAL_ERR_INVALID;
    }
    return dev->ops->write(dev->ctx, addr, buf, len);
}

hpec_hal_status_t hpec_hal_i2c_read(hpec_hal_i2c_t *dev, uint8_t addr,
                                    uint8_t *buf, size_t len)
{
    if (dev == NULL || dev->ops == NULL || dev->ops->read == NULL ||
        (buf == NULL && len != 0u)) {
        return HPEC_HAL_ERR_INVALID;
    }
    return dev->ops->read(dev->ctx, addr, buf, len);
}

/* ---- ADC ---- */
hpec_hal_status_t hpec_hal_adc_init(hpec_hal_adc_t *dev,
                                    const hpec_hal_adc_ops_t *ops,
                                    void *ctx)
{
    if (dev == NULL || !adc_ops_valid(ops)) {
        return HPEC_HAL_ERR_INVALID;
    }
    dev->ops = ops;
    dev->ctx = ctx;
    return HPEC_HAL_OK;
}

hpec_hal_status_t hpec_hal_adc_read(hpec_hal_adc_t *dev, uint32_t channel,
                                    uint32_t *value)
{
    if (dev == NULL || dev->ops == NULL || dev->ops->read_channel == NULL ||
        value == NULL) {
        return HPEC_HAL_ERR_INVALID;
    }
    return dev->ops->read_channel(dev->ctx, channel, value);
}
