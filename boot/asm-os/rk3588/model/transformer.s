// ============================================================================
// rk3588/transformer.s — AArch64 纯汇编 Transformer 前向（模型无关）
//
// 所有尺寸从 g_ctx 读取，任何模型只要 .asmbin 头自洽即可复用。
// 完整数据流：embed -> 逐层(RMSNorm -> QKV -> QK-Norm -> RoPE -> KV-cache
//             -> GQA -> O+residual -> RMSNorm -> SwiGLU+residual)
//             -> final norm -> tied LM head。
// 每层权重布局由 export_weights.py 固定（见 asm_layer_offsets）。
// ============================================================================

    .arch armv8.2-a+fp16+dotprod
    .include "asm_common.inc"
    .text

// ============================ asm_layer_offsets ============================
// void asm_layer_offsets(uint32 dim, uint32 head_dim, uint32 q_dim, uint32 kv_dim,
//                        uint32 hidden_dim, uint32 scale_shift, uint32 has_qk_norm,
//                        uint64 *off)
//   x0=dim, x1=head_dim, x2=q_dim, x3=kv_dim, x4=hidden_dim,
//   x5=scale_shift, x6=has_qk_norm, x7=off[11]
// off[11]: 0 in_norm,1 q_norm,2 k_norm,3 post_norm,4 q_proj,5 k_proj,
//          6 v_proj,7 o_proj,8 gate,9 up,10 down（字节偏移，相对层首）
// 无 QK-Norm（DeepSeek）时 q_norm/k_norm 偏移为占位，布局 = [in][post][7 proj]。
    .global asm_layer_offsets
    .type   asm_layer_offsets, %function
asm_layer_offsets:
    mov     x9, x0                  // dim
    mov     x10, x1                 // head_dim
    mov     x11, x2                 // q_dim
    mov     x12, x3                 // kv_dim
    mov     x13, x4                 // hidden_dim

    str     xzr, [x7]               // in_norm = 0
    lsl     x15, x9, #2             // dim*4
    lsl     x16, x10, #2            // head_dim*4
    cbz     x6, .Lno_qk
    str     x15, [x7, #8]           // q_norm = dim*4
    add     x17, x15, x16
    str     x17, [x7, #16]          // k_norm = dim*4 + hd*4
    add     x17, x17, x16
    str     x17, [x7, #24]          // post_norm = dim*4 + 2*hd*4
    add     x17, x17, x15           // norm_end = 2*dim*4 + 2*hd*4
    b       .Lqk_done
.Lno_qk:
    str     x15, [x7, #24]          // post_norm = dim*4
    add     x17, x15, x15           // norm_end = 2*dim*4
.Lqk_done:
    add     x17, x17, #63
    and     x17, x17, #-64          // cur = align64(norm_end)

    str     x17, [x7, #32]          // q_proj
    lsr     x15, x9, x5
    add     x15, x15, x9            // dim_stride
    mul     x14, x15, x11           // q_dim * dim_stride
    add     x17, x17, x14
    add     x17, x17, #63
    and     x17, x17, #-64
    str     x17, [x7, #40]          // k_proj
    mul     x14, x15, x12           // kv_dim * dim_stride
    add     x17, x17, x14
    add     x17, x17, #63
    and     x17, x17, #-64
    str     x17, [x7, #48]          // v_proj
    add     x17, x17, x14
    add     x17, x17, #63
    and     x17, x17, #-64
    str     x17, [x7, #56]          // o_proj
    lsr     x14, x11, x5
    add     x14, x14, x11           // q_dim_stride
    mul     x14, x14, x9            // dim * q_dim_stride
    add     x17, x17, x14
    add     x17, x17, #63
    and     x17, x17, #-64
    str     x17, [x7, #64]          // gate_proj
    mul     x14, x15, x13           // hidden_dim * dim_stride
    add     x17, x17, x14
    add     x17, x17, #63
    and     x17, x17, #-64
    str     x17, [x7, #72]          // up_proj
    add     x17, x17, x14
    add     x17, x17, #63
    and     x17, x17, #-64
    str     x17, [x7, #80]          // down_proj
    ret
    .size asm_layer_offsets, . - asm_layer_offsets

// ============================ asm_forward ============================
// void asm_forward(uint32 token, uint64 pos, uint32 compute_logits)
//   x0=token, x1=pos, x2=compute_logits
// 逐 token 前向：结果写入 buf_logits（compute_logits != 0）。
    .global asm_forward
    .type   asm_forward, %function
asm_forward:
    stp     x29, x30, [sp, #-16]!
    stp     x19, x20, [sp, #-16]!
    stp     x21, x22, [sp, #-16]!
    stp     x23, x24, [sp, #-16]!
    stp     x25, x26, [sp, #-16]!
    stp     x27, x28, [sp, #-16]!
    sub     sp, sp, #0x200

    mov     x20, x0                 // token
    mov     x21, x1                 // pos
    str     x2, [sp, #0x78]         // compute_logits

    adrp    x19, g_ctx
    add     x19, x19, :lo12:g_ctx
    ldr     w22, [x19, #CTX_DIM]
    ldr     w23, [x19, #CTX_N_LAYERS]
    ldr     w24, [x19, #CTX_SCALE_SHIFT]
    ldr     x25, [x19, #CTX_LAYER_STRIDE]
    ldr     x26, [x19, #CTX_LAYERS_PTR]

    ldr     w0, [x19, #CTX_HEAD_DIM]
    str     x0, [sp, #0x00]
    ldr     w0, [x19, #CTX_Q_DIM]
    str     x0, [sp, #0x08]
    ldr     w0, [x19, #CTX_KV_DIM]
    str     x0, [sp, #0x10]
    ldr     w0, [x19, #CTX_HIDDEN_DIM]
    str     x0, [sp, #0x18]
    ldr     w0, [x19, #CTX_VOCAB_SIZE]
    str     x0, [sp, #0x20]
    ldr     w0, [x19, #CTX_MAX_SEQ]
    str     x0, [sp, #0x28]
    ldr     w0, [x19, #CTX_N_HEADS]
    str     x0, [sp, #0x30]
    ldr     w0, [x19, #CTX_N_KV_HEADS]
    str     x0, [sp, #0x38]
    ldr     w0, [x19, #CTX_RMS_EPS]
    str     w0, [sp, #0x40]
    ldr     w0, [x19, #CTX_ROPE_THETA]
    str     w0, [sp, #0x48]

    // row strides
    mov     x0, x22
    lsr     x1, x0, x24
    add     x1, x1, x0
    str     x1, [sp, #0x50]         // dim_stride
    ldr     x0, [sp, #0x08]
    lsr     x1, x0, x24
    add     x1, x1, x0
    str     x1, [sp, #0x58]         // q_dim_stride
    ldr     x0, [sp, #0x18]
    lsr     x1, x0, x24
    add     x1, x1, x0
    str     x1, [sp, #0x60]         // hidden_stride
    ldr     x0, [sp, #0x00]
    lsl     x0, x0, #2
    str     x0, [sp, #0xF0]         // head_bytes
    ldr     x0, [sp, #0x28]
    ldr     x1, [sp, #0x00]
    lsl     x1, x1, #2
    mul     x0, x0, x1
    str     x0, [sp, #0x70]         // kv_head_stride

    // 架构标志：QK-Norm 有无、RoPE 风格
    ldr     w0, [x19, #CTX_HAS_QK_NORM]
    str     w0, [sp, #0xE8]
    ldr     w0, [x19, #CTX_ROPE_INTERLEAVED]
    str     w0, [sp, #0xE0]

    // 计算层内偏移（复用 asm_layer_offsets，结果存 off 表 0x100..）
    mov     x0, x22                 // dim
    ldr     x1, [sp, #0x00]         // head_dim
    ldr     x2, [sp, #0x08]         // q_dim
    ldr     x3, [sp, #0x10]         // kv_dim
    ldr     x4, [sp, #0x18]         // hidden_dim
    mov     x5, x24                 // scale_shift
    ldr     w6, [sp, #0xE8]         // has_qk_norm
    add     x7, sp, #0x100          // off[11]
    bl      asm_layer_offsets

    // 1) embedding lookup: dequant(embed[row], dim)
    ldr     x0, [x19, #CTX_EMB_PTR]
    ldr     x1, [sp, #0x50]
    mul     x1, x20, x1
    add     x0, x0, x1              // row
    mov     x2, x0
    add     x3, x0, x22             // scales = row + dim
    ldr     x0, [x19, #CTX_BUF_X]
    mov     x1, x2
    mov     x2, x3
    mov     x3, x22
    mov     x4, x24
    bl      asm_dequant_q8_0

    // 2) RoPE cos/sin（本位置，所有层复用）
    ldr     x0, [x19, #CTX_BUF_INV_FREQ]
    ldr     x1, [sp, #0x00]         // head_dim
    ldr     w2, [sp, #0x48]
    fmov    s0, w2                  // theta
    bl      asm_init_rope_freqs
    ldr     x0, [x19, #CTX_BUF_COS]
    ldr     x1, [x19, #CTX_BUF_SIN]
    ldr     x2, [x19, #CTX_BUF_INV_FREQ]
    ldr     x3, [sp, #0x00]
    lsr     x3, x3, #1
    mov     x4, x21
    bl      asm_compute_rope_cs

    // 3) layer loop
    mov     x27, xzr                // l
.Llayer_lp:
    cmp     x27, x23
    b.hs    .Llayers_done
    mul     x0, x27, x25
    add     x0, x26, x0             // layer_base
    mov     x1, xzr                 // i
.Loff_lp:
    cmp     x1, #11
    b.hs    .Loff_done
    add     x2, sp, #0x100          // off 表
    ldr     x3, [x2, x1, lsl #3]    // off[i]
    add     x3, x0, x3              // + layer_base
    add     x4, sp, #0x80           // 指针表
    str     x3, [x4, x1, lsl #3]
    add     x1, x1, #1
    b       .Loff_lp
.Loff_done:

    // 3a input RMSNorm
    ldr     x0, [x19, #CTX_BUF_XB]
    ldr     x1, [x19, #CTX_BUF_X]
    ldr     x2, [sp, #0x80]
    mov     x3, x22
    ldr     w4, [sp, #0x40]
    fmov    s0, w4
    bl      asm_rmsnorm

    // 3b QKV projection
    ldr     x0, [x19, #CTX_BUF_Q]
    ldr     x1, [sp, #0xA0]
    ldr     x2, [x19, #CTX_BUF_XB]
    ldr     x3, [sp, #0x08]
    mov     x4, x22
    ldr     x5, [sp, #0x50]
    mov     x6, x24
    bl      asm_matmul_q8_0
    ldr     x0, [x19, #CTX_BUF_K]
    ldr     x1, [sp, #0xA8]
    ldr     x2, [x19, #CTX_BUF_XB]
    ldr     x3, [sp, #0x10]
    mov     x4, x22
    ldr     x5, [sp, #0x50]
    mov     x6, x24
    bl      asm_matmul_q8_0
    ldr     x0, [x19, #CTX_BUF_V]
    ldr     x1, [sp, #0xB0]
    ldr     x2, [x19, #CTX_BUF_XB]
    ldr     x3, [sp, #0x10]
    mov     x4, x22
    ldr     x5, [sp, #0x50]
    mov     x6, x24
    bl      asm_matmul_q8_0

    // 3c QK-Norm（仅 QK-Norm 模型，如 Qwen3；DeepSeek 无）
    ldr     w0, [sp, #0xE8]
    cbz     w0, .Lqknorm_skip
    ldr     x8, [sp, #0x30]         // n_heads
    ldr     x9, [sp, #0x00]         // head_dim
    ldr     x12, [sp, #0xF0]        // head_bytes
    ldr     x10, [x19, #CTX_BUF_Q]
    mov     x11, xzr
.Lqnorm_lp:
    cmp     x11, x8
    b.hs    .Lqnorm_done
    mov     x0, x10
    mov     x1, x10
    ldr     x2, [sp, #0x88]
    mov     x3, x9
    ldr     w4, [sp, #0x40]
    fmov    s0, w4
    bl      asm_rmsnorm
    add     x10, x10, x12
    add     x11, x11, #1
    b       .Lqnorm_lp
.Lqnorm_done:
    ldr     x8, [sp, #0x38]         // n_kv_heads
    ldr     x10, [x19, #CTX_BUF_K]
    mov     x11, xzr
.Lknorm_lp:
    cmp     x11, x8
    b.hs    .Lknorm_done
    mov     x0, x10
    mov     x1, x10
    ldr     x2, [sp, #0x90]
    mov     x3, x9
    ldr     w4, [sp, #0x40]
    fmov    s0, w4
    bl      asm_rmsnorm
    add     x10, x10, x12
    add     x11, x11, #1
    b       .Lknorm_lp
.Lknorm_done:
.Lqknorm_skip:

    // 3d RoPE（风格按 flag：NeoX split-half / interleaved）
    ldr     w6, [sp, #0xE0]
    ldr     x0, [x19, #CTX_BUF_Q]
    ldr     x1, [x19, #CTX_BUF_COS]
    ldr     x2, [x19, #CTX_BUF_SIN]
    ldr     x3, [sp, #0x30]
    ldr     x4, [sp, #0x00]
    cbz     w6, .Lrope_q_neo
    bl      asm_rope_apply_interleaved
    b       .Lrope_q_done
.Lrope_q_neo:
    bl      asm_rope_apply
.Lrope_q_done:
    ldr     w6, [sp, #0xE0]
    ldr     x0, [x19, #CTX_BUF_K]
    ldr     x1, [x19, #CTX_BUF_COS]
    ldr     x2, [x19, #CTX_BUF_SIN]
    ldr     x3, [sp, #0x38]
    ldr     x4, [sp, #0x00]
    cbz     w6, .Lrope_k_neo
    bl      asm_rope_apply_interleaved
    b       .Lrope_k_done
.Lrope_k_neo:
    bl      asm_rope_apply
.Lrope_k_done:

    // 3e KV-cache 写入
    ldr     x0, [sp, #0x28]
    ldr     x1, [sp, #0x10]
    mul     x0, x0, x1
    lsl     x0, x0, #2
    mul     x0, x0, x27
    str     x0, [sp, #0x68]         // layer_kv_base
    ldr     x1, [x19, #CTX_K_CACHE_PTR]
    add     x0, x1, x0
    ldr     x1, [x19, #CTX_BUF_K]
    ldr     x2, [sp, #0x38]
    ldr     x3, [sp, #0x00]
    ldr     x4, [sp, #0x70]
    mov     x5, x21
    bl      asm_kv_write
    ldr     x0, [sp, #0x68]
    ldr     x1, [x19, #CTX_V_CACHE_PTR]
    add     x0, x1, x0
    ldr     x1, [x19, #CTX_BUF_V]
    ldr     x2, [sp, #0x38]
    ldr     x3, [sp, #0x00]
    ldr     x4, [sp, #0x70]
    mov     x5, x21
    bl      asm_kv_write

    // 3f GQA attention
    ldr     x0, [sp, #0x68]
    mov     x1, x21
    bl      asm_gqa_attn

    // 3g O projection + residual
    ldr     x0, [x19, #CTX_BUF_XB]
    ldr     x1, [sp, #0xB8]
    ldr     x2, [x19, #CTX_BUF_ATT_OUT]
    mov     x3, x22
    ldr     x4, [sp, #0x08]
    ldr     x5, [sp, #0x58]
    mov     x6, x24
    bl      asm_matmul_q8_0
    ldr     x0, [x19, #CTX_BUF_X]
    ldr     x1, [x19, #CTX_BUF_XB]
    mov     x2, x22
    bl      asm_vec_add

    // 3h post-norm + SwiGLU + residual
    ldr     x0, [x19, #CTX_BUF_XB]
    ldr     x1, [x19, #CTX_BUF_X]
    ldr     x2, [sp, #0x98]
    mov     x3, x22
    ldr     w4, [sp, #0x40]
    fmov    s0, w4
    bl      asm_rmsnorm
    ldr     x0, [x19, #CTX_BUF_GATE]
    ldr     x1, [sp, #0xC0]
    ldr     x2, [x19, #CTX_BUF_XB]
    ldr     x3, [sp, #0x18]
    mov     x4, x22
    ldr     x5, [sp, #0x50]
    mov     x6, x24
    bl      asm_matmul_q8_0
    ldr     x0, [x19, #CTX_BUF_UP]
    ldr     x1, [sp, #0xC8]
    ldr     x2, [x19, #CTX_BUF_XB]
    ldr     x3, [sp, #0x18]
    mov     x4, x22
    ldr     x5, [sp, #0x50]
    mov     x6, x24
    bl      asm_matmul_q8_0
    ldr     x0, [x19, #CTX_BUF_GATE]
    ldr     x1, [x19, #CTX_BUF_UP]
    ldr     x2, [sp, #0x18]
    bl      asm_silu_mul
    ldr     x0, [x19, #CTX_BUF_XB]
    ldr     x1, [sp, #0xD0]
    ldr     x2, [x19, #CTX_BUF_GATE]
    mov     x3, x22
    ldr     x4, [sp, #0x18]
    ldr     x5, [sp, #0x60]
    mov     x6, x24
    bl      asm_matmul_q8_0
    ldr     x0, [x19, #CTX_BUF_X]
    ldr     x1, [x19, #CTX_BUF_XB]
    mov     x2, x22
    bl      asm_vec_add

    add     x27, x27, #1
    b       .Llayer_lp
.Llayers_done:

    // 4) final norm + LM head（可选）
    ldr     x0, [sp, #0x78]
    cbz     x0, .Ldone
    ldr     x0, [x19, #CTX_BUF_X]
    ldr     x1, [x19, #CTX_BUF_X]
    ldr     x2, [x19, #CTX_FINAL_NORM_PTR]
    mov     x3, x22
    ldr     w4, [sp, #0x40]
    fmov    s0, w4
    bl      asm_rmsnorm
    ldr     x0, [x19, #CTX_BUF_LOGITS]
    ldr     x1, [x19, #CTX_EMB_PTR]
    ldr     x2, [x19, #CTX_BUF_X]
    ldr     x3, [sp, #0x20]
    mov     x4, x22
    ldr     x5, [sp, #0x50]
    mov     x6, x24
    bl      asm_matmul_q8_0
.Ldone:
    add     sp, sp, #0x200
    ldp     x27, x28, [sp], #16
    ldp     x25, x26, [sp], #16
    ldp     x23, x24, [sp], #16
    ldp     x21, x22, [sp], #16
    ldp     x19, x20, [sp], #16
    ldp     x29, x30, [sp], #16
    ret
    .size asm_forward, . - asm_forward

    .end
