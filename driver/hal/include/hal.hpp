// hal —— 硬件抽象层设计（C++ 兼容层）
// 对应文档: ../硬件抽象层设计.md
// 主接口: include/hal.h（C ABI）
// 职责: C++ 虚拟接口/CRTP 兼容层；新驱动优先使用 C ABI。
#pragma once

#include <cstdint>
#include <cstddef>

#include "hal.h"

namespace hal {

// C++ 层不重新定义错误码：直接复用 C ABI 的 hpec_hal_status_t（hpec_status_t 别名）。
using status = hpec_hal_status_t;

// ---- GPIO 抽象接口 ----
// 状态经返回值；读取值经 *level 输出，禁止用 bool 混淆低电平与错误。
struct igpio {
    virtual ~igpio() = default;
    igpio() = default;
    igpio(const igpio &) = delete;
    igpio &operator=(const igpio &) = delete;
    igpio(igpio &&) = delete;
    igpio &operator=(igpio &&) = delete;

    virtual status set_direction(std::uint32_t pin, bool output) noexcept = 0;
    virtual status set_level(std::uint32_t pin, bool high) noexcept = 0;
    virtual status get_level(std::uint32_t pin, bool *level) noexcept = 0;
};

// ---- UART 抽象接口：读写字节数经 *xferred 输出 ----
struct iuart {
    virtual ~iuart() = default;
    iuart() = default;
    iuart(const iuart &) = delete;
    iuart &operator=(const iuart &) = delete;
    iuart(iuart &&) = delete;
    iuart &operator=(iuart &&) = delete;

    virtual status write(const std::uint8_t *src, std::size_t length,
                         std::size_t *written) noexcept = 0;
    virtual status read(std::uint8_t *dst, std::size_t length,
                        std::size_t *read_count) noexcept = 0;
    virtual status flush() noexcept = 0;
};

// ---- SPI 抽象接口 ----
struct ispi {
    virtual ~ispi() = default;
    ispi() = default;
    ispi(const ispi &) = delete;
    ispi &operator=(const ispi &) = delete;
    ispi(ispi &&) = delete;
    ispi &operator=(ispi &&) = delete;

    virtual status transfer(const std::uint8_t *tx_buffer, std::uint8_t *rx_buffer,
                            std::size_t length) noexcept = 0;
};

// ---- I2C 抽象接口 ----
struct ii2c {
    virtual ~ii2c() = default;
    ii2c() = default;
    ii2c(const ii2c &) = delete;
    ii2c &operator=(const ii2c &) = delete;
    ii2c(ii2c &&) = delete;
    ii2c &operator=(ii2c &&) = delete;

    virtual status write(std::uint8_t device_addr, const std::uint8_t *tx_buffer,
                         std::size_t length) noexcept = 0;
    virtual status read(std::uint8_t device_addr, std::uint8_t *rx_buffer,
                        std::size_t length) noexcept = 0;
};

// ---- ADC 抽象接口：采样值经 *value 输出 ----
struct iadc {
    virtual ~iadc() = default;
    iadc() = default;
    iadc(const iadc &) = delete;
    iadc &operator=(const iadc &) = delete;
    iadc(iadc &&) = delete;
    iadc &operator=(iadc &&) = delete;

    virtual status read_channel(std::uint32_t channel, std::uint32_t *sample) noexcept = 0;
};

// ---- 硬件抽象聚合（依赖注入入口）：裸指针不拥有所有权 ----
struct hal_iface {
    igpio *gpio = nullptr;
    iuart *uart = nullptr;
    ispi  *spi  = nullptr;
    ii2c  *i2c  = nullptr;
    iadc  *adc  = nullptr;
};

// ---- 热路径零开销抽象：CRTP 静态多态（无虚函数） ----
// Derived 必须提供 set_level_impl(uint32_t,bool) 与 get_level_impl(uint32_t,bool*)。
template <typename Derived>
struct static_gpio {
    status set_level(std::uint32_t pin, bool high) noexcept
    {
        return static_cast<Derived *>(this)->set_level_impl(pin, high);
    }
    status get_level(std::uint32_t pin, bool *level) noexcept
    {
        return static_cast<Derived *>(this)->get_level_impl(pin, level);
    }
};

} // namespace hal
