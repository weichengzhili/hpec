// nn/linear.s
    .arch armv8.2-a+fp16+dotprod
    .include "asm_common.inc"
    .text

// ============================ asm_dot_f32 ============================
// float asm_dot_f32(const float *a, const float *b, uint64 n)   // s0 -> s0
    .global asm_dot_f32
    .type   asm_dot_f32, %function
asm_dot_f32:
    movi    v4.4s, #0
    mov     x3, x2
    lsr     x3, x3, #2
1:
    cbz     x3, 2f
    ld1     {v0.4s}, [x0], #16
    ld1     {v1.4s}, [x1], #16
    fmla    v4.4s, v0.4s, v1.4s
    subs    x3, x3, #1
    b.ne    1b
2:
    faddp   v4.4s, v4.4s, v4.4s
    faddp   v4.4s, v4.4s, v4.4s
    mov     w0, v4.s[0]
    fmov    s0, w0
    ret
    .size asm_dot_f32, . - asm_dot_f32


// ============================ asm_dequant_q8_0 ============================
// void asm_dequant_q8_0(float *dst, const int8 *q, const uint8 *scales,
//                       uint64 k, uint32 scale_shift)
//   x0=dst, x1=q, x2=scales, x3=k (32 的倍数), x4=scale_shift(3=fp32,4=fp16)
// dst[i] = (float)q[i] * scale[i/32]
    .global asm_dequant_q8_0
    .type   asm_dequant_q8_0, %function
asm_dequant_q8_0:
    lsr     x5, x3, #5             // nb = k/32
    mov     x6, #2                 // v2 fp16 scale = 2 bytes
    cmp     x4, #4
    b.eq    0f
    mov     x6, #4                 // v1 fp32 scale = 4 bytes
0:
1:
    cbz     x5, 3f
    cmp     x6, #2
    b.eq    4f
    ldr     s5, [x2], #4           // fp32 scale
    b       5f
4:
    ldrh    w7, [x2], #2           // fp16 scale
    fmov    h5, w7
    fcvt    s5, h5
5:
    mov     x7, #32
2:
    cbz     x7, 6f
    ldrb    w8, [x1], #1
    sxtb    w8, w8
    scvtf   s6, w8
    fmul    s6, s6, s5
    str     s6, [x0], #4
    subs    x7, x7, #1
    b.ne    2b
6:
    subs    x5, x5, #1
    b.ne    1b
3:
    ret
    .size asm_dequant_q8_0, . - asm_dequant_q8_0


// ============================ asm_matmul_q8_0 ============================
// void asm_matmul_q8_0(float *out, const int8 *w, const float *x,
//                      uint64 M, uint64 K, uint64 row_stride, uint32 scale_shift)
//   x0=out, x1=w, x2=x, x3=M, x4=K, x5=row_stride, w6=scale_shift(3=fp32,4=fp16)
// w 为交织布局：[M, row_stride]，每行 = [K int8][(K>>scale_shift) scale 字节]
// out[m] = sum_k w[m,k] * x[k] * scale[m, k/32]   (Q8_0 GEMV, 阶段4 换 SDOT)
    .global asm_matmul_q8_0
    .type   asm_matmul_q8_0, %function
asm_matmul_q8_0:
    stp     x29, x30, [sp, #-16]!
    stp     x19, x20, [sp, #-16]!
    stp     x21, x22, [sp, #-16]!
    stp     x23, x24, [sp, #-16]!
    stp     x25, x26, [sp, #-16]!
    mov     x19, x0                 // out
    mov     x20, x1                 // w
    mov     x21, x2                 // x 基址
    mov     x22, x3                 // M
    mov     x23, x4                 // K
    mov     x24, x5                 // row_stride
    mov     w25, w6                 // scale_shift
    lsr     x26, x23, #5            // nb = K/32
    mov     w27, #2                 // v2 fp16 scale = 2 bytes
    cmp     w25, #4
    b.eq    .Lsb_done
    mov     w27, #4                 // v1 fp32 scale = 4 bytes
.Lsb_done:
    mov     x9, xzr                 // m
.Lrow:
    cmp     x9, x22
    b.hs    .Ldone
    mul     x10, x9, x24
    add     x10, x20, x10           // row_base
    add     x11, x10, x23           // scale_base = row_base + K
    movi    d16, #0                 // acc = 0
    mov     x12, x21                // x 指针
    mov     x13, xzr                // b
.Lblk:
    cmp     x13, x26
    b.hs    .Lstore
    cmp     w27, #2
    b.eq    .Lfp16
    ldr     s5, [x11]
    add     x11, x11, #4
    b       .Lgot_scale
.Lfp16:
    ldrh    w14, [x11]
    add     x11, x11, #2
    fmov    h5, w14
    fcvt    s5, h5
.Lgot_scale:
    mov     x14, #32
.Lelem:
    cbz     x14, .Lnext_blk
    ldrb    w15, [x10], #1
    sxtb    w15, w15
    scvtf   s6, w15                 // q
    ldr     s7, [x12], #4           // x[k]
    fmul    s6, s6, s7
    fmul    s6, s6, s5
    fadd    s16, s16, s6
    subs    x14, x14, #1
    b.ne    .Lelem
.Lnext_blk:
    add     x13, x13, #1
    b       .Lblk
.Lstore:
    fmov    w13, s16
    str     w13, [x19, x9, lsl #2]
    add     x9, x9, #1
    b       .Lrow
.Ldone:
    ldp     x25, x26, [sp], #16
    ldp     x23, x24, [sp], #16
    ldp     x21, x22, [sp], #16
    ldp     x19, x20, [sp], #16
    ldp     x29, x30, [sp], #16
    ret
    .size asm_matmul_q8_0, . - asm_matmul_q8_0


// ============================ asm_quantize_act ============================
// float asm_quantize_act(int8 *q, const float *x, uint64 n)
//   x0=q, x1=x, x2=n -> s0 = 全局 scale
// 对称量化：scale = max|x|/127，q[i] = round(x[i]/scale)。
    .global asm_quantize_act
    .type   asm_quantize_act, %function
asm_quantize_act:
    mov     w3, #0
    fmov    s5, w3                  // max = 0
    mov     x4, xzr
1:
    cmp     x4, x2
    b.hs    2f
    ldr     s0, [x1, x4, lsl #2]
    fabs    s0, s0
    fmax    s5, s5, s0
    add     x4, x4, #1
    b       1b
2:
    ldr     w3, =0x42FE0000         // 127.0f
    fmov    s6, w3
    fdiv    s5, s5, s6              // scale
    mov     w3, #0x3F800000
    fmov    s7, w3                  // 1.0
    ldr     w3, =0x3727C5AC         // 1e-6f
    fmov    s6, w3
    fcmp    s5, s6
    b.gt    3f
    fmov    s5, s7                  // 防除零：scale = 1.0
3:
    mov     x4, xzr
4:
    cmp     x4, x2
    b.hs    5f
    ldr     s0, [x1, x4, lsl #2]
    fdiv    s0, s0, s5
    frintn  s0, s0
    fcvtzs  w6, s0
    sxtb    w6, w6
    strb    w6, [x0, x4]
    add     x4, x4, #1
    b       4b
5:
    fmov    s0, s5                  // 返回 scale
    ret
    .size asm_quantize_act, . - asm_quantize_act


// ============================ asm_matmul_q8_0_i8 ============================
// void asm_matmul_q8_0_i8(float *out, const int8 *w, const int8 *xq, float scale_x,
//                         uint64 M, uint64 K, uint64 row_stride, uint32 scale_shift)
//   x0=out, x1=w, x2=xq, s0=scale_x, x3=M, x4=K, x5=row_stride, w6=scale_shift
// 权重 Q8_0 交织布局；激活已量化为 int8。用 SDOT 累加 int32，再按 block scale
// 与激活全局 scale 还原。阶段 4：替换 asm_matmul_q8_0 的浮点反量化点积。
    .global asm_matmul_q8_0_i8
    .type   asm_matmul_q8_0_i8, %function
asm_matmul_q8_0_i8:
    stp     x29, x30, [sp, #-16]!
    stp     x19, x20, [sp, #-16]!
    stp     x21, x22, [sp, #-16]!
    stp     x23, x24, [sp, #-16]!
    stp     x25, x26, [sp, #-16]!
    stp     x27, x28, [sp, #-16]!
    str     s0, [sp, #-16]!         // scale_x
    mov     x19, x0                 // out
    mov     x20, x1                 // w
    mov     x21, x2                 // xq 基址
    mov     x22, x3                 // M
    mov     x23, x4                 // K
    mov     x24, x5                 // row_stride
    mov     w25, w6                 // scale_shift
    mov     w26, #2                 // v2 fp16 scale = 2 bytes
    cmp     w25, #4
    b.eq    0f
    mov     w26, #4                 // v1 fp32 scale = 4 bytes
0:
    lsr     x27, x23, #5            // nb = K/32
    mov     x28, x21                // xq 游标
    mov     x9, xzr                 // m
1:
    cmp     x9, x22
    b.hs    8f
    mul     x10, x9, x24
    add     x10, x20, x10           // row_base
    add     x11, x10, x23           // scale_base = row + K
    movi    d16, #0                 // acc f32
    mov     x12, xzr                // b
2:
    cmp     x12, x27
    b.hs    3f
    cmp     w26, #2
    b.eq    4f
    ldr     s5, [x11], #4
    b       5f
4:
    ldrh    w13, [x11], #2
    fmov    h5, w13
    fcvt    s5, h5
5:
    ld1     {v0.16b}, [x10], #16
    ld1     {v1.16b}, [x10], #16
    ld1     {v2.16b}, [x28], #16
    ld1     {v3.16b}, [x28], #16
    movi    v4.4s, #0
    sdot    v4.4s, v0.16b, v2.16b
    sdot    v4.4s, v1.16b, v3.16b
    addv    s6, v4.4s               // int32 总和
    scvtf   s6, s6
    fmul    s6, s6, s5              // * weight scale
    fadd    s16, s16, s6
    add     x12, x12, #1
    b       2b
3:
    ldr     s0, [sp]
    fmul    s0, s16, s0             // * scale_x
    fmov    w13, s0
    str     w13, [x19, x9, lsl #2]
    mov     x28, x21                // 重置 xq
    add     x9, x9, #1
    b       1b
8:
    add     sp, sp, #16
    ldp     x27, x28, [sp], #16
    ldp     x25, x26, [sp], #16
    ldp     x23, x24, [sp], #16
    ldp     x21, x22, [sp], #16
    ldp     x19, x20, [sp], #16
    ldp     x29, x30, [sp], #16
    ret
    .size asm_matmul_q8_0_i8, . - asm_matmul_q8_0_i8


    .end