/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
/* Quick silicon verifier for kv260_bench_kmod: PMU EL0, Coherency/AFI regs, WB vs NC latency */
#define _GNU_SOURCE
#include <fcntl.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#include "../hardware/driver/kv260_bench_kmod.h"
#include "../benchmarks/common/pmu_el0.h"

int main(void) {
    cpu_set_t set; CPU_ZERO(&set); CPU_SET(3, &set);
    sched_setaffinity(0, sizeof(set), &set);

    int fd = open(K26C_DEV_PATH, O_RDWR | O_SYNC);
    if (fd < 0) { perror("open /dev/kv260_bench"); return 1; }

    struct k26c_hw_status st;
    if (ioctl(fd, K26C_IOC_GET_HW_STATUS, &st) != 0) { perror("GET_HW_STATUS"); return 1; }
    printf("pmu_enabled_mask   = 0x%x\n", st.pmu_enabled_mask);
    printf("lpd_slcr_apu_val   = 0x%08x (BrdcstInner/Outer=bits[1:0])\n", st.lpd_slcr_apu_val);
    printf("cci_s3_snoop_val   = 0x%08x\n", st.cci_s3_snoop_val);
    printf("fpd_afi_fs_val     = 0x%08x\n", st.fpd_afi_fs_val);
    printf("afifm0_rd/wr (HPC) = 0x%08x / 0x%08x\n", st.afifm0_rdctrl_val, st.afifm0_wrctrl_val);
    printf("afifm2_rd/wr (HP0) = 0x%08x / 0x%08x\n", st.afifm2_rdctrl_val, st.afifm2_wrctrl_val);
    printf("uci_enabled        = %u\n", st.uci_enabled);
    printf("el1_irq_virq       = %u\n", st.el1_irq_virq);
    printf("coherency_write_ok = 0x%x\n", st.coherency_write_ok);

    double ghz = pmu_calibrate_ghz();
    double ns_cyc = 1.0 / ghz;
    printf("a53_pmu_ghz        = %.4f (%.3f ns/cyc)\n", ghz, ns_cyc);

    /* WB_CACHEABLE vs NC_COHERENT latency proof (pointer chase across 256 KB to hit L2, not L1!) */
    struct k26c_buf_req wb_req = { 0, K26C_BUF_WB_CACHEABLE, 1024 * 1024, 0 };
    struct k26c_buf_req nc_req = { 1, K26C_BUF_NC_COHERENT,  1024 * 1024, 0 };
    if (ioctl(fd, K26C_IOC_ALLOC_BUF, &wb_req) != 0) { perror("ALLOC WB"); return 1; }
    if (ioctl(fd, K26C_IOC_ALLOC_BUF, &nc_req) != 0) { perror("ALLOC NC"); return 1; }
    printf("wb_phys = 0x%llx, nc_phys = 0x%llx\n",
           (unsigned long long)wb_req.phys_addr, (unsigned long long)nc_req.phys_addr);

    volatile uint64_t *wb = mmap(NULL, wb_req.size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, K26C_MMAP_SLOT0_OFF);
    volatile uint64_t *nc = mmap(NULL, nc_req.size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, K26C_MMAP_SLOT1_OFF);
    const size_t lines = 262144 / 64; /* 256 KB -> fits L2, spills L1 */
    const size_t step = 8;
    for (size_t i = 0; i < lines; ++i) {
        wb[i * step] = ((i + 1) % lines) * step;
        nc[i * step] = ((i + 1) % lines) * step;
    }

    size_t idx = 0;
    const size_t iters = 200000;
    for (size_t i = 0; i < lines; ++i) idx = wb[idx];
    PmuSnap p0 = pmu_snap();
    for (size_t i = 0; i < iters; ++i) idx = wb[idx];
    PmuSnap p1 = pmu_snap();
    PmuSnap dw = pmu_diff(p0, p1);
    double wb_ns = (double)dw.cycles * ns_cyc / iters;

    idx = 0;
    for (size_t i = 0; i < lines; ++i) idx = nc[idx];
    p0 = pmu_snap();
    for (size_t i = 0; i < iters; ++i) idx = nc[idx];
    p1 = pmu_snap();
    PmuSnap dn = pmu_diff(p0, p1);
    double nc_ns = (double)dn.cycles * ns_cyc / iters;

    printf("WB_CACHEABLE 256KB chase: %.2f ns/access (L1_refill=%llu, L2_refill=%llu)\n",
           wb_ns, (unsigned long long)dw.l1d_refill, (unsigned long long)dw.l2d_refill);
    printf("NC_COHERENT  256KB chase: %.2f ns/access (L1_refill=%llu, L2_refill=%llu)\n",
           nc_ns, (unsigned long long)dn.l1d_refill, (unsigned long long)dn.l2d_refill);

    /* Cache maint timing on 64 KB */
    struct k26c_cache_req cm = { 0, K26C_CM_CLEAN_INVAL, 0, 65536, 0 };
    if (ioctl(fd, K26C_IOC_CACHE_MAINT, &cm) == 0)
        printf("DC CIVAC 64KB = %llu cyc (%.2f us)\n",
               (unsigned long long)cm.cycles, (double)cm.cycles * ns_cyc * 1e-3);

    munmap((void *)wb, wb_req.size);
    munmap((void *)nc, nc_req.size);
    close(fd);
    return (wb_ns < 28.0 && nc_ns > wb_ns * 2.0) ? 0 : 2;
}
