<div align="center">

# Kria KV260 → K26C · 6-Core Silicon Benchmark, Latency & Architecture Evaluation Suite

**Empirical, silicon-verified performance, tail-latency, determinism, and thermal evaluation of AMD/Xilinx Zynq UltraScale+ MPSoC (`4× Cortex-A53` + `2× Cortex-R5F` + `200 MHz` PL + Vitis HLS) across `N = 100` independent hardware runs.**

[![Hardware](https://img.shields.io/badge/Hardware-Kria%20KV260%20%E2%86%92%20K26C-00A8E8?style=flat-square&logo=amd)](hardware/package/)
[![SoC](https://img.shields.io/badge/SoC-Zynq%20UltraScale%2B%20xck26-22D3EE?style=flat-square)](docs/FINAL_REPORT_K26C.md)
[![Runs](https://img.shields.io/badge/Silicon%20Runs-N%20%3D%20100%20%28PF0%20%2B%20PF3%29-10B981?style=flat-square)](data/processed/statistical_summary_N100.md)
[![RTOS](https://img.shields.io/badge/R5F%20RTOS-FreeRTOS%20V10.6.1%20%2B%20Bare--Metal-A78BFA?style=flat-square)](firmware/r5f_deep/)
[![Display](https://img.shields.io/badge/Live%20UI-Mali--400%201080p%20%2B%20Three.js-F59E0B?style=flat-square)](engine/)
[![CI](https://img.shields.io/github/actions/workflow/status/nlahoua/mpsoc-arch-bench-kv260/ci.yml?branch=main&style=flat-square&label=CI)](https://github.com/nlahoua/mpsoc-arch-bench-kv260/actions/workflows/ci.yml)
[![License](https://img.shields.io/badge/License-PolyForm%20Noncommercial%201.0.0%20%2F%20GPL--2.0--only-64748B?style=flat-square)](LICENSE)

</div>

> **Philosophy — *Expose complexity instead of hiding it.***  
> Every latency spike, cache miss, Linux page-fault trap, PL390 active-interrupt race, `O_SYNC` `DC ZVA` fault, and `1080p` HDMI frame in this repository comes from **real KV260 silicon** — never synthetic estimates or cherry-picked single runs.

<p align="center">
  <img src="docs/media/k26c_cockpit_showcase.gif" alt="Kria KV260 6-Core Live 3D Benchmark Cockpit (1080p Mali-400 + N=100 Telemetry)" width="960" />
</p>

## Live 1080p HDMI Showcase Gallery (Arm Mali-400 MP2 DRM/KMS/GLES 2.0)

| Dual-R5F Split & PS–PL (`M01`) | `ACP` / `HPC0` / `HP0` & Vitis HLS (`M07`) | `R5F_0` FreeRTOS V10.6.1 + `R5F_1` (`M09`) | `N = 100` Complete (`10/10` + Drift) |
| :---: | :---: | :---: | :---: |
| ![Dual-R5F Split](docs/media/01_cockpit_dual_r5f_split.png) | ![ACP HPC HLS](docs/media/02_cockpit_acp_hpc_dma.png) | ![FreeRTOS V10.6.1](docs/media/03_cockpit_r5f_freertos_lockstep.png) | ![N=100 Complete](docs/media/04_cockpit_n100_stats_done.png) |

---

## Executive `N = 100` Silicon & Statistical Audit (`t_0.975,99 = 1.984`)

Measured on real **AMD/Xilinx Kria KV260** (`xck26-sfvc784-2LV-c`, Ubuntu `24.04`, kernel `6.8.0-1036-xilinx`, Vivado `2026.2` bitstream @ `200.000 MHz`, `WNS = +0.008 ns`, `TNS = 0.000 ns`). Full 46-metric table: [`data/processed/statistical_summary_N100.md`](data/processed/statistical_summary_N100.md).

| Metric | Domain / Path | Mean (µ) | ± SD (σ) | ± 95% CI | CV [%] | Worst-of-100 Max | Verdict |
|---|---|---:|---:|---:|---:|---:|---|
| `ACP 64B Push` (E2E L2-warm) | PL → `S_AXI_ACP_FPD` → L2 | **165.99 ns** | 0.37 ns | 0.07 ns | **0.23%** | 166.33 ns | Deterministic |
| `CPU L2 Read` after ACP | A53 ← L2 Cache | **8.99 ns** | 0.00 ns | 0.00 ns | **0.00%** | 8.99 ns | Zero-DDR hit |
| `HPM0 FPD` MMIO RD32 | A53 → AXI-Lite PL | **146.10 ns** | 0.00 ns | 0.00 ns | **0.00%** | 146.10 ns | Deterministic |
| `HP0` / `HPC0` 16 MB HW Peak | PL DMA ↔ DDR4 / CCI-400 | **3,051.68 MB/s** | 0.00 | 0.00 | **0.00%** | 3,051.69 MB/s | Line-rate |
| `S_AXI_LPD` 128b → OCM / BTCM0 | PL → RPU LPD | **2,966 / 1,192 MB/s** | 0.29 / 0.05 | 0.06 / 0.01 | **0.01%** | 2,966.8 MB/s | Deterministic |
| `R5F_0` Banked **0-Push FIQ** | PL390 Group-0 `nFIQ` | **221.12 ns** | 0.55 ns | 0.11 ns | **0.25%** | 221.80 ns | **Hard-RT best** |
| `R5F_0` Tight LPD Poll | `TB_IRQ_COUNT(1)` @ `0x0A0` | **243.37 ns** | 2.70 ns | 0.54 ns | **1.11%** | 247.80 ns | Hard-RT |
| `R5F_0` Std PL390 IRQ (Quiet / Torture) | `GIC SPI 122` (`100 kHz`) | **340.00 ns** | 0.00 ns | 0.00 ns | **0.00%** | **355 / 375 ns** | **Immune to torture** |
| `R5F_0` FreeRTOS V10.6.1 `taskYIELD` | VFPv3-D16 context switch | **633.17 ns** | 0.11 ns | 0.02 ns | **0.02%** | 633.80 ns | Deterministic |
| `R5F_0` FreeRTOS V10.6.1 `ISR→Queue` | `20 kHz` PL IRQ → Task | **1,646.25 ns** | 0.28 ns | 0.05 ns | **0.02%** | 1,648.00 ns | Deterministic |
| `OpenAMP` RPMsg VirtIO RTT | OCM vring + PL Doorbell | **4.25 µs** | 0.00 µs | 0.00 µs | **0.00%** | 4.25 µs | Deterministic |
| `A53` EL1 Hard-IRQ **PF0** (Max tail) | Linux `SCHED_FIFO` `100 kHz` | **15.24 µs** | 24.09 µs | 4.78 µs | **158.07%** | **95.60 µs** | OS tail-bound |
| `A53` EL1 Hard-IRQ **PF3** Live UI (Max) | HDMI+Web pinned `cpu0-1` | **37.85 µs** | 31.58 µs | 6.27 µs | **83.44%** | **287.50 µs** | UI jitter penalty |
| `Demand-Paged` vs `mlockall + 2MB THP` | Minor page-fault trap (Max) | **165.9 → 17.1 µs** | 10.8 / 8.2 µs | 2.1 / 1.6 µs | 6.5 / 48.2% | 209.0 → 36.5 µs | **9.7× tighter** |
| `Vitis HLS HP1` vs `A53 1C NEON` | Roofline `64` stages (`Mode 1`) | **1.98 vs 0.98 GOPS** | 0.23 / 0.00 | 0.04 / 0.00 | 11.4 / 0.1% | **2.48 vs 4.92 nJ/op** | **2.0× faster & cooler** |
| SOM Power & PL Die Thermal Span | `INA260` + `AMS` (~33 min) | **4.82 W** | 0.02 W | 0.00 W | **0.42%** | **+1.7 °C PL span** | **0 throttles** |

---

## Where the Architecture Differences Actually Lie (`N = 100` Distribution Plots)

### 11 · Master 4-Panel Violin + Box-Whisker + `µ ± σ` + Worst-of-100 Comparison
![fig11 Architecture Differences Box Violin](docs/assets/fig11_n100_architecture_differences_box_violin.png)

### 12 · Repeatability (`CV%`), Run `1..100` Drift & Full-Campaign Power/Thermal Timeline
![fig12 Repeatability CV and Drift](docs/assets/fig12_n100_repeatability_cv_and_drift.png)

---

## System Architecture (All 6 Cores + 8 AXI Ports in One Bitstream)

```mermaid
flowchart LR
    subgraph PS["Zynq UltraScale+ PS (Ubuntu 24.04 · 6.8.0-1036-xilinx)"]
        A01["A53-0 / A53-1\nSMP · HDMI Mali-400\nWebserver :8080"]
        A23["A53-2 / A53-3\nISOL-RT (SCHED_FIFO)\nEL1 Hard-IRQ · AMP"]
        L2["1 MB Shared L2\n+ CCI-400"]
        DDR["4 GB DDR4\n(WB / NC / CMA)"]
        R0["R5F_0 (381 MHz)\n64K ATCM + 64K BTCM\nBare-Metal / FreeRTOS V10.6.1"]
        R1["R5F_1 (381 MHz)\n64K ATCM + 64K BTCM\nLPD / OCM Contention"]
        A01 --- L2
        A23 --- L2
        L2 --- DDR
    end
    subgraph PL["PL Fabric @ 200.000 MHz (xck26 · WNS +0.008 ns)"]
        TB["k26c_timebase_irq\n64b Timebase · 3x Hist\nPL Doorbell · ILA / VIO"]
        BRAM["16 KB Dual-Port\nIPC BRAM"]
        ACP["ACP 128b Push\n(0xA002_0000)"]
        DMA["HPC0 / HP0 / S_AXI_LPD\n128b DMA Engines"]
        HLS["Vitis HLS HP1\n(k26c_hls_kernels)"]
    end
    A23 -- "HPM0/1 FPD" --> TB
    ACP -- "S_AXI_ACP_FPD (Direct L2)" --> L2
    DMA -- "S_AXI_HPC0_FPD" --> L2
    DMA -- "S_AXI_HP0_FPD" --> DDR
    HLS -- "S_AXI_HP1_FPD" --> DDR
    R0 -- "HPM0_LPD" --> TB
    R0 -- "DP-BRAM" --> BRAM
    R1 -- "HPM0_LPD / OCM" --> TB
    DMA -- "S_AXI_LPD 128b" --> R0
    TB -- "SPI 89 (EL1)" --> A23
    TB -- "SPI 90 / GIC 122" --> R0
```

---

## Complete Evaluation Gallery (`Modules 01–10`)

Full silicon engineering & statistical report: [`docs/FINAL_REPORT_K26C.md`](docs/FINAL_REPORT_K26C.md).

| Module | Plot |
|---|---|
| **01 · PS–PL Datapaths** (`HPM0/1` vs `ACP` vs `HPC0` vs `HP0`) | ![fig01](docs/assets/fig01_ps_pl_ppm_tail_and_throughput.png) |
| **02 · Core Scaling & OS** (`1C/2C/4C` × `SMP` / `Isol-RT` / `AMP` / `R5F`) | ![fig02](docs/assets/fig02_cores_os_amp_r5f_scaling.png) |
| **03 · Cache Hierarchy & L2 Contention** (`L1`/`L2`/`DDR`, False Sharing) | ![fig03](docs/assets/fig03_cache_workingset_contention.png) |
| **04 · Dual-Domain IRQ Jitter & Traps** (`100 kHz`, Pause, Net-Flood, `ILA/VIO`) | ![fig04](docs/assets/fig04_irq_jitter_traps_and_ila.png) |
| **05 · Language Standards** (`C99..C23`, `C++11..C++23`, `NEON ASM`) | ![fig05](docs/assets/fig05_lang_standards_c_cpp_asm.png) |
| **06 · Compiler Flags & Safety** (`GCC`/`Clang`, `-O0..-Ofast`, IEEE-754) | ![fig06](docs/assets/fig06_compiler_flags_and_safety.png) |
| **07 · Partitioning & Break-Even** (`A53` vs `ACP` vs `R5F` vs `Vitis HLS`) | ![fig07](docs/assets/fig07_roofline_and_breakeven.png) |
| **08 · Frontend Overhead** (`PF0` Clean vs `PF1` Web vs `PF2` SMP vs `PF3` Isol) | ![fig08](docs/assets/fig08_frontend_overhead_impact.png) |
| **09 · Dual-R5F Deep Dive & FreeRTOS V10.6.1** (FIQ, ECC, OpenAMP, LPD DMA) | ![fig09](docs/assets/fig09_r5f_deep_dive_configs.png) |
| **10 · Series Reliability & Torture** (Mixed-Crit, `mlockall/THP`, Closed-Loop, `nJ/op`) | ![fig10](docs/assets/fig10_series_reliability_torture_closedloop.png) |

---

## What Was Hard (Real Bring-Up Battles Won)

Full technical notes: [`docs/LESSONS_LEARNED.md`](docs/LESSONS_LEARNED.md).

1. **Linux `6.8.0-1036-xilinx` `xlnx,cluster-mode` inversion & reversed `remoteproc` indices:** Unlike legacy 5.x docs, Ubuntu `6.8` maps `<0>` → `lockstep` and `<1>` → `split`, while configfs overlays invert `remoteproc0` (`r5f_1`) vs `remoteproc1` (`r5f_0`). Solved by `xlnx,cluster-mode = <1>` and strict `/sys/class/remoteproc/*/name` matching across all scripts, C tools, HDMI engine, and web backend.
2. **1-in-50 PL390 `GICD_ISACTIVER[122]` race on `remoteproc stop`:** At Run `50/100` (~`150` restarts), halting FreeRTOS mid-1-kHz-tick-ISR left `SPI 122` active inside the shared PL390 GIC (which CPU reset does not clear). Solved permanently with host pre-stop `TB_IRQ_CTRL(1)=0` quiesce + R5F boot `GICD_ICACTIVER`/`ICPENDR`/`EOIR` drain (unstuck live without reboot!).
3. **ARM64 `O_SYNC` `memset()` `SIGBUS` & R5F BTCM stack overlap:** Glibc `memset()`/`memcpy()` emits `DC ZVA` on `O_SYNC` OCM Device memory (`SIGBUS`), and `S_AXI_LPD` 16 KB DMA writes at `0xFFE24000` overwrote `R5F_0`'s stack. Replaced with word-aligned `volatile uint32_t` helpers and moved DMA scratch buffers to the free `20 KB` BTCM window `0xFFE2A000` / `0xFFEBA000`.
4. **Shared PL390 Group-0 persistence & FreeRTOS tick startup:** On ZynqMP R5F PL390, **both** IRQ and FIQ must stay in Group 0 (`ICDISR=0`), switched solely via `GICC_CTLR.FIQEn` (`0x09` vs `0x01`). FreeRTOS `vTaskHigh` (prio 4) previously starved `vTaskCtrl` (prio 2) before the 1 kHz PL tick began, and `q_task`'s `100 ms` timeout deadlocked `sm==2` when `g_isr_mode` flipped early.
5. **Real-world `HLS_MODE = 1` & `SCHED_OTHER` torture isolation:** Catching `HLS_MODE=0` (1-beat scalar) vs `HLS_MODE=1` (streaming `HP1` Roofline) prevented a bogus `23 TOPS` readout and revealed the true **`1.98 GOPS / 2.48 nJ/op`** vs **`0.98 GOPS / 4.92 nJ/op`** silicon win.
6. **`S_AXI_ACP_FPD` vs. `S_AXI_HPC0_FPD` coherency on stock Ubuntu 24.04 ATF:** Stock `bl31` leaves Secure-only `CCI-400 S3` (`0xFD6E4000`) disabled, so `HPC0` writes bypass A53 snoop filters (`NO-EL3-SNOOP`), while `ACP` routes directly into the A53 SCU/L2 cache controller (`PASS`, `166 ns` E2E, `9 ns` read) with zero TF-A patches.

---

## Quickstart (Reproduce on Your KV260 / K26C)

```bash
# 1. Install PL bitstream overlay (200 MHz), kernel module, and Dual-R5F Split DTBO (once per boot)
bash hardware/package/install_on_kv260.sh hardware/package

# 2. Build C/C++ benchmark suite (Modules 01-10) & isolated Mali-400 HDMI engine
cmake -B build && cmake --build build -j4
make -C engine PLATFORM=mali

# 3. Run the N=100 statistical campaign (PF0 clean headless + PF3 live UI)
bash os/scripts/run_statistical_campaign.sh --runs 100 --out data/measured/20261224_k26c_stat_N100

# 4. Launch Live 3D Cockpit (1080p HDMI + Three.js Webserver :8080, isolated to cpu0-1)
bash os/scripts/start_live_ui.sh

# 5. Regenerate all 12 publication-grade 200-DPI figures + report (strict check)
python3 analysis/evaluate_k26c.py --input data/measured/20261224_k26c_stat_N100 --strict
python3 tools/check_links.py
```

## Repository Structure

```text
mpsoc-arch-bench-kv260/
├── analysis/          # evaluate_k26c.py (12 200-DPI plots, N=100 stats & report), logger.py
├── benchmarks/        # Modules 01..10 (C/C++/NEON/ASM, OS/AMP, cache, IRQ, HLS, torture)
├── data/
│   ├── measured/      # Raw KV260 silicon JSON/CSV captures (N=100 PF0+PF3 + baseline + ILA)
│   └── processed/     # Aggregated statistical_summary_N100.{json,md}
├── docs/
│   ├── assets/        # fig01..fig12 (200 DPI) + Vivado/HLS reports
│   ├── media/         # 1080p Mali-400 HDMI screenshots & animated showcase GIF
│   ├── FINAL_REPORT_K26C.md
│   └── LESSONS_LEARNED.md
├── engine/            # 1080p Arm Mali-400 MP2 DRM/KMS/OpenGL ES 2.0 3D Digital Twin
├── firmware/          # Dual Cortex-R5F Bare-Metal, FreeRTOS V10.6.1, OpenAMP & Lockstep
├── hardware/          # Vivado 2026.2 HDL/TCL, Vitis HLS kernels, kmod & DT overlays
├── os/scripts/        # Core isolation, PF0/PF3 runners & N=100 statistical harness
├── tools/             # SHM controller, stats updater, link checker & net/GIC flooder
├── web/               # Zero-dependency HTTP/WebSocket server + offline Three.js cockpit
├── CHANGELOG.md
├── CONTRIBUTING.md
└── LICENSE
```

## Documentation & Governance
- Full engineering report: [`docs/FINAL_REPORT_K26C.md`](docs/FINAL_REPORT_K26C.md)
- Multi-run statistical table (`N = 100`): [`data/processed/statistical_summary_N100.md`](data/processed/statistical_summary_N100.md)
- Silicon bring-up notes (12 lessons): [`docs/LESSONS_LEARNED.md`](docs/LESSONS_LEARNED.md)
- Release history: [`CHANGELOG.md`](CHANGELOG.md) · Contribution & KV260 safety guide: [`CONTRIBUTING.md`](CONTRIBUTING.md)

## Honest Scope & Constraints
- **Tested Hardware:** Single **Kria KV260** (`xck26-sfvc784-2LV-c`) running Ubuntu `24.04` (`6.8.0-1036-xilinx`); commercial **K26C** SOM shares the identical die, with series carrier thermals and enclosures requiring final validation.
- **Lockstep 256 KB Unified TCM (`M09C`):** Firmware (`k26c_r5f_lockstep.elf`) and DT overlay (`k26c-r5f-lockstep.dtsi`, `xlnx,cluster-mode = <0>`) are built and ready; runtime configfs overlay removal is intentionally **disabled by default** for crash safety (boot-time DTB switch recommended for production Lockstep testing).
- **Power/Thermal Scope:** `INA260` measures total SOM rail power; `AMS` reports LPD/FPD/PL die temperatures. Active heatsink cooling kept `ΔT_PL = +1.7 °C` over the ~33-minute campaign.

## License
Userspace benchmarks, HDL/TCL, firmware, UI, and analysis are licensed under the [**PolyForm Noncommercial License 1.0.0**](LICENSE) (`PolyForm-Noncommercial-1.0.0`; see [`NOTICE`](NOTICE)); the out-of-tree Linux kernel module (`hardware/driver/kv260_bench_kmod.c`) is licensed separately under [**`GPL-2.0-only`**](hardware/driver/kv260_bench_kmod.c) (`GPL-2.0 WITH Linux-syscall-note` in [`kv260_bench_kmod.h`](hardware/driver/kv260_bench_kmod.h)).

Reading, academic study, and personal noncommercial research are permitted, plus a 30-day internal non-production technical evaluation for prospective employers and clients (see [`NOTICE`](NOTICE)). Any commercial use, production deployment, or commercial product/service integration requires a separate commercial license — inquiries via [@nlahoua](https://github.com/nlahoua).
