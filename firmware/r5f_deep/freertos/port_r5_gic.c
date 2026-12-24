/* SPDX-License-Identifier: MIT */
/*
 * Minimal standalone ARM_CR5 FreeRTOS V10.6.1 port glue + PL390 GIC driver.
 * Avoids heavy Xilinx xscugic/xttcps BSP dependencies so the entire RTOS fits in 64K ATCM + 60K BTCM!
 */
#include "FreeRTOS.h"
#include "task.h"
#include "k26c_bench_regs.h"

/* Required globals referenced by portASM.S */
__attribute__((used)) const uint32_t ulICCIAR = portICCIAR_INTERRUPT_ACKNOWLEDGE_REGISTER_ADDRESS;
__attribute__((used)) const uint32_t ulICCEOIR = portICCEOIR_END_OF_INTERRUPT_REGISTER_ADDRESS;
__attribute__((used)) const uint32_t ulICCPMR = portICCPMR_PRIORITY_MASK_REGISTER_ADDRESS;
__attribute__((used)) const uint32_t ulMaxAPIPriorityMask = (configMAX_API_CALL_INTERRUPT_PRIORITY << portPRIORITY_SHIFT);

volatile uint32_t ulCriticalNesting = 9999UL;
uint32_t ulPortTaskHasFPUContext = pdFALSE;
uint32_t ulPortYieldRequired = pdFALSE;
uint32_t ulPortInterruptNesting = 0UL;

extern void vPortRestoreTaskContext(void);
extern void r5_rtos_pl_isr(void);

static inline void w32(uint32_t a, uint32_t v) { *(volatile uint32_t *)a = v; }
static inline uint32_t r32(uint32_t a) { return *(volatile uint32_t *)a; }

void *memcpy(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    while (n--) *d++ = *s++;
    return dst;
}

void *memset(void *dst, int c, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    uint8_t v = (uint8_t)c;
    while (n--) *d++ = v;
    return dst;
}

int strcmp(const char *a, const char *b) {
    while (*a && (*a == *b)) { a++; b++; }
    return *(const unsigned char *)a - *(const unsigned char *)b;
}

void vApplicationAssertCalled(void) {
    __asm__ volatile("cpsid if" ::: "memory");
    for (;;) { __asm__ volatile("wfi"); }
}

void vPortEnterCritical(void) {
    __asm__ volatile("cpsid i" ::: "memory");
    ulCriticalNesting++;
    __asm__ volatile("dsb\nisb" ::: "memory");
}

void vPortExitCritical(void) {
    if (ulCriticalNesting > 0U) {
        ulCriticalNesting--;
        if (ulCriticalNesting == 0U) {
            w32(portICCPMR_PRIORITY_MASK_REGISTER_ADDRESS, 0xFFU);
            __asm__ volatile("dsb\nisb\ncpsie i" ::: "memory");
        }
    }
}

uint32_t ulPortSetInterruptMask(void) {
    uint32_t old = r32(portICCPMR_PRIORITY_MASK_REGISTER_ADDRESS);
    __asm__ volatile("cpsid i" ::: "memory");
    w32(portICCPMR_PRIORITY_MASK_REGISTER_ADDRESS, ulMaxAPIPriorityMask);
    __asm__ volatile("dsb\nisb\ncpsie i" ::: "memory");
    return old;
}

void vPortClearInterruptMask(uint32_t ulNewMaskValue) {
    __asm__ volatile("cpsid i" ::: "memory");
    w32(portICCPMR_PRIORITY_MASK_REGISTER_ADDRESS, ulNewMaskValue ? ulNewMaskValue : 0xFFU);
    __asm__ volatile("dsb\nisb\ncpsie i" ::: "memory");
}

/* Initial task stack matching portASM.S portRESTORE_CONTEXT layout */
StackType_t *pxPortInitialiseStack(StackType_t *pxTopOfStack, TaskFunction_t pxCode, void *pvParameters) {
    *pxTopOfStack-- = (StackType_t)0;
    *pxTopOfStack-- = (StackType_t)0;
    *pxTopOfStack-- = (StackType_t)0;
    *pxTopOfStack-- = (StackType_t)0x1FU; /* SYS mode, ARM, IRQ/FIQ enabled */
    if (((uint32_t)pxCode & 1U) != 0U) pxTopOfStack[1] |= 0x20U;
    *pxTopOfStack-- = (StackType_t)pxCode;
    *pxTopOfStack-- = (StackType_t)0x14141414UL; /* LR */
    *pxTopOfStack-- = (StackType_t)0x12121212UL; /* R12 */
    *pxTopOfStack-- = (StackType_t)0x11111111UL;
    *pxTopOfStack-- = (StackType_t)0x10101010UL;
    *pxTopOfStack-- = (StackType_t)0x09090909UL;
    *pxTopOfStack-- = (StackType_t)0x08080808UL;
    *pxTopOfStack-- = (StackType_t)0x07070707UL;
    *pxTopOfStack-- = (StackType_t)0x06060606UL;
    *pxTopOfStack-- = (StackType_t)0x05050505UL;
    *pxTopOfStack-- = (StackType_t)0x04040404UL;
    *pxTopOfStack-- = (StackType_t)0x03030303UL;
    *pxTopOfStack-- = (StackType_t)0x02020202UL;
    *pxTopOfStack-- = (StackType_t)0x01010101UL;
    *pxTopOfStack-- = (StackType_t)pvParameters;  /* R0 */
    *pxTopOfStack-- = (StackType_t)0U;           /* critical nesting */

    /* configUSE_TASK_FPU_SUPPORT == 2: full VFPv3-D16 context (D0-D15 + FPSCR) */
    for (int i = 0; i < 33; ++i) *pxTopOfStack-- = (StackType_t)0U;
    *pxTopOfStack = (StackType_t)pdTRUE;
    ulPortTaskHasFPUContext = pdTRUE;
    return pxTopOfStack;
}

void vSetupTickInterrupt(void) {
    /* Configure PL390 GIC for SPI 90 (GIC ID 122) — driven by TB_IRQ(1) */
    const uint32_t irq = K26C_RPU_IRQ_PL_ID;
    const uint32_t bank_off = (irq >> 5) * 4U;
    const uint32_t bit_m = 1U << (irq & 31U);
    w32(K26C_RPU_GICD_BASE + 0x000U, 0U);
    w32(K26C_RPU_GICC_BASE + 0x000U, 0U);

    /* Clear any stuck PL390 active/pending state left by a remoteproc reset mid-ISR */
    w32(K26C_RPU_GICD_BASE + 0x380U + bank_off, bit_m); /* GICD_ICACTIVER */
    w32(K26C_RPU_GICD_BASE + 0x280U + bank_off, bit_m); /* GICD_ICPENDR */
    w32(K26C_RPU_GICC_BASE + 0x000U, 0x01U);
    w32(K26C_RPU_GICC_BASE + 0x010U, irq);
    for (int d = 0; d < 8; ++d) {
        uint32_t iar = r32(K26C_RPU_GICC_BASE + 0x00CU);
        if ((iar & 0x3FFU) >= 1020U) break;
        w32(K26C_RPU_GICC_BASE + 0x010U, iar);
    }
    w32(K26C_RPU_GICC_BASE + 0x000U, 0U);
    __asm__ volatile("dsb\nisb" ::: "memory");

    uint32_t icfgr_a = K26C_RPU_GICD_BASE + 0xC00U + ((irq >> 4) * 4U);
    uint32_t icfgr_s = (irq & 15U) * 2U;
    w32(icfgr_a, r32(icfgr_a) & ~(3U << icfgr_s)); /* level high */

    uint32_t ipr_a = K26C_RPU_GICD_BASE + 0x400U + (irq & ~3U);
    uint32_t ipr_s = (irq & 3U) * 8U;
    uint32_t prio = (configMAX_API_CALL_INTERRUPT_PRIORITY + 2U) << portPRIORITY_SHIFT;
    w32(ipr_a, (r32(ipr_a) & ~(0xFFU << ipr_s)) | (prio << ipr_s));

    uint32_t itr_a = K26C_RPU_GICD_BASE + 0x800U + (irq & ~3U);
    uint32_t itr_s = (irq & 3U) * 8U;
    w32(itr_a, (r32(itr_a) & ~(0xFFU << itr_s)) | (0x01U << itr_s));

    /* Explicitly keep SPI 90 (ID 122) in Group 0 (ICDISR=0) for PL390 IRQ routing */
    uint32_t grp_a = K26C_RPU_GICD_BASE + 0x080U + bank_off;
    w32(grp_a, r32(grp_a) & ~bit_m);

    w32(K26C_RPU_GICD_BASE + 0x100U + bank_off, bit_m);
    w32(K26C_RPU_GICC_BASE + 0x004U, 0xFFU);
    w32(K26C_RPU_GICC_BASE + 0x000U, 0x01U);
    w32(K26C_RPU_GICD_BASE + 0x000U, 0x01U);
    __asm__ volatile("dsb\nisb" ::: "memory");
}

void vClearTickInterrupt(void) {
    w32(K26C_LPD_TB_BASE + TB_IRQ_ACK(1), 1U);
}

void vApplicationIRQHandler(uint32_t ulICCIAR) {
    uint32_t id = ulICCIAR & 0x3FFU;
    if (id == K26C_RPU_IRQ_PL_ID) {
        r5_rtos_pl_isr();
    }
}

BaseType_t xPortStartScheduler(void) {
    ulPortInterruptNesting = 0UL;
    ulCriticalNesting = 0UL;
    configSETUP_TICK_INTERRUPT();
    vPortRestoreTaskContext();
    return pdFALSE;
}

void vPortEndScheduler(void) { }

void vPortValidateInterruptPriority(void) { }
