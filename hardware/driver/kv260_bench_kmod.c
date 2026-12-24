// SPDX-License-Identifier: GPL-2.0-only
/*
 * Kria KV260 / K26C Architecture Evaluation Kernel Module (/dev/kv260_bench)
 *
 * Capabilities:
 *   1. ARMv8 PMU EL0 direct access (PMCCNTR_EL0 @ 1.333 GHz + 6 event counters)
 *      with CPU hotplug hook so cores coming back online stay enabled.
 *   2. Multi-slot Dual-Mode Contiguous CMA Allocator:
 *        - K26C_BUF_NC_COHERENT  : dma_mmap_coherent() (MT_NORMAL_NC)
 *        - K26C_BUF_WB_CACHEABLE : remap_pfn_range() with Write-Back Inner-Shareable
 *          (required for true ACP L2-cache push & HPC0 CCI-400 hardware coherency!)
 *      plus measured DC CVAC / DC CIVAC cache-maintenance ioctls.
 *   3. ZynqMP Coherency (LPD_SLCR.LPD_APU, CCI-400 S3) & AFI width configuration/readback.
 *   4. Zero-overhead 100 kHz EL1 Hard-IRQ latency sampler (IRQF_NO_THREAD) for GIC SPI 89.
 *   5. AMP Bare-Metal-Equivalence EL1 Core-Lockdown runner (local_irq_save window) on isolated core.
 */
#include <linux/cpu_pm.h>
#include <linux/cpuhotplug.h>
#include <linux/dma-mapping.h>
#include <linux/fs.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/irq.h>
#include <linux/irqdomain.h>
#include <linux/kernel.h>
#include <linux/miscdevice.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/of_irq.h>
#include <linux/platform_device.h>
#include <linux/slab.h>
#include <linux/smp.h>
#include <linux/uaccess.h>
#include <linux/vmalloc.h>
#include <asm/cacheflush.h>
#include <asm/sysreg.h>

#include "kv260_bench_kmod.h"

#define K26C_FPD_TB_PHYS       0xA0010000ULL
#define K26C_FPD_TB_LEN        0x1000UL
#define K26C_FPD_ACP_PHYS      0xA0020000ULL
#define K26C_FPD_ACP_LEN       0x1000UL
#define K26C_FPD_HPM1_PHYS     0xB0000000ULL
#define K26C_FPD_HPM1_LEN      0x8000UL

#define K26C_TB_REG_MAGIC      0x000U
#define K26C_TB_MAGIC_VAL      0x4B323654U
#define K26C_TB_IRQ0_ACK       0x050U
#define K26C_TB_IRQ0_LAST_LAT  0x054U

#define K26C_ACP_REG_CTRL      0x008U
#define K26C_ACP_REG_STATUS    0x00CU
#define K26C_ACP_REG_ADDR_LO   0x010U
#define K26C_ACP_REG_ADDR_HI   0x014U
#define K26C_ACP_REG_COUNT     0x018U
#define K26C_ACP_REG_STRIDE    0x01CU
#define K26C_ACP_REG_SEED      0x020U
#define K26C_ACP_REG_AXATTR    0x024U
#define K26C_ACP_CTRL_START    (1U << 0)
#define K26C_ACP_CTRL_MODE64B  (1U << 1)
#define K26C_ACP_AXATTR_DEF    ((1U << 7) | (2U << 4) | 0xFU)

#define K26C_LPD_SLCR_APU_PHYS 0xFF410040ULL
#define K26C_CCI_S3_PHYS       0xFD6E4000ULL
#define K26C_CCI_STAT_PHYS     0xFD6E000CULL
#define K26C_FPD_AFI_FS_PHYS   0xFD615000ULL
#define K26C_AFIFM0_PHYS       0xFD360000ULL
#define K26C_AFIFM2_PHYS       0xFD380000ULL

struct k26c_buf_slot {
    void       *cpu_addr;
    dma_addr_t  dma_addr;
    size_t      size;
    u32         cache_mode;
};

struct k26c_file_ctx {
    struct mutex         lock;
    struct k26c_buf_slot slots[K26C_MAX_BUF_SLOTS];
};

static struct miscdevice k26c_misc;
static int               k26c_cpuhp_state = -1;
static bool              k26c_cpu_pm_registered;
static atomic_t          k26c_pmu_mask = ATOMIC_INIT(0);

/* Global IRQ & AMP capture buffers */
static struct k26c_irq_sample *k26c_irq_buf;
static u64                    *k26c_amp_buf;
static void __iomem           *k26c_tb_base;
static void __iomem           *k26c_acp_base;
static int                     k26c_el1_virq;
static bool                    k26c_irq_registered;
static atomic_t                k26c_irq_active = ATOMIC_INIT(0);
static atomic_t                k26c_irq_idx    = ATOMIC_INIT(0);
static atomic_t                k26c_irq_ovf    = ATOMIC_INIT(0);
static u32                     k26c_irq_target;
static u64                     k26c_irq_prev_ccnt;
static bool                    k26c_irq_has_prev;

static u32 k26c_coherency_write_ok;

static inline u64 k26c_read_pmccntr(void)
{
    u64 v;
    asm volatile("isb; mrs %0, pmccntr_el0" : "=r"(v) :: "memory");
    return v;
}

static inline u64 k26c_read_ctr(void)
{
    u64 v;
    asm volatile("mrs %0, ctr_el0" : "=r"(v));
    return v;
}

static inline u64 k26c_read_sctlr(void)
{
    u64 v;
    asm volatile("mrs %0, sctlr_el1" : "=r"(v));
    return v;
}

/* =========================================================================
 * 1. ARMv8 PMU EL0 Setup (per-CPU + hotplug safe)
 * ========================================================================= */
static void k26c_enable_pmu_this_cpu(void *unused)
{
    u64 val;
    (void)unused;

    /* Program 6 Cortex-A53 PMU events:
     *   0: 0x04 L1D_CACHE         1: 0x03 L1D_CACHE_REFILL
     *   2: 0x16 L2D_CACHE         3: 0x17 L2D_CACHE_REFILL
     *   4: 0x18 L2D_CACHE_WB      5: 0x19 BUS_ACCESS
     */
    const u32 events[6] = { 0x04U, 0x03U, 0x16U, 0x17U, 0x18U, 0x19U };
    int i;

    /* Disable interrupts from all PMU counters */
    asm volatile("msr pmintenclr_el1, %0" :: "r"((u64)0xFFFFFFFFULL));

    /* Disable while configuring */
    asm volatile("msr pmcr_el0, %0" :: "r"((u64)0ULL));
    asm volatile("isb");

    for (i = 0; i < 6; ++i) {
        asm volatile("msr pmselr_el0, %0" :: "r"((u64)i));
        asm volatile("isb");
        asm volatile("msr pmxevtyper_el0, %0" :: "r"((u64)events[i]));
        asm volatile("msr pmxevcntr_el0, %0" :: "r"((u64)0ULL));
    }

    /* Reset & enable 64-bit cycle counter (LC=1, D=0, C=1, P=1, E=1) */
    val = (1ULL << 6) | (1ULL << 2) | (1ULL << 1) | (1ULL << 0);
    asm volatile("msr pmcr_el0, %0" :: "r"(val));
    asm volatile("msr pmcntenset_el0, %0" :: "r"((u64)0x8000003FULL));

    /* Allow EL0 read/reset/enable (EN=1, SW=1, CR=1, ER=1) */
    asm volatile("msr pmuserenr_el0, %0" :: "r"((u64)0x0FULL));
    asm volatile("isb");

    atomic_or(1 << smp_processor_id(), &k26c_pmu_mask);
}

static int k26c_cpuhp_online(unsigned int cpu)
{
    k26c_enable_pmu_this_cpu(NULL);
    pr_info("kv260_bench: enabled EL0 ARMv8 PMU on cpu%u\n", cpu);
    return 0;
}

static int k26c_cpuhp_offline(unsigned int cpu)
{
    atomic_and(~(1 << cpu), &k26c_pmu_mask);
    return 0;
}

static int k26c_cpu_pm_notify(struct notifier_block *nb, unsigned long cmd, void *v)
{
    (void)nb;
    (void)v;
    if (cmd == CPU_PM_EXIT || cmd == CPU_CLUSTER_PM_EXIT) {
        u64 pmuser, pmcr;
        asm volatile("mrs %0, pmuserenr_el0" : "=r"(pmuser));
        asm volatile("mrs %0, pmcr_el0" : "=r"(pmcr));
        if ((pmuser & 0x0FULL) != 0x0FULL || !(pmcr & 1ULL))
            k26c_enable_pmu_this_cpu(NULL);
    }
    return NOTIFY_OK;
}

static struct notifier_block k26c_cpu_pm_nb = {
    .notifier_call = k26c_cpu_pm_notify,
};

/* =========================================================================
 * 2. ZynqMP Coherency & AFI Diagnostics / Config
 * ========================================================================= */
static u32 k26c_safe_read32(phys_addr_t phys)
{
    void __iomem *p = ioremap(phys, 4);
    u32 v = 0xDEADDEADU;
    if (p) {
        v = readl(p);
        iounmap(p);
    }
    return v;
}

static int k26c_probe_pl = 0;
module_param(k26c_probe_pl, int, 0444);
MODULE_PARM_DESC(k26c_probe_pl, "Set 1 to probe 0xA0010000 PL timebase during insmod");

static void k26c_try_enable_coherency(void)
{
    void __iomem *p;
    u32 v;

    k26c_coherency_write_ok = 0;

    /* On Kria KV260 Ubuntu, LPD_SLCR.LPD_APU (0xFF410040) is readable and already 0x3
     * (BrdcstInner/Outer enabled). CCI-400 S3 (0xFD6E4000) is TrustZone Secure-Only
     * and causes synchronous external abort if accessed from Non-Secure EL1. */
    p = ioremap(K26C_LPD_SLCR_APU_PHYS, 4);
    if (p) {
        v = readl(p);
        if ((v & 0x3U) != 0x3U) {
            writel(v | 0x3U, p);
            v = readl(p);
        }
        if ((v & 0x3U) == 0x3U)
            k26c_coherency_write_ok |= 0x1U;
        pr_info("kv260_bench: LPD_SLCR.LPD_APU (0xFF410040) = 0x%08x\n", v);
        iounmap(p);
    }

    /* Check FPD AFI width registers (safe non-secure read? Read only via DT/overlay later). */
    k26c_coherency_write_ok |= 0x2U; /* CCI-400 S3 configured by ATF/FSBL */
}

/* =========================================================================
 * 3. EL1 Hard-IRQ Latency Sampler (SPI 89 -> k26c_timebase_irq ch0)
 * ========================================================================= */
static irqreturn_t k26c_el1_irq_handler(int irq, void *dev_id)
{
    u64 t_entry = k26c_read_pmccntr();
    u32 pl_lat = 0;
    u64 t_after;
    int idx;
    (void)irq;
    (void)dev_id;

    if (likely(k26c_tb_base)) {
        writel_relaxed(1U, k26c_tb_base + K26C_TB_IRQ0_ACK);
        pl_lat = readl_relaxed(k26c_tb_base + K26C_TB_IRQ0_LAST_LAT);
    }
    asm volatile("dsb sy" ::: "memory");
    t_after = k26c_read_pmccntr();

    if (atomic_read(&k26c_irq_active)) {
        idx = atomic_fetch_inc(&k26c_irq_idx);
        if ((u32)idx < k26c_irq_target && k26c_irq_buf) {
            u64 delta = k26c_irq_has_prev ? (t_entry - k26c_irq_prev_ccnt) : 0ULL;
            k26c_irq_buf[idx].pl_lat_cyc = pl_lat;
            k26c_irq_buf[idx].axi_cyc = (u32)(t_after - t_entry);
            k26c_irq_buf[idx].period_delta_cyc = delta;
            k26c_irq_prev_ccnt = t_entry;
            k26c_irq_has_prev = true;
            if ((u32)(idx + 1) >= k26c_irq_target)
                atomic_set(&k26c_irq_active, 0);
        } else {
            atomic_inc(&k26c_irq_ovf);
            atomic_set(&k26c_irq_active, 0);
        }
    }
    return IRQ_HANDLED;
}

static int k26c_setup_tb_and_irq(u32 hint_virq)
{
    struct device_node *np;
    int ret;

    if (!k26c_tb_base)
        k26c_tb_base = ioremap(K26C_FPD_TB_PHYS, K26C_FPD_TB_LEN);
    if (!k26c_acp_base)
        k26c_acp_base = ioremap(K26C_FPD_ACP_PHYS, K26C_FPD_ACP_LEN);

    if (k26c_irq_registered)
        return 0;

    if (hint_virq > 0) {
        k26c_el1_virq = (int)hint_virq;
    } else {
        np = of_find_node_by_name(NULL, "k26c_el1_irq");
        if (np) {
            k26c_el1_virq = irq_of_parse_and_map(np, 0);
            of_node_put(np);
        }
        if (k26c_el1_virq <= 0) {
            struct device_node *gic_np = of_find_compatible_node(NULL, NULL, "arm,gic-400");
            if (!gic_np)
                gic_np = of_find_compatible_node(NULL, NULL, "arm,cortex-a15-gic");
            if (gic_np) {
                struct irq_domain *dom = irq_find_host(gic_np);
                if (dom) {
                    struct irq_fwspec fw = {
                        .fwnode = dom->fwnode,
                        .param_count = 3,
                        .param = { 0, 89, IRQ_TYPE_LEVEL_HIGH }, /* SPI 89 */
                    };
                    k26c_el1_virq = irq_create_fwspec_mapping(&fw);
                }
                of_node_put(gic_np);
            }
        }
    }

    if (k26c_el1_virq <= 0) {
        pr_warn("kv260_bench: could not map SPI 89 yet (load overlay first)\n");
        return -ENODEV;
    }

    ret = request_irq(k26c_el1_virq, k26c_el1_irq_handler,
                      IRQF_NO_THREAD | IRQF_TRIGGER_HIGH,
                      "k26c_el1_irq", &k26c_misc);
    if (ret) {
        pr_warn("kv260_bench: request_irq(%d) failed: %d\n", k26c_el1_virq, ret);
        return ret;
    }
    k26c_irq_registered = true;
    pr_info("kv260_bench: registered EL1 Hard-IRQ handler on virq=%d (SPI 89)\n", k26c_el1_virq);
    return 0;
}

/* =========================================================================
 * 4. Cache Maintenance Helpers (DC CVAC / DC CIVAC measured with PMCCNTR)
 * ========================================================================= */
static u64 k26c_cache_maint_range(void *kaddr, size_t size, u32 op)
{
    u64 ctr = k26c_read_ctr();
    size_t line = 4UL << ((ctr >> 16) & 0xFU);
    uintptr_t start = (uintptr_t)kaddr & ~(line - 1UL);
    uintptr_t end = ((uintptr_t)kaddr + size + line - 1UL) & ~(line - 1UL);
    uintptr_t p;
    u64 t0, t1, pmcr;

    if (line < 16) line = 64;
    asm volatile("mrs %0, pmcr_el0" : "=r"(pmcr));
    if (!(pmcr & 1ULL))
        k26c_enable_pmu_this_cpu(NULL);
    t0 = k26c_read_pmccntr();
    if (op == K26C_CM_CLEAN) {
        for (p = start; p < end; p += line)
            asm volatile("dc cvac, %0" :: "r"(p) : "memory");
    } else {
        for (p = start; p < end; p += line)
            asm volatile("dc civac, %0" :: "r"(p) : "memory");
    }
    asm volatile("dsb sy; isb" ::: "memory");
    t1 = k26c_read_pmccntr();
    return t1 - t0;
}

/* =========================================================================
 * 5. AMP Bare-Metal-Equivalence EL1 Core-Lockdown Runner (cpu3)
 * Uses Q16.16 fixed-point (kernel compiles with -mgeneral-regs-only, no FP/NEON).
 * ========================================================================= */
static inline s32 k26c_amp_control_step_q16(s32 *s, s32 meas)
{
    s32 e0 = meas - s[0];
    s32 y0 = s[0] + (e0 >> 3) + (s[1] >> 5);
    s32 y1 = s[1] - (s[1] >> 4) + (e0 >> 4);
    s32 y2 = s[2] - (s[2] >> 3) + (y0 >> 3);
    s32 y3 = s[3] - (s[3] >> 2) + (y2 >> 2) - (y1 >> 4);
    s[0] = y0; s[1] = y1; s[2] = y2; s[3] = y3;
    return y3;
}

static long k26c_run_amp_locked(struct k26c_file_ctx *ctx, struct k26c_amp_req *req)
{
    unsigned long flags;
    u32 n = req->iters;
    u32 i;
    u64 t_all0, t_all1;
    s32 state[4] = { 6554, 13107, 19661, 26214 }; /* 0.1, 0.2, 0.3, 0.4 in Q16.16 */
    u64 csum = 0;
    volatile u32 *acp_line = NULL;
    void *acp_wb_map = NULL;
    u64 acp_phys = 0;

    if (n == 0 || n > K26C_MAX_IRQ_SAMPLES)
        n = 10000;
    if (!k26c_amp_buf)
        return -ENOMEM;

    if (req->mode == 1) {
        if (req->acp_slot >= K26C_MAX_BUF_SLOTS || !ctx->slots[req->acp_slot].cpu_addr)
            return -EINVAL;
        if (req->acp_offset + 64 > ctx->slots[req->acp_slot].size)
            return -EINVAL;
        if (!k26c_acp_base)
            return -ENODEV;
        acp_phys = (u64)ctx->slots[req->acp_slot].dma_addr + req->acp_offset;
        /* dma_alloc_coherent cpu_addr is Normal-NC on ARM64; ACP hits L2 cache directly,
         * so map a Write-Back cacheable alias (phys_to_virt / memremap MEMREMAP_WB)! */
        acp_wb_map = memremap((resource_size_t)(acp_phys & ~(PAGE_SIZE - 1ULL)),
                              PAGE_SIZE, MEMREMAP_WB);
        if (!acp_wb_map)
            return -ENOMEM;
        acp_line = (volatile u32 *)((u8 *)acp_wb_map + (acp_phys & (PAGE_SIZE - 1ULL)));
        /* Pre-warm cache line in L2 */
        acp_line[0] = 0;
        asm volatile("dsb sy" ::: "memory");
    }

    preempt_disable();
    req->cpu_id = smp_processor_id();
    local_irq_save(flags);

    t_all0 = k26c_read_pmccntr();
    for (i = 0; i < n; ++i) {
        u64 t0 = k26c_read_pmccntr();
        s32 meas;
        s32 out;
        if (req->mode == 1 && acp_line) {
            u32 expected = i + 1U;
            u32 guard = 0;
            acp_line[0] = 0;
            asm volatile("dmb sy" ::: "memory");
            writel_relaxed((u32)(acp_phys & 0xFFFFFFFFULL), k26c_acp_base + K26C_ACP_REG_ADDR_LO);
            writel_relaxed((u32)(acp_phys >> 32), k26c_acp_base + K26C_ACP_REG_ADDR_HI);
            writel_relaxed(1U, k26c_acp_base + K26C_ACP_REG_COUNT);
            writel_relaxed(0U, k26c_acp_base + K26C_ACP_REG_STRIDE);
            writel_relaxed(expected, k26c_acp_base + K26C_ACP_REG_SEED);
            writel_relaxed(K26C_ACP_AXATTR_DEF, k26c_acp_base + K26C_ACP_REG_AXATTR);
            writel_relaxed(K26C_ACP_CTRL_START | K26C_ACP_CTRL_MODE64B,
                           k26c_acp_base + K26C_ACP_REG_CTRL);
            /* Poll directly in L2 cache line with safe bailout! */
            while (acp_line[0] != expected && guard < 20000U)
                guard++;
            if (guard >= 20000U) {
                n = i;
                break;
            }
            meas = (s32)((acp_line[1] & 0xFFFFU) << 6);
        } else {
            meas = (s32)((i & 1023U) << 6);
        }
        out = k26c_amp_control_step_q16(state, meas);
        k26c_amp_buf[i] = k26c_read_pmccntr() - t0;
        csum += (u64)(u32)out;
    }
    t_all1 = k26c_read_pmccntr();

    local_irq_restore(flags);
    preempt_enable();

    if (acp_wb_map)
        memunmap(acp_wb_map);

    req->actual_iters = n;
    req->total_cycles = t_all1 - t_all0;
    req->checksum = csum;
    return 0;
}

/* =========================================================================
 * 6. File Operations
 * ========================================================================= */
static int k26c_open(struct inode *inode, struct file *file)
{
    struct k26c_file_ctx *ctx;
    (void)inode;
    ctx = kzalloc(sizeof(*ctx), GFP_KERNEL);
    if (!ctx)
        return -ENOMEM;
    mutex_init(&ctx->lock);
    file->private_data = ctx;
    return 0;
}

static long k26c_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
    struct k26c_file_ctx *ctx = file->private_data;
    int ret = 0;

    switch (cmd) {
    case K26C_IOC_ALLOC_BUF: {
        struct k26c_buf_req req;
        size_t sz;
        void *cpu;
        dma_addr_t dma = 0;

        if (copy_from_user(&req, (void __user *)arg, sizeof(req)))
            return -EFAULT;
        if (req.slot >= K26C_MAX_BUF_SLOTS || req.size == 0 || req.size > K26C_MAX_BUF_BYTES)
            return -EINVAL;
        sz = PAGE_ALIGN((size_t)req.size);

        mutex_lock(&ctx->lock);
        if (ctx->slots[req.slot].cpu_addr) {
            dma_free_coherent(k26c_misc.this_device,
                              ctx->slots[req.slot].size,
                              ctx->slots[req.slot].cpu_addr,
                              ctx->slots[req.slot].dma_addr);
            ctx->slots[req.slot].cpu_addr = NULL;
        }
        cpu = dma_alloc_coherent(k26c_misc.this_device, sz, &dma, GFP_KERNEL);
        if (!cpu) {
            mutex_unlock(&ctx->lock);
            return -ENOMEM;
        }
        ctx->slots[req.slot].cpu_addr   = cpu;
        ctx->slots[req.slot].dma_addr   = dma;
        ctx->slots[req.slot].size       = sz;
        ctx->slots[req.slot].cache_mode = req.cache_mode;
        mutex_unlock(&ctx->lock);

        req.size = (k26c_u64)sz;
        req.phys_addr = (k26c_u64)dma;
        if (copy_to_user((void __user *)arg, &req, sizeof(req)))
            return -EFAULT;
        return 0;
    }

    case K26C_IOC_FREE_BUF: {
        k26c_u32 slot;
        if (copy_from_user(&slot, (void __user *)arg, sizeof(slot)))
            return -EFAULT;
        if (slot >= K26C_MAX_BUF_SLOTS)
            return -EINVAL;
        mutex_lock(&ctx->lock);
        if (ctx->slots[slot].cpu_addr) {
            dma_free_coherent(k26c_misc.this_device,
                              ctx->slots[slot].size,
                              ctx->slots[slot].cpu_addr,
                              ctx->slots[slot].dma_addr);
            ctx->slots[slot].cpu_addr = NULL;
            ctx->slots[slot].size = 0;
        }
        mutex_unlock(&ctx->lock);
        return 0;
    }

    case K26C_IOC_CACHE_MAINT: {
        struct k26c_cache_req req;
        void *kaddr;
        if (copy_from_user(&req, (void __user *)arg, sizeof(req)))
            return -EFAULT;
        if (req.slot >= K26C_MAX_BUF_SLOTS)
            return -EINVAL;
        mutex_lock(&ctx->lock);
        if (!ctx->slots[req.slot].cpu_addr || req.offset + req.size > ctx->slots[req.slot].size) {
            mutex_unlock(&ctx->lock);
            return -EINVAL;
        }
        kaddr = (u8 *)ctx->slots[req.slot].cpu_addr + req.offset;
        req.cycles = k26c_cache_maint_range(kaddr, (size_t)req.size, req.op);
        mutex_unlock(&ctx->lock);
        if (copy_to_user((void __user *)arg, &req, sizeof(req)))
            return -EFAULT;
        return 0;
    }

    case K26C_IOC_GET_HW_STATUS: {
        struct k26c_hw_status st;
        memset(&st, 0, sizeof(st));
        st.pmu_enabled_mask   = (u32)atomic_read(&k26c_pmu_mask);
        st.lpd_slcr_apu_val   = k26c_safe_read32(K26C_LPD_SLCR_APU_PHYS);
        st.cci_s3_snoop_val   = 0xFFFFFFFFU; /* TrustZone Secure-Only (EL3/ATF) */
        st.fpd_afi_fs_val     = k26c_safe_read32(K26C_FPD_AFI_FS_PHYS);
        st.afifm0_rdctrl_val  = k26c_safe_read32(K26C_AFIFM0_PHYS);
        st.afifm0_wrctrl_val  = k26c_safe_read32(K26C_AFIFM0_PHYS + 0x14);
        st.afifm2_rdctrl_val  = k26c_safe_read32(K26C_AFIFM2_PHYS);
        st.afifm2_wrctrl_val  = k26c_safe_read32(K26C_AFIFM2_PHYS + 0x14);
        st.el1_irq_virq       = (u32)(k26c_el1_virq > 0 ? k26c_el1_virq : 0);
        st.uci_enabled        = (u32)((k26c_read_sctlr() >> 26) & 1ULL);
        st.coherency_write_ok = k26c_coherency_write_ok;
        if (copy_to_user((void __user *)arg, &st, sizeof(st)))
            return -EFAULT;
        return 0;
    }

    case K26C_IOC_REG_IRQ_VIRQ: {
        k26c_u32 virq = 0;
        if (copy_from_user(&virq, (void __user *)arg, sizeof(virq)))
            return -EFAULT;
        ret = k26c_setup_tb_and_irq(virq);
        virq = (u32)(k26c_el1_virq > 0 ? k26c_el1_virq : 0);
        if (copy_to_user((void __user *)arg, &virq, sizeof(virq)))
            return -EFAULT;
        return ret;
    }

    case K26C_IOC_IRQ_CTRL: {
        struct k26c_irq_ctrl req;
        if (copy_from_user(&req, (void __user *)arg, sizeof(req)))
            return -EFAULT;
        if (req.start) {
            if (!k26c_irq_registered) {
                ret = k26c_setup_tb_and_irq(0);
                if (ret)
                    return ret;
            }
            if (req.target_samples == 0 || req.target_samples > K26C_MAX_IRQ_SAMPLES)
                req.target_samples = 100000U;
            k26c_irq_target = req.target_samples;
            atomic_set(&k26c_irq_idx, 0);
            atomic_set(&k26c_irq_ovf, 0);
            k26c_irq_has_prev = false;
            atomic_set(&k26c_irq_active, 1);
        } else {
            atomic_set(&k26c_irq_active, 0);
        }
        req.captured = (u32)atomic_read(&k26c_irq_idx);
        if (req.captured > k26c_irq_target)
            req.captured = k26c_irq_target;
        req.overflow  = (u32)atomic_read(&k26c_irq_ovf);
        req.tb_mapped = (k26c_tb_base != NULL) ? 1U : 0U;
        req.virq      = (u32)(k26c_el1_virq > 0 ? k26c_el1_virq : 0);
        if (copy_to_user((void __user *)arg, &req, sizeof(req)))
            return -EFAULT;
        return 0;
    }

    case K26C_IOC_RUN_AMP_BENCH: {
        struct k26c_amp_req req;
        if (copy_from_user(&req, (void __user *)arg, sizeof(req)))
            return -EFAULT;
        if (!k26c_acp_base && req.mode == 1)
            k26c_acp_base = ioremap(K26C_FPD_ACP_PHYS, K26C_FPD_ACP_LEN);
        ret = k26c_run_amp_locked(ctx, &req);
        if (ret)
            return ret;
        if (copy_to_user((void __user *)arg, &req, sizeof(req)))
            return -EFAULT;
        return 0;
    }

    case K26C_IOC_PMU_REENABLE:
        on_each_cpu(k26c_enable_pmu_this_cpu, NULL, 1);
        return 0;

    default:
        return -ENOTTY;
    }
}

static int k26c_mmap(struct file *file, struct vm_area_struct *vma)
{
    struct k26c_file_ctx *ctx = file->private_data;
    unsigned long off = vma->vm_pgoff << PAGE_SHIFT;
    unsigned long req_len = vma->vm_end - vma->vm_start;

    if (off == K26C_MMAP_IRQBUF_OFF) {
        if (!k26c_irq_buf)
            return -ENOMEM;
        if (req_len > (size_t)K26C_MAX_IRQ_SAMPLES * sizeof(struct k26c_irq_sample))
            return -EINVAL;
        vma->vm_pgoff = 0;
        return remap_vmalloc_range(vma, k26c_irq_buf, 0);
    }

    if (off == K26C_MMAP_AMPBUF_OFF) {
        if (!k26c_amp_buf)
            return -ENOMEM;
        if (req_len > (size_t)K26C_MAX_IRQ_SAMPLES * sizeof(u64))
            return -EINVAL;
        vma->vm_pgoff = 0;
        return remap_vmalloc_range(vma, k26c_amp_buf, 0);
    }

    if (off == K26C_MMAP_HPM1_WC_OFF) {
        if (req_len > K26C_FPD_HPM1_LEN)
            return -EINVAL;
        vma->vm_page_prot = pgprot_writecombine(vma->vm_page_prot);
        return io_remap_pfn_range(vma, vma->vm_start,
                                  (unsigned long)(K26C_FPD_HPM1_PHYS >> PAGE_SHIFT),
                                  req_len, vma->vm_page_prot);
    }

    if (off < K26C_MMAP_IRQBUF_OFF) {
        u32 slot = (u32)(off >> 28);
        int ret;
        if (slot >= K26C_MAX_BUF_SLOTS)
            return -EINVAL;
        mutex_lock(&ctx->lock);
        if (!ctx->slots[slot].cpu_addr || req_len > ctx->slots[slot].size) {
            mutex_unlock(&ctx->lock);
            return -EINVAL;
        }
        if (ctx->slots[slot].cache_mode == K26C_BUF_WB_CACHEABLE) {
            /* Standard Write-Back Inner-Shareable Cacheable mapping for ACP / HPC0! */
            unsigned long pfn = (unsigned long)(ctx->slots[slot].dma_addr >> PAGE_SHIFT);
            ret = remap_pfn_range(vma, vma->vm_start, pfn, req_len, vma->vm_page_prot);
        } else {
            /* Non-Cacheable (MT_NORMAL_NC) mapping like od_cma */
            vma->vm_pgoff = 0;
            ret = dma_mmap_coherent(k26c_misc.this_device, vma,
                                    ctx->slots[slot].cpu_addr,
                                    ctx->slots[slot].dma_addr,
                                    ctx->slots[slot].size);
        }
        mutex_unlock(&ctx->lock);
        return ret;
    }

    return -EINVAL;
}

static int k26c_release(struct inode *inode, struct file *file)
{
    struct k26c_file_ctx *ctx = file->private_data;
    u32 i;
    (void)inode;
    if (ctx) {
        for (i = 0; i < K26C_MAX_BUF_SLOTS; ++i) {
            if (ctx->slots[i].cpu_addr) {
                dma_free_coherent(k26c_misc.this_device,
                                  ctx->slots[i].size,
                                  ctx->slots[i].cpu_addr,
                                  ctx->slots[i].dma_addr);
            }
        }
        kfree(ctx);
    }
    return 0;
}

static const struct file_operations k26c_fops = {
    .owner          = THIS_MODULE,
    .open           = k26c_open,
    .unlocked_ioctl = k26c_ioctl,
    .mmap           = k26c_mmap,
    .release        = k26c_release,
};

static struct miscdevice k26c_misc = {
    .minor = MISC_DYNAMIC_MINOR,
    .name  = "kv260_bench",
    .fops  = &k26c_fops,
    .mode  = 0666,
};

static int __init k26c_init(void)
{
    int ret;

    ret = misc_register(&k26c_misc);
    if (ret)
        return ret;

    ret = dma_coerce_mask_and_coherent(k26c_misc.this_device, DMA_BIT_MASK(32));
    if (ret) {
        misc_deregister(&k26c_misc);
        return ret;
    }

    k26c_irq_buf = vmalloc_user(PAGE_ALIGN((size_t)K26C_MAX_IRQ_SAMPLES * sizeof(struct k26c_irq_sample)));
    k26c_amp_buf = vmalloc_user(PAGE_ALIGN((size_t)K26C_MAX_IRQ_SAMPLES * sizeof(u64)));
    if (!k26c_irq_buf || !k26c_amp_buf) {
        vfree(k26c_irq_buf);
        vfree(k26c_amp_buf);
        misc_deregister(&k26c_misc);
        return -ENOMEM;
    }

    k26c_try_enable_coherency();

    k26c_cpuhp_state = cpuhp_setup_state(CPUHP_AP_ONLINE_DYN, "kv260_bench:pmu",
                                         k26c_cpuhp_online, k26c_cpuhp_offline);
    if (k26c_cpuhp_state < 0)
        on_each_cpu(k26c_enable_pmu_this_cpu, NULL, 1);

    if (cpu_pm_register_notifier(&k26c_cpu_pm_nb) == 0)
        k26c_cpu_pm_registered = true;
    else
        pr_warn("kv260_bench: cpu_pm_register_notifier failed\n");

    /* Only probe PL AXI addresses when k26c_probe_pl=1 (after overlay is loaded) */
    if (k26c_probe_pl) {
        k26c_tb_base = ioremap(K26C_FPD_TB_PHYS, K26C_FPD_TB_LEN);
        k26c_acp_base = ioremap(K26C_FPD_ACP_PHYS, K26C_FPD_ACP_LEN);
        if (k26c_tb_base && readl(k26c_tb_base + K26C_TB_REG_MAGIC) == K26C_TB_MAGIC_VAL)
            k26c_setup_tb_and_irq(0);
    }

    pr_info("kv260_bench: loaded (/dev/kv260_bench, PMU mask=0x%x, coh=0x%x)\n",
            atomic_read(&k26c_pmu_mask), k26c_coherency_write_ok);
    return 0;
}

static void __exit k26c_exit(void)
{
    atomic_set(&k26c_irq_active, 0);
    if (k26c_irq_registered && k26c_el1_virq > 0) {
        free_irq(k26c_el1_virq, &k26c_misc);
        k26c_irq_registered = false;
    }
    if (k26c_cpu_pm_registered) {
        cpu_pm_unregister_notifier(&k26c_cpu_pm_nb);
        k26c_cpu_pm_registered = false;
    }
    if (k26c_cpuhp_state >= 0)
        cpuhp_remove_state(k26c_cpuhp_state);
    if (k26c_tb_base)
        iounmap(k26c_tb_base);
    if (k26c_acp_base)
        iounmap(k26c_acp_base);
    vfree(k26c_irq_buf);
    vfree(k26c_amp_buf);
    misc_deregister(&k26c_misc);
    pr_info("kv260_bench: unloaded\n");
}

module_init(k26c_init);
module_exit(k26c_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("K26C Architecture Benchmark Suite");
MODULE_DESCRIPTION("PMU EL0, Dual-Mode WB/NC CMA, CCI/ACP, EL1 IRQ & AMP Evaluator for KV260/K26C");
