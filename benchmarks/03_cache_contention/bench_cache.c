/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
/*
 * Module 03: Deep Cache Hierarchy, Prefetcher, ACP-vs-Core L2 Contention & False Sharing
 *   - Working-set curve: 4 KB .. 32 MB (L1-Fit <32KB, L2-Fit <=1MB, DDR4-Spill >2MB)
 *     + fine-grained 1..64 adjacent 64B cache lines
 *   - Random Pointer-Chasing vs Sequential HW-Prefetch vs __builtin_prefetch
 *   - ARMv8 PMU L1D_REFILL, L2D_REFILL, L2D_WB counters per point
 *   - L2 Contention: ACP 64B L2-Push latency while 0/1/2/3 neighbor A53 cores thrash L2
 *   - Multicore False Sharing (packed 64B line) vs alignas(64) padded counters (1/2/4 cores)
 */
#define _GNU_SOURCE
#include <pthread.h>
#include <sched.h>
#include <stdalign.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>

#include "../common/k26c_dev_helpers.h"
#include "../common/pmu_el0.h"
#include "../common/shm_reporter.h"

typedef struct {
    volatile int stop;
    int cpu;
    size_t bytes;
} ThrashArg;

static void *l2_thrash_worker(void *vp) {
    ThrashArg *a = (ThrashArg *)vp;
    cpu_set_t set; CPU_ZERO(&set); CPU_SET(a->cpu, &set);
    pthread_setaffinity_np(pthread_self(), sizeof(set), &set);
    uint64_t *buf = NULL;
    if (posix_memalign((void **)&buf, 64, a->bytes) != 0) return NULL;
    size_t n = a->bytes / sizeof(uint64_t);
    for (size_t i = 0; i < n; i += 8) buf[i] = i;
    uint64_t acc = 0;
    while (!__atomic_load_n(&a->stop, __ATOMIC_RELAXED)) {
        for (size_t i = 0; i < n; i += 8) {
            buf[i] = buf[i] + 1;
            acc += buf[i];
        }
    }
    (void)acc;
    free(buf);
    return NULL;
}

typedef struct {
    volatile uint64_t packed[4];
} PackedCounters;

typedef struct {
    alignas(64) volatile uint64_t v;
} PaddedCounter;

typedef struct {
    int cpu;
    int idx;
    int padded;
    uint64_t iters;
    PackedCounters *pk;
    PaddedCounter *pd;
    double ns_per_op;
} FsArg;

static void *fs_worker(void *vp) {
    FsArg *a = (FsArg *)vp;
    cpu_set_t set; CPU_ZERO(&set); CPU_SET(a->cpu, &set);
    pthread_setaffinity_np(pthread_self(), sizeof(set), &set);
    uint64_t t0 = mono_raw_ns();
    if (a->padded) {
        for (uint64_t i = 0; i < a->iters; ++i) a->pd[a->idx].v++;
    } else {
        for (uint64_t i = 0; i < a->iters; ++i) a->pk->packed[a->idx]++;
    }
    uint64_t t1 = mono_raw_ns();
    a->ns_per_op = (double)(t1 - t0) / (double)a->iters;
    return NULL;
}

static inline void do_not_optimize_u64(uint64_t x) {
    __asm__ volatile("" :: "r"(x) : "memory");
}

static uint32_t xorshift32(uint32_t *s) {
    uint32_t x = *s;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    *s = x; return x;
}

int main(int argc, char **argv) {
    const char *out_path = "mod03_cache.json";
    int fast_mode = 0;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--out") && i + 1 < argc) out_path = argv[++i];
        else if (!strcmp(argv[i], "--fast")) fast_mode = 1;
    }

    cpu_set_t set; CPU_ZERO(&set); CPU_SET(3, &set);
    sched_setaffinity(0, sizeof(set), &set);
    double ghz = pmu_calibrate_ghz();
    double ns_cyc = 1.0 / ghz;

    K26cHwCtx ctx;
    k26c_hw_open(&ctx);
    K26cTelemetryShm *shm = shm_reporter_open();

    FILE *fp = fopen(out_path, "w");
    if (!fp) { perror("fopen"); return 1; }
    fprintf(fp, "{\n  \"module\":\"03_cache_contention\",\"a53_ghz\":%.6f,\n", ghz);

    /* 1. Working-Set Curve: Random Pointer-Chase vs Sequential vs SW __builtin_prefetch */
    const size_t ws_sizes[] = {
        4096, 8192, 16384, 24576, 32768, 49152, 65536, 131072,
        262144, 524288, 786432, 1048576, 1572864, 2097152, 4194304,
        8388608, 16777216, 33554432
    };
    const size_t stride = 64; /* 1 cache line */
    const size_t max_bytes = 33554432;
    size_t *next_idx = NULL;
    uint64_t *arr = NULL;
    if (posix_memalign((void **)&next_idx, 64, max_bytes) != 0 ||
        posix_memalign((void **)&arr, 64, max_bytes) != 0) {
        fprintf(stderr, "alloc failed\n"); return 1;
    }

    fprintf(fp, "  \"working_set\":[\n");
    for (size_t wi = 0; wi < sizeof(ws_sizes) / sizeof(ws_sizes[0]); ++wi) {
        size_t bytes = ws_sizes[wi];
        size_t lines = bytes / stride;
        size_t accesses = fast_mode ? ((lines < 4096) ? 120000 : 40000)
                                    : ((lines < 4096) ? 1000000 : ((bytes <= 2097152) ? 400000 : 150000));

        /* Build single Hamiltonian cycle across all 64B cache lines */
        size_t *perm = (size_t *)malloc(lines * sizeof(size_t));
        for (size_t i = 0; i < lines; ++i) perm[i] = i;
        uint32_t rng = 0x13579BDFU + (uint32_t)wi;
        for (size_t i = lines - 1; i > 0; --i) {
            size_t j = xorshift32(&rng) % (i + 1);
            size_t tmp = perm[i]; perm[i] = perm[j]; perm[j] = tmp;
        }
        size_t step_u64 = stride / sizeof(uint64_t);
        for (size_t i = 0; i < lines; ++i) {
            size_t cur = perm[i];
            size_t nxt = perm[(i + 1) % lines];
            next_idx[cur * (stride / sizeof(size_t))] = nxt * (stride / sizeof(size_t));
            arr[cur * step_u64] = (uint64_t)(i + 1);
        }
        free(perm);

        /* Random Pointer Chase */
        size_t idx = 0;
        for (size_t i = 0; i < lines; ++i) idx = next_idx[idx];
        do_not_optimize_u64((uint64_t)idx);
        PmuSnap p0 = pmu_snap();
        for (size_t i = 0; i < accesses; ++i) idx = next_idx[idx];
        do_not_optimize_u64((uint64_t)idx);
        PmuSnap p1 = pmu_snap();
        PmuSnap dr = pmu_diff(p0, p1);
        double rand_ns = ((double)dr.cycles * ns_cyc) / (double)accesses;
        double rand_l1m = dr.l1d_access ? 100.0 * (double)dr.l1d_refill / (double)dr.l1d_access : 0.0;
        double rand_l2m = dr.l2d_access ? 100.0 * (double)dr.l2d_refill / (double)dr.l2d_access : 0.0;

        /* Sequential (HW Prefetcher) */
        uint64_t sink = 0;
        size_t cur = 0;
        p0 = pmu_snap();
        for (size_t i = 0; i < accesses; ++i) {
            sink += arr[cur];
            cur += step_u64;
            if (cur >= lines * step_u64) cur = 0;
        }
        do_not_optimize_u64(sink);
        p1 = pmu_snap();
        PmuSnap ds = pmu_diff(p0, p1);
        double seq_ns = ((double)ds.cycles * ns_cyc) / (double)accesses;

        /* Sequential + Software __builtin_prefetch (+8 lines ahead) */
        cur = 0;
        p0 = pmu_snap();
        for (size_t i = 0; i < accesses; ++i) {
            size_t pf = cur + 8 * step_u64;
            if (pf >= lines * step_u64) pf -= lines * step_u64;
            __builtin_prefetch(&arr[pf], 0, 3);
            sink += arr[cur];
            cur += step_u64;
            if (cur >= lines * step_u64) cur = 0;
        }
        do_not_optimize_u64(sink);
        p1 = pmu_snap();
        PmuSnap dp = pmu_diff(p0, p1);
        double pf_ns = ((double)dp.cycles * ns_cyc) / (double)accesses;

        fprintf(fp,
            "    %s{\"bytes\":%zu,\"lines\":%zu,\"rand_ns\":%.3f,\"seq_ns\":%.3f,\"sw_prefetch_ns\":%.3f,"
            "\"rand_l1_miss_pct\":%.2f,\"rand_l2_miss_pct\":%.2f,\"l2_wb\":%llu}",
            wi ? "," : "", bytes, lines, rand_ns, seq_ns, pf_ns, rand_l1m, rand_l2m,
            (unsigned long long)dr.l2d_wb);
        fprintf(fp, "\n");
        PpmStats st_ws;
        memset(&st_ws, 0, sizeof(st_ws));
        st_ws.p50_ns = rand_ns;
        st_ws.p99_ns = seq_ns;
        st_ws.p9999_ns = rand_ns;
        st_ws.max_ns = rand_ns;
        char stxt[64], sm[48];
        snprintf(stxt, sizeof(stxt), "Working-Set %zu KB", bytes / 1024);
        snprintf(sm, sizeof(sm), "%zuKB: %.1fns rnd / %.1fns seq", bytes / 1024, rand_ns, seq_ns);
        shm_reporter_update(shm, 3, PATH_L2_CACHE | (bytes > 1048576 ? PATH_DDR_STRESS : 0),
                            (uint32_t)(8 + wi * 3), "03 Cache & Contention", stxt,
                            0.0f, &st_ws, (float)rand_l1m, (float)rand_l2m);
        shm_reporter_set_mod_summary(shm, 3, MOD_RUNNING, (float)(8 + wi * 3), sm);
    }
    fprintf(fp, "  ],\n");

    /* 2. Fine-Grained L2 Cache-Line Sweep (1..64 adjacent 64B lines) */
    fprintf(fp, "  \"cache_lines_1_64\":[\n");
    for (size_t ln = 1; ln <= 64; ln *= 2) {
        size_t bytes = ln * 64;
        size_t accesses = fast_mode ? 200000 : 2000000;
        size_t step_u64 = 8;
        uint64_t sink = 0;
        PmuSnap p0 = pmu_snap();
        for (size_t i = 0; i < accesses; ++i) sink += arr[(i % ln) * step_u64];
        do_not_optimize_u64(sink);
        PmuSnap p1 = pmu_snap();
        PmuSnap d = pmu_diff(p0, p1);
        double ns = ((double)d.cycles * ns_cyc) / (double)accesses;
        fprintf(fp, "    %s{\"lines\":%zu,\"bytes\":%zu,\"ns_per_access\":%.3f}\n",
                ln > 1 ? "," : "", ln, bytes, ns);
    }
    fprintf(fp, "  ],\n");

    /* 3. L2 Contention: Neighbor A53 cores (0,1,2,3) thrashing shared 1 MB L2 vs ACP & Local L2 read */
    fprintf(fp, "  \"l2_contention\":[\n");
    for (int nt = 0; nt <= 3; ++nt) {
        ThrashArg ta[3];
        pthread_t th[3];
        memset(ta, 0, sizeof(ta));
        for (int t = 0; t < nt; ++t) {
            ta[t].cpu = t; /* cores 0, 1, 2 thrash while core 3 measures */
            ta[t].bytes = 2 * 1024 * 1024;
            pthread_create(&th[t], NULL, l2_thrash_worker, &ta[t]);
        }
        usleep(fast_mode ? 8000 : 50000);

        /* Measure 256 KB working-set L2 latency on core 3 */
        size_t lines = 262144 / 64;
        size_t step_sz = 64 / sizeof(size_t);
        for (size_t i = 0; i < lines; ++i) next_idx[i * step_sz] = ((i + 1) % lines) * step_sz;
        size_t idx = 0;
        size_t cacc = fast_mode ? 80000 : 400000;
        PmuSnap p0 = pmu_snap();
        for (size_t i = 0; i < cacc; ++i) idx = next_idx[idx];
        do_not_optimize_u64((uint64_t)idx);
        PmuSnap p1 = pmu_snap();
        PmuSnap d = pmu_diff(p0, p1);
        double l2_ns = ((double)d.cycles * ns_cyc) / (double)cacc;
        double l2_miss = d.l2d_access ? 100.0 * (double)d.l2d_refill / (double)d.l2d_access : 0.0;

        /* Also measure ACP 64B push->CPU L2 read latency under contention if ACP present */
        double acp_e2e_ns = -1.0;
        if (ctx.fd >= 0 && ctx.acp && r32(ctx.acp, ACP_REG_MAGIC) == K26C_MAGIC_ACP) {
            struct k26c_buf_req req = { 0, K26C_BUF_WB_CACHEABLE, 65536, 0 };
            if (ioctl(ctx.fd, K26C_IOC_ALLOC_BUF, &req) == 0) {
                volatile uint32_t *wb = (volatile uint32_t *)mmap(NULL, req.size, PROT_READ | PROT_WRITE, MAP_SHARED, ctx.fd, K26C_MMAP_SLOT0_OFF);
                if (wb != MAP_FAILED) {
                    w32(ctx.acp, ACP_REG_ADDR_LO, (uint32_t)(req.phys_addr & 0xFFFFFFFFULL));
                    w32(ctx.acp, ACP_REG_ADDR_HI, (uint32_t)(req.phys_addr >> 32));
                    w32(ctx.acp, ACP_REG_COUNT, 1U);
                    w32(ctx.acp, ACP_REG_STRIDE, 0U);
                    w32(ctx.acp, ACP_REG_AXATTR, ACP_AXATTR_DEFAULT);
                    uint64_t sum = 0;
                    const uint32_t reps = fast_mode ? 3000 : 20000;
                    for (uint32_t r = 0; r < reps; ++r) {
                        uint32_t seed = r + 1U;
                        wb[0] = 0;
                        __asm__ volatile("dmb sy" ::: "memory");
                        w32(ctx.acp, ACP_REG_SEED, seed);
                        uint64_t t0 = pmu_ccnt();
                        w32(ctx.acp, ACP_REG_CTRL, ACP_CTRL_START | ACP_CTRL_MODE_64B);
                        uint32_t g = 0;
                        while (wb[0] != seed && g < 100000U) g++;
                        sum += pmu_ccnt() - t0;
                    }
                    acp_e2e_ns = ((double)sum * ns_cyc) / (double)reps;
                    munmap((void *)wb, req.size);
                }
            }
        }
        (void)idx;

        for (int t = 0; t < nt; ++t) {
            __atomic_store_n(&ta[t].stop, 1, __ATOMIC_RELAXED);
            pthread_join(th[t], NULL);
        }
        fprintf(fp, "    %s{\"thrash_cores\":%d,\"l2_256k_ns\":%.3f,\"l2_miss_pct\":%.2f,\"acp_64b_e2e_ns\":%.3f}\n",
                nt ? "," : "", nt, l2_ns, l2_miss, acp_e2e_ns);
        PpmStats st_c;
        memset(&st_c, 0, sizeof(st_c));
        st_c.p50_ns = l2_ns;
        st_c.p99_ns = (acp_e2e_ns > 0.0) ? acp_e2e_ns : l2_ns;
        st_c.max_ns = (acp_e2e_ns > l2_ns) ? acp_e2e_ns : l2_ns;
        char stxt[64], lg[80];
        snprintf(stxt, sizeof(stxt), "L2 Contention (%d Thrasher)", nt);
        snprintf(lg, sizeof(lg), "[M03] %d Thrasher: L2=%.1fns (miss %.1f%%) ACP=%.0fns", nt, l2_ns, l2_miss, acp_e2e_ns);
        shm_reporter_update(shm, 3, PATH_L2_CACHE | PATH_ACP_L2 | (nt > 0 ? PATH_DDR_STRESS : 0),
                            (uint32_t)(65 + nt * 6), "03 Cache & Contention", stxt,
                            0.0f, &st_c, 0.0f, (float)l2_miss);
        shm_reporter_push_log(shm, lg);
    }
    fprintf(fp, "  ],\n");

    /* 4. Multicore False Sharing vs alignas(64) */
    fprintf(fp, "  \"false_sharing\":[\n");
    PackedCounters pk;
    PaddedCounter pd[4];
    int fs_first = 1;
    const int ncs[3] = { 1, 2, 4 };
    for (int ci = 0; ci < 3; ++ci) {
        int nc = ncs[ci];
        for (int padded = 0; padded <= 1; ++padded) {
            memset(&pk, 0, sizeof(pk));
            memset(pd, 0, sizeof(pd));
            pthread_t th[4];
            FsArg args[4];
            for (int t = 0; t < nc; ++t) {
                args[t].cpu = t; args[t].idx = t; args[t].padded = padded;
                args[t].iters = fast_mode ? 2000000ULL : 20000000ULL; args[t].pk = &pk; args[t].pd = pd;
                pthread_create(&th[t], NULL, fs_worker, &args[t]);
            }
            double sum = 0.0;
            for (int t = 0; t < nc; ++t) { pthread_join(th[t], NULL); sum += args[t].ns_per_op; }
            fprintf(fp, "    %s{\"cores\":%d,\"layout\":\"%s\",\"ns_per_inc\":%.3f}\n",
                    fs_first ? "" : ",", nc, padded ? "alignas64_padded" : "false_sharing_packed", sum / nc);
            if (shm) {
                char sm[48];
                snprintf(sm, sizeof(sm), "%dC %s: %.1fns/inc", nc, padded ? "align64" : "packed", sum / nc);
                shm_reporter_set_mod_summary(shm, 3, MOD_RUNNING, (float)(88 + ci * 4), sm);
            }
            fs_first = 0;
        }
    }
    fprintf(fp, "  ]\n}\n");
    fclose(fp);
    free(next_idx); free(arr);
    printf("[03_cache_contention] Wrote %s\n", out_path);
    shm_reporter_close(shm);
    k26c_hw_close(&ctx);
    return 0;
}
