# Kria KV260 / K26C — Empirical Architecture, Tail-Latency & Production Evaluation Report

> Automatically generated from real KV260 silicon measurements (`analysis/evaluate_k26c.py`, **0% synthetic values**).

## 1. Executive Summary, FPGA Build & HLS Resources

- **Measurement directory:** `data/measured/20261224_k26c_stat_N100/run_001`
- **Generated 200-DPI figures:** 12 / 12
- **Calibrated clocks:** Cortex-A53 APU = `1.3347 GHz`, PL fabric `clk_pl_0` = `200.000 MHz` (`5.000 ns/cycle`)
- **Vivado 2026.2 timing closure:** `WNS = 0.008 ns`, `TNS = 0.000 ns` (failing endpoints: `0` / `118202`), `clk_pl_0 = 200.000 MHz` ([k26c_timing_summary.rpt](assets/reports/k26c_timing_summary.rpt))

### Vivado PL Resource Utilization (`xck26-sfvc784-2LV-c`)

| Resource | Used | Available | Utilization |
|---|---:|---:|---:|
| CLB LUTs | 26133 | 117120 | 22.31 % |
| CLB Registers | 45866 | 234240 | 19.58 % |
| CARRY8 | 771 | 14640 | 5.27 % |
| Block RAM Tile | 19.5 | 144 | 13.54 % |
| URAM | 0 | 64 | 0.00 % |
| DSPs | 40 | 1248 | 3.21 % |

Source: [k26c_utilization.rpt](assets/reports/k26c_utilization.rpt)

### Vitis HLS 2026.2 Kernel (`k26c_hls_kernels`)

| Metric | Value |
|---|---:|
| Target clock period / Estimated | `4.00 ns` / `2.920 ns` (`Fmax ≈ 342.5 MHz`) |
| LUT / FF | `8252` / `8866` |
| BRAM_18K / DSP / URAM | `32` / `40` / `0` |

Source: [k26c_hls_kernels_csynth.rpt](assets/reports/k26c_hls_kernels_csynth.rpt)

## 2. Module 01 — PS–PL Datapath Architecture (`HPM0/1`, `ACP`, `HPC0`, `HP0`, `R5F LPD`)

| Datapath | n | Min | p50 | p99 | p99.9 | p99.999 (10 PPM) | Max | Throughput [MB/s] | Status |
|---|---:|---:|---:|---:|---:|---:|---:|---:|:---:|
| `hpm0_fpd_mmio_rd32` | 10000 | 143.1 ns | 146.1 ns | 147.6 ns | 166.3 ns | 27.78 µs | 29.12 µs | 25.3 | PASS |
| `hpm0_fpd_mmio_wr32` | 10000 | 156.6 ns | 158.1 ns | 205.3 ns | 549.2 ns | 20.73 µs | 22.69 µs | 23.4 | PASS |
| `hpm1_fpd_neon_rd64b` | 10000 | 343.1 ns | 345.4 ns | 355.1 ns | 400.1 ns | 29.59 µs | 31.39 µs | 172.8 | PASS |
| `hpm0_ipc_bram_rd32` | 10000 | 146.8 ns | 147.6 ns | 152.8 ns | 182.8 ns | 46.49 µs | 49.58 µs | 24.6 | PASS |
| `hpm1_fpd_wc_burst_wr64b` | 10000 | 2028.2 ns | 2031.2 ns | 2055.9 ns | 10.94 µs | 26.96 µs | 27.29 µs | 1899.2 | PASS |
| `hpm1_fpd_wc_burst_rd64b` | 10000 | 15.04 µs | 15.04 µs | 22.72 µs | 26.36 µs | 80.37 µs | 83.61 µs | 257.1 | PASS |
| `cpu_read_wb_l2_hit` | 10000 | 10.5 ns | 10.5 ns | 24.0 ns | 162.6 ns | 430.7 ns | 439.1 ns | — | PASS |
| `cpu_read_nc_uncached` | 10000 | 107.9 ns | 110.1 ns | 456.3 ns | 516.2 ns | 12.08 µs | 13.35 µs | — | PASS |
| `acp_push_16B_e2e_l2warm` | 10000 | 150.6 ns | 155.1 ns | 157.3 ns | 164.8 ns | 10.60 µs | 11.76 µs | 97.9 | PASS |
| `acp_push_16B_pl_aw_to_b` | 10000 | 45.0 ns | 45.0 ns | 45.0 ns | 45.0 ns | 49.5 ns | 50.0 ns | 339.1 | PASS |
| `acp_push_16B_cpu_l2_read` | 10000 | 9.0 ns | 9.0 ns | 9.0 ns | 10.5 ns | 303.7 ns | 319.2 ns | — | PASS |
| `acp_push_64B_e2e_l2warm` | 10000 | 162.6 ns | 166.3 ns | 169.3 ns | 170.1 ns | 11.50 µs | 11.74 µs | 363.1 | PASS |
| `acp_push_64B_pl_aw_to_b` | 10000 | 60.0 ns | 60.0 ns | 60.0 ns | 60.0 ns | 83.0 ns | 85.0 ns | 1017.2 | PASS |
| `acp_push_64B_cpu_l2_read` | 10000 | 9.0 ns | 9.0 ns | 9.0 ns | 10.5 ns | 10.5 ns | 10.5 ns | — | PASS |
| `acp_wr_bw_64B` | 1 | 70.0 ns | 70.0 ns | 70.0 ns | 70.0 ns | 70.0 ns | 70.0 ns | 871.9 | PASS |
| `acp_rd_bw_64B` | 1 | 85.0 ns | 85.0 ns | 85.0 ns | 85.0 ns | 85.0 ns | 85.0 ns | 718.1 | PASS |
| `acp_wr_bw_4096B` | 1 | 2180.0 ns | 2180.0 ns | 2180.0 ns | 2180.0 ns | 2180.0 ns | 2180.0 ns | 1791.9 | PASS |
| `acp_rd_bw_4096B` | 1 | 1320.0 ns | 1320.0 ns | 1320.0 ns | 1320.0 ns | 1320.0 ns | 1320.0 ns | 2959.3 | PASS |
| `acp_wr_bw_65536B` | 1 | 28.82 µs | 28.82 µs | 28.82 µs | 28.82 µs | 28.82 µs | 28.82 µs | 2169.0 | PASS |
| `acp_rd_bw_65536B` | 1 | 20.61 µs | 20.61 µs | 20.61 µs | 20.61 µs | 20.61 µs | 20.61 µs | 3031.8 | PASS |
| `acp_wr_bw_1048576B` | 1 | 600.62 µs | 600.62 µs | 600.62 µs | 600.62 µs | 600.62 µs | 600.62 µs | 1665.0 | PASS |
| `acp_rd_bw_1048576B` | 1 | 1162.86 µs | 1162.86 µs | 1162.86 µs | 1162.86 µs | 1162.86 µs | 1162.86 µs | 860.0 | PASS |
| `hpc0_cci_wb_wr_65536B` | 20 | 20.90 µs | 20.91 µs | 20.95 µs | 20.95 µs | 20.95 µs | 20.95 µs | 2988.8 | NO-EL3-SNOOP* |
| `hpc0_cci_wb_wr_1048576B` | 4 | 328.18 µs | 328.19 µs | 328.25 µs | 328.25 µs | 328.25 µs | 328.25 µs | 3046.9 | NO-EL3-SNOOP* |
| `hpc0_cci_wb_wr_16777216B` | 2 | 5243.45 µs | 5243.47 µs | 5243.49 µs | 5243.49 µs | 5243.49 µs | 5243.49 µs | 3051.4 | NO-EL3-SNOOP* |
| `hpc0_cci_wb_hw_wr_16777216B` | 1 | 5243.02 µs | 5243.02 µs | 5243.02 µs | 5243.02 µs | 5243.02 µs | 5243.02 µs | 3051.7 | NO-EL3-SNOOP* |
| `hpc0_cci_wb_hw_rd_16777216B` | 1 | 5249.31 µs | 5249.31 µs | 5249.31 µs | 5249.31 µs | 5249.31 µs | 5249.31 µs | 3048.0 | PASS |
| `hp0_nc_noflush_wr_1048576B` | 4 | 328.27 µs | 328.30 µs | 328.34 µs | 328.34 µs | 328.34 µs | 328.34 µs | 3045.9 | PASS |
| `hp0_nc_noflush_wr_16777216B` | 2 | 5243.50 µs | 5243.52 µs | 5243.54 µs | 5243.54 µs | 5243.54 µs | 5243.54 µs | 3051.4 | PASS |
| `hp0_nc_noflush_hw_wr_16777216B` | 1 | 5243.01 µs | 5243.01 µs | 5243.01 µs | 5243.01 µs | 5243.01 µs | 5243.01 µs | 3051.7 | PASS |
| `hp0_nc_noflush_hw_rd_16777216B` | 1 | 5243.66 µs | 5243.66 µs | 5243.66 µs | 5243.66 µs | 5243.66 µs | 5243.66 µs | 3051.3 | PASS |
| `hp0_wb_swflush_wr_65536B` | 20 | 28.22 µs | 28.25 µs | 29.94 µs | 30.13 µs | 30.15 µs | 30.15 µs | 2201.3 | PASS |
| `hp0_wb_swflush_wr_1048576B` | 4 | 427.93 µs | 428.27 µs | 437.30 µs | 437.55 µs | 437.57 µs | 437.57 µs | 2322.8 | PASS |
| `hp0_wb_swflush_wr_16777216B` | 2 | 6846.03 µs | 6846.38 µs | 6846.73 µs | 6846.74 µs | 6846.74 µs | 6846.74 µs | 2337.0 | PASS |
| `r5f_hpm0_lpd_mmio_rd32` | 2000 | 246.7 ns | 293.9 ns | 314.9 ns | 314.9 ns | — | 475.0 ns | — | PASS |
| `r5f_ipc_bram_rd32` | 2000 | 186.3 ns | 188.9 ns | — | — | — | 251.9 ns | — | PASS |
| `r5f_ddr4_rd32` | 2000 | 144.3 ns | 157.5 ns | 409.4 ns | 556.3 ns | — | 579.9 ns | — | PASS |

> **\*ZynqMP Coherency Finding (`NO-EL3-SNOOP` on `S_AXI_HPC0_FPD`):** Under stock Canonical Ubuntu `24.04` ARM Trusted Firmware (`bl31`), the Secure-only `CCI-400 Snoop Control Register S3` (`0xFD6E4000`) is disabled by default. Therefore `S_AXI_HPC0_FPD` DMA writes bypass A53 L1/L2 snoop filters straight to DDR4 behind valid cache lines (`coh_ok=0`) unless custom EL3 TF-A/FSBL enables `S3`, even though pure PL bandwidth reaches `3,051.7 MB/s` (`hpc0_cci_wb_hw_rd_16777216B` = `PASS`). In contrast, **`S_AXI_ACP_FPD` routes directly into the Cortex-A53 SCU/L2 cache controller (`PASS`, 100% hardware-coherent with zero TF-A modifications)**.

![fig01_ps_pl_ppm_tail_and_throughput.png](assets/fig01_ps_pl_ppm_tail_and_throughput.png)

## 3. Module 02 — Core Scaling (1C/2C/4C) & Execution Models (SMP / Isol-RT / EL1-AMP / R5F)

| Mode | Benchmark | Cores | Throughput | p50 | p99.9 | Max |
|---|---|---:|---:|---:|---:|---:|
| SMP (Affinity) | `linux_smp_cfs` | 1 | 26.46 M/s | 733.2 ns | 743.7 ns | 77.14 µs |
| SMP (Affinity) | `isol_rt_fifo` | 1 | 26.58 M/s | 733.2 ns | 743.7 ns | 23.37 µs |
| SMP (Affinity) | `linux_smp_cfs` | 2 | 52.96 M/s | 733.2 ns | 743.7 ns | 74.12 µs |
| SMP (Affinity) | `isol_rt_fifo` | 2 | 53.15 M/s | 733.2 ns | 743.7 ns | 25.40 µs |
| SMP (Affinity) | `linux_smp_cfs` | 4 | 105.56 M/s | 733.2 ns | 743.7 ns | 107.76 µs |
| SMP (Affinity) | `isol_rt_fifo` | 4 | 106.36 M/s | 733.2 ns | 743.7 ns | 13.71 µs |
| SMP (Affinity) | `amp_el1_lockdown_compute` | 1 | 27.73 M/s | 18.7 ns | 18.7 ns | 463.3 ns |
| SMP (Affinity) | `amp_el1_lockdown_acp_l2` | 1 | 2.76 M/s | 327.6 ns | 725.0 ns | 818.7 ns |
| SMP (Affinity) | `r5f_baremetal_tcm_k1` | 1 | 9.29 M/s | 107.6 ns | 107.6 ns | 107.6 ns |
| RT Isol (cpu2–3) | `linux_smp_cfs` | 1 | 26.33 M/s | 732.7 ns | 743.2 ns | 41.62 µs |
| RT Isol (cpu2–3) | `isol_rt_fifo` | 1 | 26.56 M/s | 732.7 ns | 743.2 ns | 13.39 µs |
| RT Isol (cpu2–3) | `linux_smp_cfs` | 2 | 40.16 M/s | 732.7 ns | 743.2 ns | 4025.26 µs |
| RT Isol (cpu2–3) | `isol_rt_fifo` | 2 | 52.95 M/s | 732.7 ns | 743.2 ns | 13.02 µs |
| RT Isol (cpu2–3) | `linux_smp_cfs` | 4 | 105.64 M/s | 732.7 ns | 743.2 ns | 27.59 µs |
| RT Isol (cpu2–3) | `isol_rt_fifo` | 4 | 106.18 M/s | 732.7 ns | 743.2 ns | 8960.8 ns |
| RT Isol (cpu2–3) | `amp_el1_lockdown_compute` | 1 | 27.70 M/s | 18.7 ns | 18.7 ns | 146.8 ns |
| RT Isol (cpu2–3) | `amp_el1_lockdown_acp_l2` | 1 | 2.83 M/s | 328.2 ns | 559.8 ns | 883.3 ns |
| RT Isol (cpu2–3) | `r5f_baremetal_tcm_k1` | 1 | 9.29 M/s | 107.6 ns | 107.6 ns | 107.6 ns |
| Hotplug 1C | `linux_smp_cfs` | 1 | 26.24 M/s | 733.2 ns | 743.7 ns | 154.48 µs |
| Hotplug 1C | `isol_rt_fifo` | 1 | 26.56 M/s | 733.2 ns | 743.7 ns | 29.95 µs |
| Hotplug 1C | `amp_el1_lockdown_compute` | 1 | 27.73 M/s | 18.7 ns | 18.7 ns | 114.7 ns |
| Hotplug 1C | `amp_el1_lockdown_acp_l2` | 1 | 2.76 M/s | 327.6 ns | 744.5 ns | 809.7 ns |
| Hotplug 1C | `r5f_baremetal_tcm_k1` | 1 | 9.29 M/s | 107.6 ns | 107.6 ns | 107.6 ns |
| Hotplug 2C | `linux_smp_cfs` | 1 | 26.42 M/s | 733.2 ns | 743.7 ns | 70.78 µs |
| Hotplug 2C | `isol_rt_fifo` | 1 | 26.52 M/s | 733.2 ns | 743.7 ns | 38.46 µs |
| Hotplug 2C | `linux_smp_cfs` | 2 | 52.97 M/s | 733.2 ns | 743.7 ns | 34.79 µs |
| Hotplug 2C | `isol_rt_fifo` | 2 | 53.11 M/s | 733.2 ns | 743.7 ns | 24.26 µs |
| Hotplug 2C | `amp_el1_lockdown_compute` | 1 | 27.73 M/s | 18.7 ns | 18.7 ns | 146.9 ns |
| Hotplug 2C | `amp_el1_lockdown_acp_l2` | 1 | 2.76 M/s | 327.6 ns | 749.7 ns | 859.9 ns |
| Hotplug 2C | `r5f_baremetal_tcm_k1` | 1 | 9.29 M/s | 107.6 ns | 107.6 ns | 107.6 ns |

![fig02_cores_os_amp_r5f_scaling.png](assets/fig02_cores_os_amp_r5f_scaling.png)

## 4. Module 03 — Cache Hierarchy (L1/L2/DDR4), ACP Contention & False Sharing

| Working Set | Random Chase [ns/acc] | Seq Stream [ns/acc] | SW Prefetch [ns/acc] | Hierarchy Level |
|---:|---:|---:|---:|---|
| 4 KB | 2.25 | 3.86 | 5.25 | L1 (32 KB) |
| 16 KB | 2.25 | 3.76 | 5.82 | L1 (32 KB) |
| 32 KB | 6.79 | 4.94 | 5.50 | L1 (32 KB) |
| 64 KB | 10.72 | 6.08 | 5.81 | L2 (1 MB) |
| 256 KB | 12.79 | 6.38 | 7.06 | L2 (1 MB) |
| 512 KB | 14.43 | 10.70 | 6.79 | L2 (1 MB) |
| 1024 KB | 66.38 | 20.88 | 9.30 | L2 (1 MB) |
| 2048 KB | 142.33 | 24.78 | 12.82 | DDR4 Spill |
| 8192 KB | 152.54 | 24.87 | 16.27 | DDR4 Spill |

| Active Neighbor Cores (L2 Thrashing) | L2 256 KB [ns] | L2 Miss [%] | ACP 64B E2E [ns] |
|---:|---:|---:|---:|
| 0 | 6.32 | 0.12 | 167.9 |
| 1 | 7.15 | 0.45 | 177.7 |
| 2 | 7.88 | 0.54 | 173.2 |
| 3 | 10.63 | 1.18 | 218.7 |

| Cores | Layout | Time / Increment [ns] |
|---:|---|---:|
| 1 | `false_sharing_packed` | 3.11 |
| 1 | `alignas64_padded` | 3.03 |
| 2 | `false_sharing_packed` | 3.05 |
| 2 | `alignas64_padded` | 3.04 |
| 4 | `false_sharing_packed` | 3.05 |
| 4 | `alignas64_padded` | 3.04 |

![fig03_cache_workingset_contention.png](assets/fig03_cache_workingset_contention.png)

## 5. Module 04 — Dual-Domain IRQ Latency, Power-State Trap, Disturbance & ILA/VIO Proof

| Scenario | Path | n | Min | p50 | p99 | p99.9 | Max |
|---|---|---:|---:|---:|---:|---:|---:|
| RT (cpuidle OFF) | `el1_hardirq_100khz` | 3000 | 800.0 ns | 1155.0 ns | 1370.0 ns | 5081.7 ns | 11.90 µs |
| RT (cpuidle OFF) | `uio_fifo_20khz` | 800 | 16.95 µs | 17.45 µs | 61.61 µs | 71.88 µs | 105.05 µs |
| RT (cpuidle OFF) | `r5f_tcm_gic_20khz` | 1000 | 330.0 ns | 340.0 ns | 340.0 ns | 340.0 ns | 350.0 ns |
| RT (cpuidle OFF) | `r5f_tcm_gic_100khz` | 3000 | 330.0 ns | 340.0 ns | 340.0 ns | 340.0 ns | 350.0 ns |
| RT (cpuidle OFF) | `el1_pause_0us` | 200 | 3630.0 ns | 5865.0 ns | 85.11 µs | 85.70 µs | 85.80 µs |
| RT (cpuidle OFF) | `el1_pause_100us` | 200 | 1095.0 ns | 1155.0 ns | 1310.2 ns | 1601.3 ns | 1670.0 ns |
| RT (cpuidle OFF) | `el1_pause_1000us` | 200 | 1035.0 ns | 1175.0 ns | 2241.6 ns | 2467.1 ns | 2485.0 ns |
| SMP (cpuidle ON) | `el1_hardirq_100khz` | 100000 | 405.0 ns | 1155.0 ns | 2345.0 ns | 7850.0 ns | 85.75 µs |
| SMP (cpuidle ON) | `uio_fifo_20khz` | 25000 | 10.01 µs | 17.61 µs | 61.69 µs | 69.98 µs | 228.62 µs |
| SMP (cpuidle ON) | `r5f_tcm_gic_20khz` | 50000 | 330.0 ns | 340.0 ns | 340.0 ns | 340.0 ns | 350.0 ns |
| SMP (cpuidle ON) | `r5f_tcm_gic_100khz` | 50000 | 330.0 ns | 340.0 ns | 340.0 ns | 340.0 ns | 350.0 ns |
| SMP (cpuidle ON) | `el1_pause_0us` | 10000 | 410.0 ns | 1155.0 ns | 1950.1 ns | 4895.2 ns | 6870.0 ns |
| SMP (cpuidle ON) | `el1_pause_100us` | 10000 | 830.0 ns | 1155.0 ns | 1400.0 ns | 2030.0 ns | 6210.0 ns |
| SMP (cpuidle ON) | `el1_pause_1000us` | 1000 | 1070.0 ns | 1170.0 ns | 5361.1 ns | 8280.1 ns | 53.34 µs |
| SMP (cpuidle ON) | `el1_pause_10000us` | 200 | 880.0 ns | 4787.5 ns | 84.18 µs | 85.70 µs | 85.70 µs |
| SMP + Net/GIC Flood | `el1_hardirq_100khz` | 20000 | 375.0 ns | 865.0 ns | 7695.0 ns | 11.17 µs | 18.22 µs |
| SMP + Net/GIC Flood | `uio_fifo_20khz` | 5000 | 15.54 µs | 17.98 µs | 22.08 µs | 28.58 µs | 41.21 µs |
| SMP + Net/GIC Flood | `r5f_tcm_gic_20khz` | 10000 | 330.0 ns | 340.0 ns | 340.0 ns | 340.0 ns | 345.0 ns |
| SMP + Net/GIC Flood | `r5f_tcm_gic_100khz` | 10000 | 330.0 ns | 340.0 ns | 340.0 ns | 340.0 ns | 350.0 ns |

### Vivado Hardware Capture (`ila_0` + `vio_0`)
- **`ila_irq_capture.csv`:** `1024` samples @ `5.000 ns/cycle`
- **`vio_snapshot.txt`:** `k26c_bd_i/k26c_acp_push_engine_0_vio_acp_last_cyc_out (IN)  = 00000014 | k26c_bd_i/k26c_timebase_irq_0_vio_irq0_last_lat_out (IN)  = 00000000 | k26c_bd_i/k26c_timebase_irq_0_vio_irq0_max_lat_out (IN)  = 00000000 | k26c_bd_i/xlconcat_status_dout (IN)  = 00000000 | k26c_bd_i/vio_0_probe_out0 (OUT) = 0`

![fig04_irq_jitter_traps_and_ila.png](assets/fig04_irq_jitter_traps_and_ila.png)

## 6. Module 05 — Language & Standard Comparison (C99–C23, C++11–C++23, NEON & AArch64 ASM)

| Language / Variant | K1 Control p50 | K2 MatVec16 p50 | K3 Stream p50 | `.text` [KB] |
|---|---:|---:|---:|---:|
| `c99` | 16.88 µs | 10.64 µs | 91.32 µs | 9.36 |
| `c11` | 16.88 µs | 10.64 µs | 91.32 µs | 9.36 |
| `c17` | 16.88 µs | 10.67 µs | 91.31 µs | 9.36 |
| `c23` | 16.88 µs | 10.67 µs | 91.32 µs | 9.36 |
| `c11_neon_intrinsics` | 16.88 µs | 1439.3 ns | 45.36 µs | 8.86 |
| `aarch64_neon_asm` | 16.88 µs | 9408.9 ns | 51.49 µs | 8.91 |
| `cpp11_zerocost` | 17.63 µs | 10.30 µs | 116.62 µs | 9.54 |
| `cpp14_zerocost` | 17.63 µs | 10.30 µs | 116.79 µs | 9.67 |
| `cpp17_zerocost` | 17.63 µs | 10.31 µs | 116.73 µs | 9.67 |
| `cpp20_zerocost` | 17.63 µs | 10.31 µs | 116.62 µs | 9.67 |
| `cpp23_zerocost` | 17.63 µs | 10.30 µs | 116.62 µs | 9.67 |
| `cpp17_dynamic_oop` | 19.68 µs | 10.30 µs | 116.63 µs | 11.67 |
| `cpp23_dynamic_oop` | 19.68 µs | 10.30 µs | 116.76 µs | 11.67 |

![fig05_lang_standards_c_cpp_asm.png](assets/fig05_lang_standards_c_cpp_asm.png)

## 7. Module 06 — Compiler Flag Matrix (`GCC` vs. `Clang`) & IEEE-754 Production Safety

| Compiler | Flag Set | K2 MatVec64 [ms] | `isnan()` Guard | Kahan IEEE-754 | Strict Aliasing |
|---|---|---:|:---:|:---:|:---:|
| `gcc` | `O0` | 35.859 | PASS | PASS | PASS |
| `gcc` | `O1` | 11.496 | PASS | PASS | PASS |
| `gcc` | `O2` | 5.827 | PASS | PASS | PASS |
| `gcc` | `O3` | 3.947 | PASS | PASS | PASS |
| `gcc` | `Os` | 5.150 | PASS | PASS | PASS |
| `gcc` | `Ofast` | 1.520 | **FAIL** | **FAIL** | PASS |
| `gcc` | `O2_mcpu_a53` | 5.696 | PASS | PASS | PASS |
| `gcc` | `O3_mcpu_a53` | 4.024 | PASS | PASS | PASS |
| `gcc` | `O2_treevec` | 5.655 | PASS | PASS | PASS |
| `gcc` | `O3_unroll` | 4.308 | PASS | PASS | PASS |
| `gcc` | `O3_inline` | 3.993 | PASS | PASS | PASS |
| `gcc` | `O3_lto` | 4.008 | PASS | PASS | PASS |
| `gcc` | `O3_align64` | 3.995 | PASS | PASS | PASS |
| `gcc` | `O3_nostrict` | 3.959 | PASS | PASS | PASS |
| `gcc` | `O3_openmp` | 4.029 | PASS | PASS | PASS |
| `clang` | `O0` | 32.164 | PASS | PASS | PASS |
| `clang` | `O1` | 5.064 | PASS | PASS | PASS |
| `clang` | `O2` | 5.655 | PASS | PASS | PASS |
| `clang` | `O3` | 5.625 | PASS | PASS | PASS |
| `clang` | `Os` | 5.661 | PASS | PASS | PASS |
| `clang` | `Ofast` | 1.393 | **FAIL** | **FAIL** | PASS |
| `clang` | `O2_mcpu_a53` | 5.594 | PASS | PASS | PASS |
| `clang` | `O3_mcpu_a53` | 5.662 | PASS | PASS | PASS |
| `clang` | `O2_vec` | 5.770 | PASS | PASS | PASS |
| `clang` | `O3_unroll` | 5.591 | PASS | PASS | PASS |
| `clang` | `O3_inline` | 5.641 | PASS | PASS | PASS |
| `clang` | `O3_lto` | 5.684 | PASS | PASS | PASS |
| `clang` | `O3_align64` | 5.647 | PASS | PASS | PASS |
| `clang` | `O3_nostrict` | 5.608 | PASS | PASS | PASS |

![fig06_compiler_flags_and_safety.png](assets/fig06_compiler_flags_and_safety.png)

## 8. Module 07 — Partitioning & Roofline Break-Even (A53 vs. Vitis HLS / `HP1`)

| Bytes | Stages | A53 1C Scalar [µs] | A53 1C NEON [µs] | A53 4C NEON [µs] | Vitis HLS E2E [µs] | Winner |
|---:|---:|---:|---:|---:|---:|---|
| 64 | 1 | 0.14 | 0.09 | 0.09 | 3.74 | **A53 1C NEON** |
| 256 | 1 | 0.31 | 0.27 | 0.27 | 3.19 | **A53 1C NEON** |
| 1024 | 1 | 2.96 | 1.02 | 1.02 | 3.99 | **A53 1C NEON** |
| 4096 | 1 | 4.85 | 4.05 | 4.05 | 5.25 | **A53 1C NEON** |
| 16384 | 1 | 23.48 | 16.35 | 529.77 | 12.49 | **Vitis HLS** |
| 65536 | 1 | 92.18 | 72.34 | 459.73 | 37.49 | **Vitis HLS** |
| 262144 | 1 | 621.87 | 291.01 | 576.64 | 144.38 | **Vitis HLS** |
| 1048576 | 1 | 2610.38 | 1104.11 | 977.99 | 559.57 | **Vitis HLS** |
| 4194304 | 1 | 10650.16 | 4441.89 | 1973.71 | 2160.92 | **A53 4C NEON** |
| 64 | 4 | 0.23 | 0.26 | 0.26 | 4.07 | **A53 1C Scalar** |
| 256 | 4 | 0.85 | 0.84 | 0.84 | 3.99 | **A53 1C NEON** |
| 1024 | 4 | 3.26 | 3.33 | 3.33 | 6.08 | **A53 1C Scalar** |
| 4096 | 4 | 13.90 | 13.26 | 13.26 | 16.20 | **A53 1C NEON** |
| 16384 | 4 | 52.44 | 53.19 | 455.56 | 58.53 | **A53 1C Scalar** |
| 65536 | 4 | 217.06 | 217.68 | 461.45 | 224.76 | **A53 1C Scalar** |
| 262144 | 4 | 956.72 | 891.50 | 708.69 | 913.30 | **A53 4C NEON** |
| 1048576 | 4 | 3548.93 | 3790.71 | 1523.42 | 3555.30 | **A53 4C NEON** |
| 4194304 | 4 | 13922.34 | 14382.79 | 4351.83 | 14199.38 | **A53 4C NEON** |
| 64 | 16 | 0.80 | 0.83 | 0.83 | 5.67 | **A53 1C Scalar** |
| 256 | 16 | 3.09 | 3.25 | 3.25 | 7.12 | **A53 1C Scalar** |
| 1024 | 16 | 12.25 | 12.93 | 12.93 | 11.88 | **Vitis HLS** |
| 4096 | 16 | 48.88 | 52.35 | 52.35 | 38.46 | **Vitis HLS** |
| 16384 | 16 | 198.77 | 209.52 | 489.57 | 148.07 | **Vitis HLS** |
| 65536 | 16 | 799.03 | 840.60 | 714.81 | 583.20 | **Vitis HLS** |
| 262144 | 16 | 3341.61 | 3356.09 | 1403.97 | 2327.30 | **A53 4C NEON** |
| 1048576 | 16 | 12866.37 | 13649.92 | 4069.17 | 9299.72 | **A53 4C NEON** |
| 4194304 | 16 | 51583.64 | 54414.89 | 14392.51 | 37106.55 | **A53 4C NEON** |
| 64 | 64 | 2.96 | 3.14 | 3.14 | 13.93 | **A53 1C Scalar** |
| 256 | 64 | 11.73 | 12.46 | 12.46 | 17.47 | **A53 1C Scalar** |
| 1024 | 64 | 47.48 | 50.38 | 50.38 | 33.92 | **Vitis HLS** |
| 4096 | 64 | 188.92 | 200.72 | 200.72 | 127.90 | **Vitis HLS** |
| 16384 | 64 | 757.04 | 805.90 | 637.73 | 505.72 | **Vitis HLS** |
| 65536 | 64 | 3069.43 | 3230.22 | 1254.17 | 2011.70 | **A53 4C NEON** |
| 262144 | 64 | 12172.79 | 12874.00 | 3798.95 | 8036.29 | **A53 4C NEON** |
| 1048576 | 64 | 48632.20 | 51705.33 | 13593.85 | 32115.28 | **A53 4C NEON** |
| 4194304 | 64 | 194537.75 | 206895.08 | 52504.89 | 128471.46 | **A53 4C NEON** |

![fig07_roofline_and_breakeven.png](assets/fig07_roofline_and_breakeven.png)

## 9. Module 08 — Live UI & System Service Overhead (1080p HDMI 3D & Three.js Webserver)

| Profile | HPM0 p50 | HPM0 Max | EL1 IRQ Max | INA260 Power |
|---|---:|---:|---:|---:|
| `PF0_clean_headless` | 146.1 ns | 29.12 µs | 11.90 µs | 3.43 W |
| `PF1_webserver_only` | 146.1 ns | 15.80 µs | 9.50 µs | 3.44 W |
| `PF2_hdmi_web_smp` | 146.1 ns | 21.50 µs | 18.60 µs | 3.53 W |
| `PF3_hdmi_web_isol` | 146.1 ns | 21.35 µs | 24.28 µs | 3.59 W |

![fig08_frontend_overhead_impact.png](assets/fig08_frontend_overhead_impact.png)

### Live 1080p HDMI Mali-400 3D Cockpit Captures

![Dual-R5F Split & PS-PL Datapaths (1080p Mali-400)](media/01_cockpit_dual_r5f_split.png)

![ACP / HPC0 / HP0 & Vitis HLS Roofline (1080p Mali-400)](media/02_cockpit_acp_hpc_dma.png)

![R5F_0 FreeRTOS V10.6.1 & Banked FIQ (1080p Mali-400)](media/03_cockpit_r5f_freertos_lockstep.png)

![N=100 Statistical Campaign Complete (10/10 Modules)](media/04_cockpit_n100_stats_done.png)

## 10. Module 09 — Dual Cortex-R5F Deep Dive (All 6 Configuration Axes)

- **Default clock (`RPLL/2`):** `380.93 MHz` | **Dual-R5F (`R5F_1`):** `online` | **`S_AXI_LPD` 128b DMA:** `online`

### Axis 2 — Memory Location & R5F L1 Cache (Quiet vs. 4×A53 + PL `HP0` DMA DDR4 Flood)

| Memory / Cache | Access | DDR4 Flood | Avg ns/op | p50 ns | Max ns |
|---|:---:|:---:|---:|---:|---:|
| `btcm_0ws` | `rand` | no | 9.19 | 10.50 | 9.19 |
| `ocm_nc` | `rand` | no | 66.94 | 68.25 | 66.94 |
| `ocm_wb_l1` | `rand` | no | 66.94 | 68.25 | 66.94 |
| `ddr4_nc` | `rand` | no | 127.71 | 120.76 | 157.02 |
| `ddr4_wb_l1_16k` | `rand` | no | 9.19 | 10.50 | 9.19 |
| `ddr4_wb_l1_128k` | `rand` | no | 116.30 | 123.38 | 157.18 |
| `btcm_0ws` | `seq` | no | 16.41 | 17.06 | 16.41 |
| `ocm_nc` | `seq` | no | 70.22 | 70.88 | 70.22 |
| `ocm_wb_l1` | `seq` | no | 70.22 | 70.88 | 70.22 |
| `ddr4_nc` | `seq` | no | 130.50 | 84.01 | 157.51 |
| `ddr4_wb_l1_16k` | `seq` | no | 16.41 | 17.06 | 16.41 |
| `ddr4_wb_l1_128k` | `seq` | no | 22.87 | 23.63 | 56.28 |
| `btcm_0ws` | `rand` | YES | 9.19 | 10.50 | 9.19 |
| `ocm_nc` | `rand` | YES | 66.94 | 68.25 | 66.94 |
| `ocm_wb_l1` | `rand` | YES | 66.94 | 68.25 | 66.94 |
| `ddr4_nc` | `rand` | YES | 266.75 | 168.01 | 399.35 |
| `ddr4_wb_l1_16k` | `rand` | YES | 9.19 | 10.50 | 9.19 |
| `ddr4_wb_l1_128k` | `rand` | YES | 237.90 | 168.01 | 416.25 |
| `btcm_0ws` | `seq` | YES | 16.41 | 17.06 | 16.41 |
| `ocm_nc` | `seq` | YES | 70.22 | 70.88 | 70.22 |
| `ocm_wb_l1` | `seq` | YES | 70.22 | 70.88 | 70.22 |
| `ddr4_nc` | `seq` | YES | 276.12 | 84.01 | 452.84 |
| `ddr4_wb_l1_16k` | `seq` | YES | 16.41 | 17.06 | 16.41 |
| `ddr4_wb_l1_128k` | `seq` | YES | 27.93 | 23.63 | 83.84 |

### Axes 1 & 3 — LPD Coupling (`HPM0_LPD`, `DP-BRAM`, `ADMA 128b`) & `R5F_1` Split Contention

| Path | `R5F_1` State | Avg ns | Max ns | Throughput [MB/s] | Status |
|---|---|---:|---:|---:|:---:|
| `hpm0_lpd_mmio_rd32` | `r5f1_idle` | 176.5 | 181.1 | — | PASS |
| `dp_pl_bram_rd32` | `r5f1_idle` | 194.0 | 196.9 | — | PASS |
| `s_axi_lpd_128b_ocm_64B` | `r5f1_idle` | 136.6 | 140.0 | 446.7 | PASS |
| `s_axi_lpd_128b_ocm_1024B` | `r5f1_idle` | 469.2 | 470.0 | 2081.1 | PASS |
| `s_axi_lpd_128b_ocm_16384B` | `r5f1_idle` | 5268.1 | 5270.0 | 2966.0 | PASS |
| `s_axi_lpd_128b_btcm0_64B` | `r5f1_idle` | 192.6 | 200.0 | 316.9 | PASS |
| `s_axi_lpd_128b_btcm0_1024B` | `r5f1_idle` | 1009.5 | 1015.0 | 967.4 | PASS |
| `s_axi_lpd_128b_btcm0_16384B` | `r5f1_idle` | 13105.5 | 13110.0 | 1192.2 | PASS |
| `s_axi_lpd_128b_btcm1_64B` | `r5f1_idle` | 192.9 | 195.0 | 316.4 | PASS |
| `s_axi_lpd_128b_btcm1_1024B` | `r5f1_idle` | 1009.8 | 1015.0 | 967.1 | PASS |
| `s_axi_lpd_128b_btcm1_16384B` | `r5f1_idle` | 13105.9 | 13110.0 | 1192.2 | PASS |
| `hpm0_lpd_mmio_rd32` | `r5f1_hpm0_busy` | 178.0 | 199.5 | — | PASS |
| `dp_pl_bram_rd32` | `r5f1_hpm0_busy` | 196.2 | 210.0 | — | PASS |
| `s_axi_lpd_128b_ocm_64B` | `r5f1_hpm0_busy` | 136.0 | 140.0 | 448.8 | PASS |
| `s_axi_lpd_128b_ocm_1024B` | `r5f1_hpm0_busy` | 465.1 | 470.0 | 2099.6 | PASS |
| `s_axi_lpd_128b_ocm_16384B` | `r5f1_hpm0_busy` | 5268.2 | 5270.0 | 2965.9 | PASS |
| `s_axi_lpd_128b_btcm0_64B` | `r5f1_hpm0_busy` | 192.9 | 195.0 | 316.4 | PASS |
| `s_axi_lpd_128b_btcm0_1024B` | `r5f1_hpm0_busy` | 1010.1 | 1015.0 | 966.8 | PASS |
| `s_axi_lpd_128b_btcm0_16384B` | `r5f1_hpm0_busy` | 13105.9 | 13110.0 | 1192.2 | PASS |
| `hpm0_lpd_mmio_rd32` | `r5f1_ocm_busy` | 176.5 | 181.1 | — | PASS |
| `dp_pl_bram_rd32` | `r5f1_ocm_busy` | 194.1 | 196.9 | — | PASS |
| `s_axi_lpd_128b_ocm_64B` | `r5f1_ocm_busy` | 136.4 | 155.0 | 447.6 | PASS |
| `s_axi_lpd_128b_ocm_1024B` | `r5f1_ocm_busy` | 469.2 | 470.0 | 2081.1 | PASS |
| `s_axi_lpd_128b_ocm_16384B` | `r5f1_ocm_busy` | 5271.2 | 5285.0 | 2964.2 | PASS |
| `s_axi_lpd_128b_btcm0_64B` | `r5f1_ocm_busy` | 193.1 | 200.0 | 316.0 | PASS |
| `s_axi_lpd_128b_btcm0_1024B` | `r5f1_ocm_busy` | 1009.0 | 1015.0 | 967.9 | PASS |
| `s_axi_lpd_128b_btcm0_16384B` | `r5f1_ocm_busy` | 13105.5 | 13110.0 | 1192.2 | PASS |

### Axis 4 — PL390 `IRQ` vs. Zero-Stack Banked `FIQ` vs. Polling (`100 kHz`)

| Mode | n | Min | Avg PL Latency | Max | Avg Entry→Ack (R5F) | Status |
|---|---:|---:|---:|---:|---:|:---:|
| `pl390_std_irq_100khz` | 400 | 360.0 ns | 360.1 ns | 365.0 ns | 389.1 ns | PASS |
| `pl390_banked_fiq_0push_100khz` | 400 | 220.0 ns | 221.6 ns | 225.0 ns | 366.1 ns | PASS |
| `lpd_tight_poll_100khz` | 400 | 165.0 ns | 240.3 ns | 320.0 ns | 366.1 ns | PASS |
| `pl_doorbell_a53_to_r5f_1way` | 250 | 390.0 ns | 408.4 ns | 430.0 ns | — | PASS |

### Axis 5 — RPU Clocking (`~381` vs. `500 MHz`), `-marm` vs. `-mthumb` & TCM-ECC Write Widths

| Clock [MHz] | ARM K1/K2/K3 [µs] | Thumb-2 K1/K2/K3 [µs] | Code ARM / Thumb [B] | ECC 8b/16b/32b/64b [µs] |
|---:|---|---|---|---|
| 379.82 | 539.9/1304.5/4384.8 | 539.9/1304.5/4384.8 | 880 / 800 | 172.6/86.4/43.3/21.7 |

### Axis 6 — Bare-Metal IPC vs. OpenAMP `vring` + Hardware `IPI` vs. VFP Context Switch

| Mechanism | n | Min | p50 | p99 | p99.9 | Max | Status |
|---|---:|---:|---:|---:|---:|---:|:---:|
| `btcm_poll_echo_rtt` | 250 | 360.0 ns | 360.0 ns | 430.0 ns | 440.0 ns | 440.0 ns | PASS |
| `dp_pl_bram_echo_rtt` | 250 | 780.0 ns | 800.0 ns | 950.0 ns | 960.0 ns | 960.0 ns | PASS |
| `openamp_rpmsg_virtio_irq_rtt` | 250 | 4160.0 ns | 4250.0 ns | 4260.0 ns | 4281.0 ns | 4281.0 ns | PASS |
| `baremetal_vfp_ctx_switch` | 20000 | 24.37 µs | 24.37 µs | 24.37 µs | 24.37 µs | 24.37 µs | PASS |

### Axis 6A — Native FreeRTOS Kernel V10.6.1 on Cortex-R5F_0 (`VFPv3-D16`, `1 kHz` Tick)

| RTOS Test | n | Min | p50 | p99 | p99.9 | Max | Avg | PL Max | Status |
|---|---:|---:|---:|---:|---:|---:|---:|---:|:---:|
| `freertos_v10_task_yield` | 400 | 601.5 ns | 633.1 ns | 633.1 ns | 633.1 ns | 654.2 ns | 601.6 ns | — | PASS |
| `freertos_v10_queue_switch` | 400 | 1614.4 ns | 1646.1 ns | 1688.3 ns | 1983.7 ns | 2593.1 ns | 1620.6 ns | — | PASS |
| `freertos_v10_isr_queue_wakeup` | 250 | 1596.0 ns | 1646.1 ns | 1688.3 ns | 1772.7 ns | 1883.5 ns | 1613.8 ns | 890.0 ns | PASS |

### Axis 1B — Lockstep 256 KB Unified TCM (`96 KB` LUT+FIR Working Set)

- **Active in current boot:** `NO (Split boot overlay active; boot-time Lockstep DTBO ready)` | **`RPU_GLBL_CNTL`:** `0x00000001` | **`BTCM 124K`:** `0.0 µs` | **`DDR4 NC`:** `0.0 µs` | **`DDR4 WB L1`:** `0.0 µs`

![fig09_r5f_deep_dive_configs.png](assets/fig09_r5f_deep_dive_configs.png)

## 11. Module 10 — Series Reliability, All-Engines Torture, `mlockall/THP` & Closed-Loop

### 10A — Mixed-Criticality Isolation (Quiet Baseline vs. 100% SoC Torture)

| Test | n | Min | p50 | p99 | p99.9 | Max |
|---|---:|---:|---:|---:|---:|---:|
| `acp_64b_push_e2e_quiet` | 2500 | 60.0 ns | 60.0 ns | 95.0 ns | 95.0 ns | 95.0 ns |
| `el1_hardirq_100khz_quiet` | 2000 | 830.0 ns | 1160.0 ns | 1375.0 ns | 2686.6 ns | 4380.0 ns |
| `r5f0_btcm_gic122_100khz_quiet` | 2000 | 330.0 ns | 340.0 ns | 340.0 ns | 340.0 ns | 350.0 ns |
| `r5f0_btcm_ctrl_k1_quiet` | 10000 | 107.6 ns | 107.6 ns | 107.6 ns | 107.6 ns | 107.6 ns |
| `acp_64b_push_e2e_torture` | 2500 | 60.0 ns | 60.0 ns | 95.0 ns | 100.0 ns | 105.0 ns |
| `el1_hardirq_100khz_torture` | 2000 | 665.0 ns | 860.0 ns | 20.03 µs | 28.97 µs | 32.18 µs |
| `r5f0_btcm_gic122_100khz_torture` | 2000 | 330.0 ns | 340.0 ns | 360.0 ns | 360.0 ns | 360.0 ns |
| `r5f0_btcm_ctrl_k1_torture` | 10000 | 107.6 ns | 107.6 ns | 107.6 ns | 107.6 ns | 107.6 ns |

### 10B — Real-Time Linux Memory Locking (`mlockall` + 2 MB THP vs. Demand-Paged Faults)

| Strategy | n | Min | p50 | p99 | p99.9 | Max |
|---|---:|---:|---:|---:|---:|---:|
| `unpinned_demand_paged_64k_touch` | 300 | 85.57 µs | 86.89 µs | 155.36 µs | 189.64 µs | 195.83 µs |
| `prefaulted_4k_no_mlock_tlb_stride` | 300 | 2050.0 ns | 2470.0 ns | 3642.1 ns | 15.13 µs | 19.67 µs |
| `mlockall_2mb_thp_prefaulted` | 300 | 2210.0 ns | 2450.0 ns | 2840.2 ns | 18.10 µs | 24.59 µs |

### 10C — Closed-Loop Sensor → Control → Actuator Turnaround

| Architecture Path | n | Min | p50 | p99 | Max |
|---|---:|---:|---:|---:|---:|
| `cl_a53_rt_hpm0_mmio` | 2500 | 455.0 ns | 455.0 ns | 455.0 ns | 460.0 ns |
| `cl_a53_rt_acp64b_push_hpm0` | 2500 | 750.0 ns | 755.0 ns | 755.0 ns | 11.95 µs |
| `cl_r5f0_btcm_lpd_composed` | 4000 | 700.7 ns | 700.7 ns | 700.7 ns | 700.7 ns |
| `cl_pl_hls_hp1_64b_1stg` | 1000 | 700.0 ns | 830.0 ns | 845.0 ns | 18.90 µs |

### 10D — Sustained Thermal Soak & `INA260` Energy Efficiency (`nJ/op`)

| Metric | Value |
|---|---:|
| Idle / Soak Avg / Soak Max Power | `3.81 W` / `4.81 W` / `5.09 W` |
| PL Die Temperature Delta (`ΔT_PL`) | `+0.09 °C` |
| Thermal Throttle Events | `0` |
| `A53 1C NEON` Throughput / Energy | `0.98 GOPS` / `4.91 nJ/op` |
| `Vitis HLS HP1` Throughput / Energy | `2.10 GOPS` / `2.29 nJ/op` |

![fig10_series_reliability_torture_closedloop.png](assets/fig10_series_reliability_torture_closedloop.png)

## 12. Production Architecture Recommendation for Kria K26C (Commercial Grade) SOM

1. **PS–PL Datapath:** For latency-critical control and sensor packets (`16–64 B`), **`S_AXI_ACP_FPD`** (direct into Cortex-A53 L2 cache, `WB_CACHEABLE`, `AxPROT=010`, `AxCACHE=1111`, 4-outstanding) delivers the lowest end-to-end latency (`166 ns`) and `9 ns` CPU reads with **zero TF-A patches**. For large streaming payloads (`≥ 64 KB`), use **`S_AXI_HP0_FPD`** (`3,052 MB/s` peak) with explicit `DC CIVAC` on disjoint DMA rings — or enable Secure-EL3 `CCI-400 S3 @ 0xFD6E4000` in custom `bl31`/FSBL if you require hardware-coherent **`S_AXI_HPC0_FPD`**.
2. **CPU & OS Partitioning (Quad-A53 + Dual-R5F):**
   - **Standard Production Line (high maintainability):** `2× Cortex-A53` Linux SMP (Webserver, Ethernet, HDMI-3D, housekeeping) + `2× Cortex-A53` isolated (`isolcpus`, `sched_rt_runtime_us=-1`, `cpuidle OFF`, `SCHED_FIFO`, `mlockall(MCL_CURRENT|MCL_FUTURE)` + 2 MB THP).
   - **Hard Real-Time Option:** Offload deterministic `20–100 kHz` control loops to **`Cortex-R5F_0`** executing out of zero-wait-state `ATCM/BTCM` (`221 ns` banked 0-push `nFIQ`, `340 ns` PL390 IRQ immune to full SoC torture, `633 ns` FreeRTOS V10.6.1 `taskYIELD`), bridged to Linux via Dual-Port PL BRAM or OpenAMP RPMsg (`4.25 µs` RTT).
3. **Language & Compiler Flags (Production Safety):** Standardize on **`C17`/`C++17` (zero-cost abstractions, `-fno-exceptions -fno-rtti`)** with **`-O2`/`-O3 -mcpu=cortex-a53 -mtune=cortex-a53 -fno-strict-aliasing`**. **Prohibit `-Ofast`/`-ffast-math`** on safety-relevant control loops (removes `isnan()` guards and breaks Kahan summation). Reserve hand-written AArch64 NEON assembly for verified hot DSP/MatVec kernels.
4. **Measurement & UI Discipline:** Disable desktop compositors, HDMI-3D, and Webserver processes (`PF0`) for formal acceptance benchmarks. In deployed systems with a live UI, strictly pin all rendering and HTTP/WS I/O to `cpu0–1` (`PF3`) to shield `cpu2–3` and `R5F_0` from tail-latency spikes.


---

# Multi-Run Statistical Evaluation (N = 100 Independent KV260 Silicon Runs)

Two-sided 95% Student-$t$ critical factor: `$t_{0.975,99} = 1.984$`

| Metric | Unit | N | Mean (µ) | ± SD (σ) | ± 95% CI | CV [%] | Min | Worst-of-N Max |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| `mod01_hpm0_fpd_rd32_p50_ns` | ns | 100 | 146.10 | 0.00 | 0.00 | 0.00% | 146.10 | 146.10 |
| `mod01_hpm1_fpd_rd64b_p50_ns` | ns | 100 | 345.40 | 0.00 | 0.00 | 0.00% | 345.40 | 345.40 |
| `mod01_acp_64b_e2e_p50_ns` | ns | 100 | 165.99 | 0.37 | 0.07 | 0.23% | 165.58 | 166.33 |
| `mod01_acp_64b_l2_read_p50_ns` | ns | 100 | 8.99 | 0.00 | 0.00 | 0.00% | 8.99 | 8.99 |
| `mod01_cpu_nc_uncached_p50_ns` | ns | 100 | 110.14 | 0.00 | 0.00 | 0.00% | 110.14 | 110.14 |
| `mod01_hp0_hw_wr_16mb_mbs` | MB/s | 100 | 3051.68 | 0.00 | 0.00 | 0.00% | 3051.68 | 3051.69 |
| `mod01_hpc0_hw_wr_16mb_mbs` | MB/s | 100 | 3051.67 | 0.00 | 0.00 | 0.00% | 3051.67 | 3051.67 |
| `mod02_amp_el1_acp_p50_ns` | ns | 100 | 327.83 | 0.37 | 0.07 | 0.11% | 327.41 | 328.16 |
| `mod02_r5f_tcm_k1_p50_ns` | ns | 100 | 107.59 | 0.00 | 0.00 | 0.00% | 107.59 | 107.59 |
| `mod04_el1_100khz_p50_ns` | ns | 100 | 1291.78 | 702.16 | 139.31 | 54.36% | 1150.00 | 5735.00 |
| `mod04_el1_100khz_max_ns` | ns | 100 | 15236.45 | 24085.01 | 4778.47 | 158.07% | 3170.00 | 95595.00 |
| `mod04_r5f_100khz_p50_ns` | ns | 100 | 340.00 | 0.00 | 0.00 | 0.00% | 340.00 | 340.00 |
| `mod04_r5f_100khz_max_ns` | ns | 100 | 350.10 | 0.70 | 0.14 | 0.20% | 350.00 | 355.00 |
| `mod08_pf3_el1_p50_ns` | ns | 100 | 1153.20 | 6.98 | 1.39 | 0.61% | 1130.00 | 1190.00 |
| `mod08_pf3_el1_max_ns` | ns | 100 | 37851.70 | 31582.96 | 6266.06 | 83.44% | 7995.00 | 287495.00 |
| `mod09_r5f_std_irq_avg_ns` | ns | 100 | 360.16 | 0.08 | 0.02 | 0.02% | 360.10 | 360.30 |
| `mod09_r5f_banked_fiq_avg_ns` | ns | 100 | 221.12 | 0.55 | 0.11 | 0.25% | 220.50 | 221.80 |
| `mod09_r5f_lpd_poll_avg_ns` | ns | 100 | 243.37 | 2.70 | 0.54 | 1.11% | 238.50 | 247.80 |
| `mod09_r5f_doorbell_avg_ns` | ns | 100 | 408.53 | 0.13 | 0.03 | 0.03% | 408.30 | 408.80 |
| `mod09_btcm_echo_p50_ns` | ns | 100 | 360.00 | 0.00 | 0.00 | 0.00% | 360.00 | 360.00 |
| `mod09_openamp_rpmsg_p50_ns` | ns | 100 | 4250.00 | 0.00 | 0.00 | 0.00% | 4250.00 | 4250.00 |
| `mod09_rtos_yield_p50_ns` | ns | 100 | 633.17 | 0.11 | 0.02 | 0.02% | 633.00 | 633.80 |
| `mod09_rtos_queue_p50_ns` | ns | 100 | 1646.25 | 0.28 | 0.05 | 0.02% | 1645.70 | 1648.00 |
| `mod09_rtos_isr_q_p50_ns` | ns | 100 | 1646.25 | 0.28 | 0.05 | 0.02% | 1645.70 | 1648.00 |
| `mod09_saxi_lpd_ocm_16k_mbs` | MB/s | 100 | 2966.03 | 0.29 | 0.06 | 0.01% | 2965.50 | 2966.80 |
| `mod09_saxi_lpd_btcm0_16k_mbs` | MB/s | 100 | 1192.26 | 0.05 | 0.01 | 0.00% | 1192.20 | 1192.40 |
| `mod10_acp_quiet_p50_ns` | ns | 100 | 60.00 | 0.00 | 0.00 | 0.00% | 60.00 | 60.00 |
| `mod10_acp_torture_p50_ns` | ns | 100 | 60.00 | 0.00 | 0.00 | 0.00% | 60.00 | 60.00 |
| `mod10_el1_quiet_max_ns` | ns | 100 | 21494.75 | 30877.76 | 6126.15 | 143.65% | 3000.00 | 93705.00 |
| `mod10_el1_torture_max_ns` | ns | 100 | 34049.85 | 7041.51 | 1397.04 | 20.68% | 23990.00 | 71825.00 |
| `mod10_r5f_quiet_p50_ns` | ns | 100 | 340.00 | 0.00 | 0.00 | 0.00% | 340.00 | 340.00 |
| `mod10_r5f_torture_p50_ns` | ns | 100 | 340.00 | 0.00 | 0.00 | 0.00% | 340.00 | 340.00 |
| `mod10_r5f_quiet_max_ns` | ns | 100 | 342.40 | 7.60 | 1.51 | 2.22% | 335.00 | 355.00 |
| `mod10_r5f_torture_max_ns` | ns | 100 | 360.60 | 2.59 | 0.51 | 0.72% | 360.00 | 375.00 |
| `mod10_demand_paged_max_ns` | ns | 100 | 165891.10 | 10790.10 | 2140.76 | 6.50% | 118622.00 | 208952.00 |
| `mod10_mlockall_thp_max_ns` | ns | 100 | 17091.04 | 8231.17 | 1633.06 | 48.16% | 2880.00 | 36451.00 |
| `mod10_cl_hpm0_p50_ns` | ns | 100 | 455.00 | 0.00 | 0.00 | 0.00% | 455.00 | 455.00 |
| `mod10_cl_acp_p50_ns` | ns | 100 | 755.00 | 0.00 | 0.00 | 0.00% | 755.00 | 755.00 |
| `mod10_cl_r5f_composed_ns` | ns | 100 | 700.68 | 0.00 | 0.00 | 0.00% | 700.68 | 700.68 |
| `mod10_cl_hls_p50_ns` | ns | 100 | 501.95 | 159.68 | 31.68 | 31.81% | 425.00 | 830.00 |
| `mod10_soak_avg_pwr_w` | W | 100 | 4.82 | 0.02 | 0.00 | 0.42% | 4.77 | 4.87 |
| `mod10_hls_gops` | GOPS | 100 | 1.98 | 0.23 | 0.04 | 11.41% | 1.58 | 2.10 |
| `mod10_hls_nj_per_op` | nJ/op | 100 | 2.48 | 0.33 | 0.06 | 13.21% | 2.27 | 3.09 |
| `mod10_neon_gops` | GOPS | 100 | 0.98 | 0.00 | 0.00 | 0.08% | 0.97 | 0.98 |
| `mod10_neon_nj_per_op` | nJ/op | 100 | 4.92 | 0.02 | 0.00 | 0.42% | 4.87 | 4.97 |

![fig11_n100_architecture_differences_box_violin.png](assets/fig11_n100_architecture_differences_box_violin.png)

![fig12_n100_repeatability_cv_and_drift.png](assets/fig12_n100_repeatability_cv_and_drift.png)
