/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
/*
 * Lock-free Shared Memory Telemetry Block (/dev/shm/kv260_bench_state)
 * Synchronizes Benchmark Runner <-> HDMI 1080p Mali-400 3D <-> Three.js Webserver.
 * Benchmarks ONLY update this outside timed inner loops (zero hot-path jitter).
 */
#ifndef K26C_TELEMETRY_SHM_H
#define K26C_TELEMETRY_SHM_H

#include <stdint.h>

#define K26C_SHM_PATH        "/kv260_bench_state"
#define K26C_SHM_FILE        "/dev/shm/kv260_bench_state"
#define K26C_SHM_MAGIC       0x4B323656U /* "K26V" */
#define K26C_SHM_VERSION     3U
#define K26C_NUM_CORES       6U /* 0..3 = Cortex-A53_0..3, 4 = Cortex-R5F_0, 5 = Cortex-R5F_1 */
#define K26C_NUM_MODULES     10U
#define K26C_LIVE_LOG_LINES  4U
#define K26C_STAT_MAX_RUNS   100U
#define K26C_STAT_ARCH_CNT   8U

/* Runner state */
#define RUNNER_IDLE          0U
#define RUNNER_ACTIVE        1U
#define RUNNER_DONE          2U
#define RUNNER_STOPPED       3U

/* Per-module status */
#define MOD_PENDING          0U
#define MOD_RUNNING          1U
#define MOD_DONE             2U
#define MOD_SKIP             3U
#define MOD_FAIL             4U

/* Bitmask of active datapaths highlighted in 3D */
#define PATH_HPM0_FPD        (1U << 0)
#define PATH_HPM1_FPD        (1U << 1)
#define PATH_HPM0_LPD        (1U << 2)
#define PATH_ACP_L2          (1U << 3)
#define PATH_HPC0_CCI        (1U << 4)
#define PATH_HP0_DDR         (1U << 5)
#define PATH_HP1_HLS         (1U << 6)
#define PATH_IRQ_PL_A53      (1U << 7)
#define PATH_IRQ_PL_R5F      (1U << 8)
#define PATH_IPC_BRAM        (1U << 9)
#define PATH_ILA_VIO         (1U << 10)
#define PATH_ETH_GIC         (1U << 11)
#define PATH_DDR_STRESS      (1U << 12)
#define PATH_L2_CACHE        (1U << 13)
#define PATH_TCM_R5F         (1U << 14)

/* Per-core operating mode colors */
#define CORE_MODE_OFFLINE    0U /* Gray */
#define CORE_MODE_SMP        1U /* Blue (Linux SMP / Frontend) */
#define CORE_MODE_ISOL_RT    2U /* Emerald (Isolated SCHED_FIFO) */
#define CORE_MODE_AMP_EL1    3U /* Violet (AMP EL1-Lockdown) */
#define CORE_MODE_R5F_TCM    4U /* Amber (Bare-Metal Cortex-R5F Split TCM) */
#define CORE_MODE_FREERTOS   5U /* Cyan  (FreeRTOS V10.6.1 on Cortex-R5F_0) */
#define CORE_MODE_LOCKSTEP   6U /* Gold  (Lockstep 256 KB Unified TCM) */

#define K26C_SHM_PPM_BINS    48U

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t seq;                    /* bumped atomically on update */
    uint32_t active_module;          /* 0=idle, 1..8=modules */
    uint32_t active_paths;           /* PATH_* bitmask */
    uint32_t progress_pct;           /* 0..100 */
    uint32_t frontend_mode;          /* 0=PF0_CLEAN, 1=PF1_WEB, 2=PF2_SMP, 3=PF3_ISOL */

    char     phase_label[64];
    char     subtest_label[64];

    /* Core states: 0..3 = A53_0..3, 4 = R5F_0, 5 = R5F_1 */
    uint32_t core_mode[K26C_NUM_CORES];
    float    core_load_pct[K26C_NUM_CORES];
    float    core_freq_mhz[K26C_NUM_CORES];

    /* Live Metrics */
    float    throughput_mbs;
    float    lat_p50_ns;
    float    lat_p99_ns;
    float    lat_p9999_ns;
    float    lat_max_ns;
    float    irq_jitter_max_us;
    float    l1_miss_pct;
    float    l2_miss_pct;
    float    l2_occupancy_hint;      /* 0..1 heat indicator */

    /* Physical Sensors (INA260 + AMS) */
    float    power_w;
    float    voltage_v;
    float    current_a;
    float    temp_lpd_c;
    float    temp_fpd_c;
    float    temp_pl_c;

    /* Live Latency Histogram (log-spaced ns bins for sparkline/CCDF) */
    float    hist_x_ns[K26C_SHM_PPM_BINS];
    float    hist_ccdf[K26C_SHM_PPM_BINS];

    /* Synchronized Interactive 3D Camera State (Webserver <-> HDMI) */
    float    cam_yaw_deg;
    float    cam_pitch_deg;
    float    cam_dist;
    float    explode_factor;         /* 0.0 = assembled, 1.0 = exploded die view */
    uint32_t cam_seq;                /* bumped by browser/input when user orbits */

    uint64_t timestamp_ns;

    /* Live Test-Runner State (v3: 6 CPU cores + 10 modules) */
    uint32_t runner_state;                          /* RUNNER_* */
    uint32_t overall_progress_pct;                  /* 0..100 across active run */
    uint32_t elapsed_sec;                           /* active run elapsed seconds */
    uint32_t total_modules;                         /* 10 */
    uint32_t completed_modules;                     /* 0..10 */
    uint32_t log_seq;                               /* bumped on live_log push */
    uint32_t mod_status[K26C_NUM_MODULES];          /* MOD_* for M01..M10 */
    float    mod_progress[K26C_NUM_MODULES];        /* 0..100 per module */
    char     mod_summary[K26C_NUM_MODULES][48];     /* live/final metric summary */
    char     live_log[K26C_LIVE_LOG_LINES][80];     /* 4 most recent log lines */

    /* N=100 Statistical Comparison Graphs (v3) */
    uint32_t stat_run_cur;                          /* 0..100 current statistical run */
    uint32_t stat_run_total;                        /* e.g. 1, 10, 100 */
    float    stat_arch_mean[K26C_STAT_ARCH_CNT];    /* ns: 0=HPM0,1=ACP64,2=SMP,3=ISOL,4=AMP,5=R5F0,6=RTOS,7=HLS */
    float    stat_arch_sd[K26C_STAT_ARCH_CNT];      /* ±1σ across completed runs */
    float    stat_arch_min[K26C_STAT_ARCH_CNT];     /* best across completed runs */
    float    stat_arch_max[K26C_STAT_ARCH_CNT];     /* worst-of-N across completed runs */
    float    stat_series[4][K26C_STAT_MAX_RUNS];    /* [0]=ACP64 p50, [1]=HPM0 p50, [2]=EL1 IRQ max, [3]=R5F IRQ max */

    uint32_t reserved[8];
} K26cTelemetryShm;

#endif /* K26C_TELEMETRY_SHM_H */
