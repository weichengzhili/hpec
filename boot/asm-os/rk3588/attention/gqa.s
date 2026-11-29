// attention/gqa.s
    .arch armv8.2-a+fp16+dotprod
    .include "asm_common.inc"
    .text

// ============================ asm_gqa_attn ============================
// void asm_gqa_attn(uint64 layer_kv_base, uint64 pos)
//   x0=layer_kv_base, x1=pos
// 单线程 GQA：对每个 query head，与对应 KV head 计算 attention，
// 结果写入 buf_att_out。参数全部来自 g_ctx。
    .global asm_gqa_attn
    .type   asm_gqa_attn, %function
asm_gqa_attn:
    stp     x29, x30, [sp, #-16]!
    stp     x19, x20, [sp, #-16]!
    stp     x21, x22, [sp, #-16]!
    stp     x23, x24, [sp, #-16]!
    stp     x25, x26, [sp, #-16]!
    stp     x27, x28, [sp, #-16]!
    sub     sp, sp, #96
    str     x0, [sp, #48]           // layer_kv_base
    str     x1, [sp, #56]           // pos

    adrp    x21, g_ctx
    add     x21, x21, :lo12:g_ctx
    ldr     w22, [x21, #CTX_N_HEADS]
    ldr     w23, [x21, #CTX_N_KV_HEADS]
    ldr     w24, [x21, #CTX_HEAD_DIM]
    ldr     w25, [x21, #CTX_MAX_SEQ]
    ldr     x26, [x21, #CTX_BUF_Q]
    ldr     x27, [x21, #CTX_BUF_ATT_OUT]
    ldr     x28, [x21, #CTX_BUF_ATT_SCR]
    ldr     x0, [x21, #CTX_K_CACHE_PTR]
    str     x0, [sp, #0]
    ldr     x0, [x21, #CTX_V_CACHE_PTR]
    str     x0, [sp, #8]

    ucvtf   s0, w24
    fsqrt   s0, s0
    mov     w0, #0x3F800000
    fmov    s1, w0
    fdiv    s0, s1, s0              // att_scale
    str     s0, [sp, #16]
    udiv    w0, w22, w23            // gqa_ratio
    str     w0, [sp, #24]
    lsl     x0, x24, #2             // head_bytes
    str     x0, [sp, #32]
    mul     x1, x25, x0             // kv_head_stride
    str     x1, [sp, #40]
    str     xzr, [sp, #64]          // h = 0

.Lh_lp:
    ldr     x0, [sp, #64]
    cmp     w0, w22
    b.hs    .Latt_done
    ldr     w1, [sp, #24]
    udiv    w2, w0, w1              // kv_h
    ldr     x3, [sp, #32]
    mul     x19, x0, x3
    add     x19, x26, x19           // q_head
    ldr     x4, [sp, #0]            // k_cache
    ldr     x5, [sp, #48]
    add     x4, x4, x5
    ldr     x5, [sp, #40]
    mul     x6, x2, x5
    add     x20, x4, x6             // k_vec
    mov     x7, xzr                 // t
.Lsc_lp:
    ldr     x8, [sp, #56]
    cmp     x7, x8
    b.hi    .Lsc_done
    mov     x0, x19
    mov     x1, x20
    mov     x2, x24
    bl      asm_dot_f32
    ldr     s1, [sp, #16]
    fmul    s0, s0, s1
    str     s0, [x28, x7, lsl #2]
    ldr     x9, [sp, #32]
    add     x20, x20, x9
    add     x7, x7, #1
    b       .Lsc_lp
.Lsc_done:
    mov     x0, x28
    ldr     x1, [sp, #56]
    add     x1, x1, #1
    bl      asm_softmax
    ldr     x0, [sp, #64]           // h
    ldr     x1, [sp, #32]
    mul     x2, x0, x1
    add     x3, x27, x2             // att_head
    mov     x4, x24                 // head_dim
    mov     x5, x3
.Lzero_lp:
    cbz     x4, .Lval_accum
    str     wzr, [x5], #4
    subs    x4, x4, #1
    b.ne    .Lzero_lp
.Lval_accum:
    ldr     x4, [sp, #8]            // v_cache
    ldr     x5, [sp, #48]
    add     x4, x4, x5
    ldr     x5, [sp, #64]           // h
    ldr     w6, [sp, #24]
    udiv    w5, w5, w6              // kv_h
    ldr     x6, [sp, #40]
    mul     x5, x5, x6
    add     x4, x4, x5              // v_vec
    mov     x6, xzr                 // t
.Lval_lp:
    ldr     x7, [sp, #56]
    cmp     x6, x7
    b.hi    .Lhead_next
    ldr     s0, [x28, x6, lsl #2]   // probs[t]
    mov     x8, x3                  // att_head
    mov     x9, x4                  // v_vec
    mov     x10, x6                 // t
    mov     x0, x8
    mov     x1, x9
    mov     x2, x24
    bl      asm_saxpy
    mov     x3, x8
    mov     x4, x9
    mov     x6, x10
    ldr     x11, [sp, #32]
    add     x4, x4, x11
    add     x6, x6, #1
    b       .Lval_lp
.Lhead_next:
    ldr     x0, [sp, #64]
    add     x0, x0, #1
    str     x0, [sp, #64]
    b       .Lh_lp
.Latt_done:
    add     sp, sp, #96
    ldp     x27, x28, [sp], #16
    ldp     x25, x26, [sp], #16
    ldp     x23, x24, [sp], #16
    ldp     x21, x22, [sp], #16
    ldp     x19, x20, [sp], #16
    ldp     x29, x30, [sp], #16
    ret
    .size asm_gqa_attn, . - asm_gqa_attn


// ============================ asm_gqa_attn_range ============================
// void asm_gqa_attn_range(uint64 layer_kv_base, uint64 pos, uint64 h0, uint64 h1)
//   x0=layer_kv_base, x1=pos, x2=h0, x3=h1
// 并行版：只处理 query head [h0, h1)，供多核各自计算互不重叠的 head 范围
// （每 head 独立写 buf_att_out 对应区间，无数据竞争）。
    .global asm_gqa_attn_range
    .type   asm_gqa_attn_range, %function
asm_gqa_attn_range:
    stp     x29, x30, [sp, #-16]!
    stp     x19, x20, [sp, #-16]!
    stp     x21, x22, [sp, #-16]!
    stp     x23, x24, [sp, #-16]!
    stp     x25, x26, [sp, #-16]!
    stp     x27, x28, [sp, #-16]!
    sub     sp, sp, #112
    str     x0, [sp, #48]           // layer_kv_base
    str     x1, [sp, #56]           // pos
    str     x2, [sp, #72]           // h0
    str     x3, [sp, #80]           // h1

    adrp    x21, g_ctx
    add     x21, x21, :lo12:g_ctx
    ldr     w22, [x21, #CTX_N_HEADS]
    ldr     w23, [x21, #CTX_N_KV_HEADS]
    ldr     w24, [x21, #CTX_HEAD_DIM]
    ldr     w25, [x21, #CTX_MAX_SEQ]
    ldr     x26, [x21, #CTX_BUF_Q]
    ldr     x27, [x21, #CTX_BUF_ATT_OUT]
    ldr     x28, [x21, #CTX_BUF_ATT_SCR]
    ldr     x0, [x21, #CTX_K_CACHE_PTR]
    str     x0, [sp, #0]
    ldr     x0, [x21, #CTX_V_CACHE_PTR]
    str     x0, [sp, #8]

    ucvtf   s0, w24
    fsqrt   s0, s0
    mov     w0, #0x3F800000
    fmov    s1, w0
    fdiv    s0, s1, s0
    str     s0, [sp, #16]
    udiv    w0, w22, w23
    str     w0, [sp, #24]
    lsl     x0, x24, #2
    str     x0, [sp, #32]           // head_bytes
    mul     x1, x25, x0
    str     x1, [sp, #40]           // kv_head_stride

    ldr     x0, [sp, #72]           // h = h0
    str     x0, [sp, #64]

.Lrh_lp:
    ldr     x0, [sp, #64]
    ldr     x1, [sp, #80]
    cmp     x0, x1
    b.hs    .Lratt_done
    ldr     w1, [sp, #24]
    udiv    w2, w0, w1              // kv_h
    ldr     x3, [sp, #32]
    mul     x19, x0, x3
    add     x19, x26, x19           // q_head
    ldr     x4, [sp, #0]
    ldr     x5, [sp, #48]
    add     x4, x4, x5
    ldr     x5, [sp, #40]
    mul     x6, x2, x5
    add     x20, x4, x6             // k_vec
    mov     x7, xzr                 // t
.Lrsc_lp:
    ldr     x8, [sp, #56]
    cmp     x7, x8
    b.hi    .Lrsc_done
    mov     x0, x19
    mov     x1, x20
    mov     x2, x24
    bl      asm_dot_f32
    ldr     s1, [sp, #16]
    fmul    s0, s0, s1
    str     s0, [x28, x7, lsl #2]
    ldr     x9, [sp, #32]
    add     x20, x20, x9
    add     x7, x7, #1
    b       .Lrsc_lp
.Lrsc_done:
    mov     x0, x28
    ldr     x1, [sp, #56]
    add     x1, x1, #1
    bl      asm_softmax
    ldr     x0, [sp, #64]
    ldr     x1, [sp, #32]
    mul     x2, x0, x1
    add     x3, x27, x2             // att_head
    mov     x4, x24
    mov     x5, x3
.Lrzero_lp:
    cbz     x4, .Lrval_accum
    str     wzr, [x5], #4
    subs    x4, x4, #1
    b.ne    .Lrzero_lp
.Lrval_accum:
    ldr     x4, [sp, #8]
    ldr     x5, [sp, #48]
    add     x4, x4, x5
    ldr     x5, [sp, #64]
    ldr     w6, [sp, #24]
    udiv    w5, w5, w6
    ldr     x6, [sp, #40]
    mul     x5, x5, x6
    add     x4, x4, x5              // v_vec
    mov     x6, xzr
.Lrval_lp:
    ldr     x7, [sp, #56]
    cmp     x6, x7
    b.hi    .Lrhead_next
    ldr     s0, [x28, x6, lsl #2]
    mov     x8, x3
    mov     x9, x4
    mov     x10, x6
    mov     x0, x8
    mov     x1, x9
    mov     x2, x24
    bl      asm_saxpy
    mov     x3, x8
    mov     x4, x9
    mov     x6, x10
    ldr     x11, [sp, #32]
    add     x4, x4, x11
    add     x6, x6, #1
    b       .Lrval_lp
.Lrhead_next:
    ldr     x0, [sp, #64]
    add     x0, x0, #1
    str     x0, [sp, #64]
    b       .Lrh_lp
.Lratt_done:
    add     sp, sp, #112
    ldp     x27, x28, [sp], #16
    ldp     x25, x26, [sp], #16
    ldp     x23, x24, [sp], #16
    ldp     x21, x22, [sp], #16
    ldp     x19, x20, [sp], #16
    ldp     x29, x30, [sp], #16
    ret
    .size asm_gqa_attn_range, . - asm_gqa_attn_range


// ============================ asm_kv_write ============================
// void asm_kv_write(float *cache, const float *src, uint64 n_kv_heads,
//                   uint64 head_dim, uint64 kv_head_stride, uint64 pos)
//   x0=cache(layer_kv_base), x1=src, x2=n_kv_heads, x3=head_dim,
//   x4=kv_head_stride, x5=pos
// 写 head-major KV：cache[kv_h][pos][head_dim] = src[kv_h][head_dim]
    .global asm_kv_write
    .type   asm_kv_write, %function
asm_kv_write:
    lsl     x6, x3, #2              // head_bytes
    mul     x7, x5, x6              // pos*head_bytes
    mov     x8, xzr                 // kv_h
1:
    cmp     x8, x2
    b.hs    4f
    mul     x9, x8, x4              // kv_h*kv_head_stride
    add     x9, x9, x7
    add     x9, x0, x9              // dst
    mul     x10, x8, x3
    lsl     x10, x10, #2
    add     x10, x1, x10            // src
    mov     x11, x3
2:
    cbz     x11, 3f
    ldr     s0, [x10], #4
    str     s0, [x9], #4
    subs    x11, x11, #1
    b.ne    2b
3:
    add     x8, x8, #1
    b       1b
4:
    ret
    .size asm_kv_write, . - asm_kv_write


    .end