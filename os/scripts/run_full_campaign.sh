#!/usr/bin/env bash
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# Orchestrates the complete reproducible Kria KV260 / K26C benchmark campaign:
#   Phase A: Clean Headless (ALL background UI/system services OFF -> PF0) -> Modules 01..07
#   Phase B: Disturbance Load (net_gic_flood / iperf3) -> Module 04_disturbed
#   Phase C: Frontend Overhead Comparison (PF0..PF3) -> Module 08 + 1080p HDMI shots
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
OUT="${1:-$ROOT/data/measured/20261224_k26c}"
BIN="$ROOT/build"
mkdir -p "$OUT"

echo "=== [Phase A] Stopping all background UI/system services (PF0) for clean baseline ==="
bash "$ROOT/os/scripts/stop_perf_eaters.sh"
bash "$ROOT/os/scripts/setup_core_isolation.sh" rt

# Start 2 Hz sysfs telemetry logger in background
python3 "$ROOT/analysis/logger.py" --scenario CLEAN_BASE --run-id 20261224 --duration-sec 180 --sample-hz 2 --out-dir "$OUT/sysfs" &
LOG_PID=$!

echo "=== [01] PS-PL Datapath Architecture (HPM0/1, ACP, HPC0, HP0, R5F LPD/BRAM/DDR) ==="
sudo "$BIN/bench_ps_pl" --out "$OUT/mod01_ps_pl.json" --iters 100000 --cpu 3

echo "=== [02] Core Scaling (1C/2C/4C Affinity & Hotplug) + SMP vs Isol-RT vs AMP-EL1 vs R5F ==="
bash "$ROOT/os/scripts/setup_core_isolation.sh" smp
sudo "$BIN/bench_cores_os" --out "$OUT/mod02_cores_smp.json" --bind affinity --mode-tag smp --iters 80000
bash "$ROOT/os/scripts/setup_core_isolation.sh" rt
sudo "$BIN/bench_cores_os" --out "$OUT/mod02_cores_rt.json" --bind affinity --mode-tag rt_isol --iters 80000

# Physical CPU hotplug 1C / 2C / 4C (note: kmod cpuhp hook auto re-enables PMU!)
bash "$ROOT/os/scripts/setup_core_isolation.sh" hotplug-1
sudo "$BIN/bench_cores_os" --out "$OUT/mod02_hotplug_1c.json" --bind hotplug --mode-tag hotplug_1c --iters 40000 --max-cores 1
bash "$ROOT/os/scripts/setup_core_isolation.sh" hotplug-2
sudo "$BIN/bench_cores_os" --out "$OUT/mod02_hotplug_2c.json" --bind hotplug --mode-tag hotplug_2c --iters 40000 --max-cores 2
bash "$ROOT/os/scripts/setup_core_isolation.sh" hotplug-4
bash "$ROOT/os/scripts/setup_core_isolation.sh" rt

echo "=== [03] Cache Hierarchy, Prefetcher, ACP-vs-Core L2 Contention & False Sharing ==="
sudo "$BIN/bench_cache" --out "$OUT/mod03_cache.json"

echo "=== [04] Dual-Domain IRQ Jitter (Clean + Pause Trap w/ cpuidle ON vs OFF) ==="
sudo "$BIN/bench_irq_jitter" --out "$OUT/mod04_irq_rt_idleoff.json" --tag rt_cpuidle_off
bash "$ROOT/os/scripts/setup_core_isolation.sh" smp
sudo "$BIN/bench_irq_jitter" --out "$OUT/mod04_irq_smp_idleon.json" --tag smp_cpuidle_on

echo "=== [04B] Ethernet/GIC Storm Disturbance (net_gic_flood loopback + cpu0 load) ==="
"$BIN/net_gic_flood" --mode server --port 5202 &
SRV_PID=$!
sleep 0.2
taskset -c 0 "$BIN/net_gic_flood" --mode client --host 127.0.0.1 --port 5202 --secs 12 --threads 2 --size 1400 >"$OUT/net_flood_stats.json" &
CLI_PID=$!
sudo "$BIN/bench_irq_jitter" --out "$OUT/mod04_irq_netflood_smp.json" --tag netflood_smp --quick
wait "$CLI_PID" || true
kill "$SRV_PID" >/dev/null 2>&1 || true

bash "$ROOT/os/scripts/setup_core_isolation.sh" rt
echo "=== [05] Language Standards (C99..C23, C++11..C++23, NEON Intrinsics & AArch64 ASM) ==="
bash "$ROOT/benchmarks/05_lang_standards/run_lang_matrix.sh" "$OUT/mod05_lang.json"

echo "=== [06] Compiler Flag Matrix (GCC 13.3 + Clang) & IEEE-754 Safety Audit ==="
bash "$ROOT/benchmarks/06_compiler_flags/run_flag_matrix.sh" "$OUT/mod06_flags.json"

echo "=== [07] Partitioning & Roofline Break-Even (CPU vs R5F vs Hybrid vs Vitis HLS) ==="
sudo "$BIN/bench_breakeven" --out "$OUT/mod07_breakeven.json"

kill "$LOG_PID" >/dev/null 2>&1 || true
wait "$LOG_PID" >/dev/null 2>&1 || true

echo "=== [Phase C] Module 08: Live UI & System Service Overhead (PF0..PF3) ==="
bash "$ROOT/benchmarks/08_frontend_overhead/run_frontend_overhead.sh" "$OUT/mod08_frontend" "$BIN"

echo "=== [Phase D] Module 09: Cortex-R5F Deep Configuration Exploration (All 6 Axes) ==="
bash "$ROOT/benchmarks/09_r5f_deep_dive/run_r5f_deep_dive.sh" "$OUT/mod09_r5f_deep.json"

echo "=== ALL BENCHMARK PHASES COMPLETE -> $OUT ==="
