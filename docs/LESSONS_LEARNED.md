# Lessons Learned — AMD/Xilinx Kria KV260 → K26C Silicon Bring-Up

This document captures real hardware, kernel, toolchain, and real-time pitfalls discovered and solved during empirical bring-up of the 6-core (`4× Cortex-A53` + `2× Cortex-R5F`) + `200.000 MHz` PL benchmark suite on Ubuntu `24.04` (`6.8.0-1036-xilinx`).

## 1. Never Touch Secure / PMU / Runtime-Gated LPD Registers from Non-Secure R5F
- Reading or writing `CRL_APB` (`0xFF5E0090`, `0xFF5E00B8`), `RPU_GLBL_CNTL` (`0xFF9A0000`), unclocked `LPD_ADMA` (`0xFFA80000`), or XPPU-protected `IPI` (`0xFF310000` / `0xFF340000`) from Non-Secure EL0/R5F hangs the LPD bus.
- **Solution:** Route R5F↔A53 doorbell interrupts exclusively through the custom Non-Secure PL timebase (`TB_IRQ_CTRL(1)` bit 2 `sw_fire` → `GIC SPI 122`) and perform 128-bit LPD DMA transfers via our routed PL `S_AXI_LPD` Master (`0xA0070000`).

## 2. Never Unload (`rmdir`) Active `xlnx,zynqmp-r5-remoteproc` Configfs Overlays at Runtime
- Calling `rmdir /sys/kernel/config/device-tree/overlays/k26c_r5f` triggers `of_overlay_remove` on active `rf5ss` + `mmio-sram` nodes, and probing `0xFFEBF000` (`R5F_1 BTCM`) when `PD_R5_1_BTCM` (PMU domain 18) is powered down triggers an immediate unrecoverable `SError` / system lockup.
- **Solution:** Load `k26c-r5f-split2.dtbo` **once** after boot to expose both `remoteproc0` (`R5F_0`) and `remoteproc1` (`R5F_1`), swap firmwares strictly via `sysfs` (`stop` → `firmware` → `start`), and guard every `0xFFEBF000` `/dev/mem` mapping with **both** `/proc/iomem` (`ffeb0000.tcm_1b`) and `remoteproc1/state == "running"`.

## 3. GCC `-O3` Can Hoist Non-Volatile NEON Loads Outside Timed Regions
- During early `hpm1_fpd_neon_rd64b` verification, GCC `-O3` hoisted `vld1q_u32` outside `[t0, t1]`, falsely reporting `7.5 ns` instead of the true `345.4 ns` (`257.5 MB/s`) AXI bus read.
- **Solution:** Wrap timed SIMD loads with `asm volatile` register/memory barriers so measured latencies always reflect real silicon transactions.

## 4. `amp_el1_lockdown_acp_l2` Requires a Cacheable L2 Alias in Kernel Space
- Polling `dma_alloc_coherent` memory (Normal Non-Cacheable) misses PL `S_AXI_ACP_FPD` writes residing in the Cortex-A53 L2 cache.
- **Solution:** Map the physical buffer via `memremap(..., MEMREMAP_WB)` inside `kv260_bench_kmod.c`, achieving `~328 ns` coherent EL1 L2 reads without DDR4 round-trips.

## 5. Ubuntu `fs.protected_regular = 2` & POSIX `signal()` One-Shot Semantics
- When `sudo k26c_viz_hdmi` passed `O_CREAT | O_RDWR` to `shm_open` on an `ubuntu`-owned `/dev/shm/kv260_bench_state`, Linux rejected it with `EACCES`. Fix: open with `O_RDWR` first, fall back to `O_CREAT | O_RDWR` only on `ENOENT`, and `fchmod(0666)`.
- Under `-std=c99 -D_POSIX_C_SOURCE=200809L`, `signal()` had SysV one-shot behavior killing `k26c_viz_hdmi` on the second `SIGUSR1`. Fix: use `sigaction(..., SA_RESTART)` + lock-free SHM `reserved[0]/reserved[1]` screenshot handshakes (`k26c_shm_ctl --snap`).

## 6. Mali-400 MP2 Userspace Isolation & JTAG Safety
- Installing `libegl-mali-xlnx` globally breaks `gdm3`/`mutter`. Always keep `libMali.so` isolated under `~/mali-test/lib` via `LD_LIBRARY_PATH`.
- Never attach Vivado `hw_server`/`cs_server`/`xsdb` continuously while Linux SMP runs; CoreSight probes stall the APU under heavy load.

## 7. Ubuntu 24.04 (`6.8.0-1036-xilinx`) `xlnx,cluster-mode` Inversion & Reversed `remoteproc` Indices
- Unlike older Xilinx 5.x wiki snippets, Linux `6.8.0-1036-xilinx`'s `zynqmp_r5_remoteproc` driver maps **`xlnx,cluster-mode = <0>` → `lockstep`** and **`<1>` → `split`**. Passing `<0>` with two child nodes (`r5f_0`, `r5f_1`) fails probe silently with `-EINVAL (-22)`.
- Furthermore, configfs device-tree overlays traverse child nodes in LIFO order, which **inverted** `/sys/class/remoteproc/remoteproc0` (`rf5ss:r5f_1`) and `remoteproc1` (`rf5ss:r5f_0`).
- **Solution:** Set `xlnx,cluster-mode = <1>` in `k26c-r5f-split2.dtsi` and resolve `r5f_0`/`r5f_1` strictly by `/sys/class/remoteproc/remoteproc*/name` in every script, C binary, the HDMI engine, and `web/server.py`.

## 8. ARM64 `O_SYNC` Device Memory `DC ZVA` `SIGBUS` & R5F BTCM Stack Overlap
- Calling glibc `memset()`/`memcpy()` on `O_SYNC` `/dev/mem` mappings (e.g., OCM `0xFFFE0000`) emits `DC ZVA` on AArch64 and triggers an immediate `SIGBUS`. Always use word-aligned `volatile uint32_t` helpers (`dev_zero32`, `dev_copy_from32`, `dev_copy_to32`).
- Targeting `S_AXI_LPD` 128-bit DMA writes at `0xFFE24000` / `0xFFEB4000` overlapped `R5F_0`/`R5F_1` `.bss` and Supervisor stacks (`_fiq_stack_top = 0x29480`). Move scratch DMA buffers into the free `20 KB` BTCM window `0xFFE2A000` / `0xFFEBA000` (below `g_mbox = 0x2F000`).

## 9. Shared PL390 `GICD` Group-0 Persistence, Unmapped `s_axi_lpd` `TB_IRQ_STATUS`, & FreeRTOS Tick Deadlocks
- On ZynqMP Cortex-R5F's PL390 GIC, **both** IRQ and FIQ must remain in Group 0 (`ICDISR[122] = 0`); `GICC_CTLR.FIQEn` (bit 3) chooses `nFIQ` (`0x09`) vs. `nIRQ` (`0x01`). Writing Group 1 (`ICDISR=1`) persists across `remoteproc` restarts because RPU reset does not reset `GICD`, breaking subsequent firmwares (`FreeRTOS`, `k26c_r5f_bench.elf`).
- `s_axi_lpd` in `k26c_timebase_irq.v` decodes `TB_IRQ_COUNT(1)` (`0x0A0`), not `TB_IRQ_STATUS(1)` (`0x0AC`); poll `TB_IRQ_COUNT(1)` deltas for LPD tight polling.
- In FreeRTOS V10.6.1, avoid starving `vTaskCtrl` (prio 2) from `vTaskHigh` (prio 4) before the 1 kHz PL tick starts, wait `3 ms` with the tick active before switching `g_isr_mode = 1` for 20 kHz `ISR→Queue` tests, and use `pdMS_TO_TICKS(1)` + wake dummy token on `g_q_task` exit.

## 10. Real-Time Thread Scheduling & Streaming HLS Mode Selection
- Spawning background stress threads from a `SCHED_FIFO` parent without `PTHREAD_EXPLICIT_SCHED` + `SCHED_OTHER` inherits `SCHED_FIFO` and starves the measurement thread (`M10`). Pin torture threads to CPUs `0–2` under `SCHED_OTHER` while the RT loop runs on CPU `3`.
- Always select `HLS_MODE = 1` (streaming `HP1` Roofline kernel with `K26C_CM_CLEAN`/`INVAL`) rather than `HLS_MODE = 0` (1-beat scalar control step) when measuring sustained `GOPS` and `nJ/op`.
- **Transfer hygiene on Windows PowerShell 5.1:** Never pipe raw binary `tar -cf - | ssh ...` through PowerShell pipelines (corrupts headers). Always stage a `.tar`/`.tgz` in `$env:TEMP` and transfer via `scp` + `tar -m -xf`.

## 11. 1-in-50 `remoteproc stop` Race Mid-ISR Leaves PL390 `GICD_ISACTIVER[122]` Stuck Active
- During the `N = 100` campaign (`~150` `remoteproc` restarts by Run 50), stopping `k26c_r5f_freertos.elf` mid-1-kHz-tick-ISR (between `GICC_IAR` and `GICC_EOIR`) left `GICD_ISACTIVER[122]` set because `remoteproc` resets only the `R5F_0` CPU, not the RPU PL390 GIC (`0xF9000000`). Subsequent Group-0 `IRQ` lines stayed blocked while priority-`0x00` `FIQ` continued working.
- **Solution:** (1) Disable `TB_IRQ_CTRL(1)` and clear `TB_IRQ_ACK(1)` + `sleep 0.02` on the host **before** every `echo stop > remoteproc*/state`; (2) On every R5F boot GIC init (`r5f0_deep_main.c`, `port_r5_gic.c`, `r5f_hw.c`), write `GICD_ICACTIVER`/`GICD_ICPENDR` and drain up to 8 pending `IAR`/`EOIR` entries before enabling `GICD`/`GICC`.

## 12. `S_AXI_ACP_FPD` Works Out-of-the-Box vs. `S_AXI_HPC0_FPD` `NO-EL3-SNOOP` on Stock Ubuntu 24.04 ATF
- On stock Canonical Ubuntu `24.04` (`6.8.0-1036-xilinx`), ARM Trusted Firmware (`bl31`) leaves the Secure-only `CCI-400 Snoop Control Register S3` (`0xFD6E4000`) disabled by default. Setting `LPD_SLCR.LPD_APU` (`0xFF410040 = 0x3`) alone is insufficient for PL `S_AXI_HPC0_FPD` writes to snoop Cortex-A53 L1/L2 caches, so `hpc0_cci_wb_wr_*` hits `3,051.7 MB/s` peak bandwidth to DDR4 while stale A53 cache lines fail the readback coherency check (`NO-EL3-SNOOP`).
- **Architectural impact:** **`S_AXI_ACP_FPD`** bypasses the CCI-400 and injects coherent transactions directly into the Cortex-A53 SCU/L2 cache controller (`PASS`, `166 ns` E2E, `9 ns` CPU read) with **zero TF-A/FSBL modifications**. For `≥ 64 KB` streaming DMA under stock Ubuntu, prefer `S_AXI_HP0_FPD` + explicit `DC CIVAC` on disjoint DMA rings; only rely on `S_AXI_HPC0_FPD` coherency if your production `bl31`/FSBL explicitly sets `0xFD6E4000 = 0x3`.
