/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#include "kernels_ref.h"
#include <stdlib.h>

float kernel_k1_control_c(uint32_t iters) {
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
    return acc;
}

double kernel_k1_control_f64_ref(uint32_t iters) {
    double s0 = 0.1, s1 = 0.2, s2 = 0.3, s3 = 0.4;
    double acc = 0.0;
    for (uint32_t i = 0; i < iters; ++i) {
        double meas = (double)(i & 1023U) * 0.001;
        double e0 = meas - s0;
        double y0 = s0 + 0.125 * e0 + 0.03125 * s1;
        double y1 = s1 * 0.9375 + 0.0625 * e0;
        double y2 = s2 * 0.875 + 0.125 * y0;
        double y3 = s3 * 0.75 + 0.25 * y2 - 0.0625 * y1;
        s0 = y0; s1 = y1; s2 = y2; s3 = y3;
        acc += y3;
    }
    return acc;
}

float kernel_k2_matvec16_c(uint32_t iters) {
    float a[16 * 16], x[16], y[16];
    for (uint32_t i = 0; i < 256U; ++i) a[i] = (float)((i & 31U) + 1U) * 0.01f;
    for (uint32_t i = 0; i < 16U; ++i)  x[i] = (float)(i + 1U) * 0.1f;
    float acc = 0.0f;
    for (uint32_t k = 0; k < iters; ++k) {
        for (uint32_t r = 0; r < 16U; ++r) {
            float sum = 0.0f;
            for (uint32_t c = 0; c < 16U; ++c) sum += a[r * 16U + c] * x[c];
            y[r] = sum;
        }
        x[0] = y[0] * 0.01f;
        acc += y[15];
    }
    return acc;
}

double kernel_k2_matvec16_f64_ref(uint32_t iters) {
    double a[16 * 16], x[16], y[16];
    for (uint32_t i = 0; i < 256U; ++i) a[i] = (double)((i & 31U) + 1U) * 0.01;
    for (uint32_t i = 0; i < 16U; ++i)  x[i] = (double)(i + 1U) * 0.1;
    double acc = 0.0;
    for (uint32_t k = 0; k < iters; ++k) {
        for (uint32_t r = 0; r < 16U; ++r) {
            double sum = 0.0;
            for (uint32_t c = 0; c < 16U; ++c) sum += a[r * 16U + c] * x[c];
            y[r] = sum;
        }
        x[0] = y[0] * 0.01;
        acc += y[15];
    }
    return acc;
}

float kernel_k2_matvec64_c(uint32_t iters) {
    float *a = (float *)malloc(64U * 64U * sizeof(float));
    float x[64], y[64];
    for (uint32_t i = 0; i < 4096U; ++i) a[i] = (float)((i & 63U) + 1U) * 0.005f;
    for (uint32_t i = 0; i < 64U; ++i)   x[i] = (float)(i + 1U) * 0.02f;
    float acc = 0.0f;
    for (uint32_t k = 0; k < iters; ++k) {
        for (uint32_t r = 0; r < 64U; ++r) {
            float sum = 0.0f;
            for (uint32_t c = 0; c < 64U; ++c) sum += a[r * 64U + c] * x[c];
            y[r] = sum;
        }
        x[0] = y[0] * 0.001f;
        acc += y[63];
    }
    free(a);
    return acc;
}

float kernel_k3_stream_c(float *buf, uint32_t len, uint32_t iters) {
    for (uint32_t i = 0; i < len; ++i) buf[i] = (float)(i & 1023U) * 0.001f;
    for (uint32_t k = 0; k < iters; ++k) {
        for (uint32_t i = 1; i + 1 < len; ++i) {
            buf[i] = 0.25f * buf[i - 1] + 0.5f * buf[i] + 0.25f * buf[i + 1];
        }
    }
    return buf[len / 2];
}

double kernel_k3_stream_f64_ref(uint32_t len, uint32_t iters) {
    double *buf = (double *)malloc(len * sizeof(double));
    for (uint32_t i = 0; i < len; ++i) buf[i] = (double)(i & 1023U) * 0.001;
    for (uint32_t k = 0; k < iters; ++k) {
        for (uint32_t i = 1; i + 1 < len; ++i) {
            buf[i] = 0.25 * buf[i - 1] + 0.5 * buf[i] + 0.25 * buf[i + 1];
        }
    }
    double r = buf[len / 2];
    free(buf);
    return r;
}
