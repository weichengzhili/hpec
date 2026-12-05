/*
 * test_l0_api.c —— HAL 接口契约测试
 * 验证参数校验、操作分派、错误传播与可选能力语义。
 */

#include <stdint.h>
#include <string.h>

#include "test_harness.h"
#include "../include/hal.h"

typedef struct {
    uint32_t last_pin;
    hpec_hal_gpio_dir_t last_dir;
    hpec_hal_gpio_level_t last_level;
    hpec_hal_gpio_level_t level;
    hpec_hal_gpio_pull_t last_pull;
    uint32_t last_drive;
    uint32_t irq_enable_count;
    uint32_t irq_disable_count;
    hpec_hal_status_t next_status;
} fake_gpio_t;

static hpec_hal_status_t fake_gpio_set_direction(void *ctx, uint32_t pin,
                                                  hpec_hal_gpio_dir_t dir)
{
    fake_gpio_t *fake = (fake_gpio_t *)ctx;
    fake->last_pin = pin;
    fake->last_dir = dir;
    return fake->next_status;
}

static hpec_hal_status_t fake_gpio_set_level(void *ctx, uint32_t pin,
                                             hpec_hal_gpio_level_t level)
{
    fake_gpio_t *fake = (fake_gpio_t *)ctx;
    fake->last_pin = pin;
    fake->last_level = level;
    return fake->next_status;
}

static hpec_hal_status_t fake_gpio_get_level(void *ctx, uint32_t pin,
                                             hpec_hal_gpio_level_t *level)
{
    fake_gpio_t *fake = (fake_gpio_t *)ctx;
    fake->last_pin = pin;
    *level = fake->level;
    return fake->next_status;
}

static hpec_hal_status_t fake_gpio_set_pull(void *ctx, uint32_t pin,
                                            hpec_hal_gpio_pull_t pull)
{
    fake_gpio_t *fake = (fake_gpio_t *)ctx;
    fake->last_pin = pin;
    fake->last_pull = pull;
    return fake->next_status;
}

static hpec_hal_status_t fake_gpio_set_drive(void *ctx, uint32_t pin,
                                             uint32_t strength_ua)
{
    fake_gpio_t *fake = (fake_gpio_t *)ctx;
    fake->last_pin = pin;
    fake->last_drive = strength_ua;
    return fake->next_status;
}

static hpec_hal_status_t fake_gpio_irq_enable(void *ctx, uint32_t pin,
                                               hpec_hal_gpio_irq_t trigger,
                                               hpec_hal_gpio_irq_fn handler,
                                               void *arg)
{
    fake_gpio_t *fake = (fake_gpio_t *)ctx;
    (void)trigger;
    (void)handler;
    (void)arg;
    fake->last_pin = pin;
    fake->irq_enable_count++;
    return fake->next_status;
}

static hpec_hal_status_t fake_gpio_irq_disable(void *ctx, uint32_t pin)
{
    fake_gpio_t *fake = (fake_gpio_t *)ctx;
    fake->last_pin = pin;
    fake->irq_disable_count++;
    return fake->next_status;
}

static const hpec_hal_gpio_ops_t k_gpio_ops = {
    fake_gpio_set_direction,
    fake_gpio_set_level,
    fake_gpio_get_level,
    fake_gpio_set_pull,
    fake_gpio_set_drive,
    fake_gpio_irq_enable,
    fake_gpio_irq_disable
};

typedef struct {
    uint8_t last_tx[16];
    size_t last_len;
    hpec_hal_status_t next_status;
} fake_uart_t;

static hpec_hal_status_t fake_uart_write(void *ctx, const uint8_t *buf,
                                         size_t len, size_t *written)
{
    fake_uart_t *fake = (fake_uart_t *)ctx;
    size_t n = len < sizeof(fake->last_tx) ? len : sizeof(fake->last_tx);

    memcpy(fake->last_tx, buf, n);
    fake->last_len = len;
    *written = len;
    return fake->next_status;
}

static hpec_hal_status_t fake_uart_read(void *ctx, uint8_t *buf, size_t len,
                                        size_t *read)
{
    fake_uart_t *fake = (fake_uart_t *)ctx;
    memset(buf, 0x5A, len);
    *read = len;
    return fake->next_status;
}

static hpec_hal_status_t fake_uart_flush(void *ctx)
{
    fake_uart_t *fake = (fake_uart_t *)ctx;
    return fake->next_status;
}

static const hpec_hal_uart_ops_t k_uart_ops = {
    fake_uart_write,
    fake_uart_read,
    fake_uart_flush
};

typedef struct {
    uint32_t value;
    hpec_hal_status_t next_status;
} fake_adc_t;

static hpec_hal_status_t fake_adc_read(void *ctx, uint32_t channel,
                                       uint32_t *value)
{
    fake_adc_t *fake = (fake_adc_t *)ctx;
    (void)channel;
    *value = fake->value;
    return fake->next_status;
}

static const hpec_hal_adc_ops_t k_adc_ops = { fake_adc_read };

static void test_init_validation(void)
{
    hpec_hal_gpio_t gpio;
    hpec_hal_uart_t uart;
    hpec_hal_gpio_ops_t broken = k_gpio_ops;

    TEST_ASSERT_EQ(hpec_hal_gpio_init(NULL, &k_gpio_ops, NULL),
                   HPEC_HAL_ERR_INVALID, "gpio init null dev");
    TEST_ASSERT_EQ(hpec_hal_gpio_init(&gpio, NULL, NULL),
                   HPEC_HAL_ERR_INVALID, "gpio init null ops");
    broken.get_level = NULL;
    TEST_ASSERT_EQ(hpec_hal_gpio_init(&gpio, &broken, NULL),
                   HPEC_HAL_ERR_INVALID, "gpio init missing required op");
    TEST_ASSERT_EQ(hpec_hal_uart_init(&uart, NULL, NULL),
                   HPEC_HAL_ERR_INVALID, "uart init null ops");
}

static void test_gpio_dispatch(void)
{
    fake_gpio_t fake;
    hpec_hal_gpio_t gpio;
    hpec_hal_gpio_level_t level = HPEC_HAL_GPIO_LOW;

    memset(&fake, 0, sizeof(fake));
    fake.level = HPEC_HAL_GPIO_HIGH;
    TEST_ASSERT_EQ(hpec_hal_gpio_init(&gpio, &k_gpio_ops, &fake),
                   HPEC_HAL_OK, "gpio init");
    TEST_ASSERT_EQ(hpec_hal_gpio_set_direction(&gpio, 7u,
                                               HPEC_HAL_GPIO_OUTPUT),
                   HPEC_HAL_OK, "gpio direction");
    TEST_ASSERT_EQ(fake.last_pin, 7u, "gpio pin");
    TEST_ASSERT_EQ(fake.last_dir, HPEC_HAL_GPIO_OUTPUT, "gpio dir");
    TEST_ASSERT_EQ(hpec_hal_gpio_set_level(&gpio, 8u, HPEC_HAL_GPIO_HIGH),
                   HPEC_HAL_OK, "gpio set level");
    TEST_ASSERT_EQ(fake.last_level, HPEC_HAL_GPIO_HIGH, "gpio level");
    TEST_ASSERT_EQ(hpec_hal_gpio_get_level(&gpio, 9u, &level),
                   HPEC_HAL_OK, "gpio get level");
    TEST_ASSERT_EQ(level, HPEC_HAL_GPIO_HIGH, "gpio read level");
    TEST_ASSERT_EQ(hpec_hal_gpio_set_pull(&gpio, 10u,
                                          HPEC_HAL_GPIO_PULL_UP),
                   HPEC_HAL_OK, "gpio pull");
    TEST_ASSERT_EQ(fake.last_pull, HPEC_HAL_GPIO_PULL_UP, "gpio pull value");
    TEST_ASSERT_EQ(hpec_hal_gpio_set_drive(&gpio, 11u, 8000u),
                   HPEC_HAL_OK, "gpio drive");
    TEST_ASSERT_EQ(fake.last_drive, 8000u, "gpio drive value");
}

static void test_gpio_rejects_invalid_enums(void)
{
    fake_gpio_t fake;
    hpec_hal_gpio_t gpio;

    memset(&fake, 0, sizeof(fake));
    TEST_ASSERT_EQ(hpec_hal_gpio_init(&gpio, &k_gpio_ops, &fake),
                   HPEC_HAL_OK, "gpio init");
    TEST_ASSERT_EQ(hpec_hal_gpio_set_direction(&gpio, 1u,
                                               (hpec_hal_gpio_dir_t)9),
                   HPEC_HAL_ERR_RANGE, "gpio invalid dir");
    TEST_ASSERT_EQ(hpec_hal_gpio_set_level(&gpio, 1u,
                                           (hpec_hal_gpio_level_t)9),
                   HPEC_HAL_ERR_RANGE, "gpio invalid level");
    TEST_ASSERT_EQ(hpec_hal_gpio_get_level(&gpio, 1u, NULL),
                   HPEC_HAL_ERR_INVALID, "gpio null level");
}

static void test_uart_dispatch(void)
{
    fake_uart_t fake;
    hpec_hal_uart_t uart;
    uint8_t tx[3] = { 1u, 2u, 3u };
    uint8_t rx[3] = { 0u, 0u, 0u };
    size_t count = 0u;

    memset(&fake, 0, sizeof(fake));
    TEST_ASSERT_EQ(hpec_hal_uart_init(&uart, &k_uart_ops, &fake),
                   HPEC_HAL_OK, "uart init");
    TEST_ASSERT_EQ(hpec_hal_uart_write(&uart, tx, sizeof(tx), &count),
                   HPEC_HAL_OK, "uart write");
    TEST_ASSERT_EQ(count, 3u, "uart written");
    TEST_ASSERT_EQ(fake.last_tx[0], 1u, "uart tx0");
    TEST_ASSERT_EQ(fake.last_tx[2], 3u, "uart tx2");
    TEST_ASSERT_EQ(hpec_hal_uart_read(&uart, rx, sizeof(rx), &count),
                   HPEC_HAL_OK, "uart read");
    TEST_ASSERT_EQ(count, 3u, "uart read count");
    TEST_ASSERT_EQ(rx[0], 0x5Au, "uart rx");
    TEST_ASSERT_EQ(hpec_hal_uart_flush(&uart), HPEC_HAL_OK, "uart flush");
}

static void test_error_propagation(void)
{
    fake_gpio_t fake;
    fake_uart_t fake_uart;
    fake_adc_t fake_adc;
    hpec_hal_gpio_t gpio;
    hpec_hal_uart_t uart;
    hpec_hal_adc_t adc;
    uint8_t buf[1] = { 0u };
    size_t count = 0u;
    uint32_t value = 0u;

    memset(&fake, 0, sizeof(fake));
    fake.next_status = HPEC_HAL_ERR_IO;
    TEST_ASSERT_EQ(hpec_hal_gpio_init(&gpio, &k_gpio_ops, &fake),
                   HPEC_HAL_OK, "gpio init");
    TEST_ASSERT_EQ(hpec_hal_gpio_set_level(&gpio, 1u, HPEC_HAL_GPIO_HIGH),
                   HPEC_HAL_ERR_IO, "gpio error propagation");

    memset(&fake_uart, 0, sizeof(fake_uart));
    fake_uart.next_status = HPEC_HAL_ERR_TIMEOUT;
    TEST_ASSERT_EQ(hpec_hal_uart_init(&uart, &k_uart_ops, &fake_uart),
                   HPEC_HAL_OK, "uart init");
    TEST_ASSERT_EQ(hpec_hal_uart_write(&uart, buf, sizeof(buf), &count),
                   HPEC_HAL_ERR_TIMEOUT, "uart error propagation");

    fake_adc.value = 123u;
    fake_adc.next_status = HPEC_HAL_OK;
    TEST_ASSERT_EQ(hpec_hal_adc_init(&adc, &k_adc_ops, &fake_adc),
                   HPEC_HAL_OK, "adc init");
    TEST_ASSERT_EQ(hpec_hal_adc_read(&adc, 2u, &value), HPEC_HAL_OK,
                   "adc read");
    TEST_ASSERT_EQ(value, 123u, "adc value");
}

static void test_status_text(void)
{
    TEST_ASSERT(strcmp(hpec_hal_strerror(HPEC_HAL_OK), "ok") == 0,
                "strerror ok");
    TEST_ASSERT(strcmp(hpec_hal_strerror(HPEC_HAL_ERR_TIMEOUT), "timeout") == 0,
                "strerror timeout");
    TEST_ASSERT(strcmp(hpec_hal_strerror((hpec_hal_status_t)-99),
                       "unknown") == 0, "strerror unknown");
}

int main(void)
{
    TEST_RUN("init_validation", test_init_validation);
    TEST_RUN("gpio_dispatch", test_gpio_dispatch);
    TEST_RUN("gpio_invalid_enum", test_gpio_rejects_invalid_enums);
    TEST_RUN("uart_dispatch", test_uart_dispatch);
    TEST_RUN("error_propagation", test_error_propagation);
    TEST_RUN("status_text", test_status_text);
    TEST_SUMMARY();
    return th_fail == 0 ? 0 : 1;
}
