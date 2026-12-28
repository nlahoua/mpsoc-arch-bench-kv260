/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#ifndef R5F_HW_H
#define R5F_HW_H

#include <stdint.h>

void     r5f_enable_irq(void);
void     r5f_disable_irq(void);
uint32_t r5f_read_ccnt(void);

static inline uint32_t r5f_mmio_r32(uint32_t addr) {
    return *(volatile uint32_t *)addr;
}

static inline void r5f_mmio_w32(uint32_t addr, uint32_t val) {
    *(volatile uint32_t *)addr = val;
}

static inline void r5f_dmb(void) {
    __asm__ volatile("dmb" ::: "memory");
}

static inline void r5f_dsb(void) {
    __asm__ volatile("dsb" ::: "memory");
}

void     r5f_gic_init_pl_irq(void);
uint32_t r5f_gic_ack(void);
void     r5f_gic_eoi(uint32_t iar);

#endif /* R5F_HW_H */
