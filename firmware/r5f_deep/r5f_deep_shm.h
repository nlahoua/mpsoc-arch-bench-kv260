/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
/*
 * Module 09: Cortex-R5F Deep Configuration Exploration Shared Mailbox
 *
 * Physical addresses seen from Cortex-A53:
 *   Split R5F_0 BTCM mailbox : 0xFFE2F000 (R5F local 0x0002F000)
 *   Split R5F_1 BTCM mailbox : 0xFFEBF000 (R5F local 0x0002F000)
 *   Lockstep    BTCM mailbox : 0xFFE3F000 (R5F local 0x0003F000)
 *
 * Safe unused OCM window (verified 0xDEADBEEF on KV260 Ubuntu 24.04):
 *   0xFFFE0000 .. 0xFFFE7FFF (32 KB; NEVER touch >= 0xFFFEA000 ATF BL31!)
 */
#ifndef R5F_DEEP_SHM_H
#define R5F_DEEP_SHM_H

#include <stdint.h>

#define R5D_MAGIC                  0x4B325239U /* "K2R9" */
#define R5D_VERSION                0x00010000U

#define R5D_MBOX_SPLIT0_PA         0xFFE2F000ULL
#define R5D_MBOX_SPLIT1_PA         0xFFEBF000ULL
#define R5D_MBOX_LOCKSTEP_PA       0xFFE3F000ULL
#define R5D_MBOX_SIZE              0x00001000U

/* Safe unused OCM Bank 2 slice (32 KB) */
#define R5D_OCM_BASE               0xFFFE0000U
#define R5D_OCM_SIZE               0x00008000U
#define R5D_OCM_BUF_PA             0xFFFE0000U /* 16 KB buffer for mem/ADMA tests */
#define R5D_OCM_VRING_PA           0xFFFE4000U /* 4 KB VirtIO vring + 64B payload */

/* Verified Non-Secure LPD peripherals */
#define R5D_CRL_CPU_R5_CTRL        0xFF5E0090U
#define R5D_CRL_ADMA_REF_CTRL      0xFF5E00B8U
#define R5D_RPU_GLBL_CNTL          0xFF9A0000U

/* Non-Secure LPD ADMA (ZDMA CH0) */
#define R5D_ADMA0_BASE             0xFFA80000U

/* Non-Secure Hardware IPI: A53 uses IPI_CH7 <-> RPU0 uses IPI_RPU0
 * NOTE: 0xFF300000 (IPI_APU) is Secure-only -> NEVER touch from EL0/NS! */
#define R5D_IPI_RPU0_BASE          0xFF310000U
#define R5D_IPI_CH7_BASE           0xFF340000U
#define R5D_IPI_BIT_RPU0           (1U << 8)
#define R5D_IPI_BIT_CH7            (1U << 24)
#define R5D_RPU_GIC_IPI_ID         65U /* SPI 33 + 32 = IPI_RPU0 */

/* Optional PL S_AXI_LPD DMA bridge (when K26C_ENABLE_SAXI_LPD=1) */
#define R5D_SAXI_LPD_CTRL_PA       0xA0070000ULL
#define R5D_MAGIC_SAXI_LPD         0x4B32364CU /* "K26L" */

/* Commands */
#define R5D_CMD_NONE               0U
#define R5D_CMD_MEM_BENCH          1U
#define R5D_CMD_LPD_PATH_BENCH     2U
#define R5D_CMD_IRQ_VS_FIQ         3U
#define R5D_CMD_ISA_ECC_BENCH      4U
#define R5D_CMD_IPC_RTOS_BENCH     5U
#define R5D_CMD_LOCKSTEP_96K       6U

/* Submodes */
#define R5D_MEM_BTCM               0U
#define R5D_MEM_OCM_NC             1U
#define R5D_MEM_OCM_WB_L1          2U
#define R5D_MEM_DDR_NC             3U
#define R5D_MEM_DDR_WB_L1_16K      4U
#define R5D_MEM_DDR_WB_L1_128K     5U

#define R5D_LPD_HPM0_MMIO_RD32     0U
#define R5D_LPD_DP_BRAM_RD32       1U
#define R5D_LPD_ADMA_TO_OCM        2U
#define R5D_LPD_ADMA_TO_BTCM       3U

#define R5D_INT_STD_GIC_IRQ        0U
#define R5D_INT_BANKED_ASM_FIQ     1U
#define R5D_INT_POLL_LPD_STATUS    2U
#define R5D_INT_HW_IPI_IRQ         3U

#define R5D_IPC_BTCM_POLL_ECHO     0U
#define R5D_IPC_DP_BRAM_POLL_ECHO  1U
#define R5D_IPC_OPENAMP_VRING_IPI  2U
#define R5D_IPC_RTOS_VFP_CTX_SW    3U

#define R5D_CMD_VERIFY_BUF         7U /* arg0=pa, arg1=bytes -> checksum/verify */

#define R5D_HIST_BINS              64U

/* OpenAMP / RPMsg wire-compliant header (Linux drivers/rpmsg/virtio_rpmsg_bus.c) */
#define R5D_RPMSG_NS_EPT_ADDR      53U
#define R5D_RPMSG_LOCAL_ADDR       1024U
#define R5D_RPMSG_HOST_ADDR        1025U
#define R5D_RPMSG_NS_CREATE        0U

typedef struct {
    uint32_t src;
    uint32_t dst;
    uint32_t reserved;
    uint16_t len;
    uint16_t flags;
} __attribute__((packed)) R5dRpmsgHdr;

typedef struct {
    char     name[32];
    uint32_t addr;
    uint32_t flags;
} __attribute__((packed)) R5dRpmsgNsMsg;

/* VirtIO-style minimal descriptor vring in OCM (R5D_OCM_VRING_PA) */
typedef struct {
    volatile uint64_t addr;
    volatile uint32_t len;
    volatile uint16_t flags;
    volatile uint16_t next;
} R5dVringDesc;

typedef struct {
    volatile uint16_t flags;
    volatile uint16_t idx;
    volatile uint16_t ring[16];
} R5dVringAvail;

typedef struct {
    volatile uint32_t id;
    volatile uint32_t len;
} R5dVringUsedElem;

typedef struct {
    volatile uint16_t flags;
    volatile uint16_t idx;
    R5dVringUsedElem  ring[16];
} R5dVringUsed;

typedef struct {
    R5dVringDesc     desc[16];
    R5dVringAvail    avail;
    uint32_t         _pad0[6];
    R5dVringUsed     used;
    uint32_t         _pad1[8];
    volatile uint32_t req_payload[16]; /* 64 B */
    volatile uint32_t rsp_payload[16]; /* 64 B */
} R5dOcmVring;

/* Split TX/RX VirtIO vrings + 512B OpenAMP RPMsg buffers in OCM (0xFFFE4000, <= 16 KB) */
typedef struct {
    R5dVringDesc      tx_desc[8];
    R5dVringAvail     tx_avail;
    uint32_t          _pad_tx[4];
    R5dVringUsed      tx_used;
    uint32_t          _pad_txu[4];
    R5dVringDesc      rx_desc[8];
    R5dVringAvail     rx_avail;
    uint32_t          _pad_rx[4];
    R5dVringUsed      rx_used;
    volatile uint32_t ns_announced;
    volatile uint32_t _pad_ns[3];
    volatile uint8_t  tx_buf[4][512];
    volatile uint8_t  rx_buf[4][512];
} R5dOcmOpenAmp;

/* BTCM mailbox struct (size < 4 KB) */
typedef struct {
    /* Header / live heartbeat */
    volatile uint32_t magic;            /* 0x00 */
    volatile uint32_t version;          /* 0x04 */
    volatile uint32_t role;             /* 0x08: 0=split0, 1=split1, 2=lockstep */
    volatile uint32_t heartbeat;        /* 0x0C */
    volatile uint32_t ccnt;             /* 0x10 */
    volatile uint32_t rpu_glbl_cntl;    /* 0x14 */
    volatile uint32_t pl_probe_req;     /* 0x18: A53 sets 1 ONLY when PL overlay active */
    volatile uint32_t pl_present;       /* 0x1C */

    /* A53 -> R5F command */
    volatile uint32_t cmd_seq;          /* 0x20 */
    volatile uint32_t cmd_id;           /* 0x24 */
    volatile uint32_t cmd_submode;      /* 0x28 */
    volatile uint32_t cmd_arg0;         /* 0x2C */
    volatile uint32_t cmd_arg1;         /* 0x30 */
    volatile uint32_t cmd_iters;        /* 0x34 */

    /* R5F -> A53 status & results */
    volatile uint32_t ack_seq;          /* 0x38 */
    volatile uint32_t state;            /* 0x3C: 0=idle, 1=busy, 2=done, 3=err */
    volatile uint32_t verified;         /* 0x40 */
    volatile uint32_t checksum;         /* 0x44 */
    volatile uint32_t result_count;     /* 0x48 */
    volatile uint32_t min_cyc;          /* 0x4C */
    volatile uint32_t p50_cyc;          /* 0x50 */
    volatile uint32_t p99_cyc;          /* 0x54 */
    volatile uint32_t p999_cyc;         /* 0x58 */
    volatile uint32_t max_cyc;          /* 0x5C */
    volatile uint32_t avg_x100_cyc;     /* 0x60 */

    /* Secondary metric slots (e.g. PL vs R5 entry, ARM vs Thumb, ECC widths) */
    volatile uint32_t aux[16];          /* 0x64..0xA0 */

    /* Echo / R5F_1 control mailbox */
    volatile uint32_t echo_seq;         /* 0xA4 */
    volatile uint32_t echo_ack;         /* 0xA8 */
    volatile uint32_t echo_data[4];     /* 0xAC..0xB8 */
    volatile uint32_t stress_en;        /* 0xBC (R5F_1: 0=idle, 1=LPD bus flood) */
    volatile uint32_t stress_mode;      /* 0xC0 (0=HPM0_LPD, 1=DP_BRAM, 2=BTCM) */
    volatile uint32_t stress_ops;       /* 0xC4 */
    volatile uint32_t hist_shift;       /* 0xC8 */
    volatile uint32_t err_code;         /* 0xCC */
    volatile uint32_t hist_bins[R5D_HIST_BINS]; /* 0xD0..0x1CC */
} R5fDeepMbox;

#endif /* R5F_DEEP_SHM_H */
