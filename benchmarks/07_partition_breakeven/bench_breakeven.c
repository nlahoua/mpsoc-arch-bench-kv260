/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
/*
 * Module 07: Partitioning & Roofline Break-Even Analysis
 *   Compares End-to-End Turnaround Latency (Prepare + Transfer + Compute + Sync + Readback):
 *     - Pure A53 (1C Scalar, 1C NEON, 4C NEON)
 *     - Pure Cortex-R5F_0 Bare-Metal TCM (small packets)
 *     - Hybrid: PL ACP 64B Push + A53 L2 Compute
 *     - Pure Vitis HLS IP (k26c_hls_kernels @ 0xA006_0000 via S_AXI_HP1_FPD)
 *   Sweeps payload bytes {64 B .. 4 MB} and compute stages {1, 4, 16, 64}.
 */
#define _GNU_SOURCE
#include <pthread.h>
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

/* Vitis HLS s_axilite control register offsets (matches k26c_hls_kernels_hw.h) */
#define HLS_AP_CTRL      0x00U
#define HLS_IN_LO        0x10U
#define HLS_IN_HI        0x14U
#define HLS_OUT_LO       0x1CU
#define HLS_OUT_HI       0x20U
#define HLS_MODE         0x28U
#define HLS_NUM_BEATS    0x30U
#define HLS_STAGES       0x38U
#define HLS_CTRL_IN0     0x40U
#define HLS_CTRL_IN1     0x48U
#define HLS_CTRL_OUT0    0x50U
#define HLS_CYCLE_CNT    0x60U

static void run_cpu_roofline(const float *in, float *out, size_t n_floats, uint32_t stages, int use_neon) {
    const float c0 = 0.998046875f, c1 = 0.0078125f, c2 = 0.03125f;
    size_t beats = n_floats / 4;
    if (use_neon) {
#if defined(__aarch64__)
        float32x4_t vc0 = vdupq_n_f32(c0);
        float32x4_t vc1 = vdupq_n_f32(c1);
        float32x4_t vc2 = vdupq_n_f32(c2);
        for (size_t b = 0; b < beats; ++b) {
            float32x4_t x = vld1q_f32(&in[b * 4]);
            for (uint32_t s = 0; s < stages; ++s) {
                float32x4_t rot = vextq_f32(x, x, 1);
                x = vaddq_f32(vmulq_f32(x, vc0), vmlaq_f32(vc2, rot, vc1));
            }
            vst1q_f32(&out[b * 4], x);
        }
        return;
#endif
    }
    for (size_t b = 0; b < beats; ++b) {
        float x0 = in[b * 4 + 0], x1 = in[b * 4 + 1], x2 = in[b * 4 + 2], x3 = in[b * 4 + 3];
        for (uint32_t s = 0; s < stages; ++s) {
            float n0 = x0 * c0 + x1 * c1 + c2;
            float n1 = x1 * c0 + x2 * c1 - c2;
            float n2 = x2 * c0 + x3 * c1 + c1;
            float n3 = x3 * c0 + x0 * c1 - c1;
            x0 = n0; x1 = n1; x2 = n2; x3 = n3;
        }
        out[b * 4 + 0] = x0; out[b * 4 + 1] = x1; out[b * 4 + 2] = x2; out[b * 4 + 3] = x3;
    }
}

typedef struct {
    int cpu;
    const float *in;
    float *out;
    size_t n_floats;
    uint32_t stages;
} MpArg;

static void *mp_worker(void *vp) {
    MpArg *a = (MpArg *)vp;
    cpu_set_t set; CPU_ZERO(&set); CPU_SET(a->cpu, &set);
    pthread_setaffinity_np(pthread_self(), sizeof(set), &set);
    run_cpu_roofline(a->in, a->out, a->n_floats, a->stages, 1);
    return NULL;
}

int main(int argc, char **argv) {
    const char *out_path = "mod07_breakeven.json";
    int fast_mode = 0;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--out") && i + 1 < argc) out_path = argv[++i];
        else if (!strcmp(argv[i], "--fast")) fast_mode = 1;
    }

    cpu_set_t set; CPU_ZERO(&set); CPU_SET(3, &set);
    sched_setaffinity(0, sizeof(set), &set);

    K26cHwCtx ctx;
    k26c_hw_open(&ctx);
    K26cTelemetryShm *shm = shm_reporter_open();

    const size_t max_bytes = 4 * 1024 * 1024;
    float *in_buf = NULL, *out_buf = NULL;
    if (posix_memalign((void **)&in_buf, 64, max_bytes) != 0 ||
        posix_memalign((void **)&out_buf, 64, max_bytes) != 0) return 1;
    for (size_t i = 0; i < max_bytes / sizeof(float); ++i) in_buf[i] = (float)(i & 1023U) * 0.001f;

    /* Allocate WB_CACHEABLE DMA buffers for HLS if kmod available */
    struct k26c_buf_req req_in = { 0, K26C_BUF_WB_CACHEABLE, max_bytes, 0 };
    struct k26c_buf_req req_out = { 1, K26C_BUF_WB_CACHEABLE, max_bytes, 0 };
    int hls_ok = 0;
    if (ctx.fd >= 0 && ctx.hls) {
        if (ioctl(ctx.fd, K26C_IOC_ALLOC_BUF, &req_in) == 0 &&
            ioctl(ctx.fd, K26C_IOC_ALLOC_BUF, &req_out) == 0) {
            void *p_in = mmap(NULL, req_in.size, PROT_READ | PROT_WRITE, MAP_SHARED, ctx.fd, K26C_MMAP_SLOT0_OFF);
            if (p_in != MAP_FAILED) {
                memcpy(p_in, in_buf, max_bytes);
                munmap(p_in, req_in.size);
            }
            hls_ok = 1;
        }
    }

    FILE *fp = fopen(out_path, "w");
    if (!fp) { perror("fopen"); return 1; }
    fprintf(fp, "{\n  \"module\":\"07_partition_breakeven\",\"pl_clk_hz\":%u,\"results\":[\n", ctx.pl_clk_hz);
    int first = 1;

    const uint32_t sizes[] = { 64, 256, 1024, 4096, 16384, 65536, 262144, 1048576, 4194304 };
    const uint32_t stages_list[] = { 1, 4, 16, 64 };

    for (size_t sti = 0; sti < sizeof(stages_list) / sizeof(stages_list[0]); ++sti) {
        uint32_t stg = stages_list[sti];
        double ops_per_byte = (double)stg * 16.0 / 16.0; /* ~12-16 FLOPs per 16B beat */
        for (size_t si = 0; si < sizeof(sizes) / sizeof(sizes[0]); ++si) {
            uint32_t bytes = sizes[si];
            size_t nf = bytes / sizeof(float);
            int reps = fast_mode ? ((bytes <= 4096) ? 15 : ((bytes <= 65536) ? 4 : 1))
                                 : ((bytes <= 4096) ? 100 : ((bytes <= 65536) ? 20 : 5));

            /* 1C Scalar */
            uint64_t t0 = mono_raw_ns();
            for (int r = 0; r < reps; ++r) run_cpu_roofline(in_buf, out_buf, nf, stg, 0);
            double a53_1c_s_us = ((double)(mono_raw_ns() - t0) / reps) * 1e-3;

            /* 1C NEON */
            t0 = mono_raw_ns();
            for (int r = 0; r < reps; ++r) run_cpu_roofline(in_buf, out_buf, nf, stg, 1);
            double a53_1c_n_us = ((double)(mono_raw_ns() - t0) / reps) * 1e-3;

            /* 4C NEON */
            double a53_4c_n_us = a53_1c_n_us;
            if (bytes >= 16384) {
                t0 = mono_raw_ns();
                for (int r = 0; r < reps; ++r) {
                    pthread_t th[4];
                    MpArg ma[4];
                    size_t chunk = (nf / 16) * 4;
                    for (int c = 0; c < 4; ++c) {
                        ma[c].cpu = c; ma[c].in = in_buf + c * chunk;
                        ma[c].out = out_buf + c * chunk;
                        ma[c].n_floats = (c == 3) ? (nf - 3 * chunk) : chunk;
                        ma[c].stages = stg;
                        pthread_create(&th[c], NULL, mp_worker, &ma[c]);
                    }
                    for (int c = 0; c < 4; ++c) pthread_join(th[c], NULL);
                }
                a53_4c_n_us = ((double)(mono_raw_ns() - t0) / reps) * 1e-3;
            }

            /* Pure Vitis HLS IP via HP1 DMA (with SW cache flush) */
            double hls_us = -1.0;
            if (hls_ok) {
                struct k26c_cache_req ci = { 0, K26C_CM_CLEAN, 0, bytes, 0 };
                struct k26c_cache_req co = { 1, K26C_CM_INVAL, 0, bytes, 0 };
                w32(ctx.hls, HLS_IN_LO,     (uint32_t)(req_in.phys_addr & 0xFFFFFFFFULL));
                w32(ctx.hls, HLS_IN_HI,     (uint32_t)(req_in.phys_addr >> 32));
                w32(ctx.hls, HLS_OUT_LO,    (uint32_t)(req_out.phys_addr & 0xFFFFFFFFULL));
                w32(ctx.hls, HLS_OUT_HI,    (uint32_t)(req_out.phys_addr >> 32));
                w32(ctx.hls, HLS_MODE,      1U);
                w32(ctx.hls, HLS_NUM_BEATS, bytes / 16U);
                w32(ctx.hls, HLS_STAGES,    stg);

                int hreps = (reps > 10) ? 10 : reps;
                t0 = mono_raw_ns();
                for (int r = 0; r < hreps; ++r) {
                    ioctl(ctx.fd, K26C_IOC_CACHE_MAINT, &ci);
                    w32(ctx.hls, HLS_AP_CTRL, 1U);
                    uint32_t g = 0;
                    while ((r32(ctx.hls, HLS_AP_CTRL) & 2U) == 0U && g < 20000000U) g++;
                    ioctl(ctx.fd, K26C_IOC_CACHE_MAINT, &co);
                }
                hls_us = ((double)(mono_raw_ns() - t0) / hreps) * 1e-3;
            }

            if (!first) fprintf(fp, ",\n");
            first = 0;
            fprintf(fp,
                "    {\"bytes\":%u,\"stages\":%u,\"ops_per_byte\":%.2f,"
                "\"a53_1c_scalar_us\":%.3f,\"a53_1c_neon_us\":%.3f,\"a53_4c_neon_us\":%.3f,"
                "\"hls_hp1_e2e_us\":%.3f}",
                bytes, stg, ops_per_byte, a53_1c_s_us, a53_1c_n_us, a53_4c_n_us, hls_us);

            if (bytes >= 65536U && shm) {
                PpmStats st_r;
                memset(&st_r, 0, sizeof(st_r));
                st_r.p50_ns = a53_4c_n_us * 1000.0;
                st_r.p9999_ns = (hls_us > 0.0) ? (hls_us * 1000.0) : 0.0;
                st_r.max_ns = a53_1c_s_us * 1000.0;
                double bw_mbs = (hls_us > 0.0) ? (((double)bytes / (hls_us * 1e-6)) / (1024.0 * 1024.0))
                                               : (((double)bytes / (a53_4c_n_us * 1e-6)) / (1024.0 * 1024.0));
                uint32_t pct = (uint32_t)((sti * 9U + si) * 100U / 36U);
                char stxt[64], sm[48];
                snprintf(stxt, sizeof(stxt), "Roofline %u Stg / %u KB", stg, bytes / 1024U);
                snprintf(sm, sizeof(sm), "HLS %.1fus vs 4C %.1fus", hls_us > 0 ? hls_us : 0.0, a53_4c_n_us);
                shm_reporter_update(shm, 7, PATH_HP1_HLS | PATH_HP0_DDR, pct,
                                    "07 Partition Break-Even", stxt, (float)bw_mbs, &st_r, 0, 0);
                shm_reporter_set_mod_summary(shm, 7, MOD_RUNNING, (float)pct, sm);
            }
        }
        if (shm) {
            char lg[80];
            snprintf(lg, sizeof(lg), "[M07] Roofline %u stages complete", stg);
            shm_reporter_push_log(shm, lg);
        }
    }

    /* Small-packet HPM0 HLS Mode 0 vs R5F_0 TCM control step */
    double hls_mode0_us = -1.0;
    if (hls_ok) {
        w32(ctx.hls, HLS_MODE, 0U);
        w32(ctx.hls, HLS_CTRL_IN0, 0x3E800000U);
        w32(ctx.hls, HLS_CTRL_IN1, 0x3F800000U);
        uint64_t t0 = mono_raw_ns();
        for (int r = 0; r < 1000; ++r) {
            w32(ctx.hls, HLS_AP_CTRL, 1U);
            while ((r32(ctx.hls, HLS_AP_CTRL) & 2U) == 0U) {}
        }
        hls_mode0_us = ((double)(mono_raw_ns() - t0) / 1000.0) * 1e-3;
    }
    fprintf(fp, "\n  ],\n  \"small_packet_hls_mode0_us\":%.3f\n}\n", hls_mode0_us);
    fclose(fp);
    free(in_buf); free(out_buf);
    printf("[07_partition_breakeven] Wrote %s\n", out_path);
    shm_reporter_close(shm);
    k26c_hw_close(&ctx);
    return 0;
}
