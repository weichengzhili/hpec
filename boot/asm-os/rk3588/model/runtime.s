// ============================================================================
// rk3588/runtime.s — AArch64 纯汇编模型运行时
//
// g_ctx 是模型无关的运行时上下文（参数化），asm_model_init 解析 .asmbin
// 128 字节头并填充。所有 scratch 缓冲与 KV-cache 按 MAX_* 上限静态预留。
// ============================================================================

    .arch armv8.2-a+fp16+dotprod
    .include "asm_common.inc"
    .text

// ============================ asm_model_init ============================
// int64 asm_model_init(const void *base, uint64 size)
//   x0=base, x1=size -> x0 = 0 成功 / -1 失败
    .global asm_model_init
    .type   asm_model_init, %function
asm_model_init:
    stp     x29, x30, [sp, #-16]!
    mov     x9, x0                  // base

    ldr     w10, [x9, #HDR_MAGIC]
    ldr     w11, =0x4C4D5341
    cmp     w10, w11
    b.ne    98f

    adrp    x11, g_ctx
    add     x11, x11, :lo12:g_ctx

    ldr     w10, [x9, #HDR_DIM]
    str     w10, [x11, #CTX_DIM]
    ldr     w10, [x9, #HDR_HIDDEN_DIM]
    str     w10, [x11, #CTX_HIDDEN_DIM]
    ldr     w10, [x9, #HDR_N_LAYERS]
    str     w10, [x11, #CTX_N_LAYERS]
    ldr     w10, [x9, #HDR_N_HEADS]
    str     w10, [x11, #CTX_N_HEADS]
    ldr     w10, [x9, #HDR_N_KV_HEADS]
    str     w10, [x11, #CTX_N_KV_HEADS]
    ldr     w10, [x9, #HDR_HEAD_DIM]
    str     w10, [x11, #CTX_HEAD_DIM]

    ldr     w10, [x9, #HDR_N_HEADS]
    ldr     w12, [x9, #HDR_HEAD_DIM]
    mul     w10, w10, w12
    str     w10, [x11, #CTX_Q_DIM]
    ldr     w10, [x9, #HDR_N_KV_HEADS]
    mul     w10, w10, w12
    str     w10, [x11, #CTX_KV_DIM]

    ldr     w10, [x9, #HDR_VOCAB_SIZE]
    str     w10, [x11, #CTX_VOCAB_SIZE]
    ldr     w10, [x9, #HDR_MAX_SEQ_LEN]
    str     w10, [x11, #CTX_MAX_SEQ]
    ldr     w10, [x9, #HDR_HT_MASK]
    str     w10, [x11, #CTX_HT_MASK]
    ldr     w10, [x9, #HDR_EOS_1]
    str     w10, [x11, #CTX_EOS_1]
    ldr     w10, [x9, #HDR_EOS_2]
    str     w10, [x11, #CTX_EOS_2]
    ldr     w10, [x9, #HDR_RMS_EPS]
    str     w10, [x11, #CTX_RMS_EPS]
    ldr     w10, [x9, #HDR_ROPE_THETA]
    str     w10, [x11, #CTX_ROPE_THETA]

    ldr     w10, [x9, #HDR_FLAGS]
    and     w10, w10, #HDR_FLAG_FP16_SCALES
    cmp     w10, #0
    cset    w12, ne
    str     w12, [x11, #CTX_FP16_SCALES]
    mov     w13, #3
    b.eq    1f
    mov     w13, #4
1:
    str     w13, [x11, #CTX_SCALE_SHIFT]

    // QK-Norm 有无（Qwen3 有，DeepSeek 标准架构无）
    ldr     w10, [x9, #HDR_FLAGS]
    and     w10, w10, #HDR_FLAG_QK_NORM
    cmp     w10, #0
    cset    w10, ne
    str     w10, [x11, #CTX_HAS_QK_NORM]
    // RoPE 风格（Qwen3 NeoX split-half，DeepSeek interleaved）
    ldr     w10, [x9, #HDR_FLAGS]
    and     w10, w10, #HDR_FLAG_ROPE_INTERLEAVED
    cmp     w10, #0
    cset    w10, ne
    str     w10, [x11, #CTX_ROPE_INTERLEAVED]
    // MLA / MoE 架构
    ldr     w10, [x9, #HDR_FLAGS]
    and     w10, w10, #HDR_FLAG_MLA
    cmp     w10, #0
    cset    w10, ne
    str     w10, [x11, #CTX_HAS_MLA]
    ldr     w10, [x9, #HDR_FLAGS]
    and     w10, w10, #HDR_FLAG_MOE
    cmp     w10, #0
    cset    w10, ne
    str     w10, [x11, #CTX_HAS_MOE]

    ldr     x10, [x9, #HDR_OFF_EMBED]
    add     x10, x10, x9
    str     x10, [x11, #CTX_EMB_PTR]
    ldr     x10, [x9, #HDR_OFF_LAYERS]
    add     x10, x10, x9
    str     x10, [x11, #CTX_LAYERS_PTR]
    ldr     x10, [x9, #HDR_OFF_FINAL_NORM]
    add     x10, x10, x9
    str     x10, [x11, #CTX_FINAL_NORM_PTR]
    ldr     x10, [x9, #HDR_LAYER_STRIDE]
    str     x10, [x11, #CTX_LAYER_STRIDE]

    ldr     x10, [x9, #HDR_OFF_TOKENIZER]
    add     x10, x10, x9
    add     x12, x10, #TOKH_OFF_B2T
    str     x12, [x11, #CTX_B2T_PTR]
    add     x12, x10, #TOKH_OFF_OFFSETS
    str     x12, [x11, #CTX_TOK_OFFS_PTR]
    add     x12, x10, #TOKH_OFF_BYTES
    str     x12, [x11, #CTX_TOK_BYTES_PTR]
    add     x12, x10, #TOKH_OFF_HT
    str     x12, [x11, #CTX_HT_PTR]

    // scratch 缓冲指针
    adrp    x12, buf_x
    add     x12, x12, :lo12:buf_x
    str     x12, [x11, #CTX_BUF_X]
    adrp    x12, buf_xb
    add     x12, x12, :lo12:buf_xb
    str     x12, [x11, #CTX_BUF_XB]
    adrp    x12, buf_q
    add     x12, x12, :lo12:buf_q
    str     x12, [x11, #CTX_BUF_Q]
    adrp    x12, buf_k
    add     x12, x12, :lo12:buf_k
    str     x12, [x11, #CTX_BUF_K]
    adrp    x12, buf_v
    add     x12, x12, :lo12:buf_v
    str     x12, [x11, #CTX_BUF_V]
    adrp    x12, buf_att_out
    add     x12, x12, :lo12:buf_att_out
    str     x12, [x11, #CTX_BUF_ATT_OUT]
    adrp    x12, buf_att_scr
    add     x12, x12, :lo12:buf_att_scr
    str     x12, [x11, #CTX_BUF_ATT_SCR]
    adrp    x12, buf_gate
    add     x12, x12, :lo12:buf_gate
    str     x12, [x11, #CTX_BUF_GATE]
    adrp    x12, buf_up
    add     x12, x12, :lo12:buf_up
    str     x12, [x11, #CTX_BUF_UP]
    adrp    x12, buf_logits
    add     x12, x12, :lo12:buf_logits
    str     x12, [x11, #CTX_BUF_LOGITS]
    adrp    x12, buf_cos
    add     x12, x12, :lo12:buf_cos
    str     x12, [x11, #CTX_BUF_COS]
    adrp    x12, buf_sin
    add     x12, x12, :lo12:buf_sin
    str     x12, [x11, #CTX_BUF_SIN]
    adrp    x12, buf_inv_freq
    add     x12, x12, :lo12:buf_inv_freq
    str     x12, [x11, #CTX_BUF_INV_FREQ]
    adrp    x12, k_cache
    add     x12, x12, :lo12:k_cache
    str     x12, [x11, #CTX_K_CACHE_PTR]
    adrp    x12, v_cache
    add     x12, x12, :lo12:v_cache
    str     x12, [x11, #CTX_V_CACHE_PTR]
    adrp    x12, buf_probs
    add     x12, x12, :lo12:buf_probs
    str     x12, [x11, #CTX_BUF_PROBS]

    mov     x0, xzr
    b       99f
98:
    mov     x0, #-1
99:
    ldp     x29, x30, [sp], #16
    ret
    .size asm_model_init, . - asm_model_init

// ============================ g_ctx 与静态缓冲 ============================
    .section .bss
    .balign 16
    .global g_ctx
g_ctx:
    .space CTX_SIZE

    .balign 16
buf_x:        .space MAX_DIM * 4
buf_xb:       .space MAX_DIM * 4
buf_q:        .space MAX_Q * 4
buf_k:        .space MAX_KV * 4
buf_v:        .space MAX_KV * 4
buf_att_out:  .space MAX_Q * 4
buf_att_scr:  .space MAX_Q * MAX_SEQ_BUF * 4
buf_gate:     .space MAX_HIDDEN * 4
buf_up:       .space MAX_HIDDEN * 4
buf_logits:   .space MAX_VOCAB * 4
buf_probs:    .space MAX_VOCAB * 4
buf_cos:      .space MAX_DIM * 4
buf_sin:      .space MAX_DIM * 4
buf_inv_freq: .space MAX_DIM * 4

    .balign 64
k_cache:      .space MAX_LAYERS * MAX_SEQ_BUF * MAX_KV * 4
v_cache:      .space MAX_LAYERS * MAX_SEQ_BUF * MAX_KV * 4

    .end
