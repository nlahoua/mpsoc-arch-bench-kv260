/* SPDX-License-Identifier: GPL-2.0 WITH Linux-syscall-note */
/*
 * Userspace ABI for kv260_bench_kmod (/dev/kv260_bench)
 */
#ifndef KV26C_BENCH_KMOD_H
#define KV26C_BENCH_KMOD_H

#ifdef __KERNEL__
#include <linux/ioctl.h>
#include <linux/types.h>
typedef __u32 k26c_u32;
typedef __u64 k26c_u64;
#else
#include <stdint.h>
#include <sys/ioctl.h>
typedef uint32_t k26c_u32;
typedef uint64_t k26c_u64;
#endif

#define K26C_DEV_PATH           "/dev/kv260_bench"
#define K26C_MAX_BUF_SLOTS      4U
#define K26C_MAX_BUF_BYTES      (32UL << 20)
#define K26C_MAX_IRQ_SAMPLES    524288U /* 512K x 16B = 8 MB */

/* Buffer caching modes */
#define K26C_BUF_NC_COHERENT    0U /* Normal Non-Cacheable (dma_mmap_coherent) */
#define K26C_BUF_WB_CACHEABLE   1U /* Normal Write-Back Inner-Shareable (remap_pfn_range) */

/* Cache maintenance ops */
#define K26C_CM_CLEAN           0U /* dc cvac  (CPU -> DDR) */
#define K26C_CM_INVAL           1U /* dc civac (clean+inval, safe for RX) */
#define K26C_CM_CLEAN_INVAL     2U /* dc civac */

/* mmap pgoff selectors (in bytes = pgoff * PAGE_SIZE) */
#define K26C_MMAP_SLOT0_OFF     0x00000000UL
#define K26C_MMAP_SLOT1_OFF     0x10000000UL
#define K26C_MMAP_SLOT2_OFF     0x20000000UL
#define K26C_MMAP_SLOT3_OFF     0x30000000UL
#define K26C_MMAP_IRQBUF_OFF    0x40000000UL
#define K26C_MMAP_AMPBUF_OFF    0x50000000UL
#define K26C_MMAP_HPM1_WC_OFF   0x60000000UL /* 32 KB @ 0xB0000000 Normal-WC burst window */

struct k26c_buf_req {
    k26c_u32 slot;      /* 0..3 */
    k26c_u32 cache_mode;/* K26C_BUF_NC_COHERENT or K26C_BUF_WB_CACHEABLE */
    k26c_u64 size;      /* requested bytes -> page-aligned */
    k26c_u64 phys_addr; /* returned DMA/physical address */
};

struct k26c_cache_req {
    k26c_u32 slot;
    k26c_u32 op;        /* K26C_CM_* */
    k26c_u64 offset;
    k26c_u64 size;
    k26c_u64 cycles;    /* returned PMCCNTR_EL0 duration */
};

struct k26c_hw_status {
    k26c_u32 pmu_enabled_mask;   /* bit per CPU */
    k26c_u32 lpd_slcr_apu_val;   /* 0xFF410040 readback */
    k26c_u32 cci_s3_snoop_val;   /* 0xFD6E4000 readback */
    k26c_u32 fpd_afi_fs_val;     /* 0xFD615000 readback */
    k26c_u32 afifm0_rdctrl_val;  /* HPC0 0xFD360000 */
    k26c_u32 afifm0_wrctrl_val;  /* HPC0 0xFD360014 */
    k26c_u32 afifm2_rdctrl_val;  /* HP0  0xFD380000 */
    k26c_u32 afifm2_wrctrl_val;  /* HP0  0xFD380014 */
    k26c_u32 el1_irq_virq;       /* Linux vIRQ for SPI 89 (0 if unavailable) */
    k26c_u32 uci_enabled;        /* SCTLR_EL1.UCI (EL0 dc civac allowed) */
    k26c_u32 coherency_write_ok; /* bit0=lpd_slcr, bit1=cci_s3, bit2=afi_ok */
    k26c_u32 reserved;
};

struct k26c_irq_sample {
    k26c_u32 pl_lat_cyc;      /* PL hardware counter IRQ rise -> Ack write */
    k26c_u32 axi_cyc;         /* CPU PMCCNTR delta for MMIO Ack+Read */
    k26c_u64 period_delta_cyc;/* CPU PMCCNTR delta between consecutive ISRs */
};

struct k26c_irq_ctrl {
    k26c_u32 start;           /* 1=arm capture, 0=stop */
    k26c_u32 target_samples;  /* <= K26C_MAX_IRQ_SAMPLES */
    k26c_u32 captured;        /* returned count */
    k26c_u32 overflow;        /* dropped count */
    k26c_u32 tb_mapped;       /* 1 if 0xA0010000 mapped in kernel */
    k26c_u32 virq;
};

struct k26c_amp_req {
    k26c_u32 mode;            /* 0=pure_compute_loop, 1=acp_l2_poll_compute */
    k26c_u32 iters;           /* <= K26C_MAX_IRQ_SAMPLES */
    k26c_u32 acp_slot;        /* WB_CACHEABLE buffer slot for mode 1 */
    k26c_u32 acp_offset;
    k26c_u32 actual_iters;    /* returned */
    k26c_u32 cpu_id;          /* returned CPU it ran on */
    k26c_u64 total_cycles;    /* returned */
    k26c_u64 checksum;        /* returned */
};

#define K26C_IOC_MAGIC          'K'
#define K26C_IOC_ALLOC_BUF      _IOWR(K26C_IOC_MAGIC, 0x01, struct k26c_buf_req)
#define K26C_IOC_FREE_BUF       _IOW (K26C_IOC_MAGIC, 0x02, k26c_u32)
#define K26C_IOC_CACHE_MAINT    _IOWR(K26C_IOC_MAGIC, 0x03, struct k26c_cache_req)
#define K26C_IOC_GET_HW_STATUS  _IOR (K26C_IOC_MAGIC, 0x04, struct k26c_hw_status)
#define K26C_IOC_IRQ_CTRL       _IOWR(K26C_IOC_MAGIC, 0x05, struct k26c_irq_ctrl)
#define K26C_IOC_RUN_AMP_BENCH  _IOWR(K26C_IOC_MAGIC, 0x06, struct k26c_amp_req)
#define K26C_IOC_PMU_REENABLE   _IO  (K26C_IOC_MAGIC, 0x07)
#define K26C_IOC_REG_IRQ_VIRQ   _IOWR(K26C_IOC_MAGIC, 0x08, k26c_u32)

#endif /* KV26C_BENCH_KMOD_H */
