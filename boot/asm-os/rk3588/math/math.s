// math/math.s
    .arch armv8.2-a+fp16+dotprod
    .include "asm_common.inc"
    .text

// ============================ asm_expf ============================
// float asm_expf(float x)   // s0 -> s0
// Cody-Waite 区间规约 + 6 阶 Taylor 多项式 (|x| 安全钳位, 相对误差 ~1e-7)。
// 常量布局见下方 .rodata 的 exp_consts。
    .global asm_expf
    .type   asm_expf, %function
asm_expf:
    adrp    x9, exp_consts
    add     x9, x9, :lo12:exp_consts

    // x = clamp(x, exp_lo, exp_hi)
    ldr     s1, [x9, #0]
    fmaxnm  s0, s0, s1
    ldr     s1, [x9, #4]
    fminnm  s0, s0, s1

    // k = round(x * log2e)
    ldr     s1, [x9, #8]
    fmul    s2, s0, s1
    frintn  s2, s2
    fcvtzs  w10, s2

    // r = x - k*ln2_hi - k*ln2_lo
    scvtf   s3, w10
    ldr     s1, [x9, #12]
    fmul    s4, s3, s1
    fsub    s0, s0, s4
    ldr     s1, [x9, #16]
    fmul    s4, s3, s1
    fsub    s0, s0, s4

    // Horner: p = ((c6*r + c5)*r + ... + c1)*r + 1
    ldr     s4, [x9, #20]        // c6
    ldr     s5, [x9, #24]        // c5
    fmadd   s4, s4, s0, s5
    ldr     s5, [x9, #28]        // c4
    fmadd   s4, s4, s0, s5
    ldr     s5, [x9, #32]        // c3
    fmadd   s4, s4, s0, s5
    ldr     s5, [x9, #36]        // c2
    fmadd   s4, s4, s0, s5
    ldr     s5, [x9, #40]        // c1
    fmadd   s4, s4, s0, s5
    ldr     s5, [x9, #44]        // 1.0
    fmadd   s4, s4, s0, s5

    // 2^k 的浮点位模式 = (k + 127) << 23
    add     w10, w10, #127
    lsl     w10, w10, #23
    fmov    s5, w10
    fmul    s0, s4, s5
    ret
    .size asm_expf, . - asm_expf


// ============================ asm_logf ============================
// float asm_logf(float x)   // s0 -> s0, x > 0
// log(x) = e*ln2 + log(m), m in [1,2), log(m) 用 ln(1+t) 多项式。
    .global asm_logf
    .type   asm_logf, %function
asm_logf:
    fmov    w9, s0
    lsr     w10, w9, #23
    and     w10, w10, #0xFF
    sub     w10, w10, #127          // e
    and     w9, w9, #0x007FFFFF
    orr     w9, w9, #0x3F800000
    fmov    s1, w9                  // m in [1,2)
    mov     w11, #0x3F800000
    fmov    s2, w11
    fsub    s3, s1, s2              // t = m-1 in [0,1)

    adrp    x9, log_consts
    add     x9, x9, :lo12:log_consts
    ldr     s4, [x9, #0]            // c5 = 0.2
    ldr     s5, [x9, #4]            // c4 = -0.25
    fmadd   s4, s4, s3, s5
    ldr     s5, [x9, #8]            // c3 = 1/3
    fmadd   s4, s4, s3, s5
    ldr     s5, [x9, #12]           // c2 = -0.5
    fmadd   s4, s4, s3, s5
    ldr     s5, [x9, #16]           // c1 = 1.0
    fmadd   s4, s4, s3, s5
    fmul    s4, s4, s3              // log(m) = t*p

    scvtf   s5, w10
    ldr     s6, [x9, #20]           // ln2
    fmadd   s0, s5, s6, s4
    ret
    .size asm_logf, . - asm_logf


// ============================ asm_sincosf ============================
// void asm_sincosf(float x)  // s0=x -> s0=sin, s1=cos (~1e-6)
    .global asm_sincosf
    .type   asm_sincosf, %function
asm_sincosf:
    adrp    x9, trig_consts
    add     x9, x9, :lo12:trig_consts
    // 规约到 [-pi, pi]
    ldr     s2, [x9, #0]            // inv_2pi
    fmul    s3, s0, s2
    frintn  s3, s3
    ldr     s4, [x9, #4]            // two_pi
    fmul    s5, s3, s4
    fsub    s0, s0, s5
    fmul    s6, s0, s0              // x2

    // sin = x*(c1 + x2*(c3 + x2*(c5 + x2*(c7 + x2*c9))))
    ldr     s4, [x9, #8]            // c9
    ldr     s5, [x9, #12]           // c7
    fmadd   s4, s4, s6, s5
    ldr     s5, [x9, #16]           // c5
    fmadd   s4, s4, s6, s5
    ldr     s5, [x9, #20]           // c3
    fmadd   s4, s4, s6, s5
    ldr     s5, [x9, #24]           // c1 = 1
    fmadd   s4, s4, s6, s5
    fmul    s4, s4, s0              // sin

    // cos = c0 + x2*(c2 + x2*(c4 + x2*(c6 + x2*c8)))
    ldr     s1, [x9, #28]           // c8
    ldr     s5, [x9, #32]           // c6
    fmadd   s1, s1, s6, s5
    ldr     s5, [x9, #36]           // c4
    fmadd   s1, s1, s6, s5
    ldr     s5, [x9, #40]           // c2
    fmadd   s1, s1, s6, s5
    ldr     s5, [x9, #44]           // c0 = 1
    fmadd   s1, s1, s6, s5          // cos

    fmov    s0, s4
    ret
    .size asm_sincosf, . - asm_sincosf


// ============================ asm_expf_neon ============================
// void asm_expf_neon(float *y, const float *x, uint64 n)
//   x0=y, x1=x, x2=n  ; y[i]=expf(x[i])，4 路 NEON，余数走标量 asm_expf。
    .global asm_expf_neon
    .type   asm_expf_neon, %function
asm_expf_neon:
    stp     x29, x30, [sp, #-16]!
    adrp    x9, exp4_consts
    add     x9, x9, :lo12:exp4_consts
    ldr     q16, [x9, #0]
    ldr     q17, [x9, #16]
    ldr     q18, [x9, #32]
    ldr     q19, [x9, #48]
    ldr     q20, [x9, #64]
    ldr     q21, [x9, #80]
    ldr     q22, [x9, #96]
    ldr     q23, [x9, #112]
    ldr     q24, [x9, #128]
    ldr     q25, [x9, #144]
    ldr     q26, [x9, #160]
    ldr     q27, [x9, #176]
    mov     x4, x2
    lsr     x4, x4, #2
1:
    cbz     x4, 2f
    ld1     {v0.4s}, [x1], #16
    fmax    v0.4s, v0.4s, v16.4s
    fmin    v0.4s, v0.4s, v17.4s
    fmul    v1.4s, v0.4s, v18.4s
    frintn  v1.4s, v1.4s
    fcvtzs  v2.4s, v1.4s
    scvtf   v3.4s, v2.4s
    fmls    v0.4s, v3.4s, v19.4s
    fmls    v0.4s, v3.4s, v20.4s
    fmul    v4.4s, v0.4s, v21.4s
    fadd    v4.4s, v4.4s, v22.4s
    fmul    v4.4s, v4.4s, v0.4s
    fadd    v4.4s, v4.4s, v23.4s
    fmul    v4.4s, v4.4s, v0.4s
    fadd    v4.4s, v4.4s, v24.4s
    fmul    v4.4s, v4.4s, v0.4s
    fadd    v4.4s, v4.4s, v25.4s
    fmul    v4.4s, v4.4s, v0.4s
    fadd    v4.4s, v4.4s, v26.4s
    fmul    v4.4s, v4.4s, v0.4s
    fadd    v4.4s, v4.4s, v27.4s
    shl     v2.4s, v2.4s, #23
    add     v2.4s, v2.4s, v27.4s
    fmul    v0.4s, v4.4s, v2.4s
    st1     {v0.4s}, [x0], #16
    subs    x4, x4, #1
    b.ne    1b
2:
    and     x5, x2, #3
3:
    cbz     x5, 4f
    stp     x0, x1, [sp, #-16]!
    str     x5, [sp, #-16]!
    ldr     s0, [x1]
    bl      asm_expf
    ldr     x5, [sp], #16
    ldp     x0, x1, [sp], #16
    str     s0, [x0], #4
    add     x1, x1, #4
    subs    x5, x5, #1
    b.ne    3b
4:
    ldp     x29, x30, [sp], #16
    ret
    .size asm_expf_neon, . - asm_expf_neon


// ============================ asm_softmax ============================
// void asm_softmax(float *x, uint64 n)   // 原地: x[i] = exp(x[i]-max)/sum
    .global asm_softmax
    .type   asm_softmax, %function
asm_softmax:
    stp     x29, x30, [sp, #-16]!
    mov     x3, x1
    // 1) 求 max
    ldr     s0, [x0]
    mov     x4, x0
    add     x5, x0, x1, lsl #2     // end
1:
    add     x4, x4, #4
    cmp     x4, x5
    b.hs    2f
    ldr     s1, [x4]
    fmax    s0, s0, s1
    b       1b
2:
    // 2) exp(x - max) 并求和
    fmov    s7, s0                  // 保留 max 到 s7 (asm_expf 不碰 s7)
    movi    d6, #0                  // 用 d6 存 sum (f32 累加到 s6)
    mov     x4, x0
3:
    cmp     x4, x5
    b.hs    4f
    ldr     s2, [x4]
    fsub    s2, s2, s7
    fmov    s0, s2
    bl      asm_expf
    str     s0, [x4]
    fadd    s6, s6, s0
    add     x4, x4, #4
    b       3b
4:
    // 3) 除以 sum
    mov     x4, x0
5:
    cmp     x4, x5
    b.hs    6f
    ldr     s1, [x4]
    fdiv    s1, s1, s6
    str     s1, [x4], #4
    b       5b
6:
    ldp     x29, x30, [sp], #16
    ret
    .size asm_softmax, . - asm_softmax


// ============================ asm_softmax_neon ============================
// void asm_softmax_neon(float *x, uint64 n)   // 原地 x = exp(x-max)/sum
    .global asm_softmax_neon
    .type   asm_softmax_neon, %function
asm_softmax_neon:
    stp     x29, x30, [sp, #-16]!
    stp     x19, x20, [sp, #-16]!
    mov     x19, x0                 // x
    mov     x20, x1                 // n

    ldr     s0, [x19]
    mov     x4, #1
1:
    cmp     x4, x20
    b.hs    2f
    ldr     s1, [x19, x4, lsl #2]
    fmax    s0, s0, s1
    add     x4, x4, #1
    b       1b
2:
    dup     v4.4s, v0.s[0]
    mov     x4, x20
    lsr     x4, x4, #2
    mov     x5, x19
3:
    cbz     x4, 4f
    ld1     {v1.4s}, [x5]
    fsub    v1.4s, v1.4s, v4.4s
    st1     {v1.4s}, [x5], #16
    subs    x4, x4, #1
    b.ne    3b
4:
    and     x4, x20, #3
5:
    cbz     x4, 6f
    ldr     s1, [x5]
    fsub    s1, s1, s0
    str     s1, [x5], #4
    subs    x4, x4, #1
    b.ne    5b
6:
    mov     x0, x19
    mov     x1, x19
    mov     x2, x20
    bl      asm_expf_neon
    movi    v4.4s, #0
    mov     x4, x20
    lsr     x4, x4, #2
    mov     x5, x19
7:
    cbz     x4, 8f
    ld1     {v0.4s}, [x5], #16
    fadd    v4.4s, v4.4s, v0.4s
    subs    x4, x4, #1
    b.ne    7b
8:
    faddp   v4.4s, v4.4s, v4.4s
    faddp   v4.4s, v4.4s, v4.4s
    mov     w6, v4.s[0]
    fmov    s6, w6
    and     x4, x20, #3
9:
    cbz     x4, 10f
    ldr     s0, [x5], #4
    fadd    s6, s6, s0
    subs    x4, x4, #1
    b.ne    9b
10:
    mov     w4, #0x3F800000
    fmov    s5, w4
    fdiv    s5, s5, s6              // inv_sum
    dup     v5.4s, v5.s[0]
    mov     x4, x20
    lsr     x4, x4, #2
    mov     x5, x19
11:
    cbz     x4, 12f
    ld1     {v0.4s}, [x5]
    fmul    v0.4s, v0.4s, v5.4s
    st1     {v0.4s}, [x5], #16
    subs    x4, x4, #1
    b.ne    11b
12:
    and     x4, x20, #3
13:
    cbz     x4, 14f
    ldr     s0, [x5]
    fmul    s0, s0, s5
    str     s0, [x5], #4
    subs    x4, x4, #1
    b.ne    13b
14:
    ldp     x19, x20, [sp], #16
    ldp     x29, x30, [sp], #16
    ret
    .size asm_softmax_neon, . - asm_softmax_neon



    .end