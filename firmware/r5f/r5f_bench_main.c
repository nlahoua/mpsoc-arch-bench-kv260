/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
/*
 * Cortex-R5F_0 Bare-Metal TCM Benchmark Firmware
 * Controlled from Cortex-A53 via Dual-Port 16 KB PL BRAM (0x8001_0000 <-> 0xA004_0000)
 * plus BTCM heartbeat mailbox at 0xFFE2F000 (reachable even before PL overlay).
 */
#include "r5f_hw.h"
#include "k26c_bench_regs.h"
#include "k26c_ipc_shm.h"

typedef struct {
    volatile uint32_t magic;
    volatile uint32_t ver;
    volatile uint32_t heartbeat;
    volatile uint32_t ccnt;
    volatile uint32_t pl_present;
    volatile uint32_t last_cmd;
    volatile uint32_t irq_cnt;
    volatile uint32_t irq_max_pl;
    volatile uint32_t pl_probe_req; /* A53 sets 1 ONLY after PL overlay is loaded */
} R5fBtcmMbox;

__attribute__((section(".k26c_r5f_mbox")))
static R5fBtcmMbox g_mbox;

static inline volatile K26cIpcShm *ipc(void) {
    return (volatile K26cIpcShm *)K26C_LPD_IPC_BASE;
}

/* IRQ benchmark state in BTCM */
static volatile uint32_t g_irq_active;
static volatile uint32_t g_irq_target;
static volatile uint32_t g_irq_count;
static volatile uint32_t g_irq_prev_ccnt;
static volatile uint32_t g_irq_has_prev;
static volatile uint32_t g_irq_pl_min, g_irq_pl_max;
static volatile uint64_t g_irq_pl_sum;
static volatile uint32_t g_irq_axi_min, g_irq_axi_max;
static volatile uint64_t g_irq_axi_sum;
static volatile uint32_t g_irq_per_min, g_irq_per_max;
static volatile uint64_t g_irq_per_sum;
static volatile uint32_t g_irq_hist[R5F_IPC_HIST_BINS];
static volatile uint32_t g_irq_samples[R5F_IPC_MAX_SAMPLES];

static inline void hist_add(volatile uint32_t *h, uint32_t val, uint32_t shift) {
    uint32_t b = val >> shift;
    if (b >= R5F_IPC_HIST_BINS) b = R5F_IPC_HIST_BINS - 1U;
    h[b]++;
}

/* Minimal FPU-safe IRQ handler called from r5f_startup.S */
void r5f_irq_handler_c(void) {
    uint32_t t0 = r5f_read_ccnt();
    uint32_t iar = r5f_gic_ack();
    uint32_t id = iar & 0x3FFU;

    if (id == K26C_RPU_IRQ_PL_ID) {
        r5f_mmio_w32(K26C_LPD_TB_BASE + TB_IRQ_ACK(1), 1U);
        uint32_t pl_lat = r5f_mmio_r32(K26C_LPD_TB_BASE + TB_IRQ_LAST_LAT(1));
        uint32_t t1 = r5f_read_ccnt();
        uint32_t axi_c = t1 - t0;

        if (g_irq_active) {
            uint32_t idx = g_irq_count;
            if (idx < g_irq_target) {
                if (pl_lat < g_irq_pl_min) g_irq_pl_min = pl_lat;
                if (pl_lat > g_irq_pl_max) g_irq_pl_max = pl_lat;
                g_irq_pl_sum += pl_lat;

                if (axi_c < g_irq_axi_min) g_irq_axi_min = axi_c;
                if (axi_c > g_irq_axi_max) g_irq_axi_max = axi_c;
                g_irq_axi_sum += axi_c;

                if (g_irq_has_prev) {
                    uint32_t per = t0 - g_irq_prev_ccnt;
                    if (per < g_irq_per_min) g_irq_per_min = per;
                    if (per > g_irq_per_max) g_irq_per_max = per;
                    g_irq_per_sum += per;
                }
                g_irq_prev_ccnt = t0;
                g_irq_has_prev = 1U;
                hist_add(g_irq_hist, pl_lat, 1U); /* 2 PL cycles = 10 ns/bin */
                if (idx < R5F_IPC_MAX_SAMPLES)
                    g_irq_samples[idx] = pl_lat;
                g_irq_count = idx + 1U;
                g_mbox.irq_cnt = idx + 1U;
                if (pl_lat > g_mbox.irq_max_pl) g_mbox.irq_max_pl = pl_lat;
            }
            if (g_irq_count >= g_irq_target) {
                r5f_mmio_w32(K26C_LPD_TB_BASE + TB_IRQ_CTRL(1), 0U);
                g_irq_active = 0U;
            }
        }
    }
    r5f_gic_eoi(iar);
}

static uint32_t hist_percentile(volatile uint32_t *h, uint32_t total, uint32_t permille, uint32_t shift) {
    uint32_t target = (uint32_t)(((uint64_t)total * permille) / 1000U);
    uint32_t acc = 0U;
    for (uint32_t i = 0; i < R5F_IPC_HIST_BINS; ++i) {
        acc += h[i];
        if (acc >= target) return (i + 1U) << shift;
    }
    return R5F_IPC_HIST_BINS << shift;
}

/* Shared Benchmark Kernels matching A53 benchmarks/common/kernels_ref.c */
static uint32_t run_kernel_control(uint32_t iters) {
    float s0 = 0.1f, s1 = 0.2f, s2 = 0.3f, s3 = 0.4f;
    float acc = 0.0f;
    for (uint32_t i = 0; i < iters; ++i) {
        float meas = (float)(i & 1023U) * 0.001f;
        float e0 = meas - s0;
        float y0 = s0 + 0.125f * e0 + 0.03125f * s1;
        float y1 = s1 * 0.9375f + 0.0625f * e0;
        float y2 = s2 * 0.875f + 0.125f * y0;
        float y3 = s3 * 0.75f + 0.25f * y2 - 0.0625f * y1;
        s0 = y0; s1 = y1; s2 = y2; s3 = y3;
        acc += y3;
    }
    union { float f; uint32_t u; } c; c.f = acc; return c.u;
}

static float g_mv_a[16 * 16];
static float g_mv_x[16];
static float g_mv_y[16];

static uint32_t run_kernel_matvec(uint32_t iters) {
    for (uint32_t i = 0; i < 256U; ++i) g_mv_a[i] = (float)((i & 31U) + 1U) * 0.01f;
    for (uint32_t i = 0; i < 16U; ++i)  g_mv_x[i] = (float)(i + 1U) * 0.1f;
    float acc = 0.0f;
    for (uint32_t k = 0; k < iters; ++k) {
        for (uint32_t r = 0; r < 16U; ++r) {
            float sum = 0.0f;
            for (uint32_t c = 0; c < 16U; ++c) sum += g_mv_a[r * 16U + c] * g_mv_x[c];
            g_mv_y[r] = sum;
        }
        g_mv_x[0] = g_mv_y[0] * 0.01f;
        acc += g_mv_y[15];
    }
    union { float f; uint32_t u; } c; c.f = acc; return c.u;
}

static float g_str_buf[1024];
static uint32_t run_kernel_stream(uint32_t iters) {
    for (uint32_t i = 0; i < 1024U; ++i) g_str_buf[i] = (float)i * 0.001f;
    for (uint32_t k = 0; k < iters; ++k) {
        for (uint32_t i = 1; i < 1023U; ++i) {
            g_str_buf[i] = 0.25f * g_str_buf[i - 1] + 0.5f * g_str_buf[i] + 0.25f * g_str_buf[i + 1];
        }
    }
    union { float f; uint32_t u; } c; c.f = g_str_buf[512]; return c.u;
}

static void handle_cmd(volatile K26cIpcShm *s) {
    uint32_t cmd = s->a53.cmd_id;
    uint32_t iters = s->a53.arg_iters;
    uint32_t p0 = s->a53.arg_param0;
    uint32_t p1 = s->a53.arg_param1;
    uint32_t p2 = s->a53.arg_param2;
    if (iters == 0U) iters = 10000U;

    s->r5f.state = 1U; /* busy */
    s->r5f.last_cmd_id = cmd;
    g_mbox.last_cmd = cmd;

    if (cmd == R5F_CMD_MMIO_BENCH) {
        /* Measure LPD PL register read latency & Dual-Port BRAM read latency */
        uint32_t mn = 0xFFFFFFFFU, mx = 0U, acc = 0U;
        uint64_t sum = 0ULL;
        for (uint32_t i = 0; i < R5F_IPC_HIST_BINS; ++i) s->hist_bins[i] = 0U;
        for (uint32_t i = 0; i < iters; ++i) {
            uint32_t t0 = r5f_read_ccnt();
            uint32_t v = r5f_mmio_r32(K26C_LPD_TB_BASE + TB_REG_SCRATCH);
            uint32_t dt = r5f_read_ccnt() - t0;
            acc ^= v;
            if (dt < mn) mn = dt;
            if (dt > mx) mx = dt;
            sum += dt;
            hist_add(s->hist_bins, dt, 2U); /* 4 R5F cyc/bin */
            if (i < R5F_IPC_MAX_SAMPLES) s->samples[i] = dt;
        }
        /* BRAM read latency */
        uint32_t bmn = 0xFFFFFFFFU, bmx = 0U;
        uint64_t bsum = 0ULL;
        for (uint32_t i = 0; i < iters; ++i) {
            uint32_t t0 = r5f_read_ccnt();
            uint32_t v = s->ddr_scratch[i & 255U];
            uint32_t dt = r5f_read_ccnt() - t0;
            acc ^= v;
            if (dt < bmn) bmn = dt;
            if (dt > bmx) bmx = dt;
            bsum += dt;
        }
        s->r5f.result_count   = iters;
        s->r5f.result_min_cyc = mn;
        s->r5f.result_max_cyc = mx;
        s->r5f.result_avg_cyc = (uint32_t)(sum / iters);
        s->r5f.result_p50_cyc = hist_percentile(s->hist_bins, iters, 500U, 2U);
        s->r5f.result_p99_cyc = hist_percentile(s->hist_bins, iters, 990U, 2U);
        s->r5f.result_p999_cyc = hist_percentile(s->hist_bins, iters, 999U, 2U);
        s->r5f.aux0           = bmn;
        s->r5f.aux1           = bmx;
        s->r5f.aux2           = (uint32_t)(bsum / iters);
        s->r5f.hist_shift     = 2U;
        s->r5f.checksum       = acc;
        s->r5f.state          = 2U;
    } else if (cmd == R5F_CMD_DDR_BENCH) {
        /* Measure R5F DDR4 read latency (p0 = phys addr in 0x40000000..0x7FFFFFFF) */
        if (p0 < 0x40000000U || p0 >= 0x7FF00000U) {
            s->r5f.state = 3U;
        } else {
            volatile uint32_t *ddr = (volatile uint32_t *)p0;
            uint32_t mn = 0xFFFFFFFFU, mx = 0U, acc = 0U;
            uint64_t sum = 0ULL;
            for (uint32_t i = 0; i < R5F_IPC_HIST_BINS; ++i) s->hist_bins[i] = 0U;
            for (uint32_t i = 0; i < iters; ++i) {
                uint32_t t0 = r5f_read_ccnt();
                uint32_t v = ddr[(i * 16U) & 16383U]; /* 64B stride across 1 MB */
                uint32_t dt = r5f_read_ccnt() - t0;
                acc ^= v;
                if (dt < mn) mn = dt;
                if (dt > mx) mx = dt;
                sum += dt;
                hist_add(s->hist_bins, dt, 2U);
                if (i < R5F_IPC_MAX_SAMPLES) s->samples[i] = dt;
            }
            s->r5f.result_count   = iters;
            s->r5f.result_min_cyc = mn;
            s->r5f.result_max_cyc = mx;
            s->r5f.result_avg_cyc = (uint32_t)(sum / iters);
            s->r5f.result_p50_cyc = hist_percentile(s->hist_bins, iters, 500U, 2U);
            s->r5f.result_p99_cyc = hist_percentile(s->hist_bins, iters, 990U, 2U);
            s->r5f.result_p999_cyc = hist_percentile(s->hist_bins, iters, 999U, 2U);
            s->r5f.hist_shift     = 2U;
            s->r5f.checksum       = acc;
            s->r5f.state          = 2U;
        }
    } else if (cmd == R5F_CMD_IRQ_BENCH) {
        /* Start PL IRQ channel 1 (SPI 90 / GIC 122) and run until target reached */
        r5f_disable_irq();
        r5f_mmio_w32(K26C_LPD_TB_BASE + TB_IRQ_CTRL(1), 0U);
        for (uint32_t i = 0; i < R5F_IPC_HIST_BINS; ++i) g_irq_hist[i] = 0U;
        g_irq_target    = iters;
        g_irq_count     = 0U;
        g_irq_has_prev  = 0U;
        g_irq_pl_min    = 0xFFFFFFFFU; g_irq_pl_max = 0U; g_irq_pl_sum = 0ULL;
        g_irq_axi_min   = 0xFFFFFFFFU; g_irq_axi_max = 0U; g_irq_axi_sum = 0ULL;
        g_irq_per_min   = 0xFFFFFFFFU; g_irq_per_max = 0U; g_irq_per_sum = 0ULL;
        g_irq_active    = 1U;
        r5f_mmio_w32(K26C_LPD_TB_BASE + TB_IRQ_PERIOD(1),    p0 ? p0 : 10000U);
        r5f_mmio_w32(K26C_LPD_TB_BASE + TB_IRQ_BURST_LEN(1), p1);
        r5f_mmio_w32(K26C_LPD_TB_BASE + TB_IRQ_PAUSE(1),     p2);
        r5f_gic_init_pl_irq();
        r5f_mmio_w32(K26C_LPD_TB_BASE + TB_IRQ_CTRL(1), 1U);
        r5f_enable_irq();

        /* Wait for completion (bounded safety loop) */
        uint32_t guard = 0U;
        while (g_irq_active && guard < 800000000U) {
            __asm__ volatile("wfi");
            guard++;
        }
        r5f_mmio_w32(K26C_LPD_TB_BASE + TB_IRQ_CTRL(1), 0U);
        r5f_disable_irq();

        uint32_t n = g_irq_count;
        if (n == 0U) n = 1U;
        for (uint32_t i = 0; i < R5F_IPC_HIST_BINS; ++i) s->hist_bins[i] = g_irq_hist[i];
        uint32_t ncpy = (g_irq_count < R5F_IPC_MAX_SAMPLES) ? g_irq_count : R5F_IPC_MAX_SAMPLES;
        for (uint32_t i = 0; i < ncpy; ++i) s->samples[i] = g_irq_samples[i];
        s->r5f.irq_total       = g_irq_count;
        s->r5f.irq_misses      = r5f_mmio_r32(K26C_LPD_TB_BASE + TB_IRQ_MISS_COUNT(1));
        s->r5f.pl_irq_min_cyc  = g_irq_pl_min;
        s->r5f.pl_irq_max_cyc  = g_irq_pl_max;
        s->r5f.pl_irq_avg_cyc  = (uint32_t)(g_irq_pl_sum / n);
        s->r5f.axi_off_min_cyc = g_irq_axi_min;
        s->r5f.axi_off_max_cyc = g_irq_axi_max;
        s->r5f.axi_off_avg_cyc = (uint32_t)(g_irq_axi_sum / n);
        s->r5f.result_count    = g_irq_count;
        s->r5f.result_min_cyc  = g_irq_per_min;
        s->r5f.result_max_cyc  = g_irq_per_max;
        s->r5f.result_avg_cyc  = (uint32_t)(g_irq_per_sum / (n > 1U ? (n - 1U) : 1U));
        s->r5f.result_p50_cyc  = hist_percentile(g_irq_hist, n, 500U, 1U);
        s->r5f.result_p99_cyc  = hist_percentile(g_irq_hist, n, 990U, 1U);
        s->r5f.result_p999_cyc = hist_percentile(g_irq_hist, n, 999U, 1U);
        s->r5f.hist_shift      = 1U;
        s->r5f.state           = 2U;
    } else if (cmd == R5F_CMD_KERNEL_BENCH) {
        uint32_t t0 = r5f_read_ccnt();
        uint32_t csum = 0U;
        if (p0 == R5F_KERN_CONTROL)     csum = run_kernel_control(iters);
        else if (p0 == R5F_KERN_MATVEC) csum = run_kernel_matvec(iters);
        else                            csum = run_kernel_stream(iters);
        uint32_t dt = r5f_read_ccnt() - t0;
        s->r5f.result_count   = iters;
        s->r5f.result_avg_cyc = dt; /* total R5F cycles for 'iters' */
        s->r5f.result_min_cyc = dt;
        s->r5f.result_max_cyc = dt;
        s->r5f.checksum       = csum;
        s->r5f.state          = 2U;
    } else if (cmd == R5F_CMD_PING) {
        uint32_t tlo = r5f_mmio_r32(K26C_LPD_TB_BASE + TB_REG_TIME_LO);
        uint32_t thi = r5f_mmio_r32(K26C_LPD_TB_BASE + TB_REG_TIME_HI);
        s->r5f.pl_time_lo = tlo;
        s->r5f.pl_time_hi = thi;
        s->r5f.est_clk_hz = K26C_R5F_CLK_HZ;
        s->r5f.state      = 2U;
    } else if (cmd == R5F_CMD_STOP_IRQ) {
        r5f_mmio_w32(K26C_LPD_TB_BASE + TB_IRQ_CTRL(1), 0U);
        r5f_disable_irq();
        g_irq_active = 0U;
        s->r5f.state = 2U;
    } else {
        s->r5f.state = 2U;
    }

    r5f_dmb();
    s->r5f.cmd_ack_seq = s->a53.cmd_seq;
    r5f_dsb();
}

int main(void) {
    uint32_t pl_ok = 0U;
    g_mbox.magic        = K26C_IPC_MAGIC_R5F;
    g_mbox.ver          = K26C_IPC_ABI_VER;
    g_mbox.heartbeat    = 0U;
    g_mbox.pl_present   = 0U;
    g_mbox.last_cmd     = 0U;
    g_mbox.irq_cnt      = 0U;
    g_mbox.irq_max_pl   = 0U;
    g_mbox.pl_probe_req = 0U;
    r5f_dsb();

    uint32_t last_seq = 0U;

    for (;;) {
        uint32_t c = r5f_read_ccnt();
        g_mbox.ccnt = c;
        g_mbox.heartbeat++;

        if (!pl_ok && g_mbox.pl_probe_req == 1U) {
            pl_ok = (r5f_mmio_r32(K26C_LPD_TB_BASE + TB_REG_MAGIC) == K26C_MAGIC_TIMEBASE) ? 1U : 0U;
            g_mbox.pl_present = pl_ok;
            g_mbox.pl_probe_req = 2U;
            if (pl_ok) {
                volatile K26cIpcShm *s = ipc();
                s->r5f.abi_version = K26C_IPC_ABI_VER;
                s->r5f.heartbeat   = g_mbox.heartbeat;
                s->r5f.state       = 0U;
                s->r5f.cmd_ack_seq = 0U;
                s->r5f.est_clk_hz  = K26C_R5F_CLK_HZ;
                r5f_dmb();
                s->r5f.magic       = K26C_IPC_MAGIC_R5F;
                r5f_dsb();
                last_seq = s->a53.cmd_seq;
            }
        }

        if (pl_ok) {
            volatile K26cIpcShm *s = ipc();
            s->r5f.heartbeat     = g_mbox.heartbeat;
            s->r5f.r5f_pmccnt_lo = c;
            if (s->a53.magic == K26C_IPC_MAGIC_A53 && s->a53.cmd_seq != last_seq) {
                last_seq = s->a53.cmd_seq;
                handle_cmd(s);
            }
        }
        /* Short idle pause to keep LPD bus quiet during A53 measurements */
        for (volatile uint32_t d = 0; d < 2000U; ++d) {}
    }
    return 0;
}
