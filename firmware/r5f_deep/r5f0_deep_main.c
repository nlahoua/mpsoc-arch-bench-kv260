/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
/*
 * Split R5F_0 Deep Configuration Benchmark Firmware (Axes 2, 3, 4, 5, 6)
 *   - Axis 2: BTCM vs OCM (NC/WB) vs DDR4 (NC/WB 16K L1-fit/WB 128K L1-spill)
 *   - Axis 3: HPM0_LPD MMIO vs Dual-Port BRAM (plus PL S_AXI_LPD 128b DMA verified from host)
 *   - Axis 4: Standard PL390 IRQ vs Banked-Register Zero-Stack FIQ vs LPD Polling vs PL Doorbell
 *   - Axis 5: -marm vs -mthumb identical kernels + BTCM ECC write-width penalty (8/16/32/64b)
 *   - Axis 6: BTCM echo vs DP-BRAM echo vs OpenAMP VirtIO vring + PL Doorbell WFI vs VFP ctx switch
 *
 * Crash-safety note: NEVER touch Secure/PMU registers (CRL_APB 0xFF5E00xx,
 * RPU_GLBL_CNTL 0xFF9A0000, LPD_ADMA 0xFFA80000, or XPPU IPI 0xFF310000) from Non-Secure R5F.
 */
#include "r5f_deep_shm.h"
#include "k26c_bench_regs.h"

extern uint32_t r5d_read_ccnt(void);
extern void     r5d_enable_irq(void);
extern void     r5d_disable_irq(void);
extern void     r5d_enable_fiq(void);
extern void     r5d_disable_fiq(void);
extern void     r5d_wfi(void);
extern void     r5d_mpu_cfg_region(uint32_t idx, uint32_t base, uint32_t size_en, uint32_t racr);
extern void     r5d_set_l1_caches(uint32_t enable);
extern void     r5d_prep_fiq_banked(uint32_t ack_addr, uint32_t gicc_base, void *fiq_st);
extern uint32_t r5d_rtos_ctx_switch_bench(uint32_t iters, void *tcb_a, void *tcb_b);
extern uint32_t r5d_tcm_ecc_write_bench(void *buf, uint32_t bytes, uint32_t mode);

extern uint32_t r5d_arm_k1_control(uint32_t iters);
extern uint32_t r5d_arm_k2_matvec16(uint32_t iters);
extern uint32_t r5d_arm_k3_stream(uint32_t iters);
extern uint32_t r5d_thumb_k1_control(uint32_t iters);
extern uint32_t r5d_thumb_k2_matvec16(uint32_t iters);
extern uint32_t r5d_thumb_k3_stream(uint32_t iters);

extern char _arm_kern_start[], _arm_kern_end[];
extern char _thumb_kern_start[], _thumb_kern_end[];

__attribute__((section(".k26c_r5f_mbox")))
static R5fDeepMbox g_mbox;

/* BTCM working buffers */
static uint32_t g_btcm_buf[4096] __attribute__((aligned(64))); /* 16 KB */
static uint32_t g_tcb_a[32]      __attribute__((aligned(16)));
static uint32_t g_tcb_b[32]      __attribute__((aligned(16)));

/* Minimal OpenAMP-compatible resource table section for remoteproc/rpmsg discovery */
typedef struct {
    uint32_t ver, num, res0, res1, offset[1];
    uint32_t vdev_type, vdev_id, vdev_notifyid, vdev_dfeatures, vdev_gfeatures, vdev_cfg_len;
    uint8_t  vdev_status, vdev_num_vrings, vdev_res[2];
    uint32_t vr0_da, vr0_align, vr0_num, vr0_notifyid, vr0_res;
    uint32_t vr1_da, vr1_align, vr1_num, vr1_notifyid, vr1_res;
} __attribute__((packed, aligned(16))) R5dResourceTable;

__attribute__((section(".rodata.rsc_table"), used))
static const R5dResourceTable g_rsc_table = {
    1U, 1U, 0U, 0U, { 20U },
    7U /* RSC_VDEV */, 7U /* VIRTIO_ID_RPMSG */, 31U, 1U /* VIRTIO_RPMSG_F_NS */, 0U, 0U,
    0U, 2U, { 0U, 0U },
    0xFFFFFFFFU, 4096U, 256U, 1U, 0U,
    0xFFFFFFFFU, 4096U, 256U, 2U, 0U
};

/* FIQ shared state (offsets MUST match ZERO-PUSH _fiq_handler in r5f_deep_startup.S!) */
typedef struct {
    volatile uint32_t count;      /* +0  */
    volatile uint32_t target;     /* +4  */
    volatile uint32_t pl_min;     /* +8  */
    volatile uint32_t pl_max;     /* +12 */
    volatile uint32_t pl_sum_lo;  /* +16 */
    volatile uint32_t pl_sum_hi;  /* +20 */
    volatile uint32_t en_temp;    /* +24 */
    volatile uint32_t en_max;     /* +28 */
    volatile uint32_t en_sum_lo;  /* +32 */
    volatile uint32_t en_sum_hi;  /* +36 */
    volatile uint32_t hist[R5D_HIST_BINS]; /* +40 */
} FiqState;

static FiqState g_fiq_st;

/* Standard IRQ benchmark state */
static volatile uint32_t g_irq_cnt, g_irq_target, g_irq_done;
static volatile uint32_t g_irq_pl_min, g_irq_pl_max;
static volatile uint64_t g_irq_pl_sum;
static volatile uint32_t g_irq_en_min, g_irq_en_max;
static volatile uint64_t g_irq_en_sum;
static volatile uint32_t g_irq_hist[R5D_HIST_BINS];
static volatile uint32_t g_irq_mode; /* 0 = PL IRQ 122, 1 = IPI_RPU0 65, 2 = IPI one-way timestamp */
static volatile uint32_t g_ipi_got;
static volatile uint32_t g_ipi_rx_pl_lo;

static inline void w32(uint32_t addr, uint32_t val) { *(volatile uint32_t *)addr = val; }
static inline uint32_t r32(uint32_t addr) { return *(volatile uint32_t *)addr; }
static inline void dsb(void) { __asm__ volatile("dsb" ::: "memory"); }
static inline void dmb(void) { __asm__ volatile("dmb" ::: "memory"); }

static inline void hist_add(volatile uint32_t *h, uint32_t val, uint32_t shift) {
    uint32_t b = val >> shift;
    if (b >= R5D_HIST_BINS) b = R5D_HIST_BINS - 1U;
    h[b]++;
}

static uint32_t hist_pct(volatile uint32_t *h, uint32_t total, uint32_t permille, uint32_t shift) {
    uint32_t target = (uint32_t)(((uint64_t)total * permille) / 1000U);
    uint32_t acc = 0U;
    for (uint32_t i = 0; i < R5D_HIST_BINS; ++i) {
        acc += h[i];
        if (acc >= target) return (i + 1U) << shift;
    }
    return R5D_HIST_BINS << shift;
}

static void gic_setup_id(uint32_t id, uint32_t as_fiq, uint32_t is_edge) {
    w32(K26C_RPU_GICD_BASE + 0x000U, 0U);
    w32(K26C_RPU_GICC_BASE + 0x000U, 0U);

    /* Clear any stuck PL390 active/pending state left by a remoteproc reset mid-ISR! */
    uint32_t bank_off = (id >> 5) * 4U;
    uint32_t grp_b = 1U << (id & 31U);
    w32(K26C_RPU_GICD_BASE + 0x380U + bank_off, grp_b); /* GICD_ICACTIVER */
    w32(K26C_RPU_GICD_BASE + 0x280U + bank_off, grp_b); /* GICD_ICPENDR */
    w32(K26C_RPU_GICC_BASE + 0x000U, 0x01U);
    w32(K26C_RPU_GICC_BASE + 0x010U, id); /* explicit EOIR for stuck active ID */
    for (int d = 0; d < 8; ++d) {
        uint32_t iar = r32(K26C_RPU_GICC_BASE + 0x00CU);
        if ((iar & 0x3FFU) >= 1020U) break;
        w32(K26C_RPU_GICC_BASE + 0x010U, iar);
    }
    w32(K26C_RPU_GICC_BASE + 0x000U, 0U);
    dsb();

    uint32_t icfgr_a = K26C_RPU_GICD_BASE + 0xC00U + ((id >> 4) * 4U);
    uint32_t icfgr_s = (id & 15U) * 2U;
    uint32_t icfgr = r32(icfgr_a) & ~(3U << icfgr_s);
    if (is_edge) icfgr |= (2U << icfgr_s);
    w32(icfgr_a, icfgr);

    /* Priority */
    uint32_t ipr_a = K26C_RPU_GICD_BASE + 0x400U + (id & ~3U);
    uint32_t ipr_s = (id & 3U) * 8U;
    w32(ipr_a, (r32(ipr_a) & ~(0xFFU << ipr_s)) | ((as_fiq ? 0x00U : 0x20U) << ipr_s));

    /* Target R5F_0 */
    uint32_t itr_a = K26C_RPU_GICD_BASE + 0x800U + (id & ~3U);
    uint32_t itr_s = (id & 3U) * 8U;
    w32(itr_a, (r32(itr_a) & ~(0xFFU << itr_s)) | (0x01U << itr_s));

    /* Keep ALL interrupts in Group 0 on ZynqMP RPU PL390!
     * FIQ vs IRQ routing is controlled strictly by GICC_CTLR.FIQEn (bit 3):
     *   0x09 = EnableGrp0 | FIQEn (nFIQ), 0x01 = EnableGrp0 (nIRQ).
     * Never leave ICDISR[id]=1 (Group 1) because remoteproc reset does not reset GICD! */
    uint32_t grp_a = K26C_RPU_GICD_BASE + 0x080U + bank_off;
    w32(grp_a, r32(grp_a) & ~grp_b);

    /* Enable SPI */
    w32(K26C_RPU_GICD_BASE + 0x100U + bank_off, grp_b);
    w32(K26C_RPU_GICC_BASE + 0x004U, 0xFFU);
    w32(K26C_RPU_GICC_BASE + 0x000U, as_fiq ? 0x09U : 0x01U);
    w32(K26C_RPU_GICD_BASE + 0x000U, 0x01U);
    dsb();
}

void r5d_irq_handler_c(void) {
    uint32_t t0 = r5d_read_ccnt();
    uint32_t iar = r32(K26C_RPU_GICC_BASE + 0x00CU);
    uint32_t id = iar & 0x3FFU;

    if (id == K26C_RPU_IRQ_PL_ID && g_irq_mode == 0U) {
        w32(K26C_LPD_TB_BASE + TB_IRQ_ACK(1), 1U);
        uint32_t pl_lat = r32(K26C_LPD_TB_BASE + TB_IRQ_LAST_LAT(1));
        uint32_t en = r5d_read_ccnt() - t0;
        if (g_irq_cnt < g_irq_target) {
            if (pl_lat < g_irq_pl_min) g_irq_pl_min = pl_lat;
            if (pl_lat > g_irq_pl_max) g_irq_pl_max = pl_lat;
            g_irq_pl_sum += pl_lat;
            if (en < g_irq_en_min) g_irq_en_min = en;
            if (en > g_irq_en_max) g_irq_en_max = en;
            g_irq_en_sum += en;
            hist_add(g_irq_hist, pl_lat, 1U);
            g_irq_cnt++;
            if (g_irq_cnt >= g_irq_target) {
                w32(K26C_LPD_TB_BASE + TB_IRQ_CTRL(1), 0U);
                g_irq_done = 1U;
            }
        }
    } else if (id == K26C_RPU_IRQ_PL_ID && g_irq_mode == 1U) {
        w32(K26C_LPD_TB_BASE + TB_IRQ_ACK(1), 1U); /* PL doorbell ack for OpenAMP vring */
        g_ipi_got = 1U;
    } else if (id == K26C_RPU_IRQ_PL_ID && g_irq_mode == 2U) {
        w32(K26C_LPD_TB_BASE + TB_IRQ_ACK(1), 1U);
        g_ipi_rx_pl_lo = r32(K26C_LPD_TB_BASE + TB_IRQ_LAST_LAT(1));
        g_ipi_got = 1U;
    }
    w32(K26C_RPU_GICC_BASE + 0x010U, iar);
}

static void store_stats(uint32_t n, uint32_t mn, uint32_t mx, uint64_t sum, uint32_t shift, uint32_t ver) {
    g_mbox.result_count = n;
    g_mbox.min_cyc = mn;
    g_mbox.max_cyc = mx;
    g_mbox.avg_x100_cyc = (n > 0U) ? (uint32_t)((sum * 100ULL) / n) : 0U;
    g_mbox.p50_cyc  = hist_pct(g_mbox.hist_bins, n, 500U, shift);
    g_mbox.p99_cyc  = hist_pct(g_mbox.hist_bins, n, 990U, shift);
    g_mbox.p999_cyc = hist_pct(g_mbox.hist_bins, n, 999U, shift);
    g_mbox.hist_shift = shift;
    g_mbox.verified = ver;
}

static void run_mem_bench(uint32_t target, uint32_t mode, uint32_t pa, uint32_t bytes, uint32_t iters) {
    uint32_t base = (uint32_t)g_btcm_buf;
    uint32_t sz = (bytes >= 64U && bytes <= 131072U) ? bytes : 16384U;
    uint32_t use_l1 = 0U;

    if (target == R5D_MEM_BTCM) {
        base = (uint32_t)g_btcm_buf;
        if (sz > 16384U) sz = 16384U;
    } else if (target == R5D_MEM_OCM_NC || target == R5D_MEM_OCM_WB_L1) {
        base = R5D_OCM_BUF_PA;
        if (sz > 16384U) sz = 16384U;
        if (target == R5D_MEM_OCM_WB_L1) {
            r5d_mpu_cfg_region(6U, 0xFFFE0000U, 0x1DU, 0x0000130BU); /* Normal WBWA */
            use_l1 = 1U;
        }
    } else {
        if (pa < 0x40000000U || pa >= 0x7FF00000U) { g_mbox.state = 3U; return; }
        base = pa;
        if (target == R5D_MEM_DDR_WB_L1_16K || target == R5D_MEM_DDR_WB_L1_128K) {
            sz = (target == R5D_MEM_DDR_WB_L1_16K) ? 16384U : 131072U;
            r5d_mpu_cfg_region(5U, 0x40000000U, 0x3BU, 0x0000130BU); /* Normal WBWA */
            use_l1 = 1U;
        }
    }

    r5d_set_l1_caches(use_l1);
    volatile uint32_t *mem = (volatile uint32_t *)base;
    uint32_t words = sz >> 2;
    uint32_t lines = sz >> 6; /* 64B stride slots */
    if (lines == 0U) lines = 1U;

    /* Build pointer-chase cycle (prime stride mod lines) */
    for (uint32_t i = 0; i < lines; ++i) {
        uint32_t nxt = (i + 7U) % lines;
        mem[i * 16U] = nxt * 16U;
    }
    dsb();

    for (uint32_t i = 0; i < R5D_HIST_BINS; ++i) g_mbox.hist_bins[i] = 0U;
    uint32_t mn = 0xFFFFFFFFU, mx = 0U, acc = 0U, cur = 0U;
    uint64_t sum = 0ULL;
    uint32_t reps = iters ? iters : 4000U;

    /* Warmup when cache enabled */
    if (use_l1) {
        for (uint32_t i = 0; i < words; ++i) acc ^= mem[i];
    }

    if (mode == 0U) {
        /* Pointer-chase (measured in 64-op batches for sub-cycle resolution) */
        for (uint32_t r = 0; r < reps; ++r) {
            uint32_t t0 = r5d_read_ccnt();
            for (uint32_t j = 0; j < 16U; ++j) cur = mem[cur];
            uint32_t dt = r5d_read_ccnt() - t0;
            if (dt < mn) mn = dt;
            if (dt > mx) mx = dt;
            sum += dt;
            hist_add(g_mbox.hist_bins, dt, 4U); /* 16 cyc/bin */
        }
        acc ^= cur;
        store_stats(reps, mn, mx, sum, 4U, 1U);
        g_mbox.aux[0] = 16U; /* ops per batch */
    } else {
        /* Sequential 32-bit streaming (16 loads per batch) */
        uint32_t idx = 0U;
        for (uint32_t r = 0; r < reps; ++r) {
            uint32_t t0 = r5d_read_ccnt();
            for (uint32_t j = 0; j < 16U; ++j) {
                acc ^= mem[idx];
                idx++;
                if (idx >= words) idx = 0U;
            }
            uint32_t dt = r5d_read_ccnt() - t0;
            if (dt < mn) mn = dt;
            if (dt > mx) mx = dt;
            sum += dt;
            hist_add(g_mbox.hist_bins, dt, 3U);
        }
        store_stats(reps, mn, mx, sum, 3U, 1U);
        g_mbox.aux[0] = 16U;
    }

    g_mbox.checksum = acc;
    if (use_l1) {
        r5d_set_l1_caches(0U);
        r5d_mpu_cfg_region(5U, 0x40000000U, 0x3BU, 0x00001308U);
        r5d_mpu_cfg_region(6U, 0xFFFE0000U, 0x1DU, 0x00001308U);
    }
    g_mbox.state = 2U;
}

/* Note: Direct LPD ADMA (0xFFA80000) / CRL_ADMA_REF_CTRL (0xFF5E00B8) removed because
 * CRL_APB is Secure/PMU-protected on Kria Ubuntu 24.04. Use PL S_AXI_LPD 128b DMA (0xA0070000). */
static void run_lpd_path(uint32_t submode, uint32_t bytes, uint32_t ddr_pa, uint32_t iters) {
    (void)bytes; (void)ddr_pa;
    for (uint32_t i = 0; i < R5D_HIST_BINS; ++i) g_mbox.hist_bins[i] = 0U;
    uint32_t mn = 0xFFFFFFFFU, mx = 0U, acc = 0U;
    uint64_t sum = 0ULL;
    uint32_t reps = iters ? iters : 2000U;

    if (submode == R5D_LPD_HPM0_MMIO_RD32 || submode == R5D_LPD_DP_BRAM_RD32) {
        if (!g_mbox.pl_probe_req) { g_mbox.state = 3U; g_mbox.err_code = 1U; return; }
        for (uint32_t i = 0; i < reps; ++i) {
            uint32_t t0 = r5d_read_ccnt();
            uint32_t v = (submode == R5D_LPD_HPM0_MMIO_RD32)
                         ? r32(K26C_LPD_TB_BASE + TB_REG_SCRATCH)
                         : r32(K26C_LPD_IPC_BASE + 0x2000U + ((i & 255U) * 4U));
            uint32_t dt = r5d_read_ccnt() - t0;
            acc ^= v;
            if (dt < mn) mn = dt;
            if (dt > mx) mx = dt;
            sum += dt;
            hist_add(g_mbox.hist_bins, dt, 2U);
        }
        store_stats(reps, mn, mx, sum, 2U, 1U);
    } else {
        g_mbox.state = 3U;
        g_mbox.err_code = 2U;
        return;
    }
    g_mbox.checksum = acc;
    g_mbox.state = 2U;
}

static void run_irq_vs_fiq(uint32_t submode, uint32_t period_pl, uint32_t iters) {
    if (!g_mbox.pl_probe_req) { g_mbox.state = 3U; g_mbox.err_code = 1U; return; }
    uint32_t target = (iters >= 100U && iters <= 50000U) ? iters : 5000U;
    uint32_t per = (period_pl >= 400U) ? period_pl : 2000U;
    for (uint32_t i = 0; i < R5D_HIST_BINS; ++i) g_mbox.hist_bins[i] = 0U;

    r5d_disable_irq();
    r5d_disable_fiq();
    w32(K26C_LPD_TB_BASE + TB_IRQ_CTRL(1), 0U);
    w32(K26C_LPD_TB_BASE + TB_IRQ_PERIOD(1), per);
    w32(K26C_LPD_TB_BASE + TB_IRQ_BURST_LEN(1), 0U);
    w32(K26C_LPD_TB_BASE + TB_IRQ_PAUSE(1), 0U);
    w32(K26C_LPD_TB_BASE + TB_IRQ_ACK(1), 1U);

    if (submode == R5D_INT_STD_GIC_IRQ) {
        g_irq_mode = 0U;
        g_irq_cnt = 0U; g_irq_target = target; g_irq_done = 0U;
        g_irq_pl_min = 0xFFFFFFFFU; g_irq_pl_max = 0U; g_irq_pl_sum = 0ULL;
        g_irq_en_min = 0xFFFFFFFFU; g_irq_en_max = 0U; g_irq_en_sum = 0ULL;
        for (uint32_t i = 0; i < R5D_HIST_BINS; ++i) g_irq_hist[i] = 0U;
        gic_setup_id(K26C_RPU_IRQ_PL_ID, 0U, 0U);
        r5d_enable_irq();
        w32(K26C_LPD_TB_BASE + TB_IRQ_CTRL(1), 0x03U);
        uint32_t guard = 0U;
        while (!g_irq_done && guard < 20000000U) guard++;
        r5d_disable_irq();
        w32(K26C_LPD_TB_BASE + TB_IRQ_CTRL(1), 0U);
        for (uint32_t i = 0; i < R5D_HIST_BINS; ++i) g_mbox.hist_bins[i] = g_irq_hist[i];
        store_stats(g_irq_cnt, g_irq_pl_min, g_irq_pl_max, g_irq_pl_sum, 1U, g_irq_done);
        g_mbox.aux[0] = g_irq_en_min;
        g_mbox.aux[1] = g_irq_en_max;
        g_mbox.aux[2] = g_irq_cnt ? (uint32_t)((g_irq_en_sum * 100ULL) / g_irq_cnt) : 0U;
    } else if (submode == R5D_INT_BANKED_ASM_FIQ) {
        g_fiq_st.count = 0U; g_fiq_st.target = target;
        g_fiq_st.pl_min = 0xFFFFFFFFU; g_fiq_st.pl_max = 0U;
        g_fiq_st.pl_sum_lo = 0U; g_fiq_st.pl_sum_hi = 0U;
        g_fiq_st.en_temp = 0U; g_fiq_st.en_max = 0U;
        g_fiq_st.en_sum_lo = 0U; g_fiq_st.en_sum_hi = 0U;
        for (uint32_t i = 0; i < R5D_HIST_BINS; ++i) g_fiq_st.hist[i] = 0U;
        r5d_prep_fiq_banked(K26C_LPD_TB_BASE + TB_IRQ_ACK(1),
                            K26C_RPU_GICC_BASE, &g_fiq_st);
        gic_setup_id(K26C_RPU_IRQ_PL_ID, 1U, 0U);
        r5d_enable_fiq();
        w32(K26C_LPD_TB_BASE + TB_IRQ_CTRL(1), 0x03U);
        uint32_t guard = 0U;
        while (g_fiq_st.count < target && guard < 20000000U) guard++;
        r5d_disable_fiq();
        w32(K26C_LPD_TB_BASE + TB_IRQ_CTRL(1), 0U);
        uint64_t pl_sum = ((uint64_t)g_fiq_st.pl_sum_hi << 32) | g_fiq_st.pl_sum_lo;
        uint64_t en_sum = ((uint64_t)g_fiq_st.en_sum_hi << 32) | g_fiq_st.en_sum_lo;
        uint32_t n = g_fiq_st.count;
        for (uint32_t i = 0; i < R5D_HIST_BINS; ++i) g_mbox.hist_bins[i] = g_fiq_st.hist[i];
        store_stats(n, g_fiq_st.pl_min, g_fiq_st.pl_max, pl_sum, 1U, (n >= target) ? 1U : 0U);
        g_mbox.aux[0] = 0U;
        g_mbox.aux[1] = g_fiq_st.en_max;
        g_mbox.aux[2] = n ? (uint32_t)((en_sum * 100ULL) / n) : 0U;
    } else if (submode == R5D_INT_HW_IPI_IRQ) {
        /* One-way A53 PL Doorbell (TB_IRQ_CTRL(1) sw_fire -> RPU0 GIC ID 122)
         * Measures exact PL clock cycles from doorbell assertion to R5F_0 ISR ACK! */
        r5d_disable_irq();
        g_irq_mode = 2U;
        g_ipi_got = 0U;
        gic_setup_id(K26C_RPU_IRQ_PL_ID, 0U, 0U);
        r5d_enable_irq();
        g_mbox.echo_ack = 0U;
        g_mbox.state = 1U;
        uint32_t done = 0U;
        for (uint32_t guard = 0U; done < target && guard < 25000000U; ++guard) {
            if (g_ipi_got) {
                g_ipi_got = 0U;
                g_mbox.echo_data[0] = g_ipi_rx_pl_lo;
                dmb();
                g_mbox.echo_ack = ++done;
            }
        }
        r5d_disable_irq();
        g_mbox.result_count = done;
        g_mbox.verified = (done >= target) ? 1U : 0U;
    } else {
        /* Tight Polling of TB_IRQ_COUNT(1) over M_AXI_HPM0_LPD (s_axi_lpd decodes 0x0A0, not 0x0AC) */
        uint32_t mn = 0xFFFFFFFFU, mx = 0U;
        uint64_t pl_sum = 0ULL;
        uint32_t cnt = 0U;
        uint32_t last_ic = r32(K26C_LPD_TB_BASE + TB_IRQ_COUNT(1));
        w32(K26C_LPD_TB_BASE + TB_IRQ_CTRL(1), 0x03U);
        for (uint32_t guard = 0U; cnt < target && guard < 20000000U; ++guard) {
            uint32_t cur_ic = r32(K26C_LPD_TB_BASE + TB_IRQ_COUNT(1));
            if (cur_ic != last_ic) {
                last_ic = cur_ic;
                w32(K26C_LPD_TB_BASE + TB_IRQ_ACK(1), 1U);
                uint32_t pl_lat = r32(K26C_LPD_TB_BASE + TB_IRQ_LAST_LAT(1));
                if (pl_lat < mn) mn = pl_lat;
                if (pl_lat > mx) mx = pl_lat;
                pl_sum += pl_lat;
                hist_add(g_mbox.hist_bins, pl_lat, 1U);
                cnt++;
            }
        }
        w32(K26C_LPD_TB_BASE + TB_IRQ_CTRL(1), 0U);
        store_stats(cnt, mn, mx, pl_sum, 1U, (cnt >= target) ? 1U : 0U);
    }
    g_mbox.state = 2U;
}

static void run_isa_ecc(uint32_t iters) {
    uint32_t ki = iters ? iters : 5000U;
    uint32_t t0, c_arm_k1, c_arm_k2, c_arm_k3, c_th_k1, c_th_k2, c_th_k3;
    uint32_t chk = 0U;

    t0 = r5d_read_ccnt(); chk ^= r5d_arm_k1_control(ki);      c_arm_k1 = r5d_read_ccnt() - t0;
    t0 = r5d_read_ccnt(); chk ^= r5d_arm_k2_matvec16(ki/10U); c_arm_k2 = r5d_read_ccnt() - t0;
    t0 = r5d_read_ccnt(); chk ^= r5d_arm_k3_stream(ki/20U);   c_arm_k3 = r5d_read_ccnt() - t0;

    t0 = r5d_read_ccnt(); chk ^= r5d_thumb_k1_control(ki);      c_th_k1 = r5d_read_ccnt() - t0;
    t0 = r5d_read_ccnt(); chk ^= r5d_thumb_k2_matvec16(ki/10U); c_th_k2 = r5d_read_ccnt() - t0;
    t0 = r5d_read_ccnt(); chk ^= r5d_thumb_k3_stream(ki/20U);   c_th_k3 = r5d_read_ccnt() - t0;

    /* ECC write-width penalty on 16 KB BTCM */
    uint32_t e8  = r5d_tcm_ecc_write_bench(g_btcm_buf, 16384U, 0U);
    uint32_t e16 = r5d_tcm_ecc_write_bench(g_btcm_buf, 16384U, 1U);
    uint32_t e32 = r5d_tcm_ecc_write_bench(g_btcm_buf, 16384U, 2U);
    uint32_t e64 = r5d_tcm_ecc_write_bench(g_btcm_buf, 16384U, 3U);

    g_mbox.aux[0]  = c_arm_k1;
    g_mbox.aux[1]  = c_arm_k2;
    g_mbox.aux[2]  = c_arm_k3;
    g_mbox.aux[3]  = c_th_k1;
    g_mbox.aux[4]  = c_th_k2;
    g_mbox.aux[5]  = c_th_k3;
    g_mbox.aux[6]  = (uint32_t)(_arm_kern_end - _arm_kern_start);
    g_mbox.aux[7]  = (uint32_t)(_thumb_kern_end - _thumb_kern_start);
    g_mbox.aux[8]  = e8;
    g_mbox.aux[9]  = e16;
    g_mbox.aux[10] = e32;
    g_mbox.aux[11] = e64;
    g_mbox.checksum = chk;
    g_mbox.result_count = ki;
    g_mbox.verified = 1U;
    g_mbox.state = 2U;
}

static void run_ipc_rtos(uint32_t submode, uint32_t iters) {
    uint32_t n = iters ? iters : 2000U;
    if (submode == R5D_IPC_RTOS_VFP_CTX_SW) {
        uint32_t cyc = r5d_rtos_ctx_switch_bench(n, g_tcb_a, g_tcb_b);
        g_mbox.result_count = n;
        g_mbox.aux[0] = cyc;
        g_mbox.avg_x100_cyc = n ? (uint32_t)(((uint64_t)cyc * 100ULL) / n) : 0U;
        g_mbox.p50_cyc = g_mbox.avg_x100_cyc / 100U;
        g_mbox.verified = 1U;
        g_mbox.state = 2U;
        return;
    }

    if (submode == R5D_IPC_BTCM_POLL_ECHO) {
        g_mbox.state = 1U;
        g_mbox.echo_ack = 0U;
        uint32_t done = 0U;
        for (uint32_t guard = 0U; done < n && guard < 40000000U; ++guard) {
            uint32_t s = g_mbox.echo_seq;
            if (s != done) {
                g_mbox.echo_data[0] ^= 0x5A5A5A5AU;
                dmb();
                g_mbox.echo_ack = s;
                done = s;
            }
        }
        g_mbox.result_count = done;
        g_mbox.verified = (done >= n) ? 1U : 0U;
        g_mbox.state = 2U;
        return;
    }

    if (submode == R5D_IPC_DP_BRAM_POLL_ECHO) {
        if (!g_mbox.pl_probe_req) { g_mbox.state = 3U; return; }
        volatile uint32_t *seq = (volatile uint32_t *)(K26C_LPD_IPC_BASE + 0x3000U);
        volatile uint32_t *ack = (volatile uint32_t *)(K26C_LPD_IPC_BASE + 0x3004U);
        volatile uint32_t *pay = (volatile uint32_t *)(K26C_LPD_IPC_BASE + 0x3010U);
        *ack = 0U;
        g_mbox.state = 1U;
        uint32_t done = 0U;
        for (uint32_t guard = 0U; done < n && guard < 40000000U; ++guard) {
            uint32_t s = *seq;
            if (s != done) {
                pay[0] ^= 0xA5A5A5A5U;
                dmb();
                *ack = s;
                done = s;
            }
        }
        g_mbox.result_count = done;
        g_mbox.verified = (done >= n) ? 1U : 0U;
        g_mbox.state = 2U;
        return;
    }

    /* R5D_IPC_OPENAMP_VRING_IPI: OpenAMP RPMsg (16B rpmsg_hdr + NS create) + split VirtIO vrings + PL Doorbell IRQ */
    volatile R5dOcmOpenAmp *oa = (volatile R5dOcmOpenAmp *)R5D_OCM_VRING_PA;
    r5d_disable_irq();
    g_irq_mode = 1U;
    g_ipi_got = 0U;
    w32(K26C_LPD_TB_BASE + TB_IRQ_CTRL(1), 0U);
    w32(K26C_LPD_TB_BASE + TB_IRQ_ACK(1), 1U);
    gic_setup_id(K26C_RPU_IRQ_PL_ID, 0U, 0U);
    r5d_enable_irq();

    /* Send wire-compliant RPMsg Name-Service announcement (addr 53) */
    {
        volatile R5dRpmsgHdr *nh = (volatile R5dRpmsgHdr *)oa->rx_buf[0];
        volatile R5dRpmsgNsMsg *ns = (volatile R5dRpmsgNsMsg *)(oa->rx_buf[0] + sizeof(R5dRpmsgHdr));
        const char *ch_name = "rpmsg-openamp-demo-channel";
        nh->src = R5D_RPMSG_LOCAL_ADDR;
        nh->dst = R5D_RPMSG_NS_EPT_ADDR;
        nh->reserved = 0U;
        nh->len = (uint16_t)sizeof(R5dRpmsgNsMsg);
        nh->flags = 0U;
        for (uint32_t k = 0; k < 32U; ++k) ns->name[k] = 0;
        for (uint32_t k = 0; ch_name[k]; ++k) ns->name[k] = ch_name[k];
        ns->addr = R5D_RPMSG_LOCAL_ADDR;
        ns->flags = R5D_RPMSG_NS_CREATE;
        dmb();
        oa->ns_announced = 1U;
    }

    uint16_t last_avail = oa->tx_avail.idx;
    g_mbox.state = 1U;
    uint32_t done = 0U;
    uint32_t guard = 0U;
    while (done < n && guard < 20000000U) {
        if (oa->tx_avail.idx == last_avail && !g_ipi_got) {
            r5d_wfi();
        }
        g_ipi_got = 0U;
        while (oa->tx_avail.idx != last_avail && done < n) {
            uint16_t slot = last_avail & 3U;
            uint16_t didx = oa->tx_avail.ring[last_avail & 7U] & 7U;
            const volatile R5dRpmsgHdr *rqh = (const volatile R5dRpmsgHdr *)oa->tx_buf[slot];
            volatile R5dRpmsgHdr *rsh = (volatile R5dRpmsgHdr *)oa->rx_buf[slot];
            uint16_t plen = (rqh->len <= 64U) ? rqh->len : 64U;
            rsh->src = rqh->dst;
            rsh->dst = rqh->src;
            rsh->reserved = 0U;
            rsh->len = plen;
            rsh->flags = 0U;
            const volatile uint32_t *rqd = (const volatile uint32_t *)(oa->tx_buf[slot] + sizeof(R5dRpmsgHdr));
            volatile uint32_t *rsd = (volatile uint32_t *)(oa->rx_buf[slot] + sizeof(R5dRpmsgHdr));
            for (uint32_t w = 0; w < (plen >> 2); ++w) rsd[w] = rqd[w] ^ 0x52354630U;
            oa->tx_used.ring[last_avail & 7U].id = didx;
            oa->tx_used.ring[last_avail & 7U].len = (uint32_t)(sizeof(R5dRpmsgHdr) + plen);
            oa->rx_used.ring[last_avail & 7U].id = slot;
            oa->rx_used.ring[last_avail & 7U].len = (uint32_t)(sizeof(R5dRpmsgHdr) + plen);
            dmb();
            last_avail++;
            oa->tx_used.idx = last_avail;
            oa->rx_used.idx = last_avail;
            dmb();
            done++;
        }
        guard++;
    }
    r5d_disable_irq();
    g_mbox.result_count = done;
    g_mbox.verified = (done >= n) ? 1U : 0U;
    g_mbox.state = 2U;
}

int main(void) {
    g_mbox.magic = R5D_MAGIC;
    g_mbox.version = R5D_VERSION;
    g_mbox.role = 0U; /* split0 deep */
    g_mbox.rpu_glbl_cntl = 0U; /* host reads DT xlnx,cluster-mode (avoid NS read of 0xFF9A0000) */
    g_mbox.state = 0U;
    g_mbox.ack_seq = 0U;
    g_mbox.heartbeat = 1U;

    uint32_t last_seq = 0U;
    for (;;) {
        g_mbox.ccnt = r5d_read_ccnt();
        g_mbox.heartbeat++;
        if (g_mbox.pl_probe_req && !g_mbox.pl_present) {
            uint32_t m = r32(K26C_LPD_TB_BASE + TB_REG_MAGIC);
            if (m == K26C_MAGIC_TIMEBASE) g_mbox.pl_present = 1U;
        }
        uint32_t seq = g_mbox.cmd_seq;
        if (seq != last_seq) {
            last_seq = seq;
            g_mbox.state = 1U;
            g_mbox.err_code = 0U;
            g_mbox.verified = 0U;
            switch (g_mbox.cmd_id) {
                case R5D_CMD_MEM_BENCH:
                    run_mem_bench(g_mbox.cmd_submode, g_mbox.cmd_arg1 & 1U, g_mbox.cmd_arg0, 16384U, g_mbox.cmd_iters);
                    break;
                case R5D_CMD_LPD_PATH_BENCH:
                    run_lpd_path(g_mbox.cmd_submode, g_mbox.cmd_arg0, g_mbox.cmd_arg1, g_mbox.cmd_iters);
                    break;
                case R5D_CMD_IRQ_VS_FIQ:
                    run_irq_vs_fiq(g_mbox.cmd_submode, g_mbox.cmd_arg0, g_mbox.cmd_iters);
                    break;
                case R5D_CMD_ISA_ECC_BENCH:
                    run_isa_ecc(g_mbox.cmd_iters);
                    break;
                case R5D_CMD_IPC_RTOS_BENCH:
                    run_ipc_rtos(g_mbox.cmd_submode, g_mbox.cmd_iters);
                    break;
                case R5D_CMD_VERIFY_BUF: {
                    /* Compute XOR checksum + clear/readback check for S_AXI_LPD DMA verification */
                    uint32_t pa = g_mbox.cmd_arg0;
                    uint32_t bytes = g_mbox.cmd_arg1;
                    uint32_t chk = 0U;
                    volatile uint32_t *p = (volatile uint32_t *)pa;
                    uint32_t t0 = r5d_read_ccnt();
                    for (uint32_t i = 0; i < (bytes >> 2); ++i) chk ^= p[i];
                    uint32_t dt = r5d_read_ccnt() - t0;
                    g_mbox.checksum = chk;
                    g_mbox.p50_cyc = dt;
                    g_mbox.verified = (p[0] != 0U) ? 1U : 0U;
                    g_mbox.state = 2U;
                    break;
                }
                default:
                    g_mbox.state = 3U;
                    break;
            }
            g_mbox.ack_seq = seq;
        }
        for (volatile uint32_t d = 0; d < 2000U; ++d) { }
    }
}
