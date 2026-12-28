/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
/* Identical 3 benchmark kernels compiled strictly with -marm (32-bit ARM ISA) */
#include <stdint.h>

static float g_arm_mv_a[256] __attribute__((aligned(8)));
static float g_arm_mv_x[16]  __attribute__((aligned(8)));
static float g_arm_mv_y[16]  __attribute__((aligned(8)));
static float g_arm_str[512]  __attribute__((aligned(8)));

__attribute__((section(".text.kern_arm"), noinline))
uint32_t r5d_arm_k1_control(uint32_t iters) {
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
    union { float f; uint32_t u; } c; c.f = acc; return c.u;
}

__attribute__((section(".text.kern_arm"), noinline))
uint32_t r5d_arm_k2_matvec16(uint32_t iters) {
    for (uint32_t i = 0; i < 256U; ++i) g_arm_mv_a[i] = (float)((i & 31U) + 1U) * 0.01f;
    for (uint32_t i = 0; i < 16U; ++i)  g_arm_mv_x[i] = (float)(i + 1U) * 0.1f;
    float acc = 0.0f;
    for (uint32_t k = 0; k < iters; ++k) {
        for (uint32_t r = 0; r < 16U; ++r) {
            float sum = 0.0f;
            for (uint32_t c = 0; c < 16U; ++c) sum += g_arm_mv_a[r * 16U + c] * g_arm_mv_x[c];
            g_arm_mv_y[r] = sum;
        }
        g_arm_x_upd:
        g_arm_mv_x[0] = g_arm_mv_y[0] * 0.01f;
        acc += g_arm_mv_y[15];
    }
    (void)&&g_arm_x_upd;
    union { float f; uint32_t u; } c; c.f = acc; return c.u;
}

__attribute__((section(".text.kern_arm"), noinline))
uint32_t r5d_arm_k3_stream(uint32_t iters) {
    for (uint32_t i = 0; i < 512U; ++i) g_arm_str[i] = (float)i * 0.001f;
    for (uint32_t k = 0; k < iters; ++k) {
        for (uint32_t i = 1; i < 511U; ++i) {
            g_arm_str[i] = 0.25f * g_arm_str[i - 1] + 0.5f * g_arm_str[i] + 0.25f * g_arm_str[i + 1];
        }
    }
    union { float f; uint32_t u; } c; c.f = g_arm_str[256]; return c.u;
}
