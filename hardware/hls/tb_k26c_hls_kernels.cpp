/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#include "k26c_hls_kernels.h"
#include <cmath>
#include <cstdio>

static uint32_t f2u(float f) { union { float f; uint32_t u; } c; c.f = f; return c.u; }
static float u2f(uint32_t u) { union { float f; uint32_t u; } c; c.u = u; return c.f; }

int main(void) {
    uint128_t in_buf[16];
    uint128_t out_buf[16];
    for (int i = 0; i < 16; ++i) {
        uint128_t v = 0;
        for (int k = 0; k < 4; ++k) {
            v.range(k * 32 + 31, k * 32) = f2u(0.5f * (float)(i * 4 + k));
        }
        in_buf[i] = v;
        out_buf[i] = 0;
    }

    uint32_t ctrl_out = 0, cyc = 0;
    k26c_hls_kernels(in_buf, out_buf, 0U, 0U, 1U, f2u(0.25f), f2u(1.0f), &ctrl_out, &cyc);
    std::printf("Mode 0 control_out=%.6f cyc=%u\n", u2f(ctrl_out), cyc);

    k26c_hls_kernels(in_buf, out_buf, 1U, 16U, 1U, 0U, 0U, &ctrl_out, &cyc);
    float ref0 = 0.0f * 0.998046875f + 0.5f * 0.0078125f + 0.03125f;
    float got0 = u2f(out_buf[0].range(31, 0));
    float err0 = std::fabs(got0 - ref0);
    std::printf("Mode 1 (stages=1) ref0=%.6f got0=%.6f err=%.2e beats=%u\n", ref0, got0, err0, ctrl_out);
    if (err0 > 1e-6f || ctrl_out != 16U) return 1;

    k26c_hls_kernels(in_buf, out_buf, 1U, 16U, 4U, 0U, 0U, &ctrl_out, &cyc);
    std::printf("Mode 1 (stages=4) out0=%.6f beats=%u\n", u2f(out_buf[0].range(31, 0)), ctrl_out);
    return (ctrl_out == 16U) ? 0 : 1;
}
