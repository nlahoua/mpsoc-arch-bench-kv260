/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
/*
 * Module 04: Dual-Domain IRQ Latency, Periodic Jitter & Tail-Latency Traps
 *   - PL cycle counter (200 MHz = 5 ns) vs A53 PMCCNTR_EL0 (1.333 GHz = 0.75 ns)
 *   - Separates pure GIC IRQ entry latency from AXI HPM0/LPD MMIO read/ack offset
 *   - Modes:
 *       el1_100khz   : A53 EL1 Hard-IRQ (SPI 89) via /dev/kv260_bench
 *       uio_20khz    : A53 EL0 Userspace generic-uio SCHED_FIFO (SPI 91)
 *       r5f_20khz    : Cortex-R5F_0 Bare-Metal TCM GIC 122 (SPI 90)
 *       r5f_100khz   : Cortex-R5F_0 Bare-Metal TCM GIC 122 (SPI 90)
 *       pause_sweep  : Burst=10 IRQs + pause = {0, 10us, 100us, 1ms, 10ms}
 *       poll_vs_irq  : Pure HPM0 polling vs IRQ comparison
 */
#define _GNU_SOURCE
#include <fcntl.h>
#include <poll.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include "../common/k26c_dev_helpers.h"
#include "../common/pmu_el0.h"
#include "../common/shm_reporter.h"
#include "../common/stats_ppm.h"

static void pin_cpu(int cpu) {
    cpu_set_t set; CPU_ZERO(&set); CPU_SET(cpu, &set);
    sched_setaffinity(0, sizeof(set), &set);
}

static void emit_irq_result(FILE *fp, int *first, const char *name,
                            const PpmStats *pl_st, const PpmStats *axi_st,
                            const PpmStats *per_st, uint32_t misses) {
    if (!*first) fprintf(fp, ",\n");
    *first = 0;
    fprintf(fp, "    {\"name\":\"%s\",\"misses\":%u,\"pl_irq_to_ack\":", name, misses);
    stats_write_json(fp, pl_st);
    fprintf(fp, ",\"axi_ack_offset\":");
    stats_write_json(fp, axi_st);
    fprintf(fp, ",\"period_delta\":");
    stats_write_json(fp, per_st);
    fprintf(fp, "}");
}

static void run_el1_irq(K26cHwCtx *ctx, double ns_cyc, double pl_ns,
                        const char *name, uint32_t period_cyc, uint32_t burst, uint32_t pause_cyc,
                        uint32_t target, FILE *fp, int *first, K26cTelemetryShm *shm) {
    if (ctx->fd < 0 || !ctx->tb || r32(ctx->tb, TB_REG_MAGIC) != K26C_MAGIC_TIMEBASE) return;
    struct k26c_irq_ctrl ic;
    memset(&ic, 0, sizeof(ic));
    ic.start = 1; ic.target_samples = target;
    w32(ctx->tb, TB_IRQ_CTRL(0), 0U);
    w32(ctx->tb, TB_REG_HIST_CLEAR, 1U);
    if (ioctl(ctx->fd, K26C_IOC_IRQ_CTRL, &ic) != 0) {
        printf("[04] EL1 IRQ arm failed for %s\n", name);
        return;
    }

    w32(ctx->tb, TB_IRQ_PERIOD(0), period_cyc);
    w32(ctx->tb, TB_IRQ_BURST_LEN(0), burst);
    w32(ctx->tb, TB_IRQ_PAUSE(0), pause_cyc);
    w32(ctx->tb, TB_IRQ_CTRL(0), 1U);

    int wait_ms = 0;
    int max_ms = 15000;
    if (pause_cyc > 0 && burst > 0) {
        double est_ms = ((double)target / (double)burst) * ((double)pause_cyc * pl_ns * 1e-6) + 5000.0;
        if (est_ms > max_ms) max_ms = (int)est_ms;
    }
    do {
        usleep(10000);
        wait_ms += 10;
        ic.start = 1; /* read status without resetting? No, use separate stop check via PL count */
        if (r32(ctx->tb, TB_IRQ_COUNT(0)) >= target) break;
    } while (wait_ms < max_ms);

    w32(ctx->tb, TB_IRQ_CTRL(0), 0U);
    ic.start = 0;
    ioctl(ctx->fd, K26C_IOC_IRQ_CTRL, &ic);

    uint32_t cap = ic.captured;
    uint32_t misses = r32(ctx->tb, TB_IRQ_MISS_COUNT(0));
    if (cap == 0) return;

    struct k26c_irq_sample *sbuf = (struct k26c_irq_sample *)mmap(
        NULL, (size_t)K26C_MAX_IRQ_SAMPLES * sizeof(struct k26c_irq_sample),
        PROT_READ, MAP_SHARED, ctx->fd, K26C_MMAP_IRQBUF_OFF);
    if (sbuf == MAP_FAILED) return;

    double *pl_arr = (double *)malloc(cap * sizeof(double));
    double *ax_arr = (double *)malloc(cap * sizeof(double));
    double *pd_arr = (double *)malloc(cap * sizeof(double));
    size_t pd_n = 0;
    for (uint32_t i = 0; i < cap; ++i) {
        pl_arr[i] = (double)sbuf[i].pl_lat_cyc * pl_ns;
        ax_arr[i] = (double)sbuf[i].axi_cyc * ns_cyc;
        if (i > 0 && sbuf[i].period_delta_cyc > 0)
            pd_arr[pd_n++] = (double)sbuf[i].period_delta_cyc * ns_cyc;
    }
    PpmStats st_pl, st_ax, st_pd;
    stats_compute_ns(pl_arr, cap, &st_pl);
    stats_compute_ns(ax_arr, cap, &st_ax);
    stats_compute_ns(pd_arr, pd_n, &st_pd);
    emit_irq_result(fp, first, name, &st_pl, &st_ax, &st_pd, misses);
    shm_reporter_update(shm, 4, PATH_IRQ_PL_A53 | PATH_HPM0_FPD | PATH_ILA_VIO,
                        50, "04 IRQ Jitter & Traps", name, 0.0f, &st_pl, 0, 0);
    if (shm) {
        shm->irq_jitter_max_us = (float)(st_pl.max_ns * 1e-3);
        char sm[48], lg[80];
        snprintf(sm, sizeof(sm), "EL1 p50 %.2fus | max %.2fus", st_pl.p50_ns * 1e-3, st_pl.max_ns * 1e-3);
        snprintf(lg, sizeof(lg), "[M04] %s: p50=%.0fns p99.99=%.0fns max=%.0fns miss=%u",
                 name, st_pl.p50_ns, st_pl.p9999_ns, st_pl.max_ns, misses);
        shm_reporter_set_mod_summary(shm, 4, MOD_RUNNING, 50.0f, sm);
        shm_reporter_push_log(shm, lg);
    }

    free(pl_arr); free(ax_arr); free(pd_arr);
    munmap(sbuf, (size_t)K26C_MAX_IRQ_SAMPLES * sizeof(struct k26c_irq_sample));
}

static void run_uio_irq(K26cHwCtx *ctx, double ns_cyc, double pl_ns,
                        const char *name, uint32_t period_cyc, uint32_t target,
                        FILE *fp, int *first) {
    if (!ctx->tb || r32(ctx->tb, TB_REG_MAGIC) != K26C_MAGIC_TIMEBASE) return;
    char dev[64];
    if (find_uio_by_name("k26c_timebase", dev, sizeof(dev)) != 0) return;
    int ufd = open(dev, O_RDWR);
    if (ufd < 0) return;

    struct sched_param sp = { .sched_priority = 95 };
    sched_setscheduler(0, SCHED_FIFO, &sp);

    double *pl_arr = (double *)malloc(target * sizeof(double));
    double *ax_arr = (double *)malloc(target * sizeof(double));
    double *pd_arr = (double *)malloc(target * sizeof(double));
    uint64_t prev_t = 0;

    w32(ctx->tb, TB_IRQ_CTRL(2), 0U);
    w32(ctx->tb, TB_IRQ_PERIOD(2), period_cyc);
    w32(ctx->tb, TB_IRQ_BURST_LEN(2), 0U);
    w32(ctx->tb, TB_IRQ_PAUSE(2), 0U);
    uint32_t unmask = 1;
    (void)write(ufd, &unmask, 4);
    w32(ctx->tb, TB_IRQ_CTRL(2), 1U);

    uint32_t cap = 0;
    while (cap < target) {
        struct pollfd pfd = { .fd = ufd, .events = POLLIN };
        int pr = poll(&pfd, 1, 100);
        if (pr <= 0) break;
        uint32_t cnt = 0;
        if (read(ufd, &cnt, 4) != 4) break;
        uint64_t t0 = pmu_ccnt();
        w32(ctx->tb, TB_IRQ_ACK(2), 1U);
        uint32_t pl_lat = r32(ctx->tb, TB_IRQ_LAST_LAT(2));
        uint64_t t1 = pmu_ccnt();
        (void)write(ufd, &unmask, 4);
        pl_arr[cap] = (double)pl_lat * pl_ns;
        ax_arr[cap] = (double)(t1 - t0) * ns_cyc;
        pd_arr[cap] = (cap > 0) ? ((double)(t0 - prev_t) * ns_cyc) : 0.0;
        prev_t = t0;
        cap++;
    }
    w32(ctx->tb, TB_IRQ_CTRL(2), 0U);
    uint32_t misses = r32(ctx->tb, TB_IRQ_MISS_COUNT(2));
    close(ufd);

    if (cap > 1) {
        PpmStats st_pl, st_ax, st_pd;
        stats_compute_ns(pl_arr, cap, &st_pl);
        stats_compute_ns(ax_arr, cap, &st_ax);
        stats_compute_ns(pd_arr + 1, cap - 1, &st_pd);
        emit_irq_result(fp, first, name, &st_pl, &st_ax, &st_pd, misses);
    }
    free(pl_arr); free(ax_arr); free(pd_arr);
}

static void run_r5f_irq(K26cHwCtx *ctx, double pl_ns, const char *name,
                        uint32_t period_cyc, uint32_t burst, uint32_t pause_cyc,
                        uint32_t target, FILE *fp, int *first, K26cTelemetryShm *shm) {
    if (!k26c_r5f_present(ctx)) return;
    double r5_ns = 1e9 / (double)K26C_R5F_CLK_HZ;
    if (k26c_r5f_send_cmd(ctx, R5F_CMD_IRQ_BENCH, target, period_cyc, burst, pause_cyc, 20000U) != 0)
        return;
    PpmStats st_pl, st_ax, st_pd;
    memset(&st_pl, 0, sizeof(st_pl));
    memset(&st_ax, 0, sizeof(st_ax));
    memset(&st_pd, 0, sizeof(st_pd));
    st_pl.n = ctx->ipc->r5f.irq_total;
    st_pl.min_ns = ctx->ipc->r5f.pl_irq_min_cyc * pl_ns;
    st_pl.max_ns = ctx->ipc->r5f.pl_irq_max_cyc * pl_ns;
    st_pl.mean_ns = ctx->ipc->r5f.pl_irq_avg_cyc * pl_ns;
    st_pl.p50_ns = ctx->ipc->r5f.result_p50_cyc * pl_ns;
    st_pl.p99_ns = ctx->ipc->r5f.result_p99_cyc * pl_ns;
    st_pl.p999_ns = ctx->ipc->r5f.result_p999_cyc * pl_ns;

    st_ax.n = st_pl.n;
    st_ax.min_ns = ctx->ipc->r5f.axi_off_min_cyc * r5_ns;
    st_ax.max_ns = ctx->ipc->r5f.axi_off_max_cyc * r5_ns;
    st_ax.mean_ns = ctx->ipc->r5f.axi_off_avg_cyc * r5_ns;

    st_pd.n = st_pl.n;
    st_pd.min_ns = ctx->ipc->r5f.result_min_cyc * r5_ns;
    st_pd.max_ns = ctx->ipc->r5f.result_max_cyc * r5_ns;
    st_pd.mean_ns = ctx->ipc->r5f.result_avg_cyc * r5_ns;

    emit_irq_result(fp, first, name, &st_pl, &st_ax, &st_pd, ctx->ipc->r5f.irq_misses);
    shm_reporter_update(shm, 4, PATH_IRQ_PL_R5F | PATH_HPM0_LPD | PATH_TCM_R5F,
                        88, "04 IRQ Jitter & Traps", name, 0.0f, &st_pl, 0, 0);
    if (shm) {
        shm->irq_jitter_max_us = (float)(st_pl.max_ns * 1e-3);
        char sm[48], lg[80];
        snprintf(sm, sizeof(sm), "R5F p50 %.0fns | max %.0fns", st_pl.p50_ns, st_pl.max_ns);
        snprintf(lg, sizeof(lg), "[M04] %s: p50=%.0fns max=%.0fns miss=%u",
                 name, st_pl.p50_ns, st_pl.max_ns, ctx->ipc->r5f.irq_misses);
        shm_reporter_set_mod_summary(shm, 4, MOD_RUNNING, 92.0f, sm);
        shm_reporter_push_log(shm, lg);
    }
}

int main(int argc, char **argv) {
    const char *out_path = "mod04_irq.json";
    const char *tag = "clean";
    int skip_pause = 0;
    int fast_mode = 0;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--out") && i + 1 < argc) out_path = argv[++i];
        else if (!strcmp(argv[i], "--tag") && i + 1 < argc) tag = argv[++i];
        else if (!strcmp(argv[i], "--quick")) skip_pause = 1;
        else if (!strcmp(argv[i], "--fast")) fast_mode = 1;
    }
    pin_cpu(3);
    mlockall(MCL_CURRENT | MCL_FUTURE);

    double ghz = pmu_calibrate_ghz();
    double ns_cyc = 1.0 / ghz;
    K26cHwCtx ctx;
    k26c_hw_open(&ctx);
    double pl_ns = 1e9 / (double)ctx.pl_clk_hz;
    uint32_t cyc_10us = ctx.pl_clk_hz / 100000U;
    uint32_t cyc_50us = ctx.pl_clk_hz / 20000U;

    K26cTelemetryShm *shm = shm_reporter_open();
    FILE *fp = fopen(out_path, "w");
    if (!fp) { perror("fopen"); return 1; }
    fprintf(fp, "{\n  \"module\":\"04_irq_jitter_traps\",\"tag\":\"%s\",\"pl_clk_hz\":%u,\"results\":[\n",
            tag, ctx.pl_clk_hz);
    int first = 1;

    run_el1_irq(&ctx, ns_cyc, pl_ns, "el1_hardirq_100khz", cyc_10us, 0, 0,
                fast_mode ? 3000 : (skip_pause ? 20000 : 100000), fp, &first, shm);
    run_uio_irq(&ctx, ns_cyc, pl_ns, "uio_fifo_20khz", cyc_50us,
                fast_mode ? 800 : (skip_pause ? 5000 : 25000), fp, &first);
    run_r5f_irq(&ctx, pl_ns, "r5f_tcm_gic_20khz", cyc_50us, 0, 0,
                fast_mode ? 1000 : (skip_pause ? 10000 : 50000), fp, &first, shm);
    run_r5f_irq(&ctx, pl_ns, "r5f_tcm_gic_100khz", cyc_10us, 0, 0,
                fast_mode ? 3000 : (skip_pause ? 10000 : 50000), fp, &first, shm);

    if (fast_mode) {
        const uint32_t fpauses_us[] = { 0, 100, 1000 };
        for (size_t i = 0; i < 3; ++i) {
            uint32_t p_cyc = (uint32_t)(((uint64_t)fpauses_us[i] * ctx.pl_clk_hz) / 1000000ULL);
            char lbl[64];
            snprintf(lbl, sizeof(lbl), "el1_pause_%uus", fpauses_us[i]);
            run_el1_irq(&ctx, ns_cyc, pl_ns, lbl, cyc_10us, 10, p_cyc, 200, fp, &first, shm);
        }
    } else if (!skip_pause) {
        /* Idle/Pause Trap Sweep: burst of 10 IRQs followed by idle pause */
        const uint32_t pauses_us[] = { 0, 10, 100, 1000, 10000 };
        for (size_t i = 0; i < sizeof(pauses_us) / sizeof(pauses_us[0]); ++i) {
            uint32_t p_cyc = (uint32_t)(((uint64_t)pauses_us[i] * ctx.pl_clk_hz) / 1000000ULL);
            char lbl[64];
            snprintf(lbl, sizeof(lbl), "el1_pause_%uus", pauses_us[i]);
            uint32_t tgt = (pauses_us[i] >= 10000) ? 200 : ((pauses_us[i] >= 1000) ? 1000 : 10000);
            run_el1_irq(&ctx, ns_cyc, pl_ns, lbl, cyc_10us, 10, p_cyc, tgt, fp, &first, shm);
        }
    }

    fprintf(fp, "\n  ]\n}\n");
    fclose(fp);
    printf("[04_irq_jitter_traps] Wrote %s\n", out_path);
    shm_reporter_close(shm);
    k26c_hw_close(&ctx);
    return 0;
}
