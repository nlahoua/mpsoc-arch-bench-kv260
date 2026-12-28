/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#ifndef K26C_HLS_KERNELS_H
#define K26C_HLS_KERNELS_H

#include <ap_int.h>
#include <stdint.h>

typedef ap_uint<128> uint128_t;

/*
 * Top-level Vitis HLS IP for Module 07 (CPU vs Hybrid PL+ACP vs Pure PL/HLS Break-Even).
 *   mode = 0 : Low-latency 6-state MIMO Biquad + Kalman control step (small packet)
 *   mode = 1 : Configurable arithmetic-intensity FP32 Roofline kernel over 128-bit beats
 *              num_beats = payload_bytes / 16 (1 .. 262144 beats = 16 B .. 4 MB)
 *              stages    = compute FMA/polynomial stages per beat (1, 4, 16, 64)
 */
void k26c_hls_kernels(
    const uint128_t *in_buf,
    uint128_t       *out_buf,
    uint32_t         mode,
    uint32_t         num_beats,
    uint32_t         stages,
    uint32_t         ctrl_in0,
    uint32_t         ctrl_in1,
    uint32_t        *ctrl_out0,
    uint32_t        *cycle_count
);

#endif /* K26C_HLS_KERNELS_H */
