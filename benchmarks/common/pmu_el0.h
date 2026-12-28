/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
/*
 * Zero-syscall ARMv8-A EL0 PMU access (requires kv260_bench_kmod.ko loaded).
 * Configured events on Cortex-A53:
 *   PMCCNTR_EL0 : CPU cycles @ 1.333333 GHz (0.750 ns/cycle)
 *   cntr 0      : 0x04 L1D_CACHE
 *   cntr 1      : 0x03 L1D_CACHE_REFILL
 *   cntr 2      : 0x16 L2D_CACHE
 *   cntr 3      : 0x17 L2D_CACHE_REFILL
 *   cntr 4      : 0x18 L2D_CACHE_WB
 *   cntr 5      : 0x19 BUS_ACCESS
 */
#ifndef PMU_EL0_H
#define PMU_EL0_H

#include <stdint.h>
#include <time.h>
#if defined(__aarch64__) && defined(__linux__)
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>
#endif

typedef struct {
    uint64_t cycles;
    uint64_t l1d_access;
    uint64_t l1d_refill;
    uint64_t l2d_access;
    uint64_t l2d_refill;
    uint64_t l2d_wb;
    uint64_t bus_access;
} PmuSnap;

static inline uint64_t mono_raw_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC_RAW, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

#if defined(__aarch64__)
#if defined(__linux__)
__attribute__((constructor))
static void pmu_auto_init(void) {
    int fd = open("/dev/kv260_bench_v2", O_RDWR);
    if (fd < 0)
        fd = open("/dev/kv260_bench", O_RDWR);
    if (fd >= 0) {
        (void)ioctl(fd, _IO('K', 0x07));
        close(fd);
    }
}
#endif

static inline uint64_t pmu_ccnt(void) {
    uint64_t v;
    __asm__ volatile("isb; mrs %0, pmccntr_el0" : "=r"(v) :: "memory");
    return v;
}

static inline uint64_t pmu_evcnt(int idx) {
    uint64_t v = 0;
    switch (idx) {
    case 0: __asm__ volatile("mrs %0, pmevcntr0_el0" : "=r"(v)); break;
    case 1: __asm__ volatile("mrs %0, pmevcntr1_el0" : "=r"(v)); break;
    case 2: __asm__ volatile("mrs %0, pmevcntr2_el0" : "=r"(v)); break;
    case 3: __asm__ volatile("mrs %0, pmevcntr3_el0" : "=r"(v)); break;
    case 4: __asm__ volatile("mrs %0, pmevcntr4_el0" : "=r"(v)); break;
    case 5: __asm__ volatile("mrs %0, pmevcntr5_el0" : "=r"(v)); break;
    default: break;
    }
    return v;
}

static inline PmuSnap pmu_snap(void) {
    PmuSnap s;
    __asm__ volatile("isb" ::: "memory");
    s.cycles     = pmu_ccnt();
    s.l1d_access = pmu_evcnt(0);
    s.l1d_refill = pmu_evcnt(1);
    s.l2d_access = pmu_evcnt(2);
    s.l2d_refill = pmu_evcnt(3);
    s.l2d_wb     = pmu_evcnt(4);
    s.bus_access = pmu_evcnt(5);
    return s;
}
#else
static inline uint64_t pmu_ccnt(void) { return mono_raw_ns(); }
static inline uint64_t pmu_evcnt(int idx) { (void)idx; return 0; }
static inline PmuSnap pmu_snap(void) {
    PmuSnap s = { mono_raw_ns(), 0, 0, 0, 0, 0, 0 };
    return s;
}
#endif

static inline PmuSnap pmu_diff(PmuSnap a, PmuSnap b) {
    PmuSnap d;
    d.cycles     = b.cycles - a.cycles;
    d.l1d_access = b.l1d_access - a.l1d_access;
    d.l1d_refill = b.l1d_refill - a.l1d_refill;
    d.l2d_access = b.l2d_access - a.l2d_access;
    d.l2d_refill = b.l2d_refill - a.l2d_refill;
    d.l2d_wb     = b.l2d_wb - a.l2d_wb;
    d.bus_access = b.bus_access - a.bus_access;
    return d;
}

/* Measure real A53 clock Hz against CLOCK_MONOTONIC_RAW (or reuse K26C_A53_GHZ env) */
static inline double pmu_calibrate_ghz(void) {
#if defined(__linux__)
    const char *env = getenv("K26C_A53_GHZ");
    if (env && env[0] != '\0') {
        double v = strtod(env, NULL);
        if (v > 0.5 && v < 4.0) return v;
    }
#endif
    uint64_t c0 = pmu_ccnt();
    uint64_t t0 = mono_raw_ns();
    while (mono_raw_ns() - t0 < 20000000ULL) {}
    uint64_t c1 = pmu_ccnt();
    uint64_t t1 = mono_raw_ns();
    if (t1 <= t0) return 1.333333;
    return (double)(c1 - c0) / (double)(t1 - t0);
}

#endif /* PMU_EL0_H */
