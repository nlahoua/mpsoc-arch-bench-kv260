/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
/* Hand-optimized AArch64 NEON Assembly (.S) — 16x16 MatVec & 1D 3-Tap Filter */
#if defined(__aarch64__)
    .text
    .align 6

    /* float asm_matvec16_run(const float *A, float *x, float *y, uint32_t iters)
     * x0 = A (16x16 row-major, 16B aligned), x1 = x, x2 = y, w3 = iters */
    .global asm_matvec16_run
    .type asm_matvec16_run, %function
asm_matvec16_run:
    movi    v31.4s, #0
    mov     w10, #100
    movz    w9, #0x3c80, lsl #16 /* IEEE-754 0.015625f */
    fmov    s30, w9
    cbz     w3, .Lmv_done
    mov     w4, w3              /* outer iter counter */
    ld1     {v16.4s, v17.4s, v18.4s, v19.4s}, [x1]
.Lmv_outer:
    mov     x5, x0              /* row ptr */
    mov     x6, x2              /* y ptr */
    mov     w7, #16
.Lmv_row:
    ld1     {v0.4s, v1.4s, v2.4s, v3.4s}, [x5], #64
    fmul    v4.4s, v0.4s, v16.4s
    fmla    v4.4s, v1.4s, v17.4s
    fmla    v4.4s, v2.4s, v18.4s
    fmla    v4.4s, v3.4s, v19.4s
    faddp   v4.4s, v4.4s, v4.4s
    faddp   v4.4s, v4.4s, v4.4s
    st1     {v4.s}[0], [x6], #4
    subs    w7, w7, #1
    bne     .Lmv_row
    ldr     s20, [x2]           /* y[0] */
    fmul    s20, s20, s30
    ins     v16.s[0], v20.s[0]
    ldr     s21, [x2, #60]      /* y[15] */
    fadd    s31, s31, s21
    subs    w4, w4, #1
    bne     .Lmv_outer
.Lmv_done:
    fmov    s0, s31
    ret
    .size asm_matvec16_run, .-asm_matvec16_run

    /* float asm_stream_neon(float *buf, uint32_t len, uint32_t iters)
     * 4-wide vectorized 1D stencil: 0.25*a + 0.5*b + 0.25*c */
    .global asm_stream_neon
    .type asm_stream_neon, %function
asm_stream_neon:
    fmov    v28.4s, #0.25
    fmov    v29.4s, #0.5
    cmp     w1, #6
    blt     .Lstr_ret
    sub     w4, w1, #2          /* count = len - 2 */
.Lstr_iter:
    cbz     w2, .Lstr_ret
    mov     x5, x0
    mov     w6, w4
.Lstr_loop:
    cmp     w6, #4
    blt     .Lstr_tail
    ld1     {v0.4s}, [x5]
    add     x7, x5, #4
    ld1     {v1.4s}, [x7]
    add     x8, x5, #8
    ld1     {v2.4s}, [x8]
    fmul    v3.4s, v0.4s, v28.4s
    fmla    v3.4s, v1.4s, v29.4s
    fmla    v3.4s, v2.4s, v28.4s
    st1     {v3.4s}, [x7]
    add     x5, x5, #16
    sub     w6, w6, #4
    b       .Lstr_loop
.Lstr_tail:
    subs    w2, w2, #1
    b       .Lstr_iter
.Lstr_ret:
    lsr     w9, w1, #1
    ldr     s0, [x0, w9, uxtw #2]
    ret
    .size asm_stream_neon, .-asm_stream_neon
#endif
