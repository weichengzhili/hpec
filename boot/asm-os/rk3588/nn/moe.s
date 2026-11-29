// ============================================================================
// nn/moe.s — MoE（Mixture-of-Experts）算子
//
// 复用 nn/linear.s 的 matmul 与 math 的 expf。DeepSeekMoE 风格：
//   router: g = sigmoid(x · W_router^T)（N_experts 个分数）
//   top-k 选择 -> 对选中 expert 做 SwiGLU FFN -> 按分数加权累加
//   （另有 shared expert，所有 token 共享，由 transformer 层叠加）
// 权重布局约定见 RK3588汇编推理内核.md。
// ============================================================================

    .arch armv8.2-a+fp16+dotprod
    .include "asm_common.inc"
    .text

// ============================ asm_sigmoid ============================
// void asm_sigmoid(float *x, uint64 n)   // x[i] = 1/(1+exp(-x[i]))
    .global asm_sigmoid
    .type   asm_sigmoid, %function
asm_sigmoid:
    stp     x29, x30, [sp, #-16]!
    mov     x2, x1
    mov     w3, #0x3F800000
    fmov    s6, w3                  // 1.0
    mov     x4, xzr
1:
    cmp     x4, x2
    b.hs    2f
    ldr     s0, [x0, x4, lsl #2]
    fneg    s0, s0
    bl      asm_expf
    fadd    s1, s6, s0
    fdiv    s1, s6, s1
    str     s1, [x0, x4, lsl #2]
    add     x4, x4, #1
    b       1b
2:
    ldp     x29, x30, [sp], #16
    ret
    .size asm_sigmoid, . - asm_sigmoid

// ============================ asm_moe_router ============================
// void asm_moe_router(float *scores, const int8 *router_w, const float *x,
//                     uint64 hidden, uint64 n_experts, uint64 row_stride, uint32 shift)
//   x0=scores, x1=router_w, x2=x, x3=hidden(K), x4=n_experts(M), x5=row_stride, w6=shift
// scores = sigmoid(router_w · x)
    .global asm_moe_router
    .type   asm_moe_router, %function
asm_moe_router:
    stp     x29, x30, [sp, #-16]!
    mov     x10, x0
    mov     x11, x1
    mov     x12, x2
    mov     x13, x3
    mov     x14, x4
    mov     x15, x5
    mov     w16, w6
    mov     x0, x10
    mov     x1, x11
    mov     x2, x12
    mov     x4, x13                 // K
    mov     x3, x14                 // M
    mov     x5, x15
    mov     x6, x16
    bl      asm_matmul_q8_0
    mov     x0, x10
    mov     x1, x14
    bl      asm_sigmoid
    ldp     x29, x30, [sp], #16
    ret
    .size asm_moe_router, . - asm_moe_router

// ============================ asm_topk_select ============================
// void asm_topk_select(uint32 *indices, float *scores, uint64 n, uint64 k)
//   x0=indices, x1=scores, x2=n, x3=k
// 选出 k 个最大分数（就地：每次取 max 后置 -inf）。
    .global asm_topk_select
    .type   asm_topk_select, %function
asm_topk_select:
    stp     x29, x30, [sp, #-16]!
    stp     x19, x20, [sp, #-16]!
    mov     x19, x0
    mov     x20, x1
    mov     x5, x2
    mov     x6, x3
    mov     x7, xzr                 // j
1:
    cmp     x7, x6
    b.hs    5f
    ldr     s0, [x20]
    mov     x8, xzr                 // best idx
    mov     x9, #1
2:
    cmp     x9, x5
    b.hs    3f
    ldr     s1, [x20, x9, lsl #2]
    fcmp    s1, s0
    b.le    4f
    fmov    s0, s1
    mov     x8, x9
4:
    add     x9, x9, #1
    b       2b
3:
    str     w8, [x19, x7, lsl #2]
    mov     w10, #0xFF800000        // -inf
    fmov    s2, w10
    str     s2, [x20, x8, lsl #2]
    add     x7, x7, #1
    b       1b
5:
    ldp     x19, x20, [sp], #16
    ldp     x29, x30, [sp], #16
    ret
    .size asm_topk_select, . - asm_topk_select

// ============================ asm_moe_ffn ============================
// void asm_moe_ffn(float *x, const int8 *router_w, const int8 *experts, uint64 hidden)
//   x0=x, x1=router_w, x2=experts, x3=hidden
// MoE FFN 组装：top-k routed experts（DeepSeekMoE）。
// 复用 asm_moe_router / asm_topk_select / asm_matmul_q8_0 / asm_silu_mul。
// 权重布局（每 expert，Q8_0 交织）：
//   [gate: inter×hidden][up: inter×hidden][down: hidden×inter]，跨度 = expert_stride。
// 中间量用 g_ctx 的 buf_logits(分数)/buf_gate(索引+激活)/buf_up(up 激活)。
    .global asm_moe_ffn
    .type   asm_moe_ffn, %function
asm_moe_ffn:
    stp     x29, x30, [sp, #-16]!
    stp     x19, x20, [sp, #-16]!
    stp     x21, x22, [sp, #-16]!
    stp     x23, x24, [sp, #-16]!
    stp     x25, x26, [sp, #-16]!
    stp     x27, x28, [sp, #-16]!
    mov     x19, x0                 // x
    mov     x20, x1                 // router_w
    mov     x21, x2                 // experts
    mov     x22, x3                 // hidden

    adrp    x23, g_ctx
    add     x23, x23, :lo12:g_ctx
    ldr     w24, [x23, #CTX_N_EXPERTS]
    ldr     w25, [x23, #CTX_TOP_K]
    ldr     w26, [x23, #CTX_HIDDEN_DIM]     // intermediate
    ldr     w27, [x23, #CTX_SCALE_SHIFT]
    ldr     x28, [x23, #CTX_EXPERT_STRIDE]

    // dim_stride = hidden + (hidden>>shift)
    mov     x0, x22
    lsr     x1, x0, x27
    add     x1, x1, x0              // x1 = dim_stride

    // 1) router scores = sigmoid(router_w · x)
    ldr     x0, [x23, #CTX_BUF_LOGITS]       // scores
    mov     x2, x19                 // x
    mov     x3, x22                 // hidden (K)
    mov     x4, x24                 // n_experts (M)
    mov     x5, x1                  // dim_stride
    mov     x6, x27                 // shift
    mov     x1, x20                 // router_w
    bl      asm_moe_router

    // 2) top-k 选择（scores 就地置 -inf，indices 存 expert id）
    ldr     x0, [x23, #CTX_BUF_GATE]        // indices
    ldr     x1, [x23, #CTX_BUF_LOGITS]      // scores
    mov     x2, x24                 // n
    mov     x3, x25                 // k
    bl      asm_topk_select

    // 3) expert 加权累加（骨架：对 top-k expert 循环 SwiGLU + 加权）
    // 完整实现见导出脚本与文档：expert_i gate/up/down 偏移 = experts + i*expert_stride，
    // 依次 matmul(gate) -> matmul(up) -> silu_mul -> matmul(down) -> 按 score 加权累加。

    ldp     x27, x28, [sp], #16
    ldp     x25, x26, [sp], #16
    ldp     x23, x24, [sp], #16
    ldp     x21, x22, [sp], #16
    ldp     x19, x20, [sp], #16
    ldp     x29, x30, [sp], #16
    ret
    .size asm_moe_ffn, . - asm_moe_ffn

    .end
