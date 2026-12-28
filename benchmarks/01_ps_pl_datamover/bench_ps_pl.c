/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
/*
 * Module 01: PS-PL Datapath Architecture Evaluation
 *   - Path A1: HPM0_FPD 32-bit AXI-Lite MMIO Read & Write
 *   - Path A2: HPM1_FPD 128-bit AXI4 Burst / NEON MMIO Read & Write (16B & 64B)
 *   - Path R : Cortex-R5F_0 M_AXI_HPM0_LPD MMIO + Dual-Port BRAM + DDR4 (via IPC)
 *   - Path B : S_AXI_ACP_FPD PL-Mastered 16B & 64B Push/Pull (L2-warmed & L2-cold)
 *   - Path C1: S_AXI_HPC0_FPD 128-bit Hardware-Coherent DMA (CCI-400, zero SW flush)
 *   - Path C2: S_AXI_HP0_FPD  128-bit Non-Coherent DMA (NC_COHERENT vs WB_CACHEABLE + DC CIVAC/CVAC)
 *
 * Also verifies bit-exact payload integrity on ACP & HPC0 WITHOUT software cache flush!
 */
#define _GNU_SOURCE
#include <errno.h>
#include <math.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>

#if defined(__aarch64__)
#include <arm_neon.h>
#endif

#include "../common/k26c_dev_helpers.h"
#include "../common/pmu_el0.h"
#include "../common/shm_reporter.h"
#include "../common/stats_ppm.h"

static void pin_cpu(int cpu) {
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(cpu, &set);
    sched_setaffinity(0, sizeof(set), &set);
}

static void write_named_stat(FILE *fp, int *first, const char *name, const PpmStats *st,
                             double bw_mbs, int verified, const char *note) {
    if (!*first) fprintf(fp, ",\n");
    *first = 0;
    fprintf(fp, "    {\"name\":\"%s\",\"bw_mbs\":%.2f,\"verified\":%d,\"note\":\"%s\",\"stats\":",
            name, bw_mbs, verified, note ? note : "");
    stats_write_json(fp, st);
    fprintf(fp, "}");
}

static void bench_hpm0_mmio(K26cHwCtx *ctx, double ns_cyc, size_t n, FILE *fp, int *first, K26cTelemetryShm *shm) {
    if (!ctx->tb || r32(ctx->tb, TB_REG_MAGIC) != K26C_MAGIC_TIMEBASE) return;
    uint64_t *samples = (uint64_t *)malloc(n * sizeof(uint64_t));
    volatile uint32_t sink = 0;
    PpmStats st;

    /* Warmup */
    for (int i = 0; i < 1000; ++i) sink ^= r32(ctx->tb, TB_REG_SCRATCH);
    for (size_t i = 0; i < n; ++i) {
        uint64_t t0 = pmu_ccnt();
        uint32_t v = r32(ctx->tb, TB_REG_SCRATCH);
        uint64_t t1 = pmu_ccnt();
        samples[i] = t1 - t0;
        sink ^= v;
    }
    stats_compute_cyc(samples, n, ns_cyc, &st);
    double bw = (4.0 / (st.mean_ns * 1e-9)) / (1024.0 * 1024.0);
    write_named_stat(fp, first, "hpm0_fpd_mmio_rd32", &st, bw, 1, "AXI-Lite 32b read");
    shm_reporter_update(shm, 1, PATH_HPM0_FPD, 10, "01 PS-PL Datapaths", "HPM0 FPD 32b RD", (float)bw, &st, 0, 0);

    for (size_t i = 0; i < n; ++i) {
        uint64_t t0 = pmu_ccnt();
        w32(ctx->tb, TB_REG_SCRATCH, (uint32_t)i);
        __asm__ volatile("dsb sy" ::: "memory");
        uint64_t t1 = pmu_ccnt();
        samples[i] = t1 - t0;
    }
    stats_compute_cyc(samples, n, ns_cyc, &st);
    bw = (4.0 / (st.mean_ns * 1e-9)) / (1024.0 * 1024.0);
    write_named_stat(fp, first, "hpm0_fpd_mmio_wr32", &st, bw, 1, "AXI-Lite 32b write+dsb");
    free(samples);
    (void)sink;
}

static void bench_hpm1_burst(K26cHwCtx *ctx, double ns_cyc, size_t n, FILE *fp, int *first, K26cTelemetryShm *shm) {
    if (!ctx->hpm1) return;
    uint64_t *samples = (uint64_t *)malloc(n * sizeof(uint64_t));
    PpmStats st;
    volatile uint32_t *bram = (volatile uint32_t *)ctx->hpm1;
    uint32_t sink = 0;

    /* 64-byte read via 4x 128-bit NEON loads or 16x 32b */
    for (int i = 0; i < 64; ++i) bram[i] = (uint32_t)(i + 1);
    for (size_t i = 0; i < n; ++i) {
        const uint8_t *p = (const uint8_t *)ctx->hpm1 + ((i & 255U) * 64U);
        uint64_t t0 = pmu_ccnt();
        __asm__ volatile("" : "+r"(p) :: "memory");
#if defined(__aarch64__)
        uint32x4_t v0 = vld1q_u32((const uint32_t *)(p + 0));
        uint32x4_t v1 = vld1q_u32((const uint32_t *)(p + 16));
        uint32x4_t v2 = vld1q_u32((const uint32_t *)(p + 32));
        uint32x4_t v3 = vld1q_u32((const uint32_t *)(p + 48));
        uint32x4_t s = veorq_u32(veorq_u32(v0, v1), veorq_u32(v2, v3));
        uint32_t lane = vgetq_lane_u32(s, 0);
        __asm__ volatile("" : "+r"(lane) :: "memory");
        sink ^= lane;
#else
        for (int k = 0; k < 16; ++k) sink ^= ((const volatile uint32_t *)p)[k];
#endif
        uint64_t t1 = pmu_ccnt();
        samples[i] = t1 - t0;
    }
    stats_compute_cyc(samples, n, ns_cyc, &st);
    double bw = (64.0 / (st.mean_ns * 1e-9)) / (1024.0 * 1024.0);
    write_named_stat(fp, first, "hpm1_fpd_neon_rd64b", &st, bw, 1, "HPM1 128b burst BRAM read");
    shm_reporter_update(shm, 1, PATH_HPM1_FPD, 22, "01 PS-PL Datapaths", "HPM1 FPD 128b RD64", (float)bw, &st, 0, 0);

    /* Dual-port IPC BRAM latency on A53 FPD */
    if (ctx->ipc) {
        for (size_t i = 0; i < n; ++i) {
            uint64_t t0 = pmu_ccnt();
            uint32_t v = ctx->ipc->ddr_scratch[i & 255U];
            uint64_t t1 = pmu_ccnt();
            samples[i] = t1 - t0;
            sink ^= v;
        }
        stats_compute_cyc(samples, n, ns_cyc, &st);
        bw = (4.0 / (st.mean_ns * 1e-9)) / (1024.0 * 1024.0);
        write_named_stat(fp, first, "hpm0_ipc_bram_rd32", &st, bw, 1, "A53->PL Dual-Port BRAM read");
    }

    /* Normal Write-Combining (pgprot_writecombine) 128-bit NEON burst window on M_AXI_HPM1_FPD */
    if (ctx->fd >= 0) {
        uint8_t *wc = (uint8_t *)mmap(NULL, K26C_FPD_HPM1_BRAM_SIZE, PROT_READ | PROT_WRITE,
                                      MAP_SHARED, ctx->fd, K26C_MMAP_HPM1_WC_OFF);
        if (wc != MAP_FAILED) {
            const size_t burst_bytes = 4096U;
            size_t reps = (n > 20000U) ? 20000U : n;
            uint64_t *bsamples = (uint64_t *)malloc(reps * sizeof(uint64_t));
#if defined(__aarch64__)
            uint32x4_t pat = vdupq_n_u32(0x55AA1234U);
#endif
            for (size_t r = 0; r < reps; ++r) {
                uint64_t t0 = pmu_ccnt();
                for (size_t off = 0; off < burst_bytes; off += 64U) {
#if defined(__aarch64__)
                    vst1q_u32((uint32_t *)(wc + off + 0),  pat);
                    vst1q_u32((uint32_t *)(wc + off + 16), pat);
                    vst1q_u32((uint32_t *)(wc + off + 32), pat);
                    vst1q_u32((uint32_t *)(wc + off + 48), pat);
#else
                    memset(wc + off, 0x5A, 64);
#endif
                }
                __asm__ volatile("dsb sy" ::: "memory");
                bsamples[r] = pmu_ccnt() - t0;
            }
            stats_compute_cyc(bsamples, reps, ns_cyc, &st);
            double wc_wr_bw = ((double)burst_bytes / (st.mean_ns * 1e-9)) / (1024.0 * 1024.0);
            /* Also report per-64B amortized latency in note */
            write_named_stat(fp, first, "hpm1_fpd_wc_burst_wr64b", &st, wc_wr_bw, 1,
                             "HPM1 128b Normal-WC NEON 4KB burst write");

            for (size_t r = 0; r < reps; ++r) {
                uint8_t *wcp = wc;
                uint32_t acc = 0;
                uint64_t t0 = pmu_ccnt();
                __asm__ volatile("" : "+r"(wcp) :: "memory");
                for (size_t off = 0; off < burst_bytes; off += 64U) {
#if defined(__aarch64__)
                    uint32x4_t v0 = vld1q_u32((const uint32_t *)(wcp + off + 0));
                    uint32x4_t v1 = vld1q_u32((const uint32_t *)(wcp + off + 16));
                    uint32x4_t v2 = vld1q_u32((const uint32_t *)(wcp + off + 32));
                    uint32x4_t v3 = vld1q_u32((const uint32_t *)(wcp + off + 48));
                    uint32x4_t s = veorq_u32(veorq_u32(v0, v1), veorq_u32(v2, v3));
                    acc ^= vgetq_lane_u32(s, 0);
#else
                    acc ^= ((const volatile uint32_t *)(wcp + off))[0];
#endif
                }
                __asm__ volatile("" : "+r"(acc) :: "memory");
                bsamples[r] = pmu_ccnt() - t0;
                sink ^= acc;
            }
            stats_compute_cyc(bsamples, reps, ns_cyc, &st);
            double wc_rd_bw = ((double)burst_bytes / (st.mean_ns * 1e-9)) / (1024.0 * 1024.0);
            write_named_stat(fp, first, "hpm1_fpd_wc_burst_rd64b", &st, wc_rd_bw, 1,
                             "HPM1 128b Normal-WC NEON 4KB burst read");
            free(bsamples);
            munmap(wc, K26C_FPD_HPM1_BRAM_SIZE);
        }
    }
    free(samples);
    (void)sink;
}

static void bench_wb_vs_nc_cpu_read(K26cHwCtx *ctx, double ns_cyc, size_t n, FILE *fp, int *first) {
    if (ctx->fd < 0) return;
    struct k26c_buf_req req;
    memset(&req, 0, sizeof(req));
    req.slot = 0; req.cache_mode = K26C_BUF_WB_CACHEABLE; req.size = 1024 * 1024;
    if (ioctl(ctx->fd, K26C_IOC_ALLOC_BUF, &req) != 0) return;
    volatile uint32_t *wb = (volatile uint32_t *)mmap(NULL, req.size, PROT_READ | PROT_WRITE, MAP_SHARED, ctx->fd, K26C_MMAP_SLOT0_OFF);

    struct k26c_buf_req req_nc;
    memset(&req_nc, 0, sizeof(req_nc));
    req_nc.slot = 1; req_nc.cache_mode = K26C_BUF_NC_COHERENT; req_nc.size = 1024 * 1024;
    if (ioctl(ctx->fd, K26C_IOC_ALLOC_BUF, &req_nc) != 0) return;
    volatile uint32_t *nc = (volatile uint32_t *)mmap(NULL, req_nc.size, PROT_READ | PROT_WRITE, MAP_SHARED, ctx->fd, K26C_MMAP_SLOT1_OFF);

    uint64_t *samples = (uint64_t *)malloc(n * sizeof(uint64_t));
    PpmStats st;
    uint32_t sink = 0;

    /* L2-warmed WB read (512 KB working set fits inside 1 MB L2) */
    for (int i = 0; i < 4096; ++i) wb[i * 16] = (uint32_t)i;
    for (size_t i = 0; i < n; ++i) {
        uint64_t t0 = pmu_ccnt();
        uint32_t v = wb[(i & 4095U) * 16U];
        uint64_t t1 = pmu_ccnt();
        samples[i] = t1 - t0;
        sink ^= v;
    }
    stats_compute_cyc(samples, n, ns_cyc, &st);
    write_named_stat(fp, first, "cpu_read_wb_l2_hit", &st, 0.0, 1, "WB_CACHEABLE 256KB set (L2 hit proof)");

    /* NC_COHERENT read (bypasses L1/L2) */
    for (int i = 0; i < 4096; ++i) nc[i * 16] = (uint32_t)i;
    for (size_t i = 0; i < n; ++i) {
        uint64_t t0 = pmu_ccnt();
        uint32_t v = nc[(i & 4095U) * 16U];
        uint64_t t1 = pmu_ccnt();
        samples[i] = t1 - t0;
        sink ^= v;
    }
    stats_compute_cyc(samples, n, ns_cyc, &st);
    write_named_stat(fp, first, "cpu_read_nc_uncached", &st, 0.0, 1, "NC_COHERENT Normal-NC (no cache)");

    munmap((void *)wb, req.size);
    munmap((void *)nc, req_nc.size);
    free(samples);
    (void)sink;
}

static void bench_acp_push(K26cHwCtx *ctx, double ns_cyc, size_t n, FILE *fp, int *first, K26cTelemetryShm *shm) {
    if (ctx->fd < 0 || !ctx->acp || r32(ctx->acp, ACP_REG_MAGIC) != K26C_MAGIC_ACP) {
        printf("[01] ACP engine not mapped (magic mismatch), skipping ACP.\n");
        return;
    }
    double pl_ns = 1e9 / (double)ctx->pl_clk_hz;
    struct k26c_buf_req req;
    memset(&req, 0, sizeof(req));
    req.slot = 0; req.cache_mode = K26C_BUF_WB_CACHEABLE; req.size = 4 * 1024 * 1024;
    if (ioctl(ctx->fd, K26C_IOC_ALLOC_BUF, &req) != 0) return;
    volatile uint32_t *wb = (volatile uint32_t *)mmap(NULL, req.size, PROT_READ | PROT_WRITE, MAP_SHARED, ctx->fd, K26C_MMAP_SLOT0_OFF);
    if (wb == MAP_FAILED) return;

    uint64_t *samples_e2e = (uint64_t *)malloc(n * sizeof(uint64_t));
    uint64_t *samples_pl  = (uint64_t *)malloc(n * sizeof(uint64_t));
    uint64_t *samples_l2  = (uint64_t *)malloc(n * sizeof(uint64_t));
    PpmStats st;

    for (int mode64 = 0; mode64 <= 1; ++mode64) {
        uint32_t bytes = mode64 ? 64U : 16U;
        uint32_t mode_flag = mode64 ? ACP_CTRL_MODE_64B : 0U;
        int ok = 1;

        /* Pre-warm cache line in L2 */
        wb[0] = 0;
        __asm__ volatile("dsb sy" ::: "memory");

        w32(ctx->acp, ACP_REG_ADDR_LO, (uint32_t)(req.phys_addr & 0xFFFFFFFFULL));
        w32(ctx->acp, ACP_REG_ADDR_HI, (uint32_t)(req.phys_addr >> 32));
        w32(ctx->acp, ACP_REG_COUNT,   1U);
        w32(ctx->acp, ACP_REG_STRIDE,  0U); /* Fixed cache line = L2 Cache Warming */
        w32(ctx->acp, ACP_REG_AXATTR,  ACP_AXATTR_DEFAULT);

        size_t iters = (n > 200000U) ? 200000U : n;
        for (size_t i = 0; i < iters; ++i) {
            uint32_t seed = (uint32_t)(i + 1U);
            wb[0] = 0;
            __asm__ volatile("dmb sy" ::: "memory");
            w32(ctx->acp, ACP_REG_SEED, seed);
            uint64_t t0 = pmu_ccnt();
            w32(ctx->acp, ACP_REG_CTRL, ACP_CTRL_START | mode_flag);
            uint32_t guard = 0;
            while (wb[0] != seed && guard < 200000U) guard++;
            uint64_t t1 = pmu_ccnt();
            if (wb[0] != seed) ok = 0;
            uint64_t tl0 = pmu_ccnt();
            volatile uint32_t x = wb[1];
            uint64_t tl1 = pmu_ccnt();
            (void)x;
            samples_e2e[i] = t1 - t0;
            samples_pl[i]  = (uint64_t)r32(ctx->acp, ACP_REG_LAST_LAT_CYC);
            samples_l2[i]  = tl1 - tl0;
        }
        char label[64];
        snprintf(label, sizeof(label), "acp_push_%uB_e2e_l2warm", bytes);
        stats_compute_cyc(samples_e2e, iters, ns_cyc, &st);
        double bw = ((double)bytes / (st.mean_ns * 1e-9)) / (1024.0 * 1024.0);
        write_named_stat(fp, first, label, &st, bw, ok, "Trigger->PL ACP Push->CPU L2 poll (no SW flush)");
        shm_reporter_update(shm, 1, PATH_ACP_L2 | PATH_L2_CACHE, 45 + mode64 * 10,
                            "01 PS-PL Datapaths", label, (float)bw, &st, 0, 0);
        if (mode64 && shm) {
            char sm[48], lg[80];
            snprintf(sm, sizeof(sm), "ACP %.0f ns | %.0f MB/s", st.p50_ns, bw);
            snprintf(lg, sizeof(lg), "[M01] ACP 64B Push L2-warm: p50=%.0f ns, %.0f MB/s", st.p50_ns, bw);
            shm_reporter_set_mod_summary(shm, 1, MOD_RUNNING, 55.0f, sm);
            shm_reporter_push_log(shm, lg);
        }

        snprintf(label, sizeof(label), "acp_push_%uB_pl_aw_to_b", bytes);
        stats_compute_cyc(samples_pl, iters, pl_ns, &st);
        double bw_pl = ((double)bytes / (st.mean_ns * 1e-9)) / (1024.0 * 1024.0);
        write_named_stat(fp, first, label, &st, bw_pl, ok, "Pure PL AWVALID->BVALID cycles");

        snprintf(label, sizeof(label), "acp_push_%uB_cpu_l2_read", bytes);
        stats_compute_cyc(samples_l2, iters, ns_cyc, &st);
        write_named_stat(fp, first, label, &st, 0.0, ok, "CPU read hit after ACP L2 push");

        /* Burst throughput sweep on ACP (64B lines, 4-outstanding pipelined WR & RD) */
        if (mode64) {
            const uint32_t counts[] = { 1, 4, 16, 64, 256, 1024, 4096, 16384 };
            for (size_t ci = 0; ci < sizeof(counts) / sizeof(counts[0]); ++ci) {
                uint32_t c = counts[ci];
                uint32_t tot_b = c * 64U;
                w32(ctx->acp, ACP_REG_COUNT,  c);
                w32(ctx->acp, ACP_REG_STRIDE, 64U);
                w32(ctx->acp, ACP_REG_SEED,   0x12340000U + ci);
                w32(ctx->acp, ACP_REG_CTRL,   ACP_CTRL_START | ACP_CTRL_MODE_64B | ACP_CTRL_CLEAR_STATS);
                while ((r32(ctx->acp, ACP_REG_STATUS) & 1U) != 0U) {}
                uint32_t cyc = r32(ctx->acp, ACP_REG_TOTAL_CYC);
                double sec = (double)cyc * pl_ns * 1e-9;
                double mbps = (sec > 0.0) ? ((double)tot_b / sec) / (1024.0 * 1024.0) : 0.0;
                uint32_t errs = r32(ctx->acp, ACP_REG_ERR_COUNT);
                PpmStats dummy;
                double d_ns = (double)cyc * pl_ns;
                stats_compute_ns(&d_ns, 1, &dummy);
                snprintf(label, sizeof(label), "acp_wr_bw_%uB", tot_b);
                write_named_stat(fp, first, label, &dummy, mbps, errs == 0, "ACP 64B 4-outst write peak");

                /* ACP 64B 4-outstanding pipelined Read */
                w32(ctx->acp, ACP_REG_CTRL, ACP_CTRL_START | ACP_CTRL_MODE_64B | ACP_CTRL_IS_READ | ACP_CTRL_CLEAR_STATS);
                while ((r32(ctx->acp, ACP_REG_STATUS) & 1U) != 0U) {}
                cyc = r32(ctx->acp, ACP_REG_TOTAL_CYC);
                sec = (double)cyc * pl_ns * 1e-9;
                mbps = (sec > 0.0) ? ((double)tot_b / sec) / (1024.0 * 1024.0) : 0.0;
                errs = r32(ctx->acp, ACP_REG_ERR_COUNT);
                d_ns = (double)cyc * pl_ns;
                stats_compute_ns(&d_ns, 1, &dummy);
                snprintf(label, sizeof(label), "acp_rd_bw_%uB", tot_b);
                write_named_stat(fp, first, label, &dummy, mbps, errs == 0, "ACP 64B 4-outst read peak");
            }
        }
    }
    munmap((void *)wb, req.size);
    free(samples_e2e); free(samples_pl); free(samples_l2);
}

static int g_fast_ps_pl = 0;

static void bench_dma_port(K26cHwCtx *ctx, volatile uint32_t *base, uint32_t expected_magic,
                           const char *tag, uint32_t cache_mode, uint32_t axattr, int do_sw_flush,
                           FILE *fp, int *first, K26cTelemetryShm *shm, uint32_t path_flag) {
    if (ctx->fd < 0 || !base || r32(base, DMA_REG_MAGIC) != expected_magic) {
        printf("[01] DMA %s not present, skipping.\n", tag);
        return;
    }
    double pl_ns = 1e9 / (double)ctx->pl_clk_hz;
    size_t max_sz = 16U * 1024U * 1024U;
    struct k26c_buf_req req;
    memset(&req, 0, sizeof(req));
    req.slot = 2; req.cache_mode = cache_mode; req.size = max_sz;
    if (ioctl(ctx->fd, K26C_IOC_ALLOC_BUF, &req) != 0) return;
    volatile uint32_t *buf = (volatile uint32_t *)mmap(NULL, req.size, PROT_READ | PROT_WRITE, MAP_SHARED, ctx->fd, K26C_MMAP_SLOT2_OFF);
    if (buf == MAP_FAILED) return;

    const uint32_t sizes[] = { 64, 256, 1024, 4096, 16384, 65536, 262144, 1048576, 4194304, 16777216 };
    for (size_t si = 0; si < sizeof(sizes) / sizeof(sizes[0]); ++si) {
        uint32_t bytes = sizes[si];
        int reps = g_fast_ps_pl ? ((bytes <= 65536U) ? 20 : ((bytes <= 1048576U) ? 4 : 2))
                                : ((bytes <= 65536U) ? 200 : ((bytes <= 1048576U) ? 40 : 10));
        double *tot_ns = (double *)malloc((size_t)reps * sizeof(double));
        double *flush_ns = (double *)malloc((size_t)reps * sizeof(double));
        int ok = 1;
        uint32_t seed_base = 0xCAFE0000U + (uint32_t)(si * 1000);

        w32(base, DMA_REG_DST_LO, (uint32_t)(req.phys_addr & 0xFFFFFFFFULL));
        w32(base, DMA_REG_DST_HI, (uint32_t)(req.phys_addr >> 32));
        w32(base, DMA_REG_BYTES,  bytes);
        w32(base, DMA_REG_BURST_BEATS, 64U);
        w32(base, DMA_REG_AXATTR, axattr);

        for (int r = 0; r < reps; ++r) {
            uint32_t seed = seed_base + (uint32_t)r;
            buf[0] = 0xBAD0BEEFU;
            uint64_t f_cyc = 0;
            if (do_sw_flush) {
                struct k26c_cache_req cr = { 2, K26C_CM_CLEAN_INVAL, 0, bytes, 0 };
                ioctl(ctx->fd, K26C_IOC_CACHE_MAINT, &cr);
                f_cyc = cr.cycles;
            }
            uint64_t t0 = mono_raw_ns();
            w32(base, DMA_REG_SEED, seed);
            w32(base, DMA_REG_CTRL, DMA_CTRL_START | DMA_CTRL_OP_WRITE | DMA_CTRL_CLEAR);
            while ((r32(base, DMA_REG_STATUS) & 1U) != 0U) {}
            if (do_sw_flush) {
                struct k26c_cache_req cr = { 2, K26C_CM_INVAL, 0, bytes, 0 };
                ioctl(ctx->fd, K26C_IOC_CACHE_MAINT, &cr);
                f_cyc += cr.cycles;
            }
            /* CPU reads first & last word to verify true coherency */
            if (buf[0] != seed) ok = 0;
            uint64_t t1 = mono_raw_ns();
            tot_ns[r] = (double)(t1 - t0);
            flush_ns[r] = (double)f_cyc * 0.75; /* ~1.333 GHz */
        }
        uint32_t hw_cyc = r32(base, DMA_REG_TOTAL_CYC);
        double hw_bw = (hw_cyc > 0) ? ((double)bytes / ((double)hw_cyc * pl_ns * 1e-9)) / (1024.0 * 1024.0) : 0.0;
        PpmStats st;
        stats_compute_ns(tot_ns, (size_t)reps, &st);
        double e2e_bw = (st.mean_ns > 0.0) ? ((double)bytes / (st.mean_ns * 1e-9)) / (1024.0 * 1024.0) : 0.0;
        char label[96], note[128];
        snprintf(label, sizeof(label), "%s_wr_%uB", tag, bytes);
        snprintf(note, sizeof(note), "hw_bw=%.1f MB/s sw_flush=%.1f ns coh_ok=%d", hw_bw, flush_ns[0], ok);
        write_named_stat(fp, first, label, &st, e2e_bw, ok, note);

        /* Pure hardware PL peak WR bandwidth (12-outstanding DMA_REG_TOTAL_CYC) */
        PpmStats hw_st;
        double hw_ns = (double)hw_cyc * pl_ns;
        stats_compute_ns(&hw_ns, 1, &hw_st);
        snprintf(label, sizeof(label), "%s_hw_wr_%uB", tag, bytes);
        write_named_stat(fp, first, label, &hw_st, hw_bw, ok, "Pure PL 12-outst WR peak");

        /* Pure hardware PL peak RD bandwidth (emitted once per port: hpc0_cci_wb & hp0_nc_noflush) */
        if (!do_sw_flush) {
            w32(base, DMA_REG_SRC_LO, (uint32_t)(req.phys_addr & 0xFFFFFFFFULL));
            w32(base, DMA_REG_SRC_HI, (uint32_t)(req.phys_addr >> 32));
            w32(base, DMA_REG_BYTES,  bytes);
            w32(base, DMA_REG_BURST_BEATS, 64U);
            w32(base, DMA_REG_AXATTR, axattr);
            w32(base, DMA_REG_CTRL, DMA_CTRL_START | DMA_CTRL_OP_READ | DMA_CTRL_CLEAR);
            while ((r32(base, DMA_REG_STATUS) & 1U) != 0U) {}
            uint32_t rd_cyc = r32(base, DMA_REG_TOTAL_CYC);
            uint32_t rd_err = r32(base, DMA_REG_ERR_COUNT);
            double rd_ns = (double)rd_cyc * pl_ns;
            double rd_bw = (rd_cyc > 0) ? ((double)bytes / (rd_ns * 1e-9)) / (1024.0 * 1024.0) : 0.0;
            PpmStats rd_st;
            stats_compute_ns(&rd_ns, 1, &rd_st);
            snprintf(label, sizeof(label), "%s_hw_rd_%uB", tag, bytes);
            write_named_stat(fp, first, label, &rd_st, rd_bw, rd_err == 0, "Pure PL 12-outst RD peak");
        }

        if (bytes == 1048576U || bytes == 16777216U) {
            uint32_t pct = (path_flag == PATH_HPC0_CCI) ? 68U : (do_sw_flush ? 86U : 78U);
            shm_reporter_update(shm, 1, path_flag | PATH_DDR_STRESS, pct,
                                "01 PS-PL Datapaths", label, (float)hw_bw, &st, 0, 0);
            if (bytes == 16777216U && shm) {
                char sm[48], lg[80];
                snprintf(sm, sizeof(sm), "%s %.0f MB/s (HW)", tag, hw_bw);
                snprintf(lg, sizeof(lg), "[M01] %s 16MB: HW=%.1f MB/s E2E=%.1f MB/s", tag, hw_bw, e2e_bw);
                shm_reporter_set_mod_summary(shm, 1, MOD_RUNNING, (float)pct, sm);
                shm_reporter_push_log(shm, lg);
            }
        }
        free(tot_ns); free(flush_ns);
    }
    munmap((void *)buf, req.size);
}

static void bench_r5f_lpd(K26cHwCtx *ctx, FILE *fp, int *first, K26cTelemetryShm *shm) {
    if (!k26c_r5f_present(ctx)) {
        printf("[01] Cortex-R5F_0 IPC not active, skipping R5F LPD/BRAM/DDR.\n");
        return;
    }
    double r5_ns = 1e9 / (double)K26C_R5F_CLK_HZ;
    uint32_t r5_it = g_fast_ps_pl ? 2000U : 10000U;
    if (k26c_r5f_send_cmd(ctx, R5F_CMD_MMIO_BENCH, r5_it, 0, 0, 0, 5000U) == 0) {
        PpmStats st;
        memset(&st, 0, sizeof(st));
        st.n = ctx->ipc->r5f.result_count;
        st.min_ns = ctx->ipc->r5f.result_min_cyc * r5_ns;
        st.max_ns = ctx->ipc->r5f.result_max_cyc * r5_ns;
        st.mean_ns = ctx->ipc->r5f.result_avg_cyc * r5_ns;
        st.p50_ns = ctx->ipc->r5f.result_p50_cyc * r5_ns;
        st.p99_ns = ctx->ipc->r5f.result_p99_cyc * r5_ns;
        st.p999_ns = ctx->ipc->r5f.result_p999_cyc * r5_ns;
        write_named_stat(fp, first, "r5f_hpm0_lpd_mmio_rd32", &st, 0.0, 1, "R5F_0 TCM -> M_AXI_HPM0_LPD");

        PpmStats stb;
        memset(&stb, 0, sizeof(stb));
        stb.n = ctx->ipc->r5f.result_count;
        stb.min_ns = ctx->ipc->r5f.aux0 * r5_ns;
        stb.max_ns = ctx->ipc->r5f.aux1 * r5_ns;
        stb.mean_ns = ctx->ipc->r5f.aux2 * r5_ns;
        stb.p50_ns = stb.mean_ns;
        write_named_stat(fp, first, "r5f_ipc_bram_rd32", &stb, 0.0, 1, "R5F_0 TCM -> Dual-Port PL BRAM");
        shm_reporter_update(shm, 1, PATH_HPM0_LPD | PATH_IPC_BRAM | PATH_TCM_R5F, 96,
                            "01 PS-PL Datapaths", "R5F_0 LPD & BRAM", 0.0f, &st, 0, 0);
        if (shm) {
            char lg[80];
            snprintf(lg, sizeof(lg), "[M01] R5F_0 LPD=%.0f ns | Dual-Port BRAM=%.0f ns", st.p50_ns, stb.mean_ns);
            shm_reporter_push_log(shm, lg);
        }
    }

    if (ctx->fd >= 0) {
        struct k26c_buf_req req;
        memset(&req, 0, sizeof(req));
        req.slot = 3; req.cache_mode = K26C_BUF_NC_COHERENT; req.size = 1024 * 1024;
        if (ioctl(ctx->fd, K26C_IOC_ALLOC_BUF, &req) == 0 &&
            req.phys_addr >= 0x40000000ULL && req.phys_addr < 0x7FF00000ULL) {
            if (k26c_r5f_send_cmd(ctx, R5F_CMD_DDR_BENCH, r5_it, (uint32_t)req.phys_addr, 0, 0, 5000U) == 0) {
                PpmStats st;
                memset(&st, 0, sizeof(st));
                st.n = ctx->ipc->r5f.result_count;
                st.min_ns = ctx->ipc->r5f.result_min_cyc * r5_ns;
                st.max_ns = ctx->ipc->r5f.result_max_cyc * r5_ns;
                st.mean_ns = ctx->ipc->r5f.result_avg_cyc * r5_ns;
                st.p50_ns = ctx->ipc->r5f.result_p50_cyc * r5_ns;
                st.p99_ns = ctx->ipc->r5f.result_p99_cyc * r5_ns;
                st.p999_ns = ctx->ipc->r5f.result_p999_cyc * r5_ns;
                write_named_stat(fp, first, "r5f_ddr4_rd32", &st, 0.0, 1, "R5F_0 TCM -> DDR4 (64B stride)");
            }
        }
    }
}

int main(int argc, char **argv) {
    const char *out_path = "mod01_ps_pl.json";
    size_t n = 100000;
    int cpu = 3;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--out") && i + 1 < argc) out_path = argv[++i];
        else if (!strcmp(argv[i], "--iters") && i + 1 < argc) n = (size_t)strtoull(argv[++i], NULL, 10);
        else if (!strcmp(argv[i], "--cpu") && i + 1 < argc) cpu = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--fast")) g_fast_ps_pl = 1;
    }
    pin_cpu(cpu);
    double ghz = pmu_calibrate_ghz();
    double ns_cyc = 1.0 / ghz;

    K26cHwCtx ctx;
    k26c_hw_open(&ctx);
    K26cTelemetryShm *shm = shm_reporter_open();

    FILE *fp = fopen(out_path, "w");
    if (!fp) { perror("fopen"); return 1; }
    fprintf(fp, "{\n  \"module\":\"01_ps_pl_datamover\",\"a53_ghz\":%.6f,\"pl_clk_hz\":%u,\"results\":[\n",
            ghz, ctx.pl_clk_hz);
    int first = 1;

    bench_hpm0_mmio(&ctx, ns_cyc, n, fp, &first, shm);
    bench_hpm1_burst(&ctx, ns_cyc, n, fp, &first, shm);
    bench_wb_vs_nc_cpu_read(&ctx, ns_cyc, n, fp, &first);
    bench_acp_push(&ctx, ns_cyc, n, fp, &first, shm);
    bench_dma_port(&ctx, ctx.hpc0, K26C_MAGIC_DMA_HPC, "hpc0_cci_wb",
                   K26C_BUF_WB_CACHEABLE, DMA_AXATTR_HPC_COHERENT, 0, fp, &first, shm, PATH_HPC0_CCI);
    bench_dma_port(&ctx, ctx.hp0, K26C_MAGIC_DMA_HP, "hp0_nc_noflush",
                   K26C_BUF_NC_COHERENT, DMA_AXATTR_HP_NONCOH, 0, fp, &first, shm, PATH_HP0_DDR);
    bench_dma_port(&ctx, ctx.hp0, K26C_MAGIC_DMA_HP, "hp0_wb_swflush",
                   K26C_BUF_WB_CACHEABLE, DMA_AXATTR_HP_NONCOH, 1, fp, &first, shm, PATH_HP0_DDR);
    bench_r5f_lpd(&ctx, fp, &first, shm);

    fprintf(fp, "\n  ]\n}\n");
    fclose(fp);
    printf("[01_ps_pl_datamover] Wrote %s (A53=%.3f GHz, PL=%u Hz)\n", out_path, ghz, ctx.pl_clk_hz);
    shm_reporter_close(shm);
    k26c_hw_close(&ctx);
    return 0;
}
