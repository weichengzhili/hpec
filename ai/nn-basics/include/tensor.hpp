// tensor —— 神经网络基础接口
// 对应文档: ../07-ai/ai-02-神经网络基础.md
// 职责: 张量数据结构与布局（NCHW/NHWC）定义。
#pragma once

#include <cstdint>
#include <cstddef>

namespace ai {

// ---- 数据类型 ----
enum class dtype {
    uint8 = 0,
    int8,
    float16,
    float32,
    int16,
    int32,
};

// ---- 张量布局 ----
// 类型名保持 layout；结构体成员改用 layout_kind，避免遮蔽类型名。
enum class layout {
    nchw = 0,
    nhwc = 1,   // NPU 偏好
};

// ---- 每种 dtype 的字节宽度 ----
inline constexpr std::size_t dtype_size(dtype t) noexcept
{
    switch (t) {
    case dtype::uint8:
    case dtype::int8:
        return 1u;
    case dtype::float16:
    case dtype::int16:
        return 2u;
    case dtype::float32:
    case dtype::int32:
        return 4u;
    default:
        return 0u;
    }
}

// ---- 张量描述（非拥有视图；data 为外部缓冲，生命周期由调用方管理） ----
struct tensor {
    std::uint32_t dims[4] = { 0u, 0u, 0u, 0u };  // N/C/H/W
    std::uint32_t n_dims = 0u;
    dtype         type = dtype::uint8;
    layout        layout_kind = layout::nchw;
    std::size_t   size_bytes = 0u;    // 数据大小
    void         *data = nullptr;     // 数据缓冲（可 dmabuf 零拷贝）
};

// ---- 张量工具（header-only，提供 inline 定义） ----
inline std::size_t tensor_size(const tensor &view) noexcept
{
    std::size_t elements = 1u;
    for (std::uint32_t dim = 0u; dim < view.n_dims && dim < 4u; dim++) {
        elements *= static_cast<std::size_t>(view.dims[dim]);
    }
    return elements * dtype_size(view.type);
}

inline bool tensor_reshape(tensor &view, std::uint32_t n, std::uint32_t c,
                           std::uint32_t h, std::uint32_t w, dtype type,
                           layout kind) noexcept
{
    if (n == 0u || c == 0u || h == 0u || w == 0u) {
        return false;
    }
    view.dims[0] = n;
    view.dims[1] = c;
    view.dims[2] = h;
    view.dims[3] = w;
    view.n_dims = 4u;
    view.type = type;
    view.layout_kind = kind;
    view.size_bytes = tensor_size(view);
    return true;
}

// NCHW <-> NHWC 元数据转换；data 由调用方按新布局重排，本函数只改描述。
inline bool tensor_convert_layout(const tensor &src, tensor &dst) noexcept
{
    if (src.n_dims != 4u || src.data == nullptr) {
        return false;
    }
    dst = src;
    dst.layout_kind = (src.layout_kind == layout::nchw)
                          ? layout::nhwc : layout::nchw;
    const std::uint32_t n = src.dims[0];
    const std::uint32_t c = src.dims[1];
    const std::uint32_t h = src.dims[2];
    const std::uint32_t w = src.dims[3];
    dst.dims[0] = n;
    dst.dims[1] = h;
    dst.dims[2] = w;
    dst.dims[3] = c;
    return true;
}

// ---- 算子类型（模型结构描述） ----
enum class op_type {
    conv, pool, activation, normalize, fully_connected, attention,
};

} // namespace ai
