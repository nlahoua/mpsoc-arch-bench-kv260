/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
/*
 * C++ Standard Benchmark (compiles cleanly under C++11, C++14, C++17, C++20, C++23)
 * Two architectural modes:
 *   - ZERO_COST (default): constexpr coefficients, templates, -fno-exceptions -fno-rtti
 *   - DYNAMIC_OOP        : virtual interface dispatch per step + exceptions/RTTI overhead
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <pthread.h>
#include <sched.h>
#include <stdexcept>
#include <vector>

extern "C" {
#include "../common/pmu_el0.h"
#include "../common/stats_ppm.h"
}

#ifndef LANG_LABEL
#define LANG_LABEL "cpp17_zerocost"
#endif

#if defined(DYNAMIC_OOP)
struct IController {
    virtual ~IController() = default;
    virtual float step(float meas) = 0;
};

struct DynMimoCtrl final : public IController {
    float s0 = 0.1f, s1 = 0.2f, s2 = 0.3f, s3 = 0.4f;
    float step(float meas) override {
        if (meas > 1e6f) throw std::runtime_error("range");
        float e0 = meas - s0;
        float y0 = s0 + 0.125f * e0 + 0.03125f * s1;
        float y1 = s1 * 0.9375f + 0.0625f * e0;
        float y2 = s2 * 0.875f + 0.125f * y0;
        float y3 = s3 * 0.75f + 0.25f * y2 - 0.0625f * y1;
        s0 = y0; s1 = y1; s2 = y2; s3 = y3;
        return y3;
    }
};
#endif

template <int N>
struct StaticMimoCtrl {
    static constexpr float K0 = 0.125f, K1 = 0.03125f, K2 = 0.9375f, K3 = 0.0625f;
    static constexpr float K4 = 0.875f, K5 = 0.75f, K6 = 0.25f;
    std::array<float, N> s{{0.1f, 0.2f, 0.3f, 0.4f}};
    inline float step(float meas) noexcept {
        float e0 = meas - s[0];
        float y0 = s[0] + K0 * e0 + K1 * s[1];
        float y1 = s[1] * K2 + K3 * e0;
        float y2 = s[2] * K4 + K0 * y0;
        float y3 = s[3] * K5 + K6 * y2 - K3 * y1;
        s[0] = y0; s[1] = y1; s[2] = y2; s[3] = y3;
        return y3;
    }
};

static float run_k1(uint32_t iters) {
#if defined(DYNAMIC_OOP)
    std::unique_ptr<IController> ctrl(new DynMimoCtrl());
    float acc = 0.0f;
    try {
        for (uint32_t i = 0; i < iters; ++i)
            acc += ctrl->step(static_cast<float>(i & 1023U) * 0.001f);
    } catch (...) {
        acc = -1.0f;
    }
    return acc;
#else
    StaticMimoCtrl<4> ctrl;
    float acc = 0.0f;
    for (uint32_t i = 0; i < iters; ++i)
        acc += ctrl.step(static_cast<float>(i & 1023U) * 0.001f);
    return acc;
#endif
}

template <int DIM>
static float run_matvec(uint32_t iters) {
    alignas(16) std::array<float, DIM * DIM> a{};
    alignas(16) std::array<float, DIM> x{}, y{};
    for (int i = 0; i < DIM * DIM; ++i) a[i] = static_cast<float>((i & 31) + 1) * 0.01f;
    for (int i = 0; i < DIM; ++i) x[i] = static_cast<float>(i + 1) * 0.1f;
    float acc = 0.0f;
    for (uint32_t k = 0; k < iters; ++k) {
        for (int r = 0; r < DIM; ++r) {
            float sum = 0.0f;
            for (int c = 0; c < DIM; ++c) sum += a[r * DIM + c] * x[c];
            y[r] = sum;
        }
        x[0] = y[0] * 0.015625f;
        acc += y[DIM - 1];
    }
    return acc;
}

static float run_k3(std::vector<float> &buf, uint32_t iters) {
    const size_t len = buf.size();
    for (size_t i = 0; i < len; ++i) buf[i] = static_cast<float>(i & 1023U) * 0.001f;
    for (uint32_t k = 0; k < iters; ++k) {
        for (size_t i = 1; i + 1 < len; ++i)
            buf[i] = 0.25f * buf[i - 1] + 0.5f * buf[i] + 0.25f * buf[i + 1];
    }
    return buf[len / 2];
}

struct ThreadArg {
    int cpu, kernel;
    uint32_t reps;
    double ns_cyc, total_ms;
    uint64_t *samples;
    float checksum;
};

static void *worker(void *vp) {
    auto *a = static_cast<ThreadArg *>(vp);
    cpu_set_t set; CPU_ZERO(&set); CPU_SET(a->cpu, &set);
    pthread_setaffinity_np(pthread_self(), sizeof(set), &set);
    std::vector<float> buf(a->kernel == 2 ? 4096 : 16, 0.0f);
    volatile float acc = 0.0f;
    uint64_t t_all0 = mono_raw_ns();
    for (uint32_t r = 0; r < a->reps; ++r) {
        uint64_t t0 = pmu_ccnt();
        float v = 0.0f;
        if (a->kernel == 0) v = run_k1(500);
        else if (a->kernel == 1) v = run_matvec<16>(20);
        else v = run_k3(buf, 2);
        uint64_t t1 = pmu_ccnt();
        acc = acc + v;
        if (a->samples) a->samples[r] = t1 - t0;
    }
    uint64_t t_all1 = mono_raw_ns();
    a->total_ms = static_cast<double>(t_all1 - t_all0) * 1e-6;
    a->checksum = acc;
    return nullptr;
}

int main(int argc, char **argv) {
    int cores = 1;
    uint32_t reps = 2000;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--cores") && i + 1 < argc) cores = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--reps") && i + 1 < argc) reps = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
    }
    if (cores < 1) cores = 1;
    if (cores > 4) cores = 4;
    double ns_cyc = 1.0 / pmu_calibrate_ghz();
    const char *knames[3] = { "k1_control", "k2_matvec16", "k3_stream4k" };
    std::printf("{\"lang\":\"%s\",\"cores\":%d,\"kernels\":[", LANG_LABEL, cores);
    for (int k = 0; k < 3; ++k) {
        pthread_t th[4];
        ThreadArg args[4] = {};
        std::vector<uint64_t> samp(reps, 0);
        for (int t = 0; t < cores; ++t) {
            args[t].cpu = t; args[t].kernel = k; args[t].reps = reps;
            args[t].ns_cyc = ns_cyc; args[t].samples = (t == 0) ? samp.data() : nullptr;
            pthread_create(&th[t], nullptr, worker, &args[t]);
        }
        double max_ms = 0.0;
        for (int t = 0; t < cores; ++t) {
            pthread_join(th[t], nullptr);
            if (args[t].total_ms > max_ms) max_ms = args[t].total_ms;
        }
        PpmStats st;
        stats_compute_cyc(samp.data(), reps, ns_cyc, &st);
        std::printf("%s{\"kernel\":\"%s\",\"total_ms\":%.3f,\"p50_ns\":%.2f,\"p999_ns\":%.2f,\"p9999_ns\":%.2f,\"max_ns\":%.2f,\"checksum\":%.4f}",
                    k ? "," : "", knames[k], max_ms, st.p50_ns, st.p999_ns, st.p9999_ns, st.max_ns, args[0].checksum);
    }
    std::printf("]}\n");
    return 0;
}
