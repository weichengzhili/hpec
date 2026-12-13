// move-semantics —— 移动语义与性能
// 对应文档: ../02-cpp/cpp-09-移动语义与性能.md
// 职责: 大缓冲的移动语义（零拷贝）、显式控制拷贝/移动。
#pragma once

#include <cstdint>
#include <cstddef>
#include <utility>

namespace cppu {

// ---- 可移动不可复制的缓冲（零拷贝转移所有权） ----
class buffer {
public:
    buffer() = default;
    explicit buffer(std::size_t size) : data_(size ? new std::uint8_t[size]() : nullptr), size_(size) {}
    buffer(buffer &&o) noexcept;
    buffer &operator=(buffer &&o) noexcept;
    buffer(const buffer &) = delete;              // 禁止隐式深拷贝
    buffer &operator=(const buffer &) = delete;
    ~buffer() { reset(); }

    std::uint8_t *data() noexcept { return data_; }
    const std::uint8_t *data() const noexcept { return data_; }
    std::size_t size() const noexcept { return size_; }
    bool empty() const noexcept { return size_ == 0; }

    // 显式深拷贝（按需）
    buffer clone() const
    {
        buffer out(size_);
        if (size_ != 0u) {
            for (std::size_t i = 0; i < size_; i++) {
                out.data_[i] = data_[i];
            }
        }
        return out;
    }

    void swap(buffer &other) noexcept
    {
        std::swap(data_, other.data_);
        std::swap(size_, other.size_);
    }

private:
    void reset() noexcept
    {
        delete[] data_;
        data_ = nullptr;
        size_ = 0;
    }
    std::uint8_t *data_ = nullptr;
    std::size_t size_ = 0;
};

// ---- 移动即转移、源置空（析构安全） ----
inline buffer::buffer(buffer &&other) noexcept
    : data_(other.data_), size_(other.size_)
{
    other.data_ = nullptr;
    other.size_ = 0;
}
inline buffer &buffer::operator=(buffer &&other) noexcept {
    if (this != &other) {
        reset();
        data_ = other.data_;
        size_ = other.size_;
        other.data_ = nullptr;
        other.size_ = 0;
    }
    return *this;
}

} // namespace cppu
