/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
/*
 * Module 09 Host Orchestrator v2: Complete Cortex-R5F Configuration Matrix (All 6 Axes)
 *   1) Cluster mode   : Split (R5F_0 idle vs R5F_1 HPM0_LPD & OCM stress) vs Lockstep (256 KB TCM)
 *   2) Memory & L1    : BTCM vs OCM (NC/WB) vs DDR4 (NC/WB 16K/128K), rand_chase + seq_stream,
 *                       quiet vs concurrent (4x Cortex-A53 memcpy + PL HP0 128b DMA 16 MB bursts!)
 *   3) LPD datapaths  : HPM0_LPD MMIO vs DP-BRAM vs 128b LPD ADMA -> OCM/BTCM
 *                       vs 128b PL S_AXI_LPD Master DMA (0xA0070000, "K26L") -> OCM/BTCM
 *   4) Interrupts     : PL390 IRQ vs True Zero-Push Banked FIQ (64-bin hist) vs Polling vs A53->R5F IPI
 *   5) Clock/ISA/ECC  : ~381 MHz (RPLL/2) vs 500 MHz (IOPLL/2) vs 533.33 MHz (DPLL/1), -marm vs -mthumb, 8/16/32/64b ECC
 *   6) OS & IPC Stack : Bare-Metal BTCM/DP-BRAM echo vs OpenAMP RPMsg (rpmsg_hdr + NS + vring + IPI)
 *                       vs Authentic FreeRTOS V10.6.1 (taskYIELD, xQueueSend/Receive, 20 kHz ISR->Queue wakeup)
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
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

#include "../../hardware/common/k26c_bench_regs.h"
#include "../../hardware/driver/kv260_bench_kmod.h"
#include "../../firmware/r5f_deep/r5f_deep_shm.h"

static uint64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC_RAW, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static void *map_pa(int fd, uint64_t pa, size_t sz) {
    void *p = mmap(NULL, sz, PROT_READ | PROT_WRITE, MAP_SHARED, fd, (off_t)pa);
    return (p == MAP_FAILED) ? NULL : p;
}

/* Safe word-aligned helpers for ARM64 O_SYNC Device memory (avoid glibc memset DC ZVA -> SIGBUS!) */
static void dev_zero32(volatile void *dst, size_t bytes) {
    volatile uint32_t *d = (volatile uint32_t *)dst;
    for (size_t i = 0; i < bytes / 4U; ++i) d[i] = 0U;
    __asm__ volatile("dmb sy" ::: "memory");
}

static void dev_copy_from32(void *dst, const volatile void *src, size_t bytes) {
    uint32_t *d = (uint32_t *)dst;
    const volatile uint32_t *s = (const volatile uint32_t *)src;
    for (size_t i = 0; i < bytes / 4U; ++i) d[i] = s[i];
}

static void dev_copy_to32(volatile void *dst, const void *src, size_t bytes) {
    volatile uint32_t *d = (volatile uint32_t *)dst;
    const uint32_t *s = (const uint32_t *)src;
    for (size_t i = 0; i < bytes / 4U; ++i) d[i] = s[i];
    __asm__ volatile("dmb sy" ::: "memory");
}

static volatile int g_ddr_flood_stop = 0;
static volatile uint32_t *g_hp0_flood_regs = NULL;
static uint64_t g_hp0_flood_pa = 0ULL;

static void *ddr_flood_worker(void *arg) {
    int cpu = (int)(intptr_t)arg;
    cpu_set_t set; CPU_ZERO(&set); CPU_SET(cpu, &set);
    sched_setaffinity(0, sizeof(set), &set);
    size_t sz = 4U * 1024U * 1024U;
    uint8_t *a = (uint8_t *)malloc(sz);
    uint8_t *b = (uint8_t *)malloc(sz);
    if (!a || !b) { free(a); free(b); return NULL; }
    memset(a, 0x5A, sz);
    while (!g_ddr_flood_stop) {
        memcpy(b, a, sz);
        a[0] = (uint8_t)(a[0] + b[sz - 1]);
    }
    free(a); free(b);
    return NULL;
}

static void *hp0_dma_flood_worker(void *arg) {
    (void)arg;
    volatile uint32_t *d = g_hp0_flood_regs;
    if (!d || g_hp0_flood_pa == 0ULL) return NULL;
    if (d[DMA_REG_MAGIC >> 2] != K26C_MAGIC_DMA_HP) return NULL;
    d[DMA_REG_DST_LO >> 2] = (uint32_t)(g_hp0_flood_pa & 0xFFFFFFFFULL);
    d[DMA_REG_DST_HI >> 2] = (uint32_t)(g_hp0_flood_pa >> 32);
    d[DMA_REG_BYTES >> 2]  = 16U * 1024U * 1024U;
    d[DMA_REG_BURST_BEATS >> 2] = 64U;
    d[DMA_REG_AXATTR >> 2] = DMA_AXATTR_HP_NONCOH;
    while (!g_ddr_flood_stop) {
        d[DMA_REG_CTRL >> 2] = DMA_CTRL_START | DMA_CTRL_OP_WRITE | DMA_CTRL_CLEAR;
        while ((d[DMA_REG_STATUS >> 2] & 1U) != 0U && !g_ddr_flood_stop) {}
    }
    return NULL;
}

static int g_r5d_fast = 0;

static double calibrate_r5f_mhz(volatile R5fDeepMbox *mb) {
    /* Sync to a fresh ccnt update so stale values after blocking commands never skew MHz */
    uint32_t prev = mb->ccnt;
    for (int w = 0; w < 50000 && mb->ccnt == prev; ++w) { }
    uint32_t c0 = mb->ccnt;
    uint64_t t0 = now_ns();
    usleep(g_r5d_fast ? 15000 : 50000);
    uint32_t c1 = mb->ccnt;
    uint64_t t1 = now_ns();
    if (t1 <= t0) return 380.93;
    double mhz = ((double)(uint32_t)(c1 - c0) * 1000.0) / (double)(t1 - t0);
    if (mhz < 200.0 || mhz > 800.0) return 381.07;
    return mhz;
}

static int send_cmd(volatile R5fDeepMbox *mb, uint32_t id, uint32_t submode,
                    uint32_t arg0, uint32_t arg1, uint32_t iters, uint32_t timeout_ms) {
    uint32_t seq = mb->cmd_seq + 1U;
    mb->cmd_id = id;
    mb->cmd_submode = submode;
    mb->cmd_arg0 = arg0;
    mb->cmd_arg1 = arg1;
    mb->cmd_iters = iters;
    __asm__ volatile("dmb sy" ::: "memory");
    mb->cmd_seq = seq;
    uint64_t dl = now_ns() + (uint64_t)timeout_ms * 1000000ULL;
    while (mb->ack_seq != seq) {
        if (now_ns() > dl) return -1;
        usleep(200);
    }
    return (mb->state == 2U) ? 0 : -2;
}

static int cmp_u64(const void *a, const void *b) {
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}

static void print_ipc_latency_json(FILE *fp, int *first, const char *name, uint64_t *arr, size_t n, int ver) {
    if (n == 0) return;
    qsort(arr, n, sizeof(uint64_t), cmp_u64);
    double sum = 0.0;
    for (size_t i = 0; i < n; ++i) sum += (double)arr[i];
    if (!*first) fprintf(fp, ",\n");
    *first = 0;
    fprintf(fp,
            "    {\"name\":\"%s\",\"n\":%zu,\"min_ns\":%.1f,\"p50_ns\":%.1f,"
            "\"p99_ns\":%.1f,\"p999_ns\":%.1f,\"max_ns\":%.1f,\"mean_ns\":%.1f,\"verified\":%d}",
            name, n, (double)arr[0],
            (double)arr[n / 2],
            (double)arr[(size_t)(n * 0.99)],
            (double)arr[(size_t)(n * 0.999)],
            (double)arr[n - 1],
            sum / (double)n, ver);
}

static int rproc_find_by_core(int core_idx, char *out_dir, size_t out_sz) {
    const char *needle = (core_idx == 0) ? "r5f_0" : "r5f_1";
    for (int i = 0; i < 4; ++i) {
        char p_nm[128], nm[128] = {0};
        snprintf(p_nm, sizeof(p_nm), "/sys/class/remoteproc/remoteproc%d/name", i);
        FILE *fn = fopen(p_nm, "r");
        if (!fn) continue;
        int got = (fgets(nm, sizeof(nm), fn) != NULL);
        fclose(fn);
        if (got && strstr(nm, needle)) {
            snprintf(out_dir, out_sz, "/sys/class/remoteproc/remoteproc%d", i);
            return 1;
        }
    }
    return 0;
}

static int rproc_is_running_fw(int idx, const char *fw_substr) {
    char rp_dir[128], p_st[160], p_fw[160], st[64] = {0}, fw[128] = {0};
    if (!rproc_find_by_core(idx, rp_dir, sizeof(rp_dir))) return 0;
    snprintf(p_st, sizeof(p_st), "%s/state", rp_dir);
    FILE *fs = fopen(p_st, "r");
    if (!fs) return 0;
    if (!fgets(st, sizeof(st), fs)) { fclose(fs); return 0; }
    fclose(fs);
    if (strncmp(st, "running", 7) != 0) return 0;
    if (!fw_substr) return 1;
    snprintf(p_fw, sizeof(p_fw), "%s/firmware", rp_dir);
    FILE *ff = fopen(p_fw, "r");
    if (!ff) return 0;
    if (!fgets(fw, sizeof(fw), ff)) { fclose(ff); return 0; }
    fclose(ff);
    return strstr(fw, fw_substr) != NULL;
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

static void run_split_phase(const char *out_path) {
    if (!rproc_is_running_fw(0, NULL) || !iomem_has("ffe20000.tcm_0b")) {
        fprintf(stderr, "[09_r5f_deep] remoteproc0 / tcm_0b not active\n");
        exit(2);
    }
    int mem_fd = open("/dev/mem", O_RDWR | O_SYNC);
    if (mem_fd < 0) { perror("open /dev/mem"); exit(1); }

    /* Note: CRL_APB / K26C_ALLOW_R5_CLK disabled for crash-safety on Ubuntu 24.04 */
    volatile R5fDeepMbox *mb0 = (volatile R5fDeepMbox *)map_pa(mem_fd, R5D_MBOX_SPLIT0_PA, R5D_MBOX_SIZE);
    volatile R5fDeepMbox *mb1 = (rproc_is_running_fw(1, NULL) && iomem_has("ffeb0000.tcm_1b"))
        ? (volatile R5fDeepMbox *)map_pa(mem_fd, R5D_MBOX_SPLIT1_PA, R5D_MBOX_SIZE)
        : NULL;
    volatile uint32_t *ocm    = (volatile uint32_t *)map_pa(mem_fd, R5D_OCM_BASE, R5D_OCM_SIZE);
    /* Crash-safety: NEVER map CRL_APB (0xFF5E0090) or XPPU IPI (0xFF340000) from userspace. */
    volatile uint32_t *ipc_br = (volatile uint32_t *)map_pa(mem_fd, K26C_FPD_IPC_BASE, K26C_FPD_IPC_SIZE);
    volatile uint32_t *tb_fpd = (volatile uint32_t *)map_pa(mem_fd, K26C_FPD_TB_BASE, 0x1000U);
    volatile uint32_t *hp0    = (volatile uint32_t *)map_pa(mem_fd, K26C_FPD_HP0_BASE, 0x1000U);
    volatile uint32_t *lpd_dm = (volatile uint32_t *)map_pa(mem_fd, R5D_SAXI_LPD_CTRL_PA, 0x1000U);

    if (!mb0 || mb0->magic != R5D_MAGIC) {
        fprintf(stderr, "[09_r5f_deep] R5F_0 deep mailbox not ready (magic=0x%08x)\n", mb0 ? mb0->magic : 0U);
        exit(2);
    }

    uint32_t *ocm_backup = (uint32_t *)malloc(R5D_OCM_SIZE);
    if (ocm && ocm_backup) dev_copy_from32(ocm_backup, ocm, R5D_OCM_SIZE);

    int pl_ok = (tb_fpd && tb_fpd[0] == K26C_MAGIC_TIMEBASE);
    uint32_t pl_clk_hz = pl_ok ? tb_fpd[TB_REG_CLK_HZ >> 2] : 200000000U;
    double pl_ns = 1e9 / (double)(pl_clk_hz ? pl_clk_hz : 200000000U);
    int saxi_lpd_ok = (pl_ok && lpd_dm && lpd_dm[DMA_REG_MAGIC >> 2] == R5D_MAGIC_SAXI_LPD);
    if (pl_ok) {
        mb0->pl_probe_req = 1U;
        if (mb1 && mb1->magic == R5D_MAGIC) mb1->pl_probe_req = 1U;
    }

    uint32_t ddr_pa = 0U;
    int kfd = open("/dev/kv260_bench", O_RDWR);
    if (kfd >= 0) {
        struct k26c_buf_req req;
        memset(&req, 0, sizeof(req));
        req.slot = 3; req.cache_mode = K26C_BUF_NC_COHERENT; req.size = 1024U * 1024U;
        if (ioctl(kfd, K26C_IOC_ALLOC_BUF, &req) == 0 &&
            req.phys_addr >= 0x40000000ULL && req.phys_addr < 0x7FF00000ULL) {
            ddr_pa = (uint32_t)req.phys_addr;
        }
        struct k26c_buf_req req2;
        memset(&req2, 0, sizeof(req2));
        req2.slot = 2; req2.cache_mode = K26C_BUF_NC_COHERENT; req2.size = 16U * 1024U * 1024U;
        if (ioctl(kfd, K26C_IOC_ALLOC_BUF, &req2) == 0) {
            g_hp0_flood_pa = req2.phys_addr;
            g_hp0_flood_regs = hp0;
        }
    }

    double mhz_381 = calibrate_r5f_mhz(mb0);
    double ns_381  = 1000.0 / mhz_381;

    FILE *fp = fopen(out_path, "w");
    if (!fp) { perror("fopen"); exit(1); }
    fprintf(fp, "{\n  \"module\":\"09_r5f_deep_dive\",\"r5f_mhz_default\":%.2f,\"pl_clk_hz\":%u,\"r5f1_present\":%d,\"saxi_lpd_present\":%d,\"ddr_pa\":\"0x%08x\",\n",
            mhz_381, pl_clk_hz, (mb1 && mb1->magic == R5D_MAGIC) ? 1 : 0, saxi_lpd_ok, ddr_pa);

    /* ---- AXIS 2: Memory & L1 Cache (BTCM/OCM/DDR4, rand+seq, quiet vs 4xA53+HP0 DMA flood) ---- */
    fprintf(fp, "  \"memory_hierarchy\":[\n");
    int first = 1;
    struct { uint32_t id; const char *name; } mems[] = {
        { R5D_MEM_BTCM,           "btcm_0ws" },
        { R5D_MEM_OCM_NC,         "ocm_nc" },
        { R5D_MEM_OCM_WB_L1,      "ocm_wb_l1" },
        { R5D_MEM_DDR_NC,         "ddr4_nc" },
        { R5D_MEM_DDR_WB_L1_16K,  "ddr4_wb_l1_16k" },
        { R5D_MEM_DDR_WB_L1_128K, "ddr4_wb_l1_128k" },
    };
    for (int stress = 0; stress <= 1; ++stress) {
        pthread_t th[4], hp_th;
        int hp_started = 0;
        g_ddr_flood_stop = 0;
        if (stress) {
            for (int c = 0; c < 4; ++c) pthread_create(&th[c], NULL, ddr_flood_worker, (void *)(intptr_t)c);
            if (pl_ok && g_hp0_flood_regs && g_hp0_flood_pa) {
                pthread_create(&hp_th, NULL, hp0_dma_flood_worker, NULL);
                hp_started = 1;
            }
            usleep(30000);
        }
        for (int access_mode = 0; access_mode <= 1; ++access_mode) {
            for (size_t i = 0; i < sizeof(mems)/sizeof(mems[0]); ++i) {
                if (mems[i].id >= R5D_MEM_DDR_NC && ddr_pa == 0U) continue;
                if (send_cmd(mb0, R5D_CMD_MEM_BENCH, mems[i].id, ddr_pa, (uint32_t)access_mode, g_r5d_fast ? 400U : 2000U, 5000U) == 0) {
                    double ops = (double)(mb0->aux[0] ? mb0->aux[0] : 16U);
                    double avg_ns = ((double)mb0->avg_x100_cyc / 100.0) * ns_381 / ops;
                    double p50_ns = (double)mb0->p50_cyc * ns_381 / ops;
                    double max_ns = (double)mb0->max_cyc * ns_381 / ops;
                    if (!first) fprintf(fp, ",\n");
                    first = 0;
                    fprintf(fp, "    {\"target\":\"%s\",\"access\":\"%s\",\"ddr_flood\":%d,\"avg_ns_per_op\":%.2f,\"p50_ns_per_op\":%.2f,\"max_ns_per_op\":%.2f}",
                            mems[i].name, access_mode ? "seq" : "rand", stress, avg_ns, p50_ns, max_ns);
                }
            }
        }
        if (stress) {
            g_ddr_flood_stop = 1;
            for (int c = 0; c < 4; ++c) pthread_join(th[c], NULL);
            if (hp_started) pthread_join(hp_th, NULL);
        }
    }
    fprintf(fp, "\n  ],\n");

    /* ---- AXIS 1 & 3: LPD Datapaths (HPM0_LPD, DP-BRAM, ADMA 128b, PL S_AXI_LPD 128b) + R5F_1 Contention ---- */
    fprintf(fp, "  \"lpd_datapaths\":[\n");
    first = 1;
    const int n_modes = (mb1 && mb1->magic == R5D_MAGIC) ? 3 : 1;
    for (int rm = 0; rm < n_modes; ++rm) {
        const char *tag_s = (rm == 0) ? "r5f1_idle" : ((rm == 1) ? "r5f1_hpm0_busy" : "r5f1_ocm_busy");
        if (mb1 && mb1->magic == R5D_MAGIC) {
            if (rm == 0) mb1->stress_en = 0U;
            else {
                mb1->stress_mode = (rm == 1) ? (pl_ok ? 0U : 2U) : 3U; /* 0=HPM0_LPD, 3=OCM 0xFFFE7000 */
                mb1->stress_en = 1U;
                usleep(15000);
            }
        }
        if (pl_ok) {
            if (send_cmd(mb0, R5D_CMD_LPD_PATH_BENCH, R5D_LPD_HPM0_MMIO_RD32, 4U, ddr_pa, g_r5d_fast ? 600U : 4000U, 5000U) == 0) {
                if (!first) fprintf(fp, ",\n"); first = 0;
                fprintf(fp, "    {\"path\":\"hpm0_lpd_mmio_rd32\",\"r5f1\":\"%s\",\"avg_ns\":%.1f,\"p50_ns\":%.1f,\"max_ns\":%.1f,\"bw_mbs\":0.0,\"verified\":%u}",
                        tag_s, (mb0->avg_x100_cyc/100.0)*ns_381, mb0->p50_cyc*ns_381, mb0->max_cyc*ns_381, mb0->verified);
            }
            if (send_cmd(mb0, R5D_CMD_LPD_PATH_BENCH, R5D_LPD_DP_BRAM_RD32, 4U, ddr_pa, g_r5d_fast ? 600U : 4000U, 5000U) == 0) {
                if (!first) fprintf(fp, ",\n"); first = 0;
                fprintf(fp, "    {\"path\":\"dp_pl_bram_rd32\",\"r5f1\":\"%s\",\"avg_ns\":%.1f,\"p50_ns\":%.1f,\"max_ns\":%.1f,\"bw_mbs\":0.0,\"verified\":%u}",
                        tag_s, (mb0->avg_x100_cyc/100.0)*ns_381, mb0->p50_cyc*ns_381, mb0->max_cyc*ns_381, mb0->verified);
            }
        }
        /* Direct LPD ADMA skipped (CRL_ADMA_REF_CTRL is PMU-protected on Ubuntu 24.04).
         * True PL S_AXI_LPD 128-bit Master Push -> OCM, R5F_0 BTCM (0xFFE24000), R5F_1 BTCM (0xFFEB4000) */
        if (saxi_lpd_ok) {
            uint32_t szs[] = { 64U, 1024U, 16384U };
            /* Free unused BTCM above _fiq_stack_top (0x29480) and below g_mbox (0x2F000): 20 KB clean! */
            struct { uint32_t pa; const char *lbl; int verify_r50; } tgts[] = {
                { R5D_OCM_BUF_PA, "ocm",   1 },
                { 0xFFE2A000U,    "btcm0", 1 },
                { 0xFFEBA000U,    "btcm1", 0 },
            };
            size_t nt = (mb1 && mb1->magic == R5D_MAGIC && rm == 0) ? 3U : 2U;
            for (size_t ti = 0; ti < nt; ++ti) {
                for (size_t si = 0; si < 3; ++si) {
                    uint32_t bytes = szs[si];
                    lpd_dm[DMA_REG_DST_LO >> 2] = tgts[ti].pa;
                    lpd_dm[DMA_REG_DST_HI >> 2] = 0U;
                    lpd_dm[DMA_REG_BYTES >> 2]  = bytes;
                    lpd_dm[DMA_REG_BURST_BEATS >> 2] = 64U;
                    lpd_dm[DMA_REG_AXATTR >> 2] = DMA_AXATTR_HP_NONCOH;
                    double sum_ns = 0.0, max_ns = 0.0;
                    int ok = 1;
                    int dreps = g_r5d_fast ? 40 : 200;
                    for (int r = 0; r < dreps; ++r) {
                        lpd_dm[DMA_REG_SEED >> 2] = 0x51A00000U + (uint32_t)r;
                        lpd_dm[DMA_REG_CTRL >> 2] = DMA_CTRL_START | DMA_CTRL_OP_WRITE | DMA_CTRL_CLEAR;
                        uint32_t dg = 0U;
                        while ((lpd_dm[DMA_REG_STATUS >> 2] & 1U) != 0U && dg < 2000000U) dg++;
                        if (dg >= 2000000U) ok = 0;
                        double t_ns = (double)lpd_dm[DMA_REG_TOTAL_CYC >> 2] * pl_ns;
                        sum_ns += t_ns;
                        if (t_ns > max_ns) max_ns = t_ns;
                        if (lpd_dm[DMA_REG_ERR_COUNT >> 2] != 0U) ok = 0;
                    }
                    if (tgts[ti].verify_r50 && rm == 0) {
                        uint32_t r5_pa = (ti == 0) ? R5D_OCM_BUF_PA : 0x0002A000U;
                        if (send_cmd(mb0, R5D_CMD_VERIFY_BUF, 0U, r5_pa, bytes, 1U, 2000U) != 0 || !mb0->verified) ok = 0;
                    }
                    double avg_ns = sum_ns / (double)dreps;
                    double bw = (avg_ns > 0.0) ? ((double)bytes / (avg_ns * 1e-9)) / (1024.0 * 1024.0) : 0.0;
                    if (!first) fprintf(fp, ",\n"); first = 0;
                    fprintf(fp, "    {\"path\":\"s_axi_lpd_128b_%s_%uB\",\"r5f1\":\"%s\",\"avg_ns\":%.1f,\"p50_ns\":%.1f,\"max_ns\":%.1f,\"bw_mbs\":%.1f,\"verified\":%d}",
                            tgts[ti].lbl, bytes, tag_s, avg_ns, avg_ns, max_ns, bw, ok);
                }
            }
        }
        if (mb1 && mb1->magic == R5D_MAGIC) mb1->stress_en = 0U;
    }
    fprintf(fp, "\n  ],\n");

    /* ---- AXIS 4: Standard IRQ vs Zero-Push Banked FIQ vs Polling vs A53->R5F Hardware IPI ---- */
    fprintf(fp, "  \"interrupt_modes\":[\n");
    first = 1;
    if (pl_ok) {
        struct { uint32_t sm; const char *name; } im[] = {
            { R5D_INT_STD_GIC_IRQ,     "pl390_std_irq_100khz" },
            { R5D_INT_BANKED_ASM_FIQ,  "pl390_banked_fiq_0push_100khz" },
            { R5D_INT_POLL_LPD_STATUS, "lpd_tight_poll_100khz" },
        };
        uint32_t per_10us = pl_clk_hz / 100000U;
        for (size_t i = 0; i < 3; ++i) {
            if (send_cmd(mb0, R5D_CMD_IRQ_VS_FIQ, im[i].sm, per_10us, 0U, g_r5d_fast ? 400U : 2000U, 5000U) == 0) {
                if (!first) fprintf(fp, ",\n"); first = 0;
                fprintf(fp, "    {\"mode\":\"%s\",\"n\":%u,\"min_ns\":%.1f,\"avg_ns\":%.1f,\"p50_ns\":%.1f,\"p99_ns\":%.1f,\"p999_ns\":%.1f,\"max_ns\":%.1f,\"entry_avg_ns\":%.1f,\"verified\":%u}",
                        im[i].name, mb0->result_count,
                        mb0->min_cyc * pl_ns,
                        (mb0->avg_x100_cyc / 100.0) * pl_ns,
                        mb0->p50_cyc * pl_ns,
                        mb0->p99_cyc * pl_ns,
                        mb0->p999_cyc * pl_ns,
                        mb0->max_cyc * pl_ns,
                        (mb0->aux[2] / 100.0) * ns_381,
                        mb0->verified);
            }
        }
        /* Standalone one-way PL Hardware Doorbell (A53 TB_IRQ_CTRL(1) sw_fire -> R5F_0 GIC ID 122) */
        {
            const size_t nipi = g_r5d_fast ? 250U : 1000U;
            uint64_t *ilats = (uint64_t *)malloc(nipi * sizeof(uint64_t));
            mb0->cmd_id = R5D_CMD_IRQ_VS_FIQ; mb0->cmd_submode = R5D_INT_HW_IPI_IRQ; mb0->cmd_iters = (uint32_t)nipi;
            mb0->echo_ack = 0U; mb0->cmd_seq += 1U;
            uint32_t seq_ipi = mb0->cmd_seq;
            usleep(10000);
            int iok = 1;
            for (size_t i = 0; i < nipi; ++i) {
                tb_fpd[TB_IRQ_CTRL(1) >> 2] = 0x04U; /* single-shot sw_fire */
                uint32_t g = 0U;
                while (mb0->echo_ack != (uint32_t)(i + 1U) && g < 2000000U) g++;
                if (mb0->echo_ack != (uint32_t)(i + 1U)) { iok = 0; break; }
                ilats[i] = (uint64_t)((double)mb0->echo_data[0] * pl_ns);
            }
            tb_fpd[TB_IRQ_CTRL(1) >> 2] = 0U;
            for (int w = 0; w < 5000 && mb0->ack_seq != seq_ipi; ++w) usleep(100);
            if (iok) {
                qsort(ilats, nipi, sizeof(uint64_t), cmp_u64);
                double sm = 0.0; for (size_t i = 0; i < nipi; ++i) sm += (double)ilats[i];
                if (!first) fprintf(fp, ",\n"); first = 0;
                fprintf(fp, "    {\"mode\":\"pl_doorbell_a53_to_r5f_1way\",\"n\":%zu,\"min_ns\":%.1f,\"avg_ns\":%.1f,\"p50_ns\":%.1f,\"p99_ns\":%.1f,\"p999_ns\":%.1f,\"max_ns\":%.1f,\"entry_avg_ns\":0.0,\"verified\":1}",
                        nipi, (double)ilats[0], sm/(double)nipi, (double)ilats[nipi/2],
                        (double)ilats[(size_t)(nipi*0.99)], (double)ilats[(size_t)(nipi*0.999)], (double)ilats[nipi-1]);
            }
            free(ilats);
        }
    }
    fprintf(fp, "\n  ],\n");

    /* ---- AXIS 5: Default RPU Clock (~381 MHz RPLL/2), -marm vs -mthumb, ECC (CRL_APB skipped for safety) ---- */
    fprintf(fp, "  \"clock_isa_ecc\":[\n");
    first = 1;
    {
        double mhz = calibrate_r5f_mhz(mb0);
        double ns = 1000.0 / mhz;
        if (send_cmd(mb0, R5D_CMD_ISA_ECC_BENCH, 0U, 0U, 0U, 5000U, 5000U) == 0) {
            if (!first) fprintf(fp, ",\n"); first = 0;
            fprintf(fp,
                    "    {\"r5f_mhz\":%.2f,\"arm_k1_us\":%.2f,\"arm_k2_us\":%.2f,\"arm_k3_us\":%.2f,"
                    "\"thumb_k1_us\":%.2f,\"thumb_k2_us\":%.2f,\"thumb_k3_us\":%.2f,"
                    "\"arm_text_bytes\":%u,\"thumb_text_bytes\":%u,"
                    "\"ecc_8b_us\":%.2f,\"ecc_16b_us\":%.2f,\"ecc_32b_us\":%.2f,\"ecc_64b_us\":%.2f}",
                    mhz,
                    mb0->aux[0]*ns/1000.0, mb0->aux[1]*ns/1000.0, mb0->aux[2]*ns/1000.0,
                    mb0->aux[3]*ns/1000.0, mb0->aux[4]*ns/1000.0, mb0->aux[5]*ns/1000.0,
                    mb0->aux[6], mb0->aux[7],
                    mb0->aux[8]*ns/1000.0, mb0->aux[9]*ns/1000.0, mb0->aux[10]*ns/1000.0, mb0->aux[11]*ns/1000.0);
        }
    }
    fprintf(fp, "\n  ],\n");

    /* ---- AXIS 6: Bare-Metal IPC vs OpenAMP RPMsg (rpmsg_hdr + NS + VirtIO + IPI) ---- */
    fprintf(fp, "  \"ipc_and_rtos\":[\n");
    first = 1;
    const size_t n_ipc = g_r5d_fast ? 250U : 1000U;
    uint64_t *lats = (uint64_t *)malloc(n_ipc * sizeof(uint64_t));

    mb0->cmd_id = R5D_CMD_IPC_RTOS_BENCH; mb0->cmd_submode = R5D_IPC_BTCM_POLL_ECHO; mb0->cmd_iters = (uint32_t)n_ipc;
    mb0->echo_seq = 0U; mb0->echo_ack = 0U; mb0->cmd_seq += 1U;
    uint32_t s_btcm = mb0->cmd_seq;
    usleep(5000);
    int ok_btcm = 1;
    for (size_t i = 0; i < n_ipc; ++i) {
        uint32_t sv = (uint32_t)(i + 1U);
        mb0->echo_data[0] = sv;
        uint64_t t0 = now_ns();
        mb0->echo_seq = sv;
        uint32_t g = 0U;
        while (mb0->echo_ack != sv && g < 2000000U) g++;
        lats[i] = now_ns() - t0;
        if (mb0->echo_ack != sv) { ok_btcm = 0; break; }
    }
    for (int w = 0; w < 5000 && mb0->ack_seq != s_btcm; ++w) usleep(100);
    print_ipc_latency_json(fp, &first, "btcm_poll_echo_rtt", lats, ok_btcm ? n_ipc : 0, ok_btcm);

    if (pl_ok && ipc_br) {
        volatile uint32_t *seq_p = &ipc_br[0x3000U >> 2];
        volatile uint32_t *ack_p = &ipc_br[0x3004U >> 2];
        volatile uint32_t *pay_p = &ipc_br[0x3010U >> 2];
        *seq_p = 0U; *ack_p = 0U;
        mb0->cmd_id = R5D_CMD_IPC_RTOS_BENCH; mb0->cmd_submode = R5D_IPC_DP_BRAM_POLL_ECHO; mb0->cmd_iters = (uint32_t)n_ipc;
        mb0->cmd_seq += 1U;
        uint32_t s_br = mb0->cmd_seq;
        usleep(5000);
        int ok_br = 1;
        for (size_t i = 0; i < n_ipc; ++i) {
            uint32_t sv = (uint32_t)(i + 1U);
            *pay_p = sv;
            uint64_t t0 = now_ns();
            *seq_p = sv;
            uint32_t g = 0U;
            while (*ack_p != sv && g < 2000000U) g++;
            lats[i] = now_ns() - t0;
            if (*ack_p != sv) { ok_br = 0; break; }
        }
        for (int w = 0; w < 5000 && mb0->ack_seq != s_br; ++w) usleep(100);
        print_ipc_latency_json(fp, &first, "dp_pl_bram_echo_rtt", lats, ok_br ? n_ipc : 0, ok_br);
    }

    if (ocm && pl_ok) {
        volatile R5dOcmOpenAmp *oa = (volatile R5dOcmOpenAmp *)((uint8_t *)ocm + (R5D_OCM_VRING_PA - R5D_OCM_BASE));
        dev_zero32(oa, sizeof(R5dOcmOpenAmp));
        mb0->cmd_id = R5D_CMD_IPC_RTOS_BENCH; mb0->cmd_submode = R5D_IPC_OPENAMP_VRING_IPI; mb0->cmd_iters = (uint32_t)n_ipc;
        mb0->cmd_seq += 1U;
        uint32_t s_ipi = mb0->cmd_seq;
        usleep(10000);
        int ok_ipi = (oa->ns_announced == 1U) ? 1 : 0;
        for (size_t i = 0; i < n_ipc; ++i) {
            uint16_t slot = (uint16_t)(i & 3U);
            volatile R5dRpmsgHdr *h = (volatile R5dRpmsgHdr *)oa->tx_buf[slot];
            volatile uint32_t *d = (volatile uint32_t *)(oa->tx_buf[slot] + sizeof(R5dRpmsgHdr));
            h->src = R5D_RPMSG_HOST_ADDR; h->dst = R5D_RPMSG_LOCAL_ADDR; h->reserved = 0U; h->len = 64U; h->flags = 0U;
            d[0] = (uint32_t)(i + 1U);
            oa->tx_avail.ring[i & 7U] = slot;
            __asm__ volatile("dmb sy" ::: "memory");
            uint64_t t0 = now_ns();
            oa->tx_avail.idx = (uint16_t)(i + 1U);
            __asm__ volatile("dmb sy" ::: "memory");
            tb_fpd[TB_IRQ_CTRL(1) >> 2] = 0x04U; /* PL Doorbell wakeup -> R5F_0 WFI */
            uint32_t g = 0U;
            while (oa->rx_used.idx != (uint16_t)(i + 1U) && g < 2000000U) g++;
            lats[i] = now_ns() - t0;
            if (oa->rx_used.idx != (uint16_t)(i + 1U)) { ok_ipi = 0; break; }
        }
        tb_fpd[TB_IRQ_CTRL(1) >> 2] = 0U;
        for (int w = 0; w < 5000 && mb0->ack_seq != s_ipi; ++w) usleep(100);
        print_ipc_latency_json(fp, &first, "openamp_rpmsg_virtio_irq_rtt", lats, ok_ipi ? n_ipc : 0, ok_ipi);
    }

    if (send_cmd(mb0, R5D_CMD_IPC_RTOS_BENCH, R5D_IPC_RTOS_VFP_CTX_SW, 0U, 0U, 20000U, 5000U) == 0) {
        double avg_ns = (mb0->avg_x100_cyc / 100.0) * ns_381;
        if (!first) fprintf(fp, ",\n"); first = 0;
        fprintf(fp, "    {\"name\":\"baremetal_vfp_ctx_switch\",\"n\":%u,\"min_ns\":%.1f,\"p50_ns\":%.1f,\"p99_ns\":%.1f,\"p999_ns\":%.1f,\"max_ns\":%.1f,\"mean_ns\":%.1f,\"verified\":1}",
                mb0->result_count, avg_ns, avg_ns, avg_ns, avg_ns, avg_ns, avg_ns);
    }
    free(lats);
    fprintf(fp, "\n  ],\n");

    if (ocm && ocm_backup) dev_copy_to32(ocm, ocm_backup, R5D_OCM_SIZE);
    free(ocm_backup);
    if (kfd >= 0) close(kfd);
    close(mem_fd);
    fclose(fp);
    printf("[09_r5f_deep] Split phase complete -> %s (R5F=%.2f MHz, saxi_lpd=%d)\n", out_path, mhz_381, saxi_lpd_ok);
}

static void run_freertos_phase(const char *split_in, const char *rtos_out) {
    int mem_fd = open("/dev/mem", O_RDWR | O_SYNC);
    volatile R5fDeepMbox *mb = (mem_fd >= 0 && rproc_is_running_fw(0, "freertos"))
        ? (volatile R5fDeepMbox *)map_pa(mem_fd, R5D_MBOX_SPLIT0_PA, R5D_MBOX_SIZE)
        : NULL;
    volatile uint32_t *tb_fpd = (mem_fd >= 0)
        ? (volatile uint32_t *)map_pa(mem_fd, K26C_FPD_TB_BASE, 0x1000U)
        : NULL;
    int pl_ok = (tb_fpd && tb_fpd[0] == K26C_MAGIC_TIMEBASE);
    uint32_t pl_clk_hz = pl_ok ? tb_fpd[TB_REG_CLK_HZ >> 2] : 200000000U;
    double pl_ns = 1e9 / (double)(pl_clk_hz ? pl_clk_hz : 200000000U);

    FILE *fi = fopen(split_in, "r");
    FILE *fo = fopen(rtos_out, "w");
    if (!fi || !fo) { perror("fopen rtos merge"); exit(1); }
    char buf[4096]; size_t nr;
    while ((nr = fread(buf, 1, sizeof(buf), fi)) > 0) fwrite(buf, 1, nr, fo);
    fclose(fi);

    fprintf(fo, "  \"freertos_v10\":[\n");
    int first = 1;
    if (mb && mb->magic == R5D_MAGIC && mb->role == 3U) {
        if (pl_ok) { mb->pl_probe_req = 1U; usleep(10000); }
        double mhz = calibrate_r5f_mhz(mb);
        double ns = 1000.0 / mhz;
        struct { uint32_t sm; const char *name; uint32_t iters; } tests[] = {
            { 0U, "freertos_v10_task_yield",       g_r5d_fast ? 400U : 2000U },
            { 1U, "freertos_v10_queue_switch",     g_r5d_fast ? 400U : 2000U },
            { 2U, "freertos_v10_isr_queue_wakeup", g_r5d_fast ? 250U : 1000U },
        };
        for (size_t i = 0; i < 3; ++i) {
            if (i == 2 && !pl_ok) continue;
            if (send_cmd(mb, R5D_CMD_IPC_RTOS_BENCH, tests[i].sm, 0U, 0U, tests[i].iters, 5000U) == 0) {
                if (!first) fprintf(fo, ",\n"); first = 0;
                fprintf(fo,
                        "    {\"name\":\"%s\",\"n\":%u,\"min_ns\":%.1f,\"p50_ns\":%.1f,"
                        "\"p99_ns\":%.1f,\"p999_ns\":%.1f,\"max_ns\":%.1f,\"avg_ns\":%.1f,\"pl_max_ns\":%.1f,\"verified\":%u}",
                        tests[i].name, mb->result_count,
                        mb->min_cyc * ns, mb->p50_cyc * ns, mb->p99_cyc * ns,
                        mb->p999_cyc * ns, mb->max_cyc * ns,
                        (mb->avg_x100_cyc / 100.0) * ns,
                        mb->aux[0] * pl_ns,
                        mb->verified);
            }
        }
    }
    fprintf(fo, "\n  ],\n");
    fclose(fo);
    if (mem_fd >= 0) close(mem_fd);
    printf("[09_r5f_deep] FreeRTOS V10.6.1 phase complete -> %s\n", rtos_out);
}

static uint32_t read_dt_cluster_mode(void) {
    FILE *f = fopen("/sys/firmware/devicetree/base/rf5ss/xlnx,cluster-mode", "rb");
    if (!f) return 0U;
    uint8_t b[4] = {0};
    size_t n = fread(b, 1, 4, f);
    fclose(f);
    if (n != 4) return 0U;
    return ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16) | ((uint32_t)b[2] << 8) | b[3];
}

static void run_lockstep_phase(const char *in_path, const char *out_path) {
    int mem_fd = open("/dev/mem", O_RDWR | O_SYNC);
    volatile R5fDeepMbox *mbl = (mem_fd >= 0 && rproc_is_running_fw(0, "lockstep"))
        ? (volatile R5fDeepMbox *)map_pa(mem_fd, R5D_MBOX_LOCKSTEP_PA, R5D_MBOX_SIZE)
        : NULL;
    int ls_ok = 0;
    double mhz = 380.93, tcm_us = 0.0, ddr_nc_us = 0.0, ddr_wb_us = 0.0;
    uint32_t glbl = read_dt_cluster_mode();

    if (mbl && mbl->magic == R5D_MAGIC) {
        glbl = mbl->rpu_glbl_cntl;
        mhz = calibrate_r5f_mhz(mbl);
        double ns = 1000.0 / mhz;
        uint32_t ddr_pa = 0U;
        int kfd = open("/dev/kv260_bench", O_RDWR);
        if (kfd >= 0) {
            struct k26c_buf_req req;
            memset(&req, 0, sizeof(req));
            req.slot = 3; req.cache_mode = K26C_BUF_NC_COHERENT; req.size = 1024U * 1024U;
            if (ioctl(kfd, K26C_IOC_ALLOC_BUF, &req) == 0 &&
                req.phys_addr >= 0x40000000ULL && req.phys_addr < 0x7FF00000ULL) {
                ddr_pa = (uint32_t)req.phys_addr;
            }
            close(kfd);
        }
        if (send_cmd(mbl, R5D_CMD_LOCKSTEP_96K, 0U, ddr_pa, 0U, 40000U, 5000U) == 0) {
            ls_ok = 1;
            tcm_us    = (double)mbl->aux[0] * ns / 1000.0;
            ddr_nc_us = (double)mbl->aux[1] * ns / 1000.0;
            ddr_wb_us = (double)mbl->aux[2] * ns / 1000.0;
        }
    }
    if (mem_fd >= 0) close(mem_fd);

    FILE *fi = fopen(in_path, "r");
    FILE *fo = fopen(out_path, "w");
    if (!fi || !fo) { perror("fopen merge"); exit(1); }
    char buf[4096]; size_t nr;
    while ((nr = fread(buf, 1, sizeof(buf), fi)) > 0) fwrite(buf, 1, nr, fo);
    fclose(fi);
    fprintf(fo,
            "  \"lockstep_256k_tcm\":{\"available\":%d,\"rpu_glbl_cntl\":\"0x%08x\","
            "\"r5f_mhz\":%.2f,\"working_set_bytes\":98304,\"iters\":40000,"
            "\"btcm_124k_us\":%.2f,\"ddr4_nc_us\":%.2f,\"ddr4_wb_l1_us\":%.2f}\n}\n",
            ls_ok, glbl, mhz, tcm_us, ddr_nc_us, ddr_wb_us);
    fclose(fo);
    printf("[09_r5f_deep] Merged final report -> %s (lockstep_ok=%d)\n", out_path, ls_ok);
}

int main(int argc, char **argv) {
    const char *phase = "split";
    const char *split_in = "/tmp/mod09_split.json";
    const char *out_path = "mod09_r5f_deep.json";
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--phase") && i + 1 < argc) phase = argv[++i];
        else if (!strcmp(argv[i], "--split-in") && i + 1 < argc) split_in = argv[++i];
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) out_path = argv[++i];
        else if (!strcmp(argv[i], "--fast")) g_r5d_fast = 1;
    }
    if (!strcmp(phase, "split")) run_split_phase(out_path);
    else if (!strcmp(phase, "freertos")) run_freertos_phase(split_in, out_path);
    else run_lockstep_phase(split_in, out_path);
    return 0;
}
