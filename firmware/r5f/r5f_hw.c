/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#include "r5f_hw.h"
#include "k26c_bench_regs.h"
#include <stddef.h>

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

void r5f_gic_init_pl_irq(void) {
    const uint32_t irq = K26C_RPU_IRQ_PL_ID; /* 122 = SPI 90 */
    const uint32_t reg_idx = irq >> 5;
    const uint32_t bit_pos = irq & 31U;

    r5f_mmio_w32(K26C_RPU_GICD_BASE + 0x000U, 0U);
    r5f_mmio_w32(K26C_RPU_GICC_BASE + 0x000U, 0U);

    /* Clear any stuck PL390 active/pending state left by a remoteproc reset mid-ISR */
    r5f_mmio_w32(K26C_RPU_GICD_BASE + 0x380U + (reg_idx * 4U), (1U << bit_pos)); /* GICD_ICACTIVER */
    r5f_mmio_w32(K26C_RPU_GICD_BASE + 0x280U + (reg_idx * 4U), (1U << bit_pos)); /* GICD_ICPENDR */
    r5f_mmio_w32(K26C_RPU_GICC_BASE + 0x000U, 1U);
    r5f_mmio_w32(K26C_RPU_GICC_BASE + 0x010U, irq);
    for (int d = 0; d < 8; ++d) {
        uint32_t iar = r5f_mmio_r32(K26C_RPU_GICC_BASE + 0x00CU);
        if ((iar & 0x3FFU) >= 1020U) break;
        r5f_mmio_w32(K26C_RPU_GICC_BASE + 0x010U, iar);
    }
    r5f_mmio_w32(K26C_RPU_GICC_BASE + 0x000U, 0U);
    r5f_dsb();

    /* Level-sensitive active high */
    uint32_t icfgr_addr = K26C_RPU_GICD_BASE + 0xC00U + ((irq >> 4) * 4U);
    uint32_t icfgr_shift = (irq & 15U) * 2U;
    uint32_t icfgr = r5f_mmio_r32(icfgr_addr);
    icfgr &= ~(3U << icfgr_shift);
    r5f_mmio_w32(icfgr_addr, icfgr);

    /* Highest priority 0x10 */
    uint32_t ipr_addr = K26C_RPU_GICD_BASE + 0x400U + (irq & ~3U);
    uint32_t ipr_shift = (irq & 3U) * 8U;
    uint32_t ipr = r5f_mmio_r32(ipr_addr);
    ipr = (ipr & ~(0xFFU << ipr_shift)) | (0x10U << ipr_shift);
    r5f_mmio_w32(ipr_addr, ipr);

    /* Target R5F_0 */
    uint32_t itr_addr = K26C_RPU_GICD_BASE + 0x800U + (irq & ~3U);
    uint32_t itr_shift = (irq & 3U) * 8U;
    uint32_t itr = r5f_mmio_r32(itr_addr);
    itr = (itr & ~(0xFFU << itr_shift)) | (0x01U << itr_shift);
    r5f_mmio_w32(itr_addr, itr);

    /* Explicitly keep SPI 90 (ID 122) in Group 0 (ICDISR=0) for PL390 IRQ routing */
    uint32_t grp_a = K26C_RPU_GICD_BASE + 0x080U + (reg_idx * 4U);
    r5f_mmio_w32(grp_a, r5f_mmio_r32(grp_a) & ~(1U << bit_pos));

    r5f_mmio_w32(K26C_RPU_GICD_BASE + 0x100U + (reg_idx * 4U), (1U << bit_pos));
    r5f_mmio_w32(K26C_RPU_GICC_BASE + 0x004U, 0xFFU);
    r5f_mmio_w32(K26C_RPU_GICC_BASE + 0x000U, 1U);
    r5f_mmio_w32(K26C_RPU_GICD_BASE + 0x000U, 1U);
    r5f_dsb();
}

uint32_t r5f_gic_ack(void) {
    return r5f_mmio_r32(K26C_RPU_GICC_BASE + 0x00CU);
}

void r5f_gic_eoi(uint32_t iar) {
    r5f_mmio_w32(K26C_RPU_GICC_BASE + 0x010U, iar);
}
