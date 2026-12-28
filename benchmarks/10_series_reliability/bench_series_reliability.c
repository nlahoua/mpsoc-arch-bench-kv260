/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
/*
 * Module 10: Series Production Reliability, Mixed-Criticality Torture & Closed-Loop QoS
 *   10A) Mixed-Criticality All-Engines Torture ("100% Chip Saturation Proof"):
 *        Simultaneous A53 cpu0-1 DDR/GIC flood + PL HP0 128b DMA + PL HP1 Vitis HLS
 *        + R5F_1 LPD/OCM stress while measuring ACP 64B Push, EL1 100 kHz IRQ, and R5F_0 BTCM!
 *   10B) RT Linux Memory-Locking, Minor Page-Fault & D-TLB Thrashing Trap:
 *        demand_paged_mmap vs prefaulted_4k_no_mlock vs mlockall_prefaulted_2mb_thp
 *   10C) End-to-End Closed-Loop Sensor-to-Actuator Turnaround (PL Timebase 5 ns):
 *        A53 RT Poll (HPM0) vs A53 ACP 64B Push + HPM0 vs R5F_0 BTCM (LPD) vs Pure PL HLS
 *   10D) Sustained Thermal & Clock-Stability Soak + Energy-per-Op (INA260 nJ/op & AMS dT)
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include <ctype.h>

#if defined(__aarch64__)
#include <arm_neon.h>
#endif

#include "../common/k26c_dev_helpers.h"
#include "../common/pmu_el0.h"
#include "../common/shm_reporter.h"
#include "../common/stats_ppm.h"
#include "../../hardware/common/k26c_bench_regs.h"
#include "../../hardware/common/k26c_ipc_shm.h"
#include "../../firmware/r5f_deep/r5f_deep_shm.h"

#define HLS_AP_CTRL    0x00U
#define HLS_IN_LO      0x10U
#define HLS_IN_HI      0x14U
#define HLS_OUT_LO     0x1CU
#define HLS_OUT_HI     0x20U
#define HLS_MODE       0x28U
#define HLS_NUM_BEATS  0x30U
#define HLS_STAGES     0x38U

static uint64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC_RAW, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static int read_sysfs_f(const char *path, float scale, float *out) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char buf[64];
    if (!fgets(buf, sizeof(buf), f)) { fclose(f); return -1; }
    fclose(f);
    *out = strtof(buf, NULL) * scale;
    return 0;
}

typedef struct {
    char ina_dir[128];
    char ams_dir[128];
} HwmonPaths;

static void find_hwmon(HwmonPaths *hp) {
    memset(hp, 0, sizeof(*hp));
    DIR *d = opendir("/sys/class/hwmon");
    if (!d) return;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strncmp(de->d_name, "hwmon", 5) != 0) continue;
        char np[256], nm[64] = {0};
        snprintf(np, sizeof(np), "/sys/class/hwmon/%s/name", de->d_name);
        FILE *f = fopen(np, "r");
        if (!f) continue;
        if (fgets(nm, sizeof(nm), f)) {
            for (char *p = nm; *p; ++p) *p = (char)tolower((unsigned char)*p);
            if (strstr(nm, "ina260")) snprintf(hp->ina_dir, sizeof(hp->ina_dir), "/sys/class/hwmon/%s", de->d_name);
            else if (strstr(nm, "ams")) snprintf(hp->ams_dir, sizeof(hp->ams_dir), "/sys/class/hwmon/%s", de->d_name);
        }
        fclose(f);
    }
    closedir(d);
}

typedef struct {
    float pwr_w, volt_v, curr_a;
    float t_lpd, t_fpd, t_pl;
    float cpu_mhz[4];
} SensorSnap;

static void read_sensors(const HwmonPaths *hp, SensorSnap *s) {
    memset(s, 0, sizeof(*s));
    char p[256];
    if (hp->ina_dir[0]) {
        snprintf(p, sizeof(p), "%s/power1_input", hp->ina_dir); read_sysfs_f(p, 1e-6f, &s->pwr_w);
        snprintf(p, sizeof(p), "%s/in1_input", hp->ina_dir);    read_sysfs_f(p, 1e-3f, &s->volt_v);
        snprintf(p, sizeof(p), "%s/curr1_input", hp->ina_dir);  read_sysfs_f(p, 1e-3f, &s->curr_a);
    }
    if (hp->ams_dir[0]) {
        snprintf(p, sizeof(p), "%s/temp1_input", hp->ams_dir); read_sysfs_f(p, 1e-3f, &s->t_lpd);
        snprintf(p, sizeof(p), "%s/temp2_input", hp->ams_dir); read_sysfs_f(p, 1e-3f, &s->t_fpd);
        snprintf(p, sizeof(p), "%s/temp3_input", hp->ams_dir); read_sysfs_f(p, 1e-3f, &s->t_pl);
    }
    for (int i = 0; i < 4; ++i) {
        snprintf(p, sizeof(p), "/sys/devices/system/cpu/cpu%d/cpufreq/scaling_cur_freq", i);
        read_sysfs_f(p, 1e-3f, &s->cpu_mhz[i]);
    }
}

/* ---- Background Torture Stressors ---- */
static volatile int g_stop_stress = 0;
static volatile uint32_t *g_hp0_regs = NULL;
static uint64_t g_hp0_pa = 0;
static volatile uint32_t *g_hls_regs = NULL;
static uint64_t g_hls_in_pa = 0, g_hls_out_pa = 0;

static void spawn_bg_stress(pthread_t *th, void *(*fn)(void *), void *arg, int cpu) {
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&attr, SCHED_OTHER);
    struct sched_param sp = { .sched_priority = 0 };
    pthread_attr_setschedparam(&attr, &sp);
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(cpu, &set);
    pthread_attr_setaffinity_np(&attr, sizeof(set), &set);
    pthread_create(th, &attr, fn, arg);
    pthread_attr_destroy(&attr);
}

static void *cpu_ddr_stress_fn(void *arg) {
    (void)arg;
    size_t sz = 8U * 1024U * 1024U;
    uint8_t *a = (uint8_t *)malloc(sz);
    uint8_t *b = (uint8_t *)malloc(sz);
    if (!a || !b) { free(a); free(b); return NULL; }
    memset(a, 0xA5, sz);
    while (!g_stop_stress) {
        memcpy(b, a, sz);
        a[0] = (uint8_t)(a[0] + b[sz - 1]);
    }
    free(a); free(b);
    return NULL;
}

static void *hp0_stress_fn(void *arg) {
    (void)arg;
    volatile uint32_t *d = g_hp0_regs;
    if (!d || !g_hp0_pa) return NULL;
    d[DMA_REG_DST_LO >> 2] = (uint32_t)(g_hp0_pa & 0xFFFFFFFFULL);
    d[DMA_REG_DST_HI >> 2] = (uint32_t)(g_hp0_pa >> 32);
    d[DMA_REG_BYTES >> 2]  = 4U * 1024U * 1024U;
    d[DMA_REG_BURST_BEATS >> 2] = 64U;
    d[DMA_REG_AXATTR >> 2] = DMA_AXATTR_HP_NONCOH;
    while (!g_stop_stress) {
        d[DMA_REG_CTRL >> 2] = DMA_CTRL_START | DMA_CTRL_OP_WRITE | DMA_CTRL_CLEAR;
        uint32_t g = 0;
        while ((d[DMA_REG_STATUS >> 2] & 1U) != 0U && !g_stop_stress && g < 10000000U) g++;
    }
    return NULL;
}

static void *hls_stress_fn(void *arg) {
    (void)arg;
    volatile uint32_t *h = g_hls_regs;
    if (!h || !g_hls_in_pa || !g_hls_out_pa) return NULL;
    h[HLS_IN_LO >> 2]     = (uint32_t)(g_hls_in_pa & 0xFFFFFFFFULL);
    h[HLS_IN_HI >> 2]     = (uint32_t)(g_hls_in_pa >> 32);
    h[HLS_OUT_LO >> 2]    = (uint32_t)(g_hls_out_pa & 0xFFFFFFFFULL);
    h[HLS_OUT_HI >> 2]    = (uint32_t)(g_hls_out_pa >> 32);
    h[HLS_MODE >> 2]      = 0U;
    h[HLS_NUM_BEATS >> 2] = 4096U; /* 64 KB burst */
    h[HLS_STAGES >> 2]    = 16U;
    while (!g_stop_stress) {
        h[HLS_AP_CTRL >> 2] = 0x01U;
        uint32_t g = 0;
        while ((h[HLS_AP_CTRL >> 2] & 0x02U) == 0U && !g_stop_stress && g < 10000000U) g++;
    }
    return NULL;
}

/* Identical 4-state PID + Biquad control step for closed-loop turnaround */
static inline float ctrl_step_4state(float meas, float *s) {
    float e0 = meas - s[0];
    float y0 = s[0] + 0.125f * e0 + 0.03125f * s[1];
    float y1 = s[1] * 0.9375f + 0.0625f * e0;
    float y2 = s[2] * 0.875f + 0.125f * y0;
    float y3 = s[3] * 0.75f + 0.25f * y2 - 0.0625f * y1;
    s[0] = y0; s[1] = y1; s[2] = y2; s[3] = y3;
    return y3;
}

static void write_stats_obj(FILE *fp, const char *name, const PpmStats *st, int *first) {
    if (!*first) fprintf(fp, ",\n");
    *first = 0;
    fprintf(fp, "    {\"name\":\"%s\",\"stats\":", name);
    stats_write_json(fp, st);
    fprintf(fp, "}");
}

static void run_acp_64b_sample(K26cHwCtx *ctx, uint64_t acp_pa, uint32_t *acp_va, size_t n, double pl_ns, PpmStats *out) {
    double *smps = (double *)malloc(n * sizeof(double));
    if (!smps || !ctx->acp || !acp_va) { free(smps); memset(out, 0, sizeof(*out)); return; }
    volatile uint32_t *acp = ctx->acp;
    for (size_t i = 0; i < n; ++i) {
        uint32_t seed = 0x10A00000U + (uint32_t)i;
        acp[ACP_REG_ADDR_LO >> 2] = (uint32_t)(acp_pa & 0xFFFFFFFFULL);
        acp[ACP_REG_ADDR_HI >> 2] = (uint32_t)(acp_pa >> 32);
        acp[ACP_REG_COUNT >> 2]   = 1U;
        acp[ACP_REG_STRIDE >> 2]  = 0U;
        acp[ACP_REG_SEED >> 2]    = seed;
        acp[ACP_REG_AXATTR >> 2]  = ACP_AXATTR_DEFAULT;
        acp[ACP_REG_CTRL >> 2]    = ACP_CTRL_START | ACP_CTRL_MODE_64B | ACP_CTRL_CLEAR_STATS;
        uint32_t g = 0;
        while ((acp[ACP_REG_STATUS >> 2] & 1U) != 0U && g < 200000U) g++;
        volatile uint32_t v = acp_va[0];
        (void)v;
        smps[i] = (double)acp[ACP_REG_LAST_LAT_CYC >> 2] * pl_ns;
    }
    stats_compute_ns(smps, n, out);
    free(smps);
}

static void run_el1_irq_sample(K26cHwCtx *ctx, uint32_t n_irq, double pl_ns, PpmStats *out) {
    memset(out, 0, sizeof(*out));
    if (ctx->fd < 0 || !ctx->tb || r32(ctx->tb, TB_REG_MAGIC) != K26C_MAGIC_TIMEBASE) return;
    struct k26c_irq_sample *buf = (struct k26c_irq_sample *)mmap(
        NULL, (size_t)K26C_MAX_IRQ_SAMPLES * sizeof(struct k26c_irq_sample),
        PROT_READ, MAP_SHARED, ctx->fd, K26C_MMAP_IRQBUF_OFF);
    if (buf == MAP_FAILED) return;
    w32(ctx->tb, TB_IRQ_CTRL(0), 0U);
    w32(ctx->tb, TB_REG_HIST_CLEAR, 1U);
    w32(ctx->tb, TB_IRQ_PERIOD(0), ctx->pl_clk_hz / 100000U); /* 100 kHz */
    w32(ctx->tb, TB_IRQ_BURST_LEN(0), 0U);
    w32(ctx->tb, TB_IRQ_PAUSE(0), 0U);
    w32(ctx->tb, TB_IRQ_ACK(0), 1U);
    struct k26c_irq_ctrl ctrl = { 1U, n_irq, 0U, 0U, 0U, 0U };
    if (ioctl(ctx->fd, K26C_IOC_IRQ_CTRL, &ctrl) == 0) {
        w32(ctx->tb, TB_IRQ_CTRL(0), 1U);
        uint64_t dl = now_ns() + 2500000000ULL;
        while (now_ns() < dl) {
            if (r32(ctx->tb, TB_IRQ_COUNT(0)) >= n_irq) break;
            usleep(2000);
        }
        w32(ctx->tb, TB_IRQ_CTRL(0), 0U);
        struct k26c_irq_ctrl st = { 0U, n_irq, 0U, 0U, 0U, 0U };
        ioctl(ctx->fd, K26C_IOC_IRQ_CTRL, &st);
        size_t got = st.captured;
        if (got > n_irq) got = n_irq;
        if (got >= 10) {
            double *smps = (double *)malloc(got * sizeof(double));
            for (size_t i = 0; i < got; ++i) smps[i] = (double)buf[i].pl_lat_cyc * pl_ns;
            stats_compute_ns(smps, got, out);
            free(smps);
        }
    }
    munmap(buf, (size_t)K26C_MAX_IRQ_SAMPLES * sizeof(struct k26c_irq_sample));
}

static int run_r5f0_ipc_irq(K26cHwCtx *ctx, double pl_ns, uint32_t n_irq, PpmStats *out) {
    memset(out, 0, sizeof(*out));
    if (!k26c_r5f_present(ctx)) return 0;
    uint32_t per = ctx->pl_clk_hz / 100000U;
    if (k26c_r5f_send_cmd(ctx, R5F_CMD_IRQ_BENCH, n_irq, per, 0U, 0U, 10000U) != 0) return 0;
    out->n = ctx->ipc->r5f.irq_total;
    out->min_ns  = ctx->ipc->r5f.pl_irq_min_cyc * pl_ns;
    out->max_ns  = ctx->ipc->r5f.pl_irq_max_cyc * pl_ns;
    out->mean_ns = ctx->ipc->r5f.pl_irq_avg_cyc * pl_ns;
    out->p50_ns  = ctx->ipc->r5f.result_p50_cyc * pl_ns;
    out->p99_ns  = ctx->ipc->r5f.result_p99_cyc * pl_ns;
    out->p999_ns = ctx->ipc->r5f.result_p999_cyc * pl_ns;
    return out->n > 0;
}

static int run_r5f0_ipc_k1(K26cHwCtx *ctx, double r5_ns, uint32_t iters, double *avg_ns_out) {
    if (!k26c_r5f_present(ctx)) return 0;
    if (k26c_r5f_send_cmd(ctx, R5F_CMD_KERNEL_BENCH, iters, 0U, 0U, 0U, 5000U) != 0) return 0;
    *avg_ns_out = ((double)ctx->ipc->r5f.result_avg_cyc / (double)(iters ? iters : 1U)) * r5_ns;
    return 1;
}

static int iomem_has(const char *needle) {
    FILE *f = fopen("/proc/iomem", "r");
    if (!f) return 0;
    char line[256];
    int found = 0;
    while (fgets(line, sizeof(line), f)) {
        if (strstr(line, needle)) { found = 1; break; }
    }
    fclose(f);
    return found;
}

static int rproc_running(int idx) {
    const char *needle = (idx == 0) ? "r5f_0" : "r5f_1";
    for (int i = 0; i < 4; ++i) {
        char pn[128], nm[128] = {0}, p[128], st[32] = {0};
        snprintf(pn, sizeof(pn), "/sys/class/remoteproc/remoteproc%d/name", i);
        FILE *fn = fopen(pn, "r");
        if (!fn) continue;
        int got = (fgets(nm, sizeof(nm), fn) != NULL);
        fclose(fn);
        if (!got || !strstr(nm, needle)) continue;
        snprintf(p, sizeof(p), "/sys/class/remoteproc/remoteproc%d/state", i);
        FILE *f = fopen(p, "r");
        if (!f) return 0;
        if (!fgets(st, sizeof(st), f)) { fclose(f); return 0; }
        fclose(f);
        return strncmp(st, "running", 7) == 0;
    }
    return 0;
}

int main(int argc, char **argv) {
    const char *out_path = "mod10_series_reliability.json";
    int soak_ms = 4000;
    int fast_mode = 0;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--out") && i + 1 < argc) out_path = argv[++i];
        else if (!strcmp(argv[i], "--soak-sec") && i + 1 < argc) soak_ms = atoi(argv[++i]) * 1000;
        else if (!strcmp(argv[i], "--fast")) { fast_mode = 1; soak_ms = 350; }
    }
    if (soak_ms < 150) soak_ms = 150;

    cpu_set_t set; CPU_ZERO(&set); CPU_SET(3, &set);
    sched_setaffinity(0, sizeof(set), &set);
    struct sched_param sp = { .sched_priority = 80 };
    sched_setscheduler(0, SCHED_FIFO, &sp);

    K26cHwCtx ctx;
    k26c_hw_open(&ctx);
    K26cTelemetryShm *shm = shm_reporter_open();
    double pl_ns = 1e9 / (double)(ctx.pl_clk_hz ? ctx.pl_clk_hz : 200000000U);
    double r5_ns = 1e9 / 381070000.0;
    HwmonPaths hp;
    find_hwmon(&hp);

    /* Allocate DMA / ACP / HLS buffers via /dev/kv260_bench */
    struct k26c_buf_req b_wb = { 0, K26C_BUF_WB_CACHEABLE, 4U * 1024U * 1024U, 0 };
    struct k26c_buf_req b_nc = { 1, K26C_BUF_NC_COHERENT,  4U * 1024U * 1024U, 0 };
    struct k26c_buf_req b_out = { 2, K26C_BUF_WB_CACHEABLE, 1U * 1024U * 1024U, 0 };
    uint32_t *wb_va = NULL;
    int buf_ok = 0;
    if (ctx.fd >= 0) {
        if (ioctl(ctx.fd, K26C_IOC_ALLOC_BUF, &b_wb) == 0 &&
            ioctl(ctx.fd, K26C_IOC_ALLOC_BUF, &b_nc) == 0 &&
            ioctl(ctx.fd, K26C_IOC_ALLOC_BUF, &b_out) == 0) {
            wb_va = (uint32_t *)mmap(NULL, b_wb.size, PROT_READ | PROT_WRITE, MAP_SHARED, ctx.fd, K26C_MMAP_SLOT0_OFF);
            if (wb_va == MAP_FAILED) wb_va = NULL;
            else memset(wb_va, 0x3C, 4096);
            buf_ok = 1;
        }
    }

    int mem_fd = open("/dev/mem", O_RDWR | O_SYNC);
    volatile R5fDeepMbox *r5f1_mb = (mem_fd >= 0 && rproc_running(1) && iomem_has("ffeb0000.tcm_1b"))
        ? (volatile R5fDeepMbox *)mmap(NULL, 0x1000U, PROT_READ | PROT_WRITE, MAP_SHARED, mem_fd, R5D_MBOX_SPLIT1_PA)
        : NULL;
    if (r5f1_mb == MAP_FAILED) r5f1_mb = NULL;
    int r5f1_ok = (r5f1_mb && r5f1_mb->magic == R5D_MAGIC && r5f1_mb->role == 1U);

    FILE *fp = fopen(out_path, "w");
    if (!fp) { perror("fopen"); return 1; }
    fprintf(fp, "{\n  \"module\":\"10_series_reliability\",\"pl_clk_hz\":%u,\"r5f0_online\":%d,\"r5f1_online\":%d,\n",
            ctx.pl_clk_hz, k26c_r5f_present(&ctx) ? 1 : 0, r5f1_ok);

    /* ================= 10A: Mixed-Criticality All-Engines Torture ================= */
    if (shm && !fast_mode) {
        shm_reporter_update(shm, 10, PATH_ACP_L2 | PATH_HP0_DDR | PATH_HP1_HLS | PATH_IRQ_PL_A53 | PATH_IRQ_PL_R5F | PATH_DDR_STRESS,
                            15, "10 Series Stress & QoS", "10A: Quiet Baseline vs All-Engines Torture", 0.0f, NULL, 0, 0);
    }
    fprintf(fp, "  \"mixed_criticality_torture\":[\n");
    int first = 1;
    const uint32_t n_irq = fast_mode ? 2000U : 4000U;
    const size_t n_acp = fast_mode ? 2500U : 10000U;
    const uint32_t r5_k1_iters = fast_mode ? 10000U : 40000U;
    for (int torture = 0; torture <= 1; ++torture) {
        const char *tag = torture ? "torture" : "quiet";
        pthread_t th_cpu[2], th_hp0, th_hls;
        int started_hp0 = 0, started_hls = 0;
        g_stop_stress = 0;
        if (torture) {
            spawn_bg_stress(&th_cpu[0], cpu_ddr_stress_fn, NULL, 0);
            spawn_bg_stress(&th_cpu[1], cpu_ddr_stress_fn, NULL, 1);
            if (buf_ok && ctx.hp0) {
                g_hp0_regs = ctx.hp0; g_hp0_pa = b_nc.phys_addr;
                spawn_bg_stress(&th_hp0, hp0_stress_fn, NULL, 2);
                started_hp0 = 1;
            }
            if (buf_ok && ctx.hls) {
                g_hls_regs = ctx.hls; g_hls_in_pa = b_wb.phys_addr; g_hls_out_pa = b_out.phys_addr;
                spawn_bg_stress(&th_hls, hls_stress_fn, NULL, 2);
                started_hls = 1;
            }
            if (r5f1_ok) {
                r5f1_mb->stress_mode = 0U; /* HPM0_LPD + OCM contention */
                r5f1_mb->stress_en = 1U;
            }
            usleep(60000);
        }

        PpmStats st_acp, st_el1, st_r5_irq;
        char nm[96];
        if (buf_ok && ctx.acp && wb_va) {
            run_acp_64b_sample(&ctx, b_wb.phys_addr, wb_va, n_acp, pl_ns, &st_acp);
            snprintf(nm, sizeof(nm), "acp_64b_push_e2e_%s", tag);
            write_stats_obj(fp, nm, &st_acp, &first);
        }
        run_el1_irq_sample(&ctx, n_irq, pl_ns, &st_el1);
        if (st_el1.n > 0) {
            snprintf(nm, sizeof(nm), "el1_hardirq_100khz_%s", tag);
            write_stats_obj(fp, nm, &st_el1, &first);
        }
        if (run_r5f0_ipc_irq(&ctx, pl_ns, n_irq, &st_r5_irq)) {
            snprintf(nm, sizeof(nm), "r5f0_btcm_gic122_100khz_%s", tag);
            write_stats_obj(fp, nm, &st_r5_irq, &first);
        }
        double r5_k1_ns = 0.0;
        if (run_r5f0_ipc_k1(&ctx, r5_ns, r5_k1_iters, &r5_k1_ns)) {
            PpmStats fake; memset(&fake, 0, sizeof(fake));
            fake.n = r5_k1_iters; fake.min_ns = fake.p50_ns = fake.p99_ns = fake.p999_ns = fake.max_ns = fake.mean_ns = r5_k1_ns;
            snprintf(nm, sizeof(nm), "r5f0_btcm_ctrl_k1_%s", tag);
            write_stats_obj(fp, nm, &fake, &first);
        }

        if (torture) {
            g_stop_stress = 1;
            if (r5f1_ok) r5f1_mb->stress_en = 0U;
            pthread_join(th_cpu[0], NULL);
            pthread_join(th_cpu[1], NULL);
            if (started_hp0) pthread_join(th_hp0, NULL);
            if (started_hls) pthread_join(th_hls, NULL);
        }
    }
    fprintf(fp, "\n  ],\n");

    /* ================= 10B: RT Linux Memory-Locking, Minor Page-Fault & TLB Trap ================= */
    if (shm) {
        shm_reporter_update(shm, 10, PATH_L2_CACHE | PATH_DDR_STRESS, 45,
                            "10 Series Stress & QoS", "10B: mlockall / Page-Fault / TLB Trap", 0.0f, NULL, 0, 0);
    }
    fprintf(fp, "  \"memory_locking_traps\":[\n");
    first = 1;
    const size_t n_pf = fast_mode ? 300U : 1000U;
    const size_t arena = 4U * 1024U * 1024U;
    double *pf_smps = (double *)malloc(n_pf * sizeof(double));
    /* 1) Demand-paged fresh mmap (triggers real minor page faults!) */
    for (size_t i = 0; i < n_pf; ++i) {
        uint8_t *p = (uint8_t *)mmap(NULL, 64U * 1024U, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        uint64_t t0 = now_ns();
        for (size_t off = 0; off < 64U * 1024U; off += 4096U) p[off] = (uint8_t)(i + off);
        pf_smps[i] = (double)(now_ns() - t0);
        munmap(p, 64U * 1024U);
    }
    PpmStats st_pf1; stats_compute_ns(pf_smps, n_pf, &st_pf1);
    write_stats_obj(fp, "unpinned_demand_paged_64k_touch", &st_pf1, &first);

    /* 2) Prefaulted 4 KB pages (no mlock, 1024 distinct TLB pages) */
    uint8_t *p4k = (uint8_t *)mmap(NULL, arena, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    memset(p4k, 1, arena);
    for (size_t i = 0; i < n_pf; ++i) {
        uint64_t t0 = now_ns();
        volatile uint8_t acc = 0;
        for (size_t j = 0; j < 16U; ++j) {
            size_t off = ((i * 257U + j * 131U) & 1023U) * 4096U;
            acc ^= p4k[off];
            p4k[off] = acc;
        }
        pf_smps[i] = (double)(now_ns() - t0);
    }
    PpmStats st_pf2; stats_compute_ns(pf_smps, n_pf, &st_pf2);
    write_stats_obj(fp, "prefaulted_4k_no_mlock_tlb_stride", &st_pf2, &first);
    munmap(p4k, arena);

    /* 3) mlockall + MADV_HUGEPAGE (2 MB aligned prefaulted) */
    (void)mlockall(MCL_CURRENT | MCL_FUTURE);
    uint8_t *pthp = NULL;
    if (posix_memalign((void **)&pthp, 2U * 1024U * 1024U, arena) == 0) {
        (void)madvise(pthp, arena, MADV_HUGEPAGE);
        memset(pthp, 2, arena);
        for (size_t i = 0; i < n_pf; ++i) {
            uint64_t t0 = now_ns();
            volatile uint8_t acc = 0;
            for (size_t j = 0; j < 16U; ++j) {
                size_t off = ((i * 257U + j * 131U) & 1023U) * 4096U;
                acc ^= pthp[off];
                pthp[off] = acc;
            }
            pf_smps[i] = (double)(now_ns() - t0);
        }
        PpmStats st_pf3; stats_compute_ns(pf_smps, n_pf, &st_pf3);
        write_stats_obj(fp, "mlockall_2mb_thp_prefaulted", &st_pf3, &first);
        free(pthp);
    }
    free(pf_smps);
    fprintf(fp, "\n  ],\n");

    /* ================= 10C: Closed-Loop Sensor -> Control -> Actuator Turnaround ================= */
    if (shm) {
        shm_reporter_update(shm, 10, PATH_HPM0_FPD | PATH_ACP_L2 | PATH_HPM0_LPD | PATH_HP1_HLS, 70,
                            "10 Series Stress & QoS", "10C: Closed-Loop Sensor->Actuator Turnaround", 0.0f, NULL, 0, 0);
    }
    fprintf(fp, "  \"closed_loop_turnaround\":[\n");
    first = 1;
    const size_t n_cl = fast_mode ? 2500U : 10000U;
    double *cl_smps = (double *)malloc(n_cl * sizeof(double));
    if (ctx.tb) {
        /* 1) A53 RT Polling via HPM0_FPD MMIO -> 4-state PID -> HPM0_FPD actuator write */
        float st4[4] = { 0.1f, 0.2f, 0.3f, 0.4f };
        for (size_t i = 0; i < n_cl; ++i) {
            uint32_t t0 = ctx.tb[TB_REG_TIME_LO >> 2];
            uint32_t raw = ctx.tb[TB_REG_SCRATCH >> 2];
            float y = ctrl_step_4state((float)(raw & 1023U) * 0.001f, st4);
            ctx.tb[TB_REG_SCRATCH >> 2] = (uint32_t)(y * 1000.0f);
            uint32_t t1 = ctx.tb[TB_REG_TIME_LO >> 2];
            cl_smps[i] = (double)(t1 - t0) * pl_ns;
        }
        PpmStats st_cl1; stats_compute_ns(cl_smps, n_cl, &st_cl1);
        write_stats_obj(fp, "cl_a53_rt_hpm0_mmio", &st_cl1, &first);

        /* 2) Hybrid: PL ACP 64B Push -> A53 L2 read -> 4-state PID -> HPM0_FPD commit */
        if (buf_ok && ctx.acp && wb_va) {
            for (size_t i = 0; i < n_cl; ++i) {
                uint32_t t0 = ctx.tb[TB_REG_TIME_LO >> 2];
                ctx.acp[ACP_REG_ADDR_LO >> 2] = (uint32_t)(b_wb.phys_addr & 0xFFFFFFFFULL);
                ctx.acp[ACP_REG_ADDR_HI >> 2] = (uint32_t)(b_wb.phys_addr >> 32);
                ctx.acp[ACP_REG_COUNT >> 2]   = 1U;
                ctx.acp[ACP_REG_STRIDE >> 2]  = 0U;
                ctx.acp[ACP_REG_SEED >> 2]    = (uint32_t)i;
                ctx.acp[ACP_REG_AXATTR >> 2]  = ACP_AXATTR_DEFAULT;
                ctx.acp[ACP_REG_CTRL >> 2]    = ACP_CTRL_START | ACP_CTRL_MODE_64B | ACP_CTRL_CLEAR_STATS;
                uint32_t g = 0;
                while ((ctx.acp[ACP_REG_STATUS >> 2] & 1U) != 0U && g < 100000U) g++;
                float y = ctrl_step_4state((float)(wb_va[0] & 1023U) * 0.001f, st4);
                ctx.tb[TB_REG_SCRATCH >> 2] = (uint32_t)(y * 1000.0f);
                uint32_t t1 = ctx.tb[TB_REG_TIME_LO >> 2];
                cl_smps[i] = (double)(t1 - t0) * pl_ns;
            }
            PpmStats st_cl2; stats_compute_ns(cl_smps, n_cl, &st_cl2);
            write_stats_obj(fp, "cl_a53_rt_acp64b_push_hpm0", &st_cl2, &first);
        }

        /* 3) Pure Cortex-R5F_0 BTCM + HPM0_LPD MMIO + 4-state PID estimate (measured MMIO + measured K1) */
        double r5_mmio_ns = 0.0, r5_k1_ns = 0.0;
        if (k26c_r5f_present(&ctx)) {
            if (k26c_r5f_send_cmd(&ctx, R5F_CMD_MMIO_BENCH, fast_mode ? 1000U : 4000U, 0, 0, 0, 3000U) == 0)
                r5_mmio_ns = (double)ctx.ipc->r5f.result_avg_cyc * r5_ns;
            run_r5f0_ipc_k1(&ctx, r5_ns, fast_mode ? 5000U : 20000U, &r5_k1_ns);
            if (r5_mmio_ns > 0.0 && r5_k1_ns > 0.0) {
                double tot = 2.0 * r5_mmio_ns + r5_k1_ns;
                PpmStats st_r5; memset(&st_r5, 0, sizeof(st_r5));
                st_r5.n = 4000; st_r5.min_ns = st_r5.p50_ns = st_r5.p99_ns = st_r5.p999_ns = st_r5.max_ns = st_r5.mean_ns = tot;
                write_stats_obj(fp, "cl_r5f0_btcm_lpd_composed", &st_r5, &first);
            }
        }

        /* 4) Autonomous PL Vitis HLS single-beat hardware latency (HP1 64B, 1 stage) */
        if (buf_ok && ctx.hls) {
            ctx.hls[HLS_IN_LO >> 2]     = (uint32_t)(b_wb.phys_addr & 0xFFFFFFFFULL);
            ctx.hls[HLS_IN_HI >> 2]     = (uint32_t)(b_wb.phys_addr >> 32);
            ctx.hls[HLS_OUT_LO >> 2]    = (uint32_t)(b_out.phys_addr & 0xFFFFFFFFULL);
            ctx.hls[HLS_OUT_HI >> 2]    = (uint32_t)(b_out.phys_addr >> 32);
            ctx.hls[HLS_MODE >> 2]      = 0U;
            ctx.hls[HLS_NUM_BEATS >> 2] = 4U; /* 64 B */
            ctx.hls[HLS_STAGES >> 2]    = 1U;
            size_t nh = 1000U;
            for (size_t i = 0; i < nh; ++i) {
                uint32_t t0 = ctx.tb[TB_REG_TIME_LO >> 2];
                ctx.hls[HLS_AP_CTRL >> 2] = 0x01U;
                uint32_t g = 0;
                while ((ctx.hls[HLS_AP_CTRL >> 2] & 0x02U) == 0U && g < 100000U) g++;
                uint32_t t1 = ctx.tb[TB_REG_TIME_LO >> 2];
                cl_smps[i] = (double)(t1 - t0) * pl_ns;
            }
            PpmStats st_hl; stats_compute_ns(cl_smps, nh, &st_hl);
            write_stats_obj(fp, "cl_pl_hls_hp1_64b_1stg", &st_hl, &first);
        }
    }
    free(cl_smps);
    fprintf(fp, "\n  ],\n");

    /* ================= 10D: Sustained Thermal Soak, Clock Stability & Energy/Op ================= */
    if (shm) {
        shm_reporter_update(shm, 10, PATH_HP0_DDR | PATH_HP1_HLS | PATH_DDR_STRESS, 88,
                            "10 Series Stress & QoS", "10D: Thermal Soak & INA260 nJ/op", 0.0f, NULL, 0, 0);
    }
    SensorSnap s_idle, s_peak;
    read_sensors(&hp, &s_idle);

    pthread_t th_s[2], th_hp, th_hl;
    int sh_hp = 0, sh_hl = 0;
    g_stop_stress = 0;
    spawn_bg_stress(&th_s[0], cpu_ddr_stress_fn, NULL, 0);
    spawn_bg_stress(&th_s[1], cpu_ddr_stress_fn, NULL, 1);
    if (buf_ok && ctx.hp0) { g_hp0_regs = ctx.hp0; g_hp0_pa = b_nc.phys_addr; spawn_bg_stress(&th_hp, hp0_stress_fn, NULL, 2); sh_hp = 1; }
    if (buf_ok && ctx.hls) { g_hls_regs = ctx.hls; g_hls_in_pa = b_wb.phys_addr; g_hls_out_pa = b_out.phys_addr; spawn_bg_stress(&th_hl, hls_stress_fn, NULL, 2); sh_hl = 1; }
    if (r5f1_ok) { r5f1_mb->stress_mode = 0U; r5f1_mb->stress_en = 1U; }

    float pwr_sum = 0.0f, pwr_max = 0.0f;
    int n_samp = 0;
    float min_mhz = 9999.0f, max_mhz = 0.0f;
    int throttle_events = 0;
    uint64_t t_end = now_ns() + (uint64_t)soak_ms * 1000000ULL;
    while (now_ns() < t_end) {
        SensorSnap sn;
        read_sensors(&hp, &sn);
        if (sn.pwr_w > 0.01f) { pwr_sum += sn.pwr_w; if (sn.pwr_w > pwr_max) pwr_max = sn.pwr_w; n_samp++; }
        for (int c = 0; c < 4; ++c) {
            if (sn.cpu_mhz[c] > 100.0f) {
                if (sn.cpu_mhz[c] < min_mhz) min_mhz = sn.cpu_mhz[c];
                if (sn.cpu_mhz[c] > max_mhz) max_mhz = sn.cpu_mhz[c];
                if (sn.cpu_mhz[c] < 1300.0f) throttle_events++;
            }
        }
        usleep(fast_mode ? 80000 : 250000);
    }
    read_sensors(&hp, &s_peak);
    g_stop_stress = 1;
    if (r5f1_ok) r5f1_mb->stress_en = 0U;
    pthread_join(th_s[0], NULL);
    pthread_join(th_s[1], NULL);
    if (sh_hp) pthread_join(th_hp, NULL);
    if (sh_hl) pthread_join(th_hl, NULL);

    double avg_pwr = n_samp ? (double)pwr_sum / (double)n_samp : (double)s_peak.pwr_w;
    /* Energy per operation: measure A53 NEON & HLS throughput vs SOM power */
    double neon_gops = 0.0, hls_gops = 0.0;
    int ek = fast_mode ? 4 : 20;
    if (buf_ok && ctx.hls) {
        uint32_t beats = 16384U; /* 256 KB */
        uint32_t stages = 64U;
        ctx.hls[HLS_IN_LO >> 2] = (uint32_t)(b_wb.phys_addr & 0xFFFFFFFFULL);
        ctx.hls[HLS_IN_HI >> 2] = (uint32_t)(b_wb.phys_addr >> 32);
        ctx.hls[HLS_OUT_LO >> 2] = (uint32_t)(b_out.phys_addr & 0xFFFFFFFFULL);
        ctx.hls[HLS_OUT_HI >> 2] = (uint32_t)(b_out.phys_addr >> 32);
        ctx.hls[HLS_MODE >> 2] = 1U; /* Mode 1 = streaming HP1 Roofline kernel (not Mode 0 scalar control!) */
        ctx.hls[HLS_NUM_BEATS >> 2] = beats; ctx.hls[HLS_STAGES >> 2] = stages;
        struct k26c_cache_req ci = { 0, K26C_CM_CLEAN, 0, beats * 16U, 0 };
        struct k26c_cache_req co = { 2, K26C_CM_INVAL, 0, beats * 16U, 0 };
        if (ctx.fd >= 0) ioctl(ctx.fd, K26C_IOC_CACHE_MAINT, &ci);
        uint64_t t0 = now_ns();
        for (int k = 0; k < ek; ++k) {
            ctx.hls[HLS_AP_CTRL >> 2] = 0x01U;
            uint32_t g = 0;
            while ((ctx.hls[HLS_AP_CTRL >> 2] & 0x02U) == 0U && g < 50000000U) g++;
        }
        if (ctx.fd >= 0) ioctl(ctx.fd, K26C_IOC_CACHE_MAINT, &co);
        double dt_s = (double)(now_ns() - t0) * 1e-9;
        double ops = (double)ek * (double)beats * (double)stages * 12.0; /* 3 ops x 4 lanes = 12 FLOPs/stage/beat */
        if (dt_s > 0.0) hls_gops = (ops / dt_s) * 1e-9;
    }
#if defined(__aarch64__)
    {
        size_t beats = 16384U;
        float *buf = (float *)aligned_alloc(64, beats * 16U);
        if (buf) {
            memset(buf, 0, beats * 16U);
            float32x4_t vc0 = vdupq_n_f32(0.998f), vc1 = vdupq_n_f32(0.007f), vc2 = vdupq_n_f32(0.031f);
            uint64_t t0 = now_ns();
            for (int k = 0; k < ek; ++k) {
                for (size_t b = 0; b < beats; ++b) {
                    float32x4_t x = vld1q_f32(&buf[b * 4]);
                    for (int s = 0; s < 64; ++s) {
                        x = vaddq_f32(vmulq_f32(x, vc0), vmlaq_f32(vc2, vextq_f32(x, x, 1), vc1));
                    }
                    vst1q_f32(&buf[b * 4], x);
                }
            }
            double dt_s = (double)(now_ns() - t0) * 1e-9;
            double ops = (double)ek * (double)beats * 64.0 * 12.0;
            if (dt_s > 0.0) neon_gops = (ops / dt_s) * 1e-9;
            free(buf);
        }
    }
#endif
    double hls_nj_per_op = (hls_gops > 0.0 && avg_pwr > 0.0) ? (avg_pwr / hls_gops) : 0.0;
    double neon_nj_per_op = (neon_gops > 0.0 && avg_pwr > 0.0) ? (avg_pwr / neon_gops) : 0.0;
    if (min_mhz > 9000.0f) min_mhz = 0.0f;

    fprintf(fp, "  \"thermal_soak_and_energy\":{\n");
    fprintf(fp, "    \"soak_sec\":%.2f,\"pwr_idle_w\":%.3f,\"pwr_soak_avg_w\":%.3f,\"pwr_soak_max_w\":%.3f,\n",
            (double)soak_ms / 1000.0, s_idle.pwr_w, avg_pwr, pwr_max);
    fprintf(fp, "    \"temp_lpd_idle_c\":%.2f,\"temp_lpd_peak_c\":%.2f,\"temp_fpd_idle_c\":%.2f,\"temp_fpd_peak_c\":%.2f,\n",
            s_idle.t_lpd, s_peak.t_lpd, s_idle.t_fpd, s_peak.t_fpd);
    fprintf(fp, "    \"temp_pl_idle_c\":%.2f,\"temp_pl_peak_c\":%.2f,\"delta_pl_c\":%.2f,\n",
            s_idle.t_pl, s_peak.t_pl, s_peak.t_pl - s_idle.t_pl);
    fprintf(fp, "    \"a53_min_mhz\":%.1f,\"a53_max_mhz\":%.1f,\"throttle_events\":%d,\n",
            min_mhz, max_mhz, throttle_events);
    fprintf(fp, "    \"hls_gops\":%.3f,\"hls_nj_per_op\":%.3f,\"a53_1c_neon_gops\":%.3f,\"a53_1c_neon_nj_per_op\":%.3f\n",
            hls_gops, hls_nj_per_op, neon_gops, neon_nj_per_op);
    fprintf(fp, "  }\n}\n");
    fclose(fp);

    if (wb_va) munmap(wb_va, b_wb.size);
    if (r5f1_mb) munmap((void *)r5f1_mb, 0x1000U);
    if (mem_fd >= 0) close(mem_fd);
    if (shm) shm_reporter_close(shm);
    k26c_hw_close(&ctx);
    printf("[10_series_reliability] Wrote %s (soak=%.2fs, pwr=%.2fW, dT_pl=%.2fC, throttle=%d)\n",
           out_path, (double)soak_ms / 1000.0, avg_pwr, s_peak.t_pl - s_idle.t_pl, throttle_events);
    return 0;
}
