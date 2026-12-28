/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#ifndef K26C_DEV_HELPERS_H
#define K26C_DEV_HELPERS_H

#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include "../../hardware/common/k26c_bench_regs.h"
#include "../../hardware/common/k26c_ipc_shm.h"
#include "../../hardware/driver/kv260_bench_kmod.h"

typedef struct {
    int fd;
    int mem_fd;
    volatile uint32_t *tb;
    volatile uint32_t *acp;
    volatile uint32_t *hpc0;
    volatile uint32_t *hp0;
    volatile uint32_t *hls;
    volatile K26cIpcShm *ipc;
    volatile uint8_t  *hpm1;
    uint32_t pl_clk_hz;
} K26cHwCtx;

static inline uint32_t r32(volatile uint32_t *base, uint32_t off) {
    return base[off >> 2];
}

static inline void w32(volatile uint32_t *base, uint32_t off, uint32_t v) {
    base[off >> 2] = v;
}

static inline int find_uio_by_name(const char *substr, char *dev_out, size_t cap) {
    for (int i = 0; i < 16; ++i) {
        char p[64];
        snprintf(p, sizeof(p), "/sys/class/uio/uio%d/name", i);
        FILE *f = fopen(p, "r");
        if (!f) continue;
        char name[128] = {0};
        if (fgets(name, sizeof(name), f)) {
            fclose(f);
            if (strstr(name, substr)) {
                snprintf(dev_out, cap, "/dev/uio%d", i);
                return 0;
            }
        } else {
            fclose(f);
        }
    }
    return -1;
}

static inline volatile void *map_phys_devmem(int mem_fd, uint64_t phys, size_t len) {
    void *p = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED, mem_fd, (off_t)phys);
    return (p == MAP_FAILED) ? NULL : (volatile void *)p;
}

static inline int k26c_pl_overlay_loaded(void) {
    const char *env = getenv("K26C_PROBE_PL");
    if (env && env[0] == '1') return 1;
    if (env && env[0] == '0') return 0;
    return (access("/proc/device-tree/fpga-full/k26c_el1_irq", F_OK) == 0) ||
           (access("/proc/device-tree/amba_pl@0/k26c_el1_irq", F_OK) == 0) ||
           (access("/proc/device-tree/__symbols__/k26c_el1_irq", F_OK) == 0) ||
           (access("/sys/firmware/devicetree/base/fpga-full/k26c_el1_irq", F_OK) == 0) ||
           (access("/sys/firmware/devicetree/base/__symbols__/k26c_el1_irq", F_OK) == 0);
}

static inline int k26c_hw_open(K26cHwCtx *ctx) {
    memset(ctx, 0, sizeof(*ctx));
    ctx->fd = open("/dev/kv260_bench_v2", O_RDWR | O_SYNC);
    if (ctx->fd < 0)
        ctx->fd = open(K26C_DEV_PATH, O_RDWR | O_SYNC);
    ctx->mem_fd = -1;
    ctx->pl_clk_hz = (uint32_t)K26C_DEFAULT_PL_CLK_HZ;
    if (k26c_pl_overlay_loaded()) {
        ctx->mem_fd = open("/dev/mem", O_RDWR | O_SYNC);
        if (ctx->mem_fd >= 0) {
            ctx->tb   = (volatile uint32_t *)map_phys_devmem(ctx->mem_fd, K26C_FPD_TB_BASE, K26C_FPD_TB_SIZE);
            ctx->acp  = (volatile uint32_t *)map_phys_devmem(ctx->mem_fd, K26C_FPD_ACP_BASE, K26C_FPD_ACP_SIZE);
            ctx->hpc0 = (volatile uint32_t *)map_phys_devmem(ctx->mem_fd, K26C_FPD_HPC0_BASE, K26C_FPD_HPC0_SIZE);
            ctx->hp0  = (volatile uint32_t *)map_phys_devmem(ctx->mem_fd, K26C_FPD_HP0_BASE, K26C_FPD_HP0_SIZE);
            ctx->hls  = (volatile uint32_t *)map_phys_devmem(ctx->mem_fd, K26C_FPD_HLS_BASE, K26C_FPD_HLS_SIZE);
            ctx->ipc  = (volatile K26cIpcShm *)map_phys_devmem(ctx->mem_fd, K26C_FPD_IPC_BASE, K26C_FPD_IPC_SIZE);
            ctx->hpm1 = (volatile uint8_t *)map_phys_devmem(ctx->mem_fd, K26C_FPD_HPM1_BRAM_BASE, K26C_FPD_HPM1_BRAM_SIZE);
        }
        if (ctx->tb && r32(ctx->tb, TB_REG_MAGIC) == K26C_MAGIC_TIMEBASE) {
            uint32_t hz = r32(ctx->tb, TB_REG_CLK_HZ);
            if (hz > 10000000U) ctx->pl_clk_hz = hz;
        }
    }
    return 0;
}

static inline int k26c_r5f_present(const K26cHwCtx *ctx) {
    return (ctx->ipc && ctx->ipc->r5f.magic == K26C_IPC_MAGIC_R5F);
}

static inline int k26c_r5f_send_cmd(K26cHwCtx *ctx, uint32_t cmd_id, uint32_t iters,
                                    uint32_t p0, uint32_t p1, uint32_t p2, uint32_t timeout_ms) {
    if (!k26c_r5f_present(ctx)) return -1;
    uint32_t seq = ctx->ipc->a53.cmd_seq + 1U;
    ctx->ipc->a53.abi_version = K26C_IPC_ABI_VER;
    ctx->ipc->a53.cmd_id      = cmd_id;
    ctx->ipc->a53.arg_iters   = iters;
    ctx->ipc->a53.arg_param0  = p0;
    ctx->ipc->a53.arg_param1  = p1;
    ctx->ipc->a53.arg_param2  = p2;
    ctx->ipc->a53.magic       = K26C_IPC_MAGIC_A53;
    __sync_synchronize();
    ctx->ipc->a53.cmd_seq     = seq;
    __sync_synchronize();

    uint32_t elapsed = 0;
    while (ctx->ipc->r5f.cmd_ack_seq != seq) {
        usleep(1000);
        if (++elapsed > timeout_ms) return -2;
    }
    return (ctx->ipc->r5f.state == 2U) ? 0 : -3;
}

static inline void k26c_hw_close(K26cHwCtx *ctx) {
    if (ctx->tb)   munmap((void *)ctx->tb, K26C_FPD_TB_SIZE);
    if (ctx->acp)  munmap((void *)ctx->acp, K26C_FPD_ACP_SIZE);
    if (ctx->hpc0) munmap((void *)ctx->hpc0, K26C_FPD_HPC0_SIZE);
    if (ctx->hp0)  munmap((void *)ctx->hp0, K26C_FPD_HP0_SIZE);
    if (ctx->hls)  munmap((void *)ctx->hls, K26C_FPD_HLS_SIZE);
    if (ctx->ipc)  munmap((void *)ctx->ipc, K26C_FPD_IPC_SIZE);
    if (ctx->hpm1) munmap((void *)ctx->hpm1, K26C_FPD_HPM1_BRAM_SIZE);
    if (ctx->mem_fd >= 0) close(ctx->mem_fd);
    if (ctx->fd >= 0) close(ctx->fd);
}

#endif /* K26C_DEV_HELPERS_H */
