/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
/*
 * Kria KV260 / K26C Architecture Evaluation Suite — Shared Register & Memory Map
 *
 * Single PL Clock Domain: clk_pl_0 @ 200.000 MHz (5.000 ns period, exact 1000/5 divider).
 * Fallback if WNS < 0: 166.667 MHz or 142.857 MHz (always read back / calibrate at runtime!).
 *
 * Address Map:
 *   A53 M_AXI_HPM0_FPD (32-bit AXI-Lite):
 *     0xA001_0000 (64 KB) : k26c_timebase_irq  (s_axi_fpd)
 *     0xA002_0000 (64 KB) : k26c_acp_push_engine (s_axi_ctrl -> S_AXI_ACP_FPD 128b)
 *     0xA003_0000 (64 KB) : dma_hpc0 (k26c_dma_bench_engine -> S_AXI_HPC0_FPD 128b)
 *     0xA004_0000 (16 KB) : k26c_ipc_bram (True Dual-Port BRAM Port A, A53 <-> R5F_0)
 *     0xA005_0000 (64 KB) : dma_hp0  (k26c_dma_bench_engine -> S_AXI_HP0_FPD  128b)
 *     0xA006_0000 (64 KB) : k26c_hls_kernels (Vitis HLS IP -> S_AXI_HP1_FPD 128b)
 *   A53 M_AXI_HPM1_FPD (128-bit AXI4 Full Burst):
 *     0xB000_0000 (32 KB) : axi_bram_ctrl_hpm1 (128-bit PL BRAM burst/NEON target)
 *   R5F_0 M_AXI_HPM0_LPD (32-bit AXI-Lite):
 *     0x8000_0000 (64 KB) : k26c_timebase_irq  (s_axi_lpd)
 *     0x8001_0000 (16 KB) : k26c_ipc_bram (True Dual-Port BRAM Port B, R5F_0 <-> A53)
 *
 * Interrupts (pl_ps_irq0[2:0]):
 *   [0] GIC SPI 89 (Linux DT <0 89 4>) : EL1 Hard-IRQ latency sampler (k26c_bench_kmod)
 *   [1] GIC SPI 90 (RPU GIC ID 122)    : Cortex-R5F_0 Bare-Metal TCM IRQ benchmark
 *   [2] GIC SPI 91 (Linux UIO)         : EL0 Userspace SCHED_FIFO UIO IRQ benchmark
 */
#ifndef K26C_BENCH_REGS_H
#define K26C_BENCH_REGS_H

#include <stdint.h>

#define K26C_DEFAULT_PL_CLK_HZ      200000000ULL
#define K26C_A53_CLK_HZ             1333333333ULL
#define K26C_R5F_CLK_HZ             381070000ULL

/* Base Addresses */
#define K26C_FPD_TB_BASE            0xA0010000ULL
#define K26C_FPD_TB_SIZE            0x00010000ULL
#define K26C_FPD_ACP_BASE           0xA0020000ULL
#define K26C_FPD_ACP_SIZE           0x00010000ULL
#define K26C_FPD_HPC0_BASE          0xA0030000ULL
#define K26C_FPD_HPC0_SIZE          0x00010000ULL
#define K26C_FPD_IPC_BASE           0xA0040000ULL
#define K26C_FPD_IPC_SIZE           0x00004000ULL
#define K26C_FPD_HP0_BASE           0xA0050000ULL
#define K26C_FPD_HP0_SIZE           0x00010000ULL
#define K26C_FPD_HLS_BASE           0xA0060000ULL
#define K26C_FPD_HLS_SIZE           0x00010000ULL
#define K26C_FPD_HPM1_BRAM_BASE     0xB0000000ULL
#define K26C_FPD_HPM1_BRAM_SIZE     0x00008000ULL

#define K26C_LPD_TB_BASE            0x80000000U
#define K26C_LPD_IPC_BASE           0x80010000U
#define K26C_RPU_GICD_BASE          0xF9000000U
#define K26C_RPU_GICC_BASE          0xF9001000U
#define K26C_RPU_IRQ_PL_ID          122U /* SPI 90 + 32 */

/* Magic IDs */
#define K26C_MAGIC_TIMEBASE         0x4B323654U /* "K26T" */
#define K26C_MAGIC_ACP              0x4B323641U /* "K26A" */
#define K26C_MAGIC_DMA_HPC          0x4B323643U /* "K26C" */
#define K26C_MAGIC_DMA_HP           0x4B323648U /* "K26H" */
#define K26C_BENCH_VERSION          0x00010000U

/* ============================================================================
 * 1. k26c_timebase_irq Registers (FPD 0xA001_0000 & LPD 0x8000_0000)
 * ============================================================================ */
#define TB_REG_MAGIC                0x000U
#define TB_REG_VERSION              0x004U
#define TB_REG_CLK_HZ               0x008U
#define TB_REG_TIME_LO              0x00CU /* read latches TIME_HI per port */
#define TB_REG_TIME_HI              0x010U
#define TB_REG_SCRATCH              0x014U /* RW register for HPM0/LPD MMIO bench */
#define TB_REG_VIO_STATUS           0x018U /* bit0=override_en, bit1=manual_trig */
#define TB_REG_HIST_CLEAR           0x01CU /* bit0=h0, bit1=h1, bit2=h2 */

/* IRQ Channel N (N = 0: EL1 SPI89, N = 1: R5F SPI90, N = 2: UIO SPI91) */
#define TB_IRQ_STRIDE               0x040U
#define TB_IRQ_BASE(n)              (0x040U + (uint32_t)(n) * TB_IRQ_STRIDE)
#define TB_IRQ_CTRL(n)              (TB_IRQ_BASE(n) + 0x00U) /* bit0=en, bit1=auto_burst, bit2=sw_fire */
#define TB_IRQ_PERIOD(n)            (TB_IRQ_BASE(n) + 0x04U) /* cycles between IRQs in burst */
#define TB_IRQ_BURST_LEN(n)         (TB_IRQ_BASE(n) + 0x08U) /* 0=continuous, >0=N IRQs then pause */
#define TB_IRQ_PAUSE(n)             (TB_IRQ_BASE(n) + 0x0CU) /* idle pause cycles between bursts */
#define TB_IRQ_ACK(n)               (TB_IRQ_BASE(n) + 0x10U) /* write 1 -> ack IRQ & latch lat */
#define TB_IRQ_LAST_LAT(n)          (TB_IRQ_BASE(n) + 0x14U) /* PL cycles irq_rise -> ack */
#define TB_IRQ_MIN_LAT(n)           (TB_IRQ_BASE(n) + 0x18U)
#define TB_IRQ_MAX_LAT(n)           (TB_IRQ_BASE(n) + 0x1CU)
#define TB_IRQ_COUNT(n)             (TB_IRQ_BASE(n) + 0x20U)
#define TB_IRQ_MISS_COUNT(n)        (TB_IRQ_BASE(n) + 0x24U)
#define TB_IRQ_DEADLINE(n)          (TB_IRQ_BASE(n) + 0x28U)
#define TB_IRQ_STATUS(n)            (TB_IRQ_BASE(n) + 0x2CU) /* bit0=pending, bit1=in_pause */

/* Hardware BRAM 64-bin Histogram Windows (FPD readback) */
#define TB_HIST_STATS_BASE(n)       (0x100U + (uint32_t)(n) * 0x020U)
#define TB_HIST_TOTAL(n)            (TB_HIST_STATS_BASE(n) + 0x00U)
#define TB_HIST_MIN(n)              (TB_HIST_STATS_BASE(n) + 0x04U)
#define TB_HIST_MAX(n)              (TB_HIST_STATS_BASE(n) + 0x08U)
#define TB_HIST_MISS(n)             (TB_HIST_STATS_BASE(n) + 0x0CU)
#define TB_HIST_SHIFT(n)            (TB_HIST_STATS_BASE(n) + 0x10U)
#define TB_HIST_BINS_BASE(n)        (0x200U + (uint32_t)(n) * 0x100U) /* 64 x uint32 */

/* ============================================================================
 * 2. k26c_acp_push_engine Registers (0xA002_0000 -> S_AXI_ACP_FPD 128-bit)
 * ============================================================================ */
#define ACP_REG_MAGIC               0x000U
#define ACP_REG_VERSION             0x004U
#define ACP_REG_CTRL                0x008U /* bit0=start, bit1=mode_64b(0=16B,1=64B), bit2=is_read, bit3=pingpong, bit4=clear_stats, bit5=doorbell */
#define ACP_REG_STATUS              0x00CU /* bit0=busy, bit1=done, bit2=error, bits[5:4]=bresp/rresp */
#define ACP_REG_ADDR_LO             0x010U /* 16B or 64B aligned physical address */
#define ACP_REG_ADDR_HI             0x014U
#define ACP_REG_COUNT               0x018U /* number of 16B/64B transfers */
#define ACP_REG_STRIDE              0x01CU /* byte stride (0=fixed cache line for warming, 16/64=seq) */
#define ACP_REG_PAYLOAD_SEED        0x020U /* deterministic pattern / sequence seed */
#define ACP_REG_SEED                ACP_REG_PAYLOAD_SEED
#define ACP_REG_AXATTR              0x024U /* [3:0]=AxCACHE(0xF), [6:4]=AxPROT(0x2), [8:7]=AxUSER(0x1) */
#define ACP_REG_TOTAL_CYC           0x028U /* total PL cycles start -> done */
#define ACP_REG_LAST_LAT_CYC        0x02CU /* single transaction AW/AR -> B/RLAST cycles */
#define ACP_REG_MIN_LAT_CYC         0x030U
#define ACP_REG_MAX_LAT_CYC         0x034U
#define ACP_REG_DONE_COUNT          0x038U
#define ACP_REG_ERR_COUNT           0x03CU
#define ACP_REG_READ_CHECK          0x040U /* XOR checksum of pulled beats */
#define ACP_REG_HIST_SHIFT          0x044U
#define ACP_REG_POLL_DELAY_CYC      0x048U /* interval between pushes in ping-pong mode */
#define ACP_REG_SEQ_OUT             0x04CU
#define ACP_REG_HIST_BINS_BASE      0x100U /* 64 x uint32 single-tx latency histogram */

#define ACP_CTRL_START              (1U << 0)
#define ACP_CTRL_MODE_64B           (1U << 1)
#define ACP_CTRL_IS_READ            (1U << 2)
#define ACP_CTRL_PINGPONG           (1U << 3)
#define ACP_CTRL_CLEAR_STATS        (1U << 4)
#define ACP_CTRL_SOFT_RESET         (1U << 5)

#define ACP_AXATTR_DEFAULT          ((0x1U << 7) | (0x2U << 4) | 0xFU) /* AxUSER=1, AxPROT=010(NS), AxCACHE=1111 */

/* ============================================================================
 * 3. k26c_dma_bench_engine Registers (HPC0: 0xA003_0000, HP0: 0xA005_0000)
 * ============================================================================ */
#define DMA_REG_MAGIC               0x000U
#define DMA_REG_VERSION             0x004U
#define DMA_REG_CTRL                0x008U /* bit0=start, bit2:1=op(0=WR,1=RD,2=COPY), bit3=irq_en, bit4=clear */
#define DMA_REG_STATUS              0x00CU /* bit0=busy, bit1=done, bit2=error, bits[5:4]=resp */
#define DMA_REG_SRC_LO              0x010U
#define DMA_REG_SRC_HI              0x014U
#define DMA_REG_DST_LO              0x018U
#define DMA_REG_DST_HI              0x01CU
#define DMA_REG_BYTES               0x020U /* multiple of 64 bytes */
#define DMA_REG_BURST_BEATS         0x024U /* beats per burst (1..64 of 16B) */
#define DMA_REG_SEED                0x028U
#define DMA_REG_AXATTR              0x02CU /* [3:0]=AxCACHE, [6:4]=AxPROT, [8:7]=AxUSER */
#define DMA_REG_TOTAL_CYC           0x030U
#define DMA_REG_WR_CYC              0x034U
#define DMA_REG_RD_CYC              0x038U
#define DMA_REG_ERR_COUNT           0x03CU
#define DMA_REG_CHECKSUM            0x040U
#define DMA_REG_BYTES_DONE          0x044U

#define DMA_CTRL_START              (1U << 0)
#define DMA_CTRL_OP_WRITE           (0U << 1)
#define DMA_CTRL_OP_READ            (1U << 1)
#define DMA_CTRL_OP_COPY            (2U << 1)
#define DMA_CTRL_CLEAR              (1U << 4)

#define DMA_AXATTR_HPC_COHERENT     ((0x1U << 7) | (0x2U << 4) | 0xFU) /* AxUSER=1, AxPROT=010(NS), AxCACHE=1111 */
#define DMA_AXATTR_HP_NONCOH        ((0x0U << 7) | (0x2U << 4) | 0x3U) /* AxUSER=0, AxPROT=010(NS), AxCACHE=0011 */

/* ============================================================================
 * 4. ZynqMP Coherency & AFI System Control Addresses (reference/diag)
 * ============================================================================ */
#define ZYNQMP_LPD_SLCR_APU         0xFF410040ULL /* bits[1:0] BrdcstInner/Outer */
#define ZYNQMP_CCI_S3_SNOOP_CTRL    0xFD6E4000ULL /* APU cluster slave port S3 */
#define ZYNQMP_CCI_STATUS           0xFD6E000CULL /* bit0=change_pending */
#define ZYNQMP_FPD_SLCR_AFI_FS      0xFD615000ULL
#define ZYNQMP_AFIFM0_RDCTRL        0xFD360000ULL /* HPC0 */
#define ZYNQMP_AFIFM0_WRCTRL        0xFD360014ULL
#define ZYNQMP_AFIFM2_RDCTRL        0xFD380000ULL /* HP0 */
#define ZYNQMP_AFIFM2_WRCTRL        0xFD380014ULL

#endif /* K26C_BENCH_REGS_H */
