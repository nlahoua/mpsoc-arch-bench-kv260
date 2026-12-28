/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
/*
 * Module 02: Core Scaling (1C / 2C / 4C) & OS Architecture Comparison
 *   - Modes:
 *       1) linux_smp     : standard CFS scheduler (all cores)
 *       2) isol_rt       : SCHED_FIFO prio 90 + mlockall + pinned core
 *       3) amp_el1       : EL1 Core-Lockdown (local_irq_save) via /dev/kv260_bench
 *       4) r5f_tcm       : Cortex-R5F_0 bare-metal TCM (via Dual-Port BRAM IPC)
 *   - Measures both single-instance loop determinism (PPM tails) and multi-core scaling (1/2/4 cores).
 */
#define _GNU_SOURCE
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>

#include "../common/k26c_dev_helpers.h"
#include "../common/pmu_el0.h"
#include "../common/shm_reporter.h"
#include "../common/stats_ppm.h"

typedef struct {
    int cpu;
    int use_rt;
    uint32_t iters;
    double ns_cyc;
    uint64_t *samples;
    double throughput_kops;
    float checksum;
} WorkerArg;

static inline float control_step(float *s, float meas) {
    float e0 = meas - s[0];
    float y0 = s[0] + 0.125f * e0 + 0.03125f * s[1];
    float y1 = s[1] * 0.9375f + 0.0625f * e0;
    float y2 = s[2] * 0.875f + 0.125f * y0;
    float y3 = s[3] * 0.75f + 0.25f * y2 - 0.0625f * y1;
    s[0] = y0; s[1] = y1; s[2] = y2; s[3] = y3;
    return y3;
}

static void *worker_fn(void *vp) {
    WorkerArg *a = (WorkerArg *)vp;
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(a->cpu, &set);
    pthread_setaffinity_np(pthread_self(), sizeof(set), &set);

    if (a->use_rt) {
        struct sched_param sp = { .sched_priority = 90 };
        pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
    }

    float state[4] = { 0.1f, 0.2f, 0.3f, 0.4f };
    float acc = 0.0f;
    /* Warmup */
    for (int i = 0; i < 2000; ++i) acc += control_step(state, (float)(i & 255) * 0.001f);

    uint64_t t_all0 = mono_raw_ns();
    for (uint32_t i = 0; i < a->iters; ++i) {
        uint64_t t0 = pmu_ccnt();
        /* 20 chained control steps per sample (~200 ns -> clean tail visibility) */
        for (int k = 0; k < 20; ++k) acc += control_step(state, (float)((i + k) & 1023U) * 0.001f);
        uint64_t t1 = pmu_ccnt();
        if (a->samples) a->samples[i] = t1 - t0;
    }
    uint64_t t_all1 = mono_raw_ns();
    double sec = (double)(t_all1 - t_all0) * 1e-9;
    a->throughput_kops = (sec > 0.0) ? ((double)a->iters * 20.0 / sec) / 1000.0 : 0.0;
    a->checksum = acc;
    return NULL;
}

static void emit(FILE *fp, int *first, const char *mode, int cores, const char *bind_kind,
                 double total_kops, const PpmStats *st) {
    if (!*first) fprintf(fp, ",\n");
    *first = 0;
    fprintf(fp,
        "    {\"mode\":\"%s\",\"cores\":%d,\"bind\":\"%s\",\"total_kops\":%.2f,\"stats\":",
        mode, cores, bind_kind, total_kops);
    stats_write_json(fp, st);
    fprintf(fp, "}");
}

int main(int argc, char **argv) {
    const char *out_path = "mod02_cores_os.json";
    const char *bind_kind = "affinity";
    const char *mode_tag = "auto";
    uint32_t iters = 100000;
    int max_cores = 4;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--out") && i + 1 < argc) out_path = argv[++i];
        else if (!strcmp(argv[i], "--bind") && i + 1 < argc) bind_kind = argv[++i];
        else if (!strcmp(argv[i], "--mode-tag") && i + 1 < argc) mode_tag = argv[++i];
        else if (!strcmp(argv[i], "--iters") && i + 1 < argc) iters = (uint32_t)strtoul(argv[++i], NULL, 10);
        else if (!strcmp(argv[i], "--max-cores") && i + 1 < argc) max_cores = atoi(argv[++i]);
    }
    mlockall(MCL_CURRENT | MCL_FUTURE);

    double ghz = pmu_calibrate_ghz();
    double ns_cyc = 1.0 / ghz;
    K26cHwCtx ctx;
    k26c_hw_open(&ctx);
    K26cTelemetryShm *shm = shm_reporter_open();

    FILE *fp = fopen(out_path, "w");
    if (!fp) { perror("fopen"); return 1; }
    fprintf(fp, "{\n  \"module\":\"02_cores_and_os\",\"a53_ghz\":%.6f,\"mode_tag\":\"%s\",\"results\":[\n",
            ghz, mode_tag);
    int first = 1;

    const int core_counts[3] = { 1, 2, 4 };
    int start_cpu_rt = 3;

    for (int ci = 0; ci < 3; ++ci) {
        int nc = core_counts[ci];
        if (nc > max_cores) continue;

        for (int rt = 0; rt <= 1; ++rt) {
            pthread_t th[4];
            WorkerArg args[4];
            memset(args, 0, sizeof(args));
            uint64_t *samp0 = (uint64_t *)malloc(iters * sizeof(uint64_t));
            for (int t = 0; t < nc; ++t) {
                args[t].cpu = (nc == 1 && rt) ? start_cpu_rt : (t % 4);
                args[t].use_rt = rt;
                args[t].iters = iters;
                args[t].ns_cyc = ns_cyc;
                args[t].samples = (t == 0) ? samp0 : NULL;
                pthread_create(&th[t], NULL, worker_fn, &args[t]);
            }
            double sum_kops = 0.0;
            for (int t = 0; t < nc; ++t) {
                pthread_join(th[t], NULL);
                sum_kops += args[t].throughput_kops;
            }
            PpmStats st;
            stats_compute_cyc(samp0, iters, ns_cyc, &st);
            emit(fp, &first, rt ? "isol_rt_fifo" : "linux_smp_cfs", nc, bind_kind, sum_kops, &st);
            if (rt) shm_reporter_set_core_modes(shm, CORE_MODE_SMP, CORE_MODE_SMP, CORE_MODE_ISOL_RT, CORE_MODE_ISOL_RT, CORE_MODE_R5F_TCM);
            else    shm_reporter_set_core_modes(shm, CORE_MODE_SMP, CORE_MODE_SMP, CORE_MODE_SMP, CORE_MODE_SMP, CORE_MODE_R5F_TCM);
            char stxt[64];
            snprintf(stxt, sizeof(stxt), "%s %dC (%s)", rt ? "SCHED_FIFO RT" : "Linux SMP", nc, bind_kind);
            shm_reporter_update(shm, 2, PATH_L2_CACHE, 15 + ci * 20 + rt * 10,
                                "02 Cores & OS", stxt, (float)(sum_kops / 1000.0), &st, 0, 0);
            if (shm) {
                char sm[48];
                snprintf(sm, sizeof(sm), "%dC %s %.0f kOp/s", nc, rt ? "RT" : "SMP", sum_kops);
                shm_reporter_set_mod_summary(shm, 2, MOD_RUNNING, (float)(15 + ci * 20 + rt * 10), sm);
            }
            free(samp0);
        }
    }

    /* AMP Bare-Metal-Equivalence EL1 Core-Lockdown on cpu3 */
    if (ctx.fd >= 0) {
        cpu_set_t set;
        CPU_ZERO(&set);
        CPU_SET(3, &set);
        sched_setaffinity(0, sizeof(set), &set);

        uint32_t amp_n = (iters > 100000U) ? 100000U : iters;
        struct k26c_amp_req ar;
        memset(&ar, 0, sizeof(ar));
        ar.mode = 0; /* pure compute */
        ar.iters = amp_n;
        if (ioctl(ctx.fd, K26C_IOC_RUN_AMP_BENCH, &ar) == 0) {
            uint64_t *abuf = (uint64_t *)mmap(NULL, (size_t)K26C_MAX_IRQ_SAMPLES * sizeof(uint64_t),
                                              PROT_READ, MAP_SHARED, ctx.fd, K26C_MMAP_AMPBUF_OFF);
            if (abuf != MAP_FAILED) {
                PpmStats st;
                stats_compute_cyc(abuf, ar.actual_iters, ns_cyc, &st);
                double kops = ((double)ar.actual_iters / ((double)ar.total_cycles * ns_cyc * 1e-9)) / 1000.0;
                emit(fp, &first, "amp_el1_lockdown_compute", 1, "cpu3_irqoff", kops, &st);
                munmap(abuf, (size_t)K26C_MAX_IRQ_SAMPLES * sizeof(uint64_t));
            }
        }

        /* Mode 1: AMP EL1-Lockdown + PL ACP 64B L2-Cache Push */
        if (ctx.acp && r32(ctx.acp, ACP_REG_MAGIC) == K26C_MAGIC_ACP) {
            struct k26c_buf_req breq = { 0, K26C_BUF_WB_CACHEABLE, 65536, 0 };
            if (ioctl(ctx.fd, K26C_IOC_ALLOC_BUF, &breq) == 0) {
                memset(&ar, 0, sizeof(ar));
                ar.mode = 1;
                ar.iters = (iters > 20000U) ? 20000U : iters;
                ar.acp_slot = 0;
                ar.acp_offset = 0;
                if (ioctl(ctx.fd, K26C_IOC_RUN_AMP_BENCH, &ar) == 0 && ar.actual_iters > 0) {
                    uint64_t *abuf = (uint64_t *)mmap(NULL, (size_t)K26C_MAX_IRQ_SAMPLES * sizeof(uint64_t),
                                                      PROT_READ, MAP_SHARED, ctx.fd, K26C_MMAP_AMPBUF_OFF);
                    if (abuf != MAP_FAILED) {
                        PpmStats st;
                        stats_compute_cyc(abuf, ar.actual_iters, ns_cyc, &st);
                        double kops = ((double)ar.actual_iters / ((double)ar.total_cycles * ns_cyc * 1e-9)) / 1000.0;
                        emit(fp, &first, "amp_el1_lockdown_acp_l2", 1, "cpu3_irqoff_acp", kops, &st);
                        shm_reporter_set_core_modes(shm, CORE_MODE_SMP, CORE_MODE_SMP, CORE_MODE_ISOL_RT, CORE_MODE_AMP_EL1, CORE_MODE_R5F_TCM);
                        shm_reporter_update(shm, 2, PATH_ACP_L2 | PATH_L2_CACHE, 88,
                                            "02 Cores & OS", "AMP EL1 + ACP L2", (float)(kops / 1000.0), &st, 0, 0);
                        if (shm) {
                            char sm[48], lg[80];
                            snprintf(sm, sizeof(sm), "AMP %.0f ns | p99.99 %.0f ns", st.p50_ns, st.p9999_ns);
                            snprintf(lg, sizeof(lg), "[M02] AMP EL1+ACP: p50=%.0f ns, max=%.0f ns", st.p50_ns, st.max_ns);
                            shm_reporter_set_mod_summary(shm, 2, MOD_RUNNING, 88.0f, sm);
                            shm_reporter_push_log(shm, lg);
                        }
                        munmap(abuf, (size_t)K26C_MAX_IRQ_SAMPLES * sizeof(uint64_t));
                    }
                } else {
                    fprintf(stderr, "[02] WARN: amp_el1_lockdown_acp_l2 bailed early (actual_iters=%u)\n", ar.actual_iters);
                }
            }
        }
    }

    /* Cortex-R5F_0 Bare-Metal TCM Baseline (identical K1 control kernel!) */
    if (k26c_r5f_present(&ctx)) {
        uint32_t r5_iters = 200000U;
        if (k26c_r5f_send_cmd(&ctx, R5F_CMD_KERNEL_BENCH, r5_iters, R5F_KERN_CONTROL, 0, 0, 5000U) == 0) {
            double r5_ns = 1e9 / (double)K26C_R5F_CLK_HZ;
            double total_ns = (double)ctx.ipc->r5f.result_avg_cyc * r5_ns;
            double per_step_ns = total_ns / (double)r5_iters;
            double kops = ((double)r5_iters / (total_ns * 1e-9)) / 1000.0;
            PpmStats st;
            stats_compute_ns(&per_step_ns, 1, &st);
            emit(fp, &first, "r5f_baremetal_tcm_k1", 1, "tcm_0wait", kops, &st);
            shm_reporter_set_core_modes(shm, CORE_MODE_SMP, CORE_MODE_SMP, CORE_MODE_ISOL_RT, CORE_MODE_ISOL_RT, CORE_MODE_R5F_TCM);
            shm_reporter_update(shm, 2, PATH_TCM_R5F | PATH_IPC_BRAM, 98,
                                "02 Cores & OS", "R5F_0 Bare-Metal TCM", (float)(kops / 1000.0), &st, 0, 0);
            if (shm) {
                char lg[80];
                snprintf(lg, sizeof(lg), "[M02] R5F_0 TCM K1: %.1f ns/step (%.0f kOp/s)", per_step_ns, kops);
                shm_reporter_push_log(shm, lg);
            }
        }
    }

    fprintf(fp, "\n  ]\n}\n");
    fclose(fp);
    printf("[02_cores_and_os] Wrote %s\n", out_path);
    shm_reporter_close(shm);
    k26c_hw_close(&ctx);
    return 0;
}
