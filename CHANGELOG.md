# Changelog

All notable changes to **`mpsoc-arch-bench-kv260`** are documented in this file.
Format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [1.0.0] — 2026-12-24

### Added
- **Custom 200.000 MHz Vivado 2026.2 + Vitis HLS Bitstream (`xck26-sfvc784-2LV-c`):**
  - Timing-closed single design (`WNS = +0.008 ns`, `TNS = 0.000 ns`) integrating `HPM0/1 FPD`, `HPM0 LPD`, `S_AXI_ACP_FPD` (direct Cortex-A53 L2 push/pull), `S_AXI_HPC0_FPD`, `S_AXI_HP0_FPD`, `S_AXI_HP1_FPD` (Vitis HLS `k26c_hls_kernels`), `S_AXI_LPD` 128-bit DMA, Dual-Port IPC BRAM, `k26c_timebase_irq` 64-bit hardware counter, `ila_0`, and `vio_0`.
- **Out-of-Tree Linux Kernel Module (`hardware/driver/kv260_bench_kmod.c`):**
  - Exposes `/dev/kv260_bench` for contiguous DMA buffer allocation (`WB_CACHEABLE` / `NC_COHERENT`), explicit ARM64 `DC CIVAC` / `DC IVAC` cache maintenance, EL1 Hard-IRQ timing histogramming, and `cpuhp`-aware ARMv8 PMU enablement.
- **Dual Cortex-R5F Firmware (`firmware/r5f_baremetal/`, `firmware/r5f_deep/`):**
  - Split-mode `R5F_0` + `R5F_1` bare-metal, banked 0-push `nFIQ` vs. standard PL390 `IRQ`, OpenAMP RPMsg VirtIO RTT, `S_AXI_LPD` 128-bit DMA targets, and native **FreeRTOS V10.6.1** (`VFPv3-D16`, `1 kHz` tick).
  - Boot-time Lockstep `256 KB` Unified TCM firmware (`k26c_r5f_lockstep.elf`) and DT overlay (`k26c-r5f-lockstep.dtsi`, `xlnx,cluster-mode = <0>`).
- **10-Module Benchmark Suite (`benchmarks/01..10`):**
  - PS–PL datapaths, core scaling & OS models (`1C/2C/4C`, `SMP` / `Isol-RT` / `AMP` / `R5F`), L1/L2/DDR4 cache hierarchy & false sharing, dual-domain IRQ jitter & `ILA/VIO` proof, `C99..C23`/`C++11..C++23`/`NEON ASM` comparison, GCC/Clang compiler flag safety matrix, A53 vs. Vitis HLS Roofline break-even, frontend overhead (`PF0..PF3`), Dual-R5F deep dive, and series reliability (`All-Engines Torture`, `mlockall + 2 MB THP`, closed-loop turnaround, `INA260` `nJ/op`).
- **Full `N = 100` Silicon Statistical Campaign (`data/measured/20261224_k26c_stat_N100`):**
  - `100/100` clean headless (`PF0`) runs + `100/100` live-UI (`PF3`) runs with continuous `INA260` + `AMS` telemetry (`sysfs_telemetry.csv`).
- **Synchronized Live 3D Digital Twin Cockpit (`engine/` + `web/`):**
  - 1080p Arm Mali-400 MP2 DRM/KMS/OpenGL ES 2.0 cockpit paired with a zero-dependency Python HTTP/RFC-6455 WebSocket server (`:8080`) and offline Three.js Digital Twin over `K26cTelemetryShm v3` (`3,376` bytes).
- **Publication-Grade Evaluator & CI (`.github/workflows/ci.yml`):**
  - `analysis/evaluate_k26c.py` generates 12 English 200-DPI figures (`fig01`–`fig12`), `docs/FINAL_REPORT_K26C.md`, and `data/processed/statistical_summary_N100.{json,md}` strictly from real silicon data.
  - Automated CI validates `bash -n`, C-vs-Python `K26cTelemetryShm v3` ABI alignment, strict evaluator execution on all `N = 100` runs, and Markdown link integrity.

### Fixed
- Inverted Ubuntu `6.8.0-1036-xilinx` `xlnx,cluster-mode` mapping (`<1>` split / `<0>` lockstep) and reversed `remoteproc` indices by matching `/sys/class/remoteproc/*/name` strictly.
- ARM64 `O_SYNC` Device memory `memset`/`memcpy` `SIGBUS` (`DC ZVA`) via word-aligned `volatile uint32_t` helpers and moved `S_AXI_LPD` 16 KB DMA buffers clear of `R5F_0` stacks (`0xFFE2A000` / `0xFFEBA000`).
- Shared PL390 Group-0 persistence and 1-in-50 `GICD_ISACTIVER[122]` race on `remoteproc stop` via pre-stop `TB_IRQ_CTRL(1)=0` quiesce and R5F boot `GICD_ICACTIVER`/`ICPENDR`/`EOIR` drain.
- FreeRTOS V10.6.1 tick startup starvation and `q_task` 100 ms timeout deadlock.
- `M10` `SCHED_OTHER` torture thread isolation and `HLS_MODE = 1` streaming Roofline energy/throughput measurement.
- Bitmap font glyph substitution for `σ` in the 1080p Mali-400 HDMI HUD (`MEAN+-SD/MAX`).
- Documented `S_AXI_HPC0_FPD` `NO-EL3-SNOOP` finding on stock Ubuntu 24.04 ATF (`CCI-400 S3 @ 0xFD6E4000`) vs. direct-L2 `S_AXI_ACP_FPD` coherency.
