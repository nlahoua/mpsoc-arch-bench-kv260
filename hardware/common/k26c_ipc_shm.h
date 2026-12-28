/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
/*
 * Dual-Port 16 KB PL BRAM IPC between Cortex-A53 (0xA004_0000) and Cortex-R5F_0 (0x8001_0000)
 * Strict 32-bit aligned accesses only (safe for ARM64 Device-nGnRnE and ARMv7-R Device memory).
 */
#ifndef K26C_IPC_SHM_H
#define K26C_IPC_SHM_H

#include <stdint.h>

#define K26C_IPC_MAGIC_R5F   0x4B323652U /* "K26R" */
#define K26C_IPC_MAGIC_A53   0x4B323653U /* "K26S" */
#define K26C_IPC_ABI_VER     0x00010000U

/* Commands from A53 -> R5F_0 */
#define R5F_CMD_NOP          0U
#define R5F_CMD_MMIO_BENCH   1U /* LPD PL register + BRAM read/write latency */
#define R5F_CMD_DDR_BENCH    2U /* R5F DDR4 read/write latency (MPU region 5) */
#define R5F_CMD_IRQ_BENCH    3U /* GIC IRQ 122 (pl_ps_irq0[1]) latency & jitter */
#define R5F_CMD_KERNEL_BENCH 4U /* Shared C99 K1/K2/K3 kernels in TCM */
#define R5F_CMD_PING         5U /* Update heartbeat & clock calibration */
#define R5F_CMD_STOP_IRQ     6U

/* Kernel IDs for R5F_CMD_KERNEL_BENCH */
#define R5F_KERN_CONTROL     0U
#define R5F_KERN_MATVEC      1U
#define R5F_KERN_STREAM      2U

/* Shared histogram stored inside BRAM (offset 0x0400) */
#define R5F_IPC_HIST_BINS    64U
#define R5F_IPC_MAX_SAMPLES  512U

typedef struct {
    uint32_t magic;
    uint32_t abi_version;
    uint32_t cmd_seq;
    uint32_t cmd_id;
    uint32_t arg_iters;
    uint32_t arg_param0;      /* e.g. kernel_id or ddr_phys_addr or irq_period_cyc */
    uint32_t arg_param1;      /* e.g. payload_bytes or irq_burst_len */
    uint32_t arg_param2;      /* e.g. irq_pause_cyc */
    uint32_t reserved[8];
} K26cIpcA53Block; /* 64 bytes */

typedef struct {
    uint32_t magic;
    uint32_t abi_version;
    uint32_t heartbeat;
    uint32_t state;           /* 0=idle, 1=busy, 2=done, 3=err */
    uint32_t cmd_ack_seq;
    uint32_t last_cmd_id;
    uint32_t r5f_pmccnt_lo;
    uint32_t r5f_pmccnt_hi;
    uint32_t pl_time_lo;
    uint32_t pl_time_hi;
    uint32_t est_clk_hz;
    uint32_t result_count;
    uint32_t result_min_cyc;  /* in R5F PMCCNTR cycles (or PL cycles for IRQ) */
    uint32_t result_max_cyc;
    uint32_t result_avg_cyc;
    uint32_t result_p50_cyc;
    uint32_t result_p99_cyc;
    uint32_t result_p999_cyc;
    uint32_t pl_irq_min_cyc;  /* PL hardware counter IRQ->Ack min */
    uint32_t pl_irq_max_cyc;
    uint32_t pl_irq_avg_cyc;
    uint32_t axi_off_min_cyc; /* R5F MMIO Ack overhead cycles */
    uint32_t axi_off_max_cyc;
    uint32_t axi_off_avg_cyc;
    uint32_t checksum;
    uint32_t irq_total;
    uint32_t irq_misses;
    uint32_t aux0;            /* e.g. BRAM latency min / avg */
    uint32_t aux1;
    uint32_t aux2;
    uint32_t hist_shift;
    uint32_t reserved;
} K26cIpcR5fBlock; /* 128 bytes */

typedef struct {
    K26cIpcA53Block a53;                           /* 0x0000 */
    uint32_t        pad0[48];                      /* 0x0040..0x00FF */
    K26cIpcR5fBlock r5f;                           /* 0x0100 */
    uint32_t        pad1[32];                      /* 0x0180..0x01FF */
    uint32_t        hist_bins[R5F_IPC_HIST_BINS];  /* 0x0200..0x02FF */
    uint32_t        hist_aux[R5F_IPC_HIST_BINS];   /* 0x0300..0x03FF */
    uint32_t        samples[R5F_IPC_MAX_SAMPLES];  /* 0x0400..0x0BFF (first 512 raw samples) */
    uint32_t        ddr_scratch[256];              /* 0x0C00..0x0FFF */
} K26cIpcShm;

#endif /* K26C_IPC_SHM_H */
