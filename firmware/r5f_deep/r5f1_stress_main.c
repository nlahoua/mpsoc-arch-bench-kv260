/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
/*
 * Split R5F_1 LPD Bus-Contention Stress Firmware (runs concurrently with R5F_0)
 * Controlled via BTCM mailbox @ 0xFFEBF000 (local 0x0002F000).
 */
#include "r5f_deep_shm.h"
#include "k26c_bench_regs.h"

extern uint32_t r5d_read_ccnt(void);

__attribute__((section(".k26c_r5f_mbox")))
static R5fDeepMbox g_mbox;

static volatile uint32_t g_btcm_scratch[1024] __attribute__((aligned(64)));

void r5d_irq_handler_c(void) { }

int main(void) {
    g_mbox.magic = R5D_MAGIC;
    g_mbox.version = R5D_VERSION;
    g_mbox.role = 1U; /* split1 stress */
    g_mbox.rpu_glbl_cntl = 0U; /* avoid NS read of 0xFF9A0000 */
    g_mbox.stress_en = 0U;
    g_mbox.stress_mode = 0U;
    g_mbox.stress_ops = 0U;
    g_mbox.heartbeat = 1U;

    uint32_t acc = 0U;
    uint32_t idx = 0U;
    for (;;) {
        g_mbox.ccnt = r5d_read_ccnt();
        if (g_mbox.stress_en) {
            uint32_t m = g_mbox.stress_mode;
            for (uint32_t i = 0; i < 64U; ++i) {
                if (m == 0U && g_mbox.pl_probe_req) {
                    acc ^= *(volatile uint32_t *)(K26C_LPD_TB_BASE + TB_REG_SCRATCH);
                } else if (m == 1U && g_mbox.pl_probe_req) {
                    acc ^= *(volatile uint32_t *)(K26C_LPD_IPC_BASE + 0x2000U + ((idx++ & 63U) * 4U));
                } else if (m == 3U) {
                    volatile uint32_t *ocm_s = (volatile uint32_t *)(R5D_OCM_BASE + 0x7000U);
                    ocm_s[idx & 1023U] = acc + i;
                    acc ^= ocm_s[(idx + 13U) & 1023U];
                    idx++;
                } else {
                    g_btcm_scratch[idx & 1023U] = acc + i;
                    acc ^= g_btcm_scratch[(idx + 7U) & 1023U];
                    idx++;
                }
            }
            g_mbox.stress_ops += 64U;
            g_mbox.checksum = acc;
        } else {
            g_mbox.heartbeat++;
            for (volatile uint32_t d = 0; d < 20000U; ++d) { }
        }
    }
}
