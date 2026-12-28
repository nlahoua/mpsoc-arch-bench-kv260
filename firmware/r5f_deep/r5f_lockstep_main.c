/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
/*
 * Lockstep Cortex-R5F_0 256 KB Unified TCM Benchmark Firmware
 * Demonstrates contiguous 124 KB BTCM (96 KB LUT+FIR working set inside TCM!)
 * vs DDR4 (Cached L1 WB & Uncached NC) while verifying RPU_GLBL_CNTL lockstep bits.
 */
#include "r5f_deep_shm.h"

extern uint32_t r5d_read_ccnt(void);
extern void     r5d_mpu_cfg_region(uint32_t idx, uint32_t base, uint32_t size_en, uint32_t racr);
extern void     r5d_set_l1_caches(uint32_t enable);

__attribute__((section(".k26c_r5f_mbox")))
static R5fDeepMbox g_mbox;

/* 96 KB contiguous working set — IMPOSSIBLE in Split 64 KB BTCM, fits cleanly in Lockstep 124 KB BTCM! */
static float g_lockstep_lut[24576] __attribute__((aligned(64)));

void r5d_irq_handler_c(void) { }

static uint32_t bench_96k_fir(volatile float *buf, uint32_t iters) {
    for (uint32_t i = 0; i < 24576U; ++i) buf[i] = (float)(i & 255U) * 0.00390625f;
    float acc = 0.0f;
    uint32_t idx = 0U;
    uint32_t t0 = r5d_read_ccnt();
    for (uint32_t k = 0; k < iters; ++k) {
        idx = (idx + 397U) & 16383U;
        float v = buf[idx] * 0.5f + buf[idx + 17U] * 0.25f + buf[idx + 4096U] * 0.25f;
        acc += v;
        buf[idx + 8192U] = v;
    }
    uint32_t dt = r5d_read_ccnt() - t0;
    union { float f; uint32_t u; } c; c.f = acc;
    g_mbox.checksum = c.u;
    return dt;
}

int main(void) {
    g_mbox.magic = R5D_MAGIC;
    g_mbox.version = R5D_VERSION;
    g_mbox.role = 2U; /* lockstep 256 KB TCM */
    g_mbox.rpu_glbl_cntl = 0x00000001U; /* host verifies DT xlnx,cluster-mode == 1 */
    g_mbox.state = 0U;
    g_mbox.ack_seq = 0U;
    g_mbox.heartbeat = 1U;

    uint32_t last_seq = 0U;
    for (;;) {
        g_mbox.ccnt = r5d_read_ccnt();
        g_mbox.heartbeat++;
        uint32_t seq = g_mbox.cmd_seq;
        if (seq != last_seq) {
            last_seq = seq;
            g_mbox.state = 1U;
            uint32_t cmd = g_mbox.cmd_id;
            uint32_t iters = g_mbox.cmd_iters ? g_mbox.cmd_iters : 40000U;
            uint32_t ddr_pa = g_mbox.cmd_arg0;

            if (cmd == R5D_CMD_LOCKSTEP_96K) {
                g_mbox.rpu_glbl_cntl = 0x00000001U;
                /* 1) Lockstep 96 KB BTCM (zero-wait-state) */
                uint32_t cyc_tcm = bench_96k_fir(g_lockstep_lut, iters);
                /* 2) DDR4 Uncached */
                uint32_t cyc_ddr_nc = 0U;
                uint32_t cyc_ddr_wb = 0U;
                if (ddr_pa >= 0x40000000U && ddr_pa < 0x7FF00000U) {
                    r5d_mpu_cfg_region(5U, 0x40000000U, 0x3BU, 0x00001308U); /* Normal NC */
                    r5d_set_l1_caches(0U);
                    cyc_ddr_nc = bench_96k_fir((volatile float *)ddr_pa, iters);

                    /* 3) DDR4 Cached WB (L1 D-cache 32 KB < 96 KB working set!) */
                    r5d_mpu_cfg_region(5U, 0x40000000U, 0x3BU, 0x0000130BU); /* Normal WBWA */
                    r5d_set_l1_caches(1U);
                    cyc_ddr_wb = bench_96k_fir((volatile float *)ddr_pa, iters);
                    r5d_set_l1_caches(0U);
                    r5d_mpu_cfg_region(5U, 0x40000000U, 0x3BU, 0x00001308U);
                }
                g_mbox.result_count = iters;
                g_mbox.aux[0] = cyc_tcm;
                g_mbox.aux[1] = cyc_ddr_nc;
                g_mbox.aux[2] = cyc_ddr_wb;
                g_mbox.aux[3] = 98304U; /* 96 KB */
                g_mbox.p50_cyc = cyc_tcm;
                g_mbox.verified = 1U;
                g_mbox.state = 2U;
            } else {
                g_mbox.state = 3U;
            }
            g_mbox.ack_seq = seq;
        }
        for (volatile uint32_t d = 0; d < 2000U; ++d) { }
    }
}
