/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#ifndef KERNELS_REF_H
#define KERNELS_REF_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* K1: MIMO Control / Biquad + Kalman State Update */
float kernel_k1_control_c(uint32_t iters);
double kernel_k1_control_f64_ref(uint32_t iters);

/* K2: Matrix-Vector Multiply (16x16 & 64x64) */
float kernel_k2_matvec16_c(uint32_t iters);
float kernel_k2_matvec64_c(uint32_t iters);
double kernel_k2_matvec16_f64_ref(uint32_t iters);

/* K3: 1D 3-Tap Stencil / Cache-Stream Filter */
float kernel_k3_stream_c(float *buf, uint32_t len, uint32_t iters);
double kernel_k3_stream_f64_ref(uint32_t len, uint32_t iters);

#ifdef __cplusplus
}
#endif

#endif /* KERNELS_REF_H */
