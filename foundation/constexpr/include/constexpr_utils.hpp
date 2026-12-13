// constexpr —— constexpr 与编译期计算
// 对应文档: ../02-cpp/cpp-01-constexpr与编译期计算.md
// 职责: 编译期查表、CRC、位布局等纯函数工具，零运行时开销。
#pragma once

#include <cstdint>
#include <cstddef>

namespace cppu {

// ---- 编译期 CRC 查表 ----
constexpr std::uint32_t crc32_table_entry(std::size_t i);

// ---- 编译期位布局（寄存器字段） ----
struct reg_field {
    std::uint32_t offset;
    std::uint32_t width;
    constexpr std::uint32_t mask() const {
        return ((1u << width) - 1u) << offset;
    }
    constexpr std::uint32_t extract(std::uint32_t reg_value) const {
        return (reg_value >> offset) & ((1u << width) - 1u);
    }
    constexpr std::uint32_t insert(std::uint32_t reg_value, std::uint32_t field_value) const {
        return (reg_value & ~mask()) | ((field_value << offset) & mask());
    }
};

// ---- 编译期纯函数 ----
constexpr std::uint64_t factorial(std::uint64_t value);
constexpr std::uint32_t generate_lut(std::size_t index);

// ---- if constexpr 分支裁剪 ----
// is_power_of_two = 完整谓词名；旧名 is_pow2 保留兼容别名。
template <typename T>
constexpr bool is_power_of_two(T value) { return value && !(value & (value - 1)); }

template <typename T>
constexpr bool is_pow2(T value) { return is_power_of_two(value); }

} // namespace cppu
