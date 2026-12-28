/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
/*
 * Module 06: Compiler Flag Matrix & Series-Safety Validation Suite
 *   Tests performance + mandatory numerical & safety proofs:
 *     1. K1/K2/K3 runtime vs float64 golden reference (RMS/abs error)
 *     2. IEEE-754 Safety Trap A: isnan() sensor fault clamp (-Ofast breaks this!)
 *     3. IEEE-754 Safety Trap B: Kahan compensated sum (reassociation destroys it!)
 *     4. Strict-Aliasing Trap: float->uint32 bit-cast vs memcpy
 */
#define _GNU_SOURCE
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _OPENMP
#include <omp.h>
#endif

#include "../common/kernels_ref.h"
#include "../common/pmu_el0.h"

#ifndef FLAG_LABEL
#define FLAG_LABEL "default"
#endif

/* Deliberately separate non-inlined helper so compiler proves IEEE NaN trap */
__attribute__((noinline)) static int check_nan_guard(float sensor_val) {
    if (isnan(sensor_val) || isinf(sensor_val)) return 1;
    return 0;
}

__attribute__((noinline)) static float kahan_sum_test(void) {
    /* 1.0e8 + 1.0 + ... where naive sum loses small increments; Kahan retains them */
    float sum = 0.0f;
    float c = 0.0f;
    const float big = 1.0e8f;
    const int n = 10000;
    /* Add big, then n small values, then subtract big -> exact answer = n * 1.0f */
    float inputs[3] = { big, 1.0f, -big };
    /* step 0: +big */
    {
        float y = inputs[0] - c;
        float t = sum + y;
        c = (t - sum) - y;
        sum = t;
    }
    for (int i = 0; i < n; ++i) {
        float y = inputs[1] - c;
        float t = sum + y;
        c = (t - sum) - y;
        sum = t;
    }
    {
        float y = inputs[2] - c;
        float t = sum + y;
        c = (t - sum) - y;
        sum = t;
    }
    return sum + c;
}

/* Classic strict-aliasing UB probe: returns 1 if result matches safe memcpy */
__attribute__((noinline)) static uint32_t strict_alias_probe(float f) {
    uint32_t *uptr = (uint32_t *)&f;
    float *fptr = (float *)uptr;
    *fptr = 2.0f;
    return *uptr;
}

int main(void) {
    volatile float nan_val = 0.0f / 0.0f;
    int nan_guard_ok = check_nan_guard(nan_val);

    float kahan = kahan_sum_test();
    int kahan_ok = (fabsf(kahan - 10000.0f) < 1.0f);

    float test_f = 1.0f;
    uint32_t expected_2f = 0;
    float two = 2.0f;
    memcpy(&expected_2f, &two, 4);
    uint32_t alias_got = strict_alias_probe(test_f);
    int alias_ok = (alias_got == expected_2f);

    /* Performance benchmarks (supports K26C_FAST_FLAGS=1 for N=100 statistical runs) */
    int fast_mode = (getenv("K26C_FAST_FLAGS") && getenv("K26C_FAST_FLAGS")[0] == '1');
    uint32_t k1_iters = fast_mode ? 40000U : 200000U;
    uint32_t k2_iters = fast_mode ? 300U   : 2000U;
    uint32_t k3_iters = fast_mode ? 80U    : 400U;
    uint32_t omp_iters = fast_mode ? 100U  : 500U;
    int omp_outer = fast_mode ? 4 : 16;

    double ns_cyc = 1.0 / pmu_calibrate_ghz();
    float *buf = NULL;
    if (posix_memalign((void **)&buf, 64, 4096 * sizeof(float)) != 0) return 1;

    uint64_t t0 = pmu_ccnt();
    float r1 = kernel_k1_control_c(k1_iters);
    uint64_t t1 = pmu_ccnt();
    double k1_ms = (double)(t1 - t0) * ns_cyc * 1e-6;

    double ref1 = kernel_k1_control_f64_ref(k1_iters);
    double err1 = fabs((double)r1 - ref1);

    t0 = pmu_ccnt();
    float r2 = kernel_k2_matvec64_c(k2_iters);
    t1 = pmu_ccnt();
    double k2_ms = (double)(t1 - t0) * ns_cyc * 1e-6;

    t0 = pmu_ccnt();
    float r3 = kernel_k3_stream_c(buf, 4096U, k3_iters);
    t1 = pmu_ccnt();
    double k3_ms = (double)(t1 - t0) * ns_cyc * 1e-6;

    double ref3 = kernel_k3_stream_f64_ref(4096U, k3_iters);
    double err3 = fabs((double)r3 - ref3);

#ifdef _OPENMP
    double omp_ms = 0.0;
    uint64_t to0 = mono_raw_ns();
    volatile float oacc = 0.0f;
    #pragma omp parallel for reduction(+:oacc)
    for (int i = 0; i < omp_outer; ++i) {
        oacc += kernel_k2_matvec64_c(omp_iters);
    }
    uint64_t to1 = mono_raw_ns();
    omp_ms = (double)(to1 - to0) * 1e-6;
    (void)oacc;
#else
    double omp_ms = -1.0;
#endif

    free(buf);
    printf("{\"label\":\"%s\",\"k1_ms\":%.4f,\"k2_ms\":%.4f,\"k3_ms\":%.4f,\"omp_ms\":%.4f,"
           "\"k1_err\":%.3e,\"k3_err\":%.3e,\"nan_guard_ok\":%d,\"kahan_val\":%.1f,"
           "\"kahan_ok\":%d,\"alias_ok\":%d,\"checksum\":%.3f}\n",
           FLAG_LABEL, k1_ms, k2_ms, k3_ms, omp_ms, err1, err3,
           nan_guard_ok, kahan, kahan_ok, alias_ok, r2);
    return 0;
}
