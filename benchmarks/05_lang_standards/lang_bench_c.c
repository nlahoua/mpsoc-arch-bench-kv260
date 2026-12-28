/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
/* C Standard Benchmark (compiles cleanly under C99, C11, C17, C23) */
#define _GNU_SOURCE
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__aarch64__) && defined(USE_NEON_INTRINSICS)
#include <arm_neon.h>
#endif

#if defined(__aarch64__) && defined(USE_NEON_ASM)
extern float asm_matvec16_run(const float *A, float *x, float *y, uint32_t iters);
extern float asm_stream_neon(float *buf, uint32_t len, uint32_t iters);
#endif

#include "../common/pmu_el0.h"
#include "../common/stats_ppm.h"

#ifndef LANG_LABEL
#define LANG_LABEL "c99"
#endif

typedef struct {
    int cpu;
    int kernel; /* 0=K1 control, 1=K2 matvec16, 2=K3 stream */
    uint32_t reps;
    double ns_cyc;
    uint64_t *samples;
    double total_ms;
    float checksum;
} ThreadArg;

static float run_k1(uint32_t iters) {
    float s0 = 0.1f, s1 = 0.2f, s2 = 0.3f, s3 = 0.4f, acc = 0.0f;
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
    return acc;
}

static float run_k2(uint32_t iters) {
    static float a[256] __attribute__((aligned(16)));
    float x[16] __attribute__((aligned(16)));
    float y[16] __attribute__((aligned(16)));
    for (int i = 0; i < 256; ++i) a[i] = (float)((i & 31) + 1) * 0.01f;
    for (int i = 0; i < 16; ++i)  x[i] = (float)(i + 1) * 0.1f;

#if defined(__aarch64__) && defined(USE_NEON_ASM)
    return asm_matvec16_run(a, x, y, iters);
#elif defined(__aarch64__) && defined(USE_NEON_INTRINSICS)
    float acc = 0.0f;
    float32x4_t x0 = vld1q_f32(&x[0]), x1 = vld1q_f32(&x[4]);
    float32x4_t x2 = vld1q_f32(&x[8]), x3 = vld1q_f32(&x[12]);
    for (uint32_t k = 0; k < iters; ++k) {
        for (int r = 0; r < 16; ++r) {
            const float *row = &a[r * 16];
            float32x4_t s = vmulq_f32(vld1q_f32(&row[0]), x0);
            s = vmlaq_f32(s, vld1q_f32(&row[4]), x1);
            s = vmlaq_f32(s, vld1q_f32(&row[8]), x2);
            s = vmlaq_f32(s, vld1q_f32(&row[12]), x3);
            y[r] = vaddvq_f32(s);
        }
        x0 = vsetq_lane_f32(y[0] * 0.015625f, x0, 0);
        acc += y[15];
    }
    return acc;
#else
    float acc = 0.0f;
    for (uint32_t k = 0; k < iters; ++k) {
        for (int r = 0; r < 16; ++r) {
            float sum = 0.0f;
            for (int c = 0; c < 16; ++c) sum += a[r * 16 + c] * x[c];
            y[r] = sum;
        }
        x[0] = y[0] * 0.015625f;
        acc += y[15];
    }
    return acc;
#endif
}

static float run_k3(float *buf, uint32_t len, uint32_t iters) {
    for (uint32_t i = 0; i < len; ++i) buf[i] = (float)(i & 1023U) * 0.001f;
#if defined(__aarch64__) && defined(USE_NEON_ASM)
    return asm_stream_neon(buf, len, iters);
#elif defined(__aarch64__) && defined(USE_NEON_INTRINSICS)
    float32x4_t c25 = vdupq_n_f32(0.25f), c50 = vdupq_n_f32(0.5f);
    for (uint32_t k = 0; k < iters; ++k) {
        uint32_t i = 1;
        for (; i + 4 < len - 1; i += 4) {
            float32x4_t v = vmulq_f32(vld1q_f32(&buf[i - 1]), c25);
            v = vmlaq_f32(v, vld1q_f32(&buf[i]), c50);
            v = vmlaq_f32(v, vld1q_f32(&buf[i + 1]), c25);
            vst1q_f32(&buf[i], v);
        }
    }
    return buf[len / 2];
#else
    for (uint32_t k = 0; k < iters; ++k) {
        for (uint32_t i = 1; i + 1 < len; ++i)
            buf[i] = 0.25f * buf[i - 1] + 0.5f * buf[i] + 0.25f * buf[i + 1];
    }
    return buf[len / 2];
#endif
}

static void *worker(void *vp) {
    ThreadArg *a = (ThreadArg *)vp;
    cpu_set_t set; CPU_ZERO(&set); CPU_SET(a->cpu, &set);
    pthread_setaffinity_np(pthread_self(), sizeof(set), &set);
    float *buf = NULL;
    if (a->kernel == 2) {
        if (posix_memalign((void **)&buf, 64, 4096 * sizeof(float)) != 0) return NULL;
    }
    volatile float acc = 0.0f;
    uint64_t t_all0 = mono_raw_ns();
    for (uint32_t r = 0; r < a->reps; ++r) {
        uint64_t t0 = pmu_ccnt();
        float v = 0.0f;
        if (a->kernel == 0) v = run_k1(500);
        else if (a->kernel == 1) v = run_k2(20);
        else v = run_k3(buf, 4096, 2);
        uint64_t t1 = pmu_ccnt();
        acc += v;
        if (a->samples) a->samples[r] = t1 - t0;
    }
    uint64_t t_all1 = mono_raw_ns();
    a->total_ms = (double)(t_all1 - t_all0) * 1e-6;
    a->checksum = acc;
    free(buf);
    return NULL;
}

int main(int argc, char **argv) {
    int cores = 1;
    uint32_t reps = 2000;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--cores") && i + 1 < argc) cores = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--reps") && i + 1 < argc) reps = (uint32_t)strtoul(argv[++i], NULL, 10);
    }
    if (cores < 1) cores = 1;
    if (cores > 4) cores = 4;
    double ghz = pmu_calibrate_ghz();
    double ns_cyc = 1.0 / ghz;

    const char *knames[3] = { "k1_control", "k2_matvec16", "k3_stream4k" };
    printf("{\"lang\":\"%s\",\"cores\":%d,\"kernels\":[", LANG_LABEL, cores);
    for (int k = 0; k < 3; ++k) {
        pthread_t th[4];
        ThreadArg args[4];
        memset(args, 0, sizeof(args));
        uint64_t *samp = (uint64_t *)malloc(reps * sizeof(uint64_t));
        for (int t = 0; t < cores; ++t) {
            args[t].cpu = t; args[t].kernel = k; args[t].reps = reps;
            args[t].ns_cyc = ns_cyc; args[t].samples = (t == 0) ? samp : NULL;
            pthread_create(&th[t], NULL, worker, &args[t]);
        }
        double max_ms = 0.0;
        for (int t = 0; t < cores; ++t) {
            pthread_join(th[t], NULL);
            if (args[t].total_ms > max_ms) max_ms = args[t].total_ms;
        }
        PpmStats st;
        stats_compute_cyc(samp, reps, ns_cyc, &st);
        printf("%s{\"kernel\":\"%s\",\"total_ms\":%.3f,\"p50_ns\":%.2f,\"p999_ns\":%.2f,\"p9999_ns\":%.2f,\"max_ns\":%.2f,\"checksum\":%.4f}",
               k ? "," : "", knames[k], max_ms, st.p50_ns, st.p999_ns, st.p9999_ns, st.max_ns, args[0].checksum);
        free(samp);
    }
    printf("]}\n");
    return 0;
}
