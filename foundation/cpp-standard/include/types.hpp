// cpp-standard —— 嵌入式 C++ 编码规范类型
// 对应文档: ../02-cpp/cpp-10-嵌入式C++编码规范.md
// 职责: 嵌入式安全子集使用的固定宽度类型别名与常用约定。
#pragma once

#include <cstdint>
#include <cstddef>

#include "hpec_status.h"

// ---- 固定宽度类型别名（强制显式类型，见 AUTOSAR/MISRA 风格） ----
namespace cppstd {

using u8  = std::uint8_t;
using s8  = std::int8_t;
using u16 = std::uint16_t;
using s16 = std::int16_t;
using u32 = std::uint32_t;
using s32 = std::int32_t;
using u64 = std::uint64_t;
using s64 = std::int64_t;
using usize = std::size_t;

// ---- 状态码：统一到项目 hpec_status_t，不再定义独立枚举 ----
using status = hpec_status_t;
constexpr status status_ok = HPEC_OK;
constexpr status status_busy = HPEC_EBUSY;
constexpr status status_timeout = HPEC_ETIMEDOUT;
constexpr status status_invalid = HPEC_EINVAL;

// hpec_status_t 是枚举，success 判定统一为与 HPEC_OK 相等。
constexpr bool status_is_ok(status s) noexcept { return s == HPEC_OK; }

// ---- 编译期特性控制（无异常/无 RTTI 环境标记，避免宏全局污染） ----
#if defined(__cpp_exceptions) || defined(__EXCEPTIONS)
inline constexpr bool has_exceptions = true;
#else
inline constexpr bool has_exceptions = false;
#endif

} // namespace cppstd
