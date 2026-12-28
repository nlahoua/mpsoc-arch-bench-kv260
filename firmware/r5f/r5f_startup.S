/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
/*
 * Cortex-R5F_0 Startup: PMSAv7 MPU (ATCM, BTCM, LPD PL, RPU GIC, DDR4 CMA Window),
 * VFPv3-D16 FPU, PMCCNTR cycle counter & FPU-safe IRQ vector.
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
    bic r0, r0, #(1 << 0)       /* M = 0 while configuring MPU */
    orr r0, r0, #(1 << 11)      /* Z = 1 branch prediction */
    mcr p15, 0, r0, c1, c0, 0
    isb

    /* Enable VFPv3-D16 */
    mrc p15, 0, r0, c1, c0, 2
    orr r0, r0, #(0xF << 20)
    mcr p15, 0, r0, c1, c0, 2
    isb
    mov r0, #(1 << 30)
    vmsr fpexc, r0
    mov r0, #(0x03 << 24)       /* DN=1, FZ=1 deterministic FP32 */
    vmsr fpscr, r0

    /* Region 0: 4 GB background — Strongly-Ordered, RW, XN */
    mov r0, #0
    mcr p15, 0, r0, c6, c2, 0
    mov r0, #0x00000000
    mcr p15, 0, r0, c6, c1, 0
    ldr r0, =0x00001300
    mcr p15, 0, r0, c6, c1, 4
    mov r0, #0x3F
    mcr p15, 0, r0, c6, c1, 2

    /* Region 1: ATCM 0x00000000, 64 KB — Normal NC, RW, X */
    mov r0, #1
    mcr p15, 0, r0, c6, c2, 0
    mov r0, #0x00000000
    mcr p15, 0, r0, c6, c1, 0
    ldr r0, =0x00000308
    mcr p15, 0, r0, c6, c1, 4
    mov r0, #0x1F
    mcr p15, 0, r0, c6, c1, 2

    /* Region 2: BTCM 0x00020000, 64 KB — Normal NC, RW, XN */
    mov r0, #2
    mcr p15, 0, r0, c6, c2, 0
    ldr r0, =0x00020000
    mcr p15, 0, r0, c6, c1, 0
    ldr r0, =0x00001308
    mcr p15, 0, r0, c6, c1, 4
    mov r0, #0x1F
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

    /* Region 5: DDR4 Benchmark Window 0x40000000..0x7FFFFFFF (1 GB) — Normal NC, RW, XN
     * (size=29 -> (29<<1)|1 = 0x3B) */
    mov r0, #5
    mcr p15, 0, r0, c6, c2, 0
    ldr r0, =0x40000000
    mcr p15, 0, r0, c6, c1, 0
    ldr r0, =0x00001308
    mcr p15, 0, r0, c6, c1, 4
    mov r0, #0x3B
    mcr p15, 0, r0, c6, c1, 2

    /* Enable MPU */
    dsb
    mrc p15, 0, r0, c1, c0, 0
    orr r0, r0, #(1 << 0)
    mcr p15, 0, r0, c1, c0, 0
    isb

    /* IRQ & SYS stacks in BTCM */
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
_fiq_handler:
    b _halt

    .global r5f_enable_irq
r5f_enable_irq:
    cpsie i
    bx lr

    .global r5f_disable_irq
r5f_disable_irq:
    cpsid i
    bx lr

    .global r5f_read_ccnt
r5f_read_ccnt:
    mrc p15, 0, r0, c9, c13, 0
    bx lr

    .weak r5f_irq_handler_c
_irq_handler:
    sub lr, lr, #4
    stmfd sp!, {r0-r3, r12, lr}
    vmrs r0, fpscr
    stmfd sp!, {r0}
    vpush {d0-d7}
    bl r5f_irq_handler_c
    vpop {d0-d7}
    ldmfd sp!, {r0}
    vmsr fpscr, r0
    ldmfd sp!, {r0-r3, r12, pc}^

r5f_irq_handler_c:
    bx lr
