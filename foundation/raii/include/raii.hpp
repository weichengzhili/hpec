// raii —— RAII 与资源管理
// 对应文档: ../02-cpp/cpp-03-RAII与资源管理.md
// 职责: 资源自动释放的 RAII 封装（句柄/锁/定时器/内存）。
#pragma once

#include <cstdint>
#include <utility>

namespace cppu {

// ---- 通用 RAII 句柄封装（构造获取，析构释放） ----
template <typename Handle, Handle Invalid, void (*Release)(Handle)>
class scoped_handle {
public:
    scoped_handle() noexcept : handle_(Invalid) {}
    explicit scoped_handle(Handle handle) noexcept : handle_(handle) {}

    scoped_handle(scoped_handle &&other) noexcept : handle_(other.handle_) {
        other.handle_ = Invalid;
    }
    scoped_handle &operator=(scoped_handle &&other) noexcept {
        if (this != &other) { reset(); handle_ = other.handle_; other.handle_ = Invalid; }
        return *this;
    }
    scoped_handle(const scoped_handle &) = delete;
    scoped_handle &operator=(const scoped_handle &) = delete;

    ~scoped_handle() { reset(); }

    void reset() noexcept {
        if (handle_ != Invalid) { Release(handle_); handle_ = Invalid; }
    }
    Handle release() noexcept {
        Handle released = handle_;
        handle_ = Invalid;
        return released;
    }
    Handle get() const noexcept { return handle_; }
    explicit operator bool() const noexcept { return handle_ != Invalid; }

private:
    Handle handle_;
};

// ---- 锁守卫（作用域自动解锁） ----
template <typename Lockable>
class lock_guard {
public:
    explicit lock_guard(Lockable &lockable) : lockable_(lockable) { lockable_.lock(); }
    ~lock_guard() { lockable_.unlock(); }
    lock_guard(const lock_guard &) = delete;
    lock_guard &operator=(const lock_guard &) = delete;
private:
    Lockable &lockable_;
};

// ---- 作用域退出动作（defer 语义） ----
template <typename Fn>
class scope_exit {
public:
    explicit scope_exit(Fn action) : action_(std::move(action)), active_(true) {}
    scope_exit(scope_exit &&other) noexcept
        : action_(std::move(other.action_)), active_(other.active_)
    {
        other.active_ = false;
    }
    scope_exit &operator=(const scope_exit &) = delete;
    scope_exit(const scope_exit &) = delete;
    ~scope_exit() noexcept { if (active_) { action_(); } }

    void cancel() noexcept { active_ = false; }
    bool active() const noexcept { return active_; }

private:
    Fn action_;
    bool active_;
};

// defer = RAII 作用域退出的惯用工厂名；保留 make_scope_exit 兼容别名。
template <typename Fn>
scope_exit<Fn> defer(Fn action) { return scope_exit<Fn>(std::move(action)); }

template <typename Fn>
scope_exit<Fn> make_scope_exit(Fn action) { return defer(std::move(action)); }

} // namespace cppu
