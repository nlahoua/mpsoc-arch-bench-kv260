/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
/*
 * Cortex-R5F Deep Benchmark Startup & Low-Level ARMv7-R Primitives
 *   - 8-region PMSAv7 MPU (ATCM/BTCM up to 128 KB each, OCM, DDR4, LPD PL, IPI, ADMA, GIC)
 *   - VFPv3-D16 FPU (DN=1, FZ=1 deterministic FP32)
 *   - Dynamic L1-I/D cache enable/disable (CCSIDR-based clean+invalidate)
 *   - Zero-stack-frame banked-register FIQ handler (r8-r12_fiq)
 *   - Simulated FreeRTOS-style context switch (r4-r11 + d8-d15 VFP save/restore)
 *   - ECC write-width penalty primitive (STRB / STRH / STR / STRD)
 */
    .syntax unified
    .cpu cortex-r5
    .arm

    .section .vectors, "ax"
    .global _boot
_boot:
    ldr pc, =_reset_handler
    ldr pc, =_undef_handler
    ldr pc, =_svc_handler
    ldr pc, =_pabt_handler
    ldr pc, =_dabt_handler
    nop
    ldr pc, =_irq_handler
    ldr pc, =_fiq_handler

    .section .boot, "ax"
_reset_handler:
    cpsid if

    mrc p15, 0, r0, c1, c0, 0
    bic r0, r0, #(1 << 13)      /* V = 0 (low vectors @ ATCM 0x0) */
    bic r0, r0, #(1 << 0)       /* M = 0 (MPU off during setup) */
    bic r0, r0, #(1 << 2)       /* C = 0 (D-cache off) */
    bic r0, r0, #(1 << 12)      /* I = 0 (I-cache off) */
    orr r0, r0, #(1 << 11)      /* Z = 1 (branch prediction on) */
    mcr p15, 0, r0, c1, c0, 0
    isb

    /* Enable VFPv3-D16 */
    mrc p15, 0, r0, c1, c0, 2
    orr r0, r0, #(0xF << 20)
    mcr p15, 0, r0, c1, c0, 2
    isb
    mov r0, #(1 << 30)
    vmsr fpexc, r0
    mov r0, #(0x03 << 24)       /* DN=1, FZ=1 */
    vmsr fpscr, r0

    /* Invalidate I-cache and D-cache before MPU enable */
    mov r0, #0
    mcr p15, 0, r0, c7, c5, 0   /* ICIALLU */
    mcr p15, 0, r0, c15, c5, 0  /* Cortex-R5 invalidate entire D-cache */
    dsb
    isb

    /* Region 0: 4 GB background — Strongly-Ordered, RW, XN */
    mov r0, #0
    mcr p15, 0, r0, c6, c2, 0
    mov r0, #0x00000000
    mcr p15, 0, r0, c6, c1, 0
    ldr r0, =0x00001300
    mcr p15, 0, r0, c6, c1, 4
    mov r0, #0x3F
    mcr p15, 0, r0, c6, c1, 2

    /* Region 1: ATCM 0x00000000, 128 KB (covers Split 64K & Lockstep 128K) — Normal NC, RW, X */
    mov r0, #1
    mcr p15, 0, r0, c6, c2, 0
    mov r0, #0x00000000
    mcr p15, 0, r0, c6, c1, 0
    ldr r0, =0x00000308
    mcr p15, 0, r0, c6, c1, 4
    mov r0, #0x21               /* (16 << 1) | 1 = 128 KB */
    mcr p15, 0, r0, c6, c1, 2

    /* Region 2: BTCM 0x00020000, 128 KB (covers Split 64K & Lockstep 128K) — Normal NC, RW, XN */
    mov r0, #2
    mcr p15, 0, r0, c6, c2, 0
    ldr r0, =0x00020000
    mcr p15, 0, r0, c6, c1, 0
    ldr r0, =0x00001308
    mcr p15, 0, r0, c6, c1, 4
    mov r0, #0x21               /* 128 KB */
    mcr p15, 0, r0, c6, c1, 2

    /* Region 3: PL M_AXI_HPM0_LPD 0x80000000, 128 KB — Device, RW, XN */
    mov r0, #3
    mcr p15, 0, r0, c6, c2, 0
    ldr r0, =0x80000000
    mcr p15, 0, r0, c6, c1, 0
    ldr r0, =0x00001310
    mcr p15, 0, r0, c6, c1, 4
    mov r0, #0x21
    mcr p15, 0, r0, c6, c1, 2

    /* Region 4: RPU GIC PL390 0xF9000000, 64 KB — Strongly-Ordered, RW, XN */
    mov r0, #4
    mcr p15, 0, r0, c6, c2, 0
    ldr r0, =0xF9000000
    mcr p15, 0, r0, c6, c1, 0
    ldr r0, =0x00001300
    mcr p15, 0, r0, c6, c1, 4
    mov r0, #0x1F
    mcr p15, 0, r0, c6, c1, 2

    /* Region 5: DDR4 0x40000000, 1 GB — default Normal NC (reconfigured at runtime for WB L1 tests) */
    mov r0, #5
    mcr p15, 0, r0, c6, c2, 0
    ldr r0, =0x40000000
    mcr p15, 0, r0, c6, c1, 0
    ldr r0, =0x00001308         /* TEX=001, C=0, B=0 (Normal NC) */
    mcr p15, 0, r0, c6, c1, 4
    mov r0, #0x3B               /* 1 GB */
    mcr p15, 0, r0, c6, c1, 2

    /* Region 6: OCM safe slice 0xFFFE0000, 32 KB — default Normal NC (reconfigured for WB L1) */
    mov r0, #6
    mcr p15, 0, r0, c6, c2, 0
    ldr r0, =0xFFFE0000
    mcr p15, 0, r0, c6, c1, 0
    ldr r0, =0x00001308
    mcr p15, 0, r0, c6, c1, 4
    mov r0, #0x1D               /* (14 << 1) | 1 = 32 KB */
    mcr p15, 0, r0, c6, c1, 2

    /* Region 7: LPD Peripherals 0xFF000000, 16 MB (covers IPI 0xFF310000, ADMA 0xFFA80000, RPU_GLBL 0xFF9A0000) — Device, RW, XN */
    mov r0, #7
    mcr p15, 0, r0, c6, c2, 0
    ldr r0, =0xFF000000
    mcr p15, 0, r0, c6, c1, 0
    ldr r0, =0x00001310
    mcr p15, 0, r0, c6, c1, 4
    mov r0, #0x2F               /* (23 << 1) | 1 = 16 MB */
    mcr p15, 0, r0, c6, c1, 2

    /* Enable MPU */
    dsb
    mrc p15, 0, r0, c1, c0, 0
    orr r0, r0, #(1 << 0)
    mcr p15, 0, r0, c1, c0, 0
    isb

    /* Initialize FIQ, IRQ, and SYS stacks in BTCM */
    cps #0x11
    ldr sp, =_fiq_stack_top
    cps #0x12
    ldr sp, =_irq_stack_top
    cps #0x1F
    ldr sp, =_stack_top

    /* Zero .bss */
    ldr r0, =_sbss
    ldr r1, =_ebss
    mov r2, #0
1:
    cmp r0, r1
    bge 2f
    str r2, [r0], #4
    b 1b
2:
    /* Enable PMU cycle counter (PMCR.E=1, PMCR.C=1, PMCNTENSET.C=1) */
    mrc p15, 0, r0, c9, c12, 0
    orr r0, r0, #0x05
    mcr p15, 0, r0, c9, c12, 0
    mov r0, #(1 << 31)
    mcr p15, 0, r0, c9, c12, 1
    isb

    bl main

_halt:
    wfi
    b _halt

_undef_handler:
_svc_handler:
_pabt_handler:
_dabt_handler:
    b _halt

/* ---------------------------------------------------------------------------
 * Interrupt & Control Primitives
 * --------------------------------------------------------------------------- */
    .global r5d_enable_irq
r5d_enable_irq:
    cpsie i
    bx lr

    .global r5d_disable_irq
r5d_disable_irq:
    cpsid i
    bx lr

    .global r5d_enable_fiq
r5d_enable_fiq:
    cpsie f
    bx lr

    .global r5d_disable_fiq
r5d_disable_fiq:
    cpsid f
    bx lr

    .global r5d_wfi
r5d_wfi:
    dsb
    wfi
    bx lr

    .global r5d_read_ccnt
r5d_read_ccnt:
    mrc p15, 0, r0, c9, c13, 0
    bx lr

/* Configure MPU Region R0=idx, R1=base, R2=size_en, R3=racr (attr) */
    .global r5d_mpu_cfg_region
r5d_mpu_cfg_region:
    dsb
    mcr p15, 0, r0, c6, c2, 0
    mcr p15, 0, r1, c6, c1, 0
    mcr p15, 0, r3, c6, c1, 4
    mcr p15, 0, r2, c6, c1, 2
    dsb
    isb
    bx lr

/* Clean & invalidate entire Cortex-R5 D-cache via CCSIDR (set/way) */
    .global r5d_dcache_clean_inval_all
r5d_dcache_clean_inval_all:
    push {r4-r7, lr}
    dsb
    mov r0, #0
    mcr p15, 2, r0, c0, c0, 0   /* CSSELR = L1 D-cache */
    isb
    mrc p15, 1, r1, c0, c0, 0   /* CCSIDR */
    ubfx r2, r1, #3, #10        /* ways - 1 (3 on R5) */
    ubfx r3, r1, #13, #15       /* sets - 1 */
    and  r4, r1, #7             /* line_size_log2 - 4 */
    add  r4, r4, #4             /* line_shift (5 = 32B) */
    clz  r5, r2                 /* way_shift (30 on 4-way) */
    mov  r6, #0                 /* way = 0 */
1:
    mov  r7, #0                 /* set = 0 */
2:
    lsl  r0, r6, r5
    orr  r0, r0, r7, lsl r4
    mcr  p15, 0, r0, c7, c14, 2 /* DCCISW */
    add  r7, r7, #1
    cmp  r7, r3
    ble  2b
    add  r6, r6, #1
    cmp  r6, r2
    ble  1b
    dsb
    isb
    pop {r4-r7, pc}

/* Enable (r0 != 0) or disable (r0 == 0) L1 I-cache & D-cache safely */
    .global r5d_set_l1_caches
r5d_set_l1_caches:
    push {r4, lr}
    mov  r4, r0
    bl   r5d_dcache_clean_inval_all
    mov  r0, #0
    mcr  p15, 0, r0, c7, c5, 0  /* ICIALLU */
    mrc  p15, 0, r1, c1, c0, 0
    cmp  r4, #0
    beq  1f
    orr  r1, r1, #(1 << 2)      /* C = 1 */
    orr  r1, r1, #(1 << 12)     /* I = 1 */
    b    2f
1:
    bic  r1, r1, #(1 << 2)      /* C = 0 */
    bic  r1, r1, #(1 << 12)     /* I = 0 */
2:
    mcr  p15, 0, r1, c1, c0, 0
    dsb
    isb
    pop  {r4, pc}

/* ---------------------------------------------------------------------------
 * Pre-load banked FIQ registers (r8_fiq..r13_fiq) for TRUE ZERO-PUSH FIQ!
 *   r0 = K26C_LPD_TB_BASE + TB_IRQ_ACK(1)  (LAST_LAT is at +4)
 *   r1 = K26C_RPU_GICC_BASE
 *   r2 = pointer to g_fiq_state struct in BTCM (stored in banked sp_fiq = r13_fiq!):
 *        [0] count, [4] target, [8] min, [12] max, [16] sum_lo, [20] sum_hi,
 *        [24] entry_temp, [28] entry_max, [32] entry_sum_lo, [36] entry_sum_hi,
 *        [40..295] hist[64] (uint32_t, shift=1 -> 2 PL cyc / bin = 10 ns)
 * --------------------------------------------------------------------------- */
    .global r5d_prep_fiq_banked
r5d_prep_fiq_banked:
    cps  #0x11                  /* Switch to FIQ mode */
    mov  r8, r0                 /* r8_fiq  = TB_IRQ_ACK(1) addr (+4 = LAST_LAT) */
    mov  r9, r1                 /* r9_fiq  = GICC_BASE */
    mov  sp, r2                 /* sp_fiq  = &g_fiq_state (ZERO stack push!) */
    mov  r10, #0                /* scratch */
    mov  r11, #0                /* scratch */
    mov  r12, #0                /* scratch */
    msr  cpsr_c, #0xDF          /* Back to SYS mode, IRQ+FIQ masked */
    bx   lr

/* TRUE ZERO-PUSH banked-register FIQ handler: zero memory stack pushes/pops! */
_fiq_handler:
    sub  lr, lr, #4
    mrc  p15, 0, r12, c9, c13, 0        /* r12 = t0 */
    ldr  r10, [r9, #0x0C]               /* r10 = GICC_IAR */
    mov  r11, #1
    str  r11, [r8, #0]                  /* TB_IRQ_ACK(1) = 1 */
    ldr  r11, [r8, #4]                  /* r11 = pl_lat */
    str  r10, [r9, #0x10]               /* GICC_EOIR = iar */
    mrc  p15, 0, r10, c9, c13, 0        /* r10 = t1 */
    sub  r10, r10, r12                  /* r10 = entry_to_ack_cyc */

    /* Record stats directly via sp_fiq (&g_fiq_st) — ZERO push/pop! */
    ldr  r12, [sp, #0]                  /* count */
    str  r10, [sp, #24]                 /* temp save entry_cyc */
    ldr  r10, [sp, #4]                  /* target */
    cmp  r12, r10
    bhs  fiq_done
    add  r12, r12, #1
    str  r12, [sp, #0]

    /* pl_lat min / max / sum64 */
    ldr  r10, [sp, #8]
    cmp  r11, r10
    strlo r11, [sp, #8]
    ldr  r10, [sp, #12]
    cmp  r11, r10
    strhi r11, [sp, #12]
    ldr  r10, [sp, #16]
    ldr  r12, [sp, #20]
    adds r10, r10, r11
    adc  r12, r12, #0
    str  r10, [sp, #16]
    str  r12, [sp, #20]

    /* 64-bin histogram (shift=1 -> 2 PL cyc/bin = 10 ns) at offset 40 */
    lsr  r11, r11, #1
    cmp  r11, #63
    movhi r11, #63
    add  r10, sp, #40
    ldr  r12, [r10, r11, lsl #2]
    add  r12, r12, #1
    str  r12, [r10, r11, lsl #2]

    /* entry_cyc max/sum64 update from saved temp */
    ldr  r11, [sp, #24]
    ldr  r10, [sp, #28]
    cmp  r11, r10
    strhi r11, [sp, #28]
    ldr  r10, [sp, #32]
    ldr  r12, [sp, #36]
    adds r10, r10, r11
    adc  r12, r12, #0
    str  r10, [sp, #32]
    str  r12, [sp, #36]

fiq_done:
    movs pc, lr

/* Standard C-dispatched IRQ handler (for IRQ vs FIQ apples-to-apples comparison) */
_irq_handler:
    sub  lr, lr, #4
    srsdb sp!, #0x12
    push {r0-r3, r12, lr}
    vpush {d0-d7}
    vmrs r0, fpscr
    push {r0}
    bl   r5d_irq_handler_c
    pop  {r0}
    vmsr fpscr, r0
    vpop {d0-d7}
    pop  {r0-r3, r12, lr}
    rfeia sp!

/* ---------------------------------------------------------------------------
 * Simulated FreeRTOS-style task context switch (r4-r11 + d8-d15 VFPv3-D16)
 *   r0 = iters, r1 = tcb_a_sp_ptr (128B aligned scratch), r2 = tcb_b_sp_ptr
 *   Returns elapsed PMCCNTR cycles in r0.
 * --------------------------------------------------------------------------- */
    .global r5d_rtos_ctx_switch_bench
r5d_rtos_ctx_switch_bench:
    push {r4-r12, lr}
    vpush {d8-d15}
    mov  r12, r0
    mov  r4, sp
    mrc  p15, 0, r5, c9, c13, 0         /* t0 */
1:
    /* Save Task A context to tcb_a buffer [r1] */
    add  r3, r1, #0
    stmia r3!, {r4-r11}
    vstmia r3!, {d8-d15}
    /* Restore Task B context from tcb_b buffer [r2] */
    add  r3, r2, #0
    ldmia r3!, {r4-r11}
    vldmia r3!, {d8-d15}
    subs r12, r12, #1
    bne  1b
    mrc  p15, 0, r0, c9, c13, 0         /* t1 */
    sub  r0, r0, r5
    vpop {d8-d15}
    pop  {r4-r12, pc}

/* ---------------------------------------------------------------------------
 * BTCM ECC Write-Width Penalty Benchmark (measures read-modify-write cost)
 *   r0 = buffer addr in BTCM, r1 = bytes (multiple of 64), r2 = mode:
 *        0 = 8-bit STRB, 1 = 16-bit STRH, 2 = 32-bit STR, 3 = 64-bit STRD
 *   Returns elapsed PMCCNTR cycles in r0.
 * --------------------------------------------------------------------------- */
    .global r5d_tcm_ecc_write_bench
r5d_tcm_ecc_write_bench:
    push {r4-r7, lr}
    add  r3, r0, r1                     /* end */
    mov  r4, #0x5A
    mov  r5, #0xA55A
    ldr  r6, =0x5A5AA5A5
    ldr  r7, =0xA5A55A5A
    mrc  p15, 0, lr, c9, c13, 0         /* t0 */
    cmp  r2, #0
    beq  ecc_b
    cmp  r2, #1
    beq  ecc_h
    cmp  r2, #2
    beq  ecc_w
ecc_d:
    strd r6, r7, [r0], #8
    cmp  r0, r3
    blo  ecc_d
    b    ecc_end
ecc_w:
    str  r6, [r0], #4
    cmp  r0, r3
    blo  ecc_w
    b    ecc_end
ecc_h:
    strh r5, [r0], #2
    cmp  r0, r3
    blo  ecc_h
    b    ecc_end
ecc_b:
    strb r4, [r0], #1
    cmp  r0, r3
    blo  ecc_b
ecc_end:
    dsb
    mrc  p15, 0, r0, c9, c13, 0         /* t1 */
    sub  r0, r0, lr
    pop  {r4-r7, pc}
