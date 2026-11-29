// ============================================================================
// attention/mla.s — MLA（Multi-head Latent Attention）算子
//
// DeepSeek-V2/V3 风格的低秩注意力投影，复用 nn/linear.s 的 matmul：
//   c_kv = W_DKV · x          （hidden -> kv_lora_rank 压缩，作为 KV-cache）
//   K    = W_UK  · c_kv       （kv_lora_rank -> n_heads*head_dim，再 RoPE）
//   V    = W_UV  · c_kv
//   Q    = W_DQ · x -> W_UQ   （q_lora_rank 压缩后再升维，再 RoPE）
// 注意力 score/softmax/加权累加复用 attention/gqa.s；Q_nope/Q_pe 分离见文档。
// ============================================================================

    .arch armv8.2-a+fp16+dotprod
    .include "asm_common.inc"
    .text

// ============================ asm_mla_compress_kv ============================
// void asm_mla_compress_kv(float *c_kv, const int8 *w_dkv, const float *x,
//                          uint64 hidden, uint64 kv_lora_rank, uint64 row_stride, uint32 shift)
//   x0=c_kv, x1=w_dkv, x2=x, x3=hidden(K), x4=kv_lora_rank(M), x5=row_stride, w6=shift
    .global asm_mla_compress_kv
    .type   asm_mla_compress_kv, %function
asm_mla_compress_kv:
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
    mov     x4, x13
    mov     x3, x14
    mov     x5, x15
    mov     x6, x16
    bl      asm_matmul_q8_0
    ldp     x29, x30, [sp], #16
    ret
    .size asm_mla_compress_kv, . - asm_mla_compress_kv

// ============================ asm_mla_up_k ============================
// void asm_mla_up_k(float *k, const int8 *w_uk, const float *c_kv,
//                   uint64 kv_lora_rank, uint64 kv_out, uint64 row_stride, uint32 shift)
//   x0=k, x1=w_uk, x2=c_kv, x3=kv_lora_rank(K), x4=kv_out(M), x5=row_stride, w6=shift
    .global asm_mla_up_k
    .type   asm_mla_up_k, %function
asm_mla_up_k:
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
    mov     x4, x13
    mov     x3, x14
    mov     x5, x15
    mov     x6, x16
    bl      asm_matmul_q8_0
    ldp     x29, x30, [sp], #16
    ret
    .size asm_mla_up_k, . - asm_mla_up_k

// ============================ asm_mla_up_v ============================
// void asm_mla_up_v(float *v, const int8 *w_uv, const float *c_kv,
//                   uint64 kv_lora_rank, uint64 kv_out, uint64 row_stride, uint32 shift)
    .global asm_mla_up_v
    .type   asm_mla_up_v, %function
asm_mla_up_v:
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
    mov     x4, x13
    mov     x3, x14
    mov     x5, x15
    mov     x6, x16
    bl      asm_matmul_q8_0
    ldp     x29, x30, [sp], #16
    ret
    .size asm_mla_up_v, . - asm_mla_up_v

// ============================ asm_mla_attn ============================
// void asm_mla_attn(const int8 *w_dkv, const int8 *w_uk, const int8 *w_uv,
//                   const int8 *w_dq, const int8 *w_uq, float *x, uint64 pos)
//   x0=w_dkv, x1=w_uk, x2=w_uv, x3=w_dq, x4=w_uq, x5=x, x6=pos
// MLA 组装骨架（DeepSeek-V2 低秩注意力）：
//   c_kv = W_DKV·x -> K=W_UK·c_kv(+RoPE), V=W_UV·c_kv
//   c_q  = W_DQ·x  -> Q=W_UQ·c_q(+RoPE) -> attention -> O_proj
// 复用 asm_mla_compress_kv/asm_mla_up_k/asm_mla_up_v + attention/gqa.s。
// 中间量用 buf_logits(c_kv)/buf_gate(c_q)/buf_q/buf_k/buf_v。Q_nope/Q_pe 见文档。
    .global asm_mla_attn
    .type   asm_mla_attn, %function
asm_mla_attn:
    stp     x29, x30, [sp, #-16]!
    stp     x19, x20, [sp, #-16]!
    stp     x21, x22, [sp, #-16]!
    stp     x23, x24, [sp, #-16]!
    stp     x25, x26, [sp, #-16]!
    stp     x27, x28, [sp, #-16]!
    mov     x19, x0                 // w_dkv
    mov     x20, x1                 // w_uk
    mov     x21, x2                 // w_uv
    mov     x22, x3                 // w_dq
    mov     x23, x4                 // w_uq
    mov     x24, x5                 // x
    mov     x25, x6                 // pos

    adrp    x26, g_ctx
    add     x26, x26, :lo12:g_ctx
    ldr     w27, [x26, #CTX_KV_LORA_RANK]

    // dim_stride = dim + (dim>>shift)
    ldr     w0, [x26, #CTX_DIM]
    ldr     w1, [x26, #CTX_SCALE_SHIFT]
    mov     x9, x0
    lsr     x9, x9, x1
    add     x9, x9, x0              // x9 = dim_stride

    // 1) c_kv = W_DKV · x
    ldr     x0, [x26, #CTX_BUF_LOGITS]       // c_kv
    mov     x1, x19                 // w_dkv
    mov     x2, x24                 // x
    ldr     x3, [x26, #CTX_DIM]     // hidden (K)
    mov     x4, x27                 // kv_lora_rank (M)
    mov     x5, x9                  // dim_stride
    ldr     w6, [x26, #CTX_SCALE_SHIFT]
    bl      asm_mla_compress_kv

    // 2) K=W_UK·c_kv, V=W_UV·c_kv, Q=W_DQ·x->W_UQ（+RoPE），attention，O_proj
    // 完整组装见导出脚本与文档（latent KV-cache、Q_nope/Q_pe、shared K_pe）。

    ldp     x27, x28, [sp], #16
    ldp     x25, x26, [sp], #16
    ldp     x23, x24, [sp], #16
    ldp     x21, x22, [sp], #16
    ldp     x19, x20, [sp], #16
    ldp     x29, x30, [sp], #16
    ret
    .size asm_mla_attn, . - asm_mla_attn

    .end
