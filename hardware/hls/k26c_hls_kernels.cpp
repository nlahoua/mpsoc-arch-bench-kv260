/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#include "k26c_hls_kernels.h"

static inline float u32_to_f32(uint32_t u) {
    union { uint32_t u; float f; } c;
    c.u = u;
    return c.f;
}

static inline uint32_t f32_to_u32(float f) {
    union { uint32_t u; float f; } c;
    c.f = f;
    return c.u;
}

/* Mode 0: Low-Latency MIMO Control / Biquad + Kalman Step (small-packet offload) */
static uint32_t run_control_step(uint32_t in0, uint32_t in1) {
#pragma HLS INLINE off
    static float s[4] = {0.1f, 0.2f, 0.3f, 0.4f};
#pragma HLS ARRAY_PARTITION variable=s complete dim=1
    float meas = u32_to_f32(in0);
    float ref  = u32_to_f32(in1);
    float err  = ref - meas;
    float y0, y1, y2, y3;
    y0 = s[0] + 0.125f * err + 0.03125f * s[1];
    y1 = s[1] * 0.9375f + 0.0625f * err;
    y2 = s[2] * 0.875f + 0.125f * y0;
    y3 = s[3] * 0.75f + 0.25f * y2 - 0.0625f * y1;
    s[0] = y0;
    s[1] = y1;
    s[2] = y2;
    s[3] = y3;
    return f32_to_u32(y3);
}

/* Mode 1: Configurable Arithmetic-Intensity Roofline Kernel (on-chip 64-beat tile) */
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
) {
#pragma HLS INTERFACE m_axi port=in_buf  offset=slave bundle=gmem max_read_burst_length=64  depth=256
#pragma HLS INTERFACE m_axi port=out_buf offset=slave bundle=gmem max_write_burst_length=64 depth=256
#pragma HLS INTERFACE s_axilite port=in_buf      bundle=control
#pragma HLS INTERFACE s_axilite port=out_buf     bundle=control
#pragma HLS INTERFACE s_axilite port=mode        bundle=control
#pragma HLS INTERFACE s_axilite port=num_beats   bundle=control
#pragma HLS INTERFACE s_axilite port=stages      bundle=control
#pragma HLS INTERFACE s_axilite port=ctrl_in0    bundle=control
#pragma HLS INTERFACE s_axilite port=ctrl_in1    bundle=control
#pragma HLS INTERFACE s_axilite port=ctrl_out0   bundle=control
#pragma HLS INTERFACE s_axilite port=cycle_count bundle=control
#pragma HLS INTERFACE s_axilite port=return      bundle=control

    uint32_t work_ticks = 0;
    if (mode == 0U) {
        uint32_t r = run_control_step(ctrl_in0, ctrl_in1);
        *ctrl_out0 = r;
        work_ticks = 1U;
    } else {
        uint32_t n = (num_beats > 262144U) ? 262144U : num_beats;
        /* Fixed 1-stage fast pipelined streaming path when stages == 1 (II=1 peak bandwidth) */
        if (stages <= 1U) {
        ROOFLINE_FAST:
            for (uint32_t i = 0; i < n; ++i) {
#pragma HLS PIPELINE II=1
                uint128_t b = in_buf[i];
                uint128_t o = 0;
                float x0 = u32_to_f32(b.range(31, 0));
                float x1 = u32_to_f32(b.range(63, 32));
                float x2 = u32_to_f32(b.range(95, 64));
                float x3 = u32_to_f32(b.range(127, 96));
                float n0 = x0 * 0.998046875f + x1 * 0.0078125f + 0.03125f;
                float n1 = x1 * 0.998046875f + x2 * 0.0078125f - 0.03125f;
                float n2 = x2 * 0.998046875f + x3 * 0.0078125f + 0.0078125f;
                float n3 = x3 * 0.998046875f + x0 * 0.0078125f - 0.0078125f;
                o.range(31, 0)   = f32_to_u32(n0);
                o.range(63, 32)  = f32_to_u32(n1);
                o.range(95, 64)  = f32_to_u32(n2);
                o.range(127, 96) = f32_to_u32(n3);
                out_buf[i] = o;
                work_ticks++;
            }
        } else {
            uint128_t tile_a[64];
            uint128_t tile_b[64];
            const uint32_t n_stg = (stages == 0U) ? 1U : ((stages > 64U) ? 64U : stages);
        ROOFLINE_TILES:
            for (uint32_t base = 0; base < n; base += 64U) {
#pragma HLS PIPELINE off
                uint32_t chunk = ((n - base) > 64U) ? 64U : (n - base);
            TILE_RD:
                for (uint32_t j = 0; j < chunk; ++j) {
#pragma HLS PIPELINE II=1
#pragma HLS LOOP_TRIPCOUNT min=16 max=64
                    tile_a[j] = in_buf[base + j];
                }
            STAGE_LOOP:
                for (uint32_t s = 0; s < n_stg; ++s) {
#pragma HLS LOOP_FLATTEN off
#pragma HLS PIPELINE off
#pragma HLS LOOP_TRIPCOUNT min=2 max=64
                    bool even = ((s & 1U) == 0U);
                TILE_COMP:
                    for (uint32_t j = 0; j < chunk; ++j) {
#pragma HLS PIPELINE II=1
#pragma HLS LOOP_TRIPCOUNT min=16 max=64
                        uint128_t b = even ? tile_a[j] : tile_b[j];
                        uint128_t o = 0;
                        float x0 = u32_to_f32(b.range(31, 0));
                        float x1 = u32_to_f32(b.range(63, 32));
                        float x2 = u32_to_f32(b.range(95, 64));
                        float x3 = u32_to_f32(b.range(127, 96));
                        float n0 = x0 * 0.998046875f + x1 * 0.0078125f + 0.03125f;
                        float n1 = x1 * 0.998046875f + x2 * 0.0078125f - 0.03125f;
                        float n2 = x2 * 0.998046875f + x3 * 0.0078125f + 0.0078125f;
                        float n3 = x3 * 0.998046875f + x0 * 0.0078125f - 0.0078125f;
                        o.range(31, 0)   = f32_to_u32(n0);
                        o.range(63, 32)  = f32_to_u32(n1);
                        o.range(95, 64)  = f32_to_u32(n2);
                        o.range(127, 96) = f32_to_u32(n3);
                        if (even)
                            tile_b[j] = o;
                        else
                            tile_a[j] = o;
                    }
                }
                bool odd_total = ((n_stg & 1U) != 0U);
            TILE_WR:
                for (uint32_t j = 0; j < chunk; ++j) {
#pragma HLS PIPELINE II=1
#pragma HLS LOOP_TRIPCOUNT min=16 max=64
                    out_buf[base + j] = odd_total ? tile_b[j] : tile_a[j];
                }
                work_ticks += chunk;
            }
        }
        *ctrl_out0 = work_ticks;
    }
    *cycle_count = work_ticks;
}
