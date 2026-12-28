/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
/* Cortex-R5F_0 FreeRTOS V10.6.1 Startup (wires SWI->FreeRTOS_SWI_Handler & IRQ->FreeRTOS_IRQ_Handler) */
    .syntax unified
    .cpu cortex-r5
    .arm

    .extern FreeRTOS_SWI_Handler
    .extern FreeRTOS_IRQ_Handler

    .section .vectors, "ax"
    .global _boot
_boot:
    ldr pc, =_reset_handler
    ldr pc, =_halt
    ldr pc, =FreeRTOS_SWI_Handler
    ldr pc, =_halt
    ldr pc, =_halt
    nop
    ldr pc, =FreeRTOS_IRQ_Handler
    ldr pc, =_halt

    .section .boot, "ax"
_reset_handler:
    cpsid if

    mrc p15, 0, r0, c1, c0, 0
    bic r0, r0, #(1 << 13)      /* V = 0 */
    bic r0, r0, #(1 << 0)       /* M = 0 */
    orr r0, r0, #(1 << 11)      /* Z = 1 branch pred */
    mcr p15, 0, r0, c1, c0, 0
    isb

    /* Enable VFPv3-D16 */
    mrc p15, 0, r0, c1, c0, 2
    orr r0, r0, #(0xF << 20)
    mcr p15, 0, r0, c1, c0, 2
    isb
    mov r0, #(1 << 30)
    vmsr fpexc, r0
    mov r0, #(0x03 << 24)
    vmsr fpscr, r0

    /* MPU regions: 0=BG SO, 1=ATCM 64K, 2=BTCM 64K, 3=HPM0_LPD 128K, 4=GIC 64K, 5=LPD Periph 16M */
    mov r0, #0; mcr p15, 0, r0, c6, c2, 0
    mov r0, #0; mcr p15, 0, r0, c6, c1, 0
    ldr r0, =0x00001300; mcr p15, 0, r0, c6, c1, 4
    mov r0, #0x3F; mcr p15, 0, r0, c6, c1, 2

    mov r0, #1; mcr p15, 0, r0, c6, c2, 0
    mov r0, #0; mcr p15, 0, r0, c6, c1, 0
    ldr r0, =0x00000308; mcr p15, 0, r0, c6, c1, 4
    mov r0, #0x1F; mcr p15, 0, r0, c6, c1, 2

    mov r0, #2; mcr p15, 0, r0, c6, c2, 0
    ldr r0, =0x00020000; mcr p15, 0, r0, c6, c1, 0
    ldr r0, =0x00001308; mcr p15, 0, r0, c6, c1, 4
    mov r0, #0x1F; mcr p15, 0, r0, c6, c1, 2

    mov r0, #3; mcr p15, 0, r0, c6, c2, 0
    ldr r0, =0x80000000; mcr p15, 0, r0, c6, c1, 0
    ldr r0, =0x00001310; mcr p15, 0, r0, c6, c1, 4
    mov r0, #0x21; mcr p15, 0, r0, c6, c1, 2

    mov r0, #4; mcr p15, 0, r0, c6, c2, 0
    ldr r0, =0xF9000000; mcr p15, 0, r0, c6, c1, 0
    ldr r0, =0x00001300; mcr p15, 0, r0, c6, c1, 4
    mov r0, #0x1F; mcr p15, 0, r0, c6, c1, 2

    mov r0, #5; mcr p15, 0, r0, c6, c2, 0
    ldr r0, =0xFF000000; mcr p15, 0, r0, c6, c1, 0
    ldr r0, =0x00001310; mcr p15, 0, r0, c6, c1, 4
    mov r0, #0x2F; mcr p15, 0, r0, c6, c1, 2

    dsb
    mrc p15, 0, r0, c1, c0, 0
    orr r0, r0, #(1 << 0)
    mcr p15, 0, r0, c1, c0, 0
    isb

    /* Initialize IRQ, SVC, and SYS stacks */
    cps #0x12
    ldr sp, =_irq_stack_top
    cps #0x13
    ldr sp, =_svc_stack_top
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
    /* Enable PMU cycle counter */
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

    .global r5f_rtos_read_ccnt
r5f_rtos_read_ccnt:
    mrc p15, 0, r0, c9, c13, 0
    bx lr
