// result —— 无异常与错误处理
// 对应文档: ../02-cpp/cpp-06-无异常与错误处理.md
// 职责: -fno-exceptions 环境下的 Result<T,E> 类型，强制显式错误处理。
#pragma once

#include <cstdint>
#include <utility>
#include <type_traits>
#include <new>

#include "hpec_status.h"

namespace cppu {

// ---- 错误码：以项目统一 hpec_status_t 为权威类型 ----
using error_code = hpec_status_t;

// ---- 失败标签（与成员函数 error() 区分，避免同名冲突） ----
struct error_tag {};

// ---- Result<T, E>（成功含 T，失败含 E；必须显式解包） ----
template <typename T, typename E>
class result {
public:
    using value_type = T;
    using error_type = E;

    constexpr result(T value) noexcept(std::is_nothrow_move_constructible<T>::value)
        : ok_(true)
    {
        new (static_cast<void *>(&storage_)) T(std::move(value));
    }

    constexpr result(error_tag, E err) noexcept(std::is_nothrow_move_constructible<E>::value)
        : ok_(false)
    {
        new (static_cast<void *>(&storage_)) E(std::move(err));
    }

    result(result &&other) noexcept(std::is_nothrow_move_constructible<T>::value &&
                                    std::is_nothrow_move_constructible<E>::value)
        : ok_(other.ok_)
    {
        if (ok_) {
            new (static_cast<void *>(&storage_)) T(std::move(*other.value_ptr()));
        } else {
            new (static_cast<void *>(&storage_)) E(std::move(*other.error_ptr()));
        }
    }

    result &operator=(result &&other) noexcept(std::is_nothrow_move_constructible<T>::value &&
                                               std::is_nothrow_move_constructible<E>::value)
    {
        if (this != &other) {
            destroy();
            ok_ = other.ok_;
            if (ok_) {
                new (static_cast<void *>(&storage_)) T(std::move(*other.value_ptr()));
            } else {
                new (static_cast<void *>(&storage_)) E(std::move(*other.error_ptr()));
            }
        }
        return *this;
    }

    result(const result &) = delete;
    result &operator=(const result &) = delete;

    ~result() { destroy(); }

    constexpr bool is_ok() const noexcept { return ok_; }
    constexpr bool is_err() const noexcept { return !ok_; }
    constexpr explicit operator bool() const noexcept { return ok_; }

    T &value() { return *value_ptr(); }
    const T &value() const { return *value_ptr(); }
    E &error() { return *error_ptr(); }
    const E &error() const { return *error_ptr(); }

    T value_or(T fallback) const
    {
        return ok_ ? *value_ptr() : std::move(fallback);
    }

    // ---- 链式处理：仅成功时调用函数，保留原错误类型 ----
    template <typename Fn>
    auto and_then(Fn &&continuation) -> decltype(continuation(std::declval<T &>()))
    {
        using next_type = decltype(continuation(std::declval<T &>()));
        if (!ok_) {
            return next_type(error_tag{}, *error_ptr());
        }
        return continuation(*value_ptr());
    }

    template <typename Fn>
    auto map(Fn &&transform) -> result<decltype(transform(std::declval<T &>())), E>
    {
        using mapped = decltype(transform(std::declval<T &>()));
        if (!ok_) {
            return result<mapped, E>(error_tag{}, *error_ptr());
        }
        return result<mapped, E>(transform(*value_ptr()));
    }

private:
    T *value_ptr() noexcept { return reinterpret_cast<T *>(&storage_); }
    const T *value_ptr() const noexcept { return reinterpret_cast<const T *>(&storage_); }
    E *error_ptr() noexcept { return reinterpret_cast<E *>(&storage_); }
    const E *error_ptr() const noexcept { return reinterpret_cast<const E *>(&storage_); }

    void destroy() noexcept(std::is_nothrow_destructible<T>::value &&
                            std::is_nothrow_destructible<E>::value)
    {
        if (ok_) {
            value_ptr()->~T();
        } else {
            error_ptr()->~E();
        }
    }

    bool ok_;
    alignas(T) alignas(E) unsigned char storage_[sizeof(T) > sizeof(E) ? sizeof(T) : sizeof(E)];
};

// ---- 便捷构造 ----
template <typename E, typename T>
result<T, E> ok(T value)
{
    return result<T, E>(std::move(value));
}

template <typename T, typename E>
result<T, E> err(E error_value)
{
    return result<T, E>(error_tag{}, std::move(error_value));
}

} // namespace cppu
