#!/usr/bin/env bash
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# Runs K26C Benchmark Modules 01..08 live with continuous SHM telemetry updates
# for both 1080p HDMI (k26c_viz_hdmi) and Webserver (web/server.py).
# Preserves data/measured/20261224_k26c by writing to data/measured/live_run by default.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
BIN="$ROOT/build"
CTL="$BIN/k26c_shm_ctl"
TARGET="all"
PROFILE="live"
OUT="$ROOT/data/measured/live_run"

while [[ $# -gt 0 ]]; do
    case "$1" in
        --target)  TARGET="$2"; shift 2 ;;
        --profile) PROFILE="$2"; shift 2 ;;
        --runs)    RUNS="$2"; shift 2 ;;
        --out)     OUT="$2"; shift 2 ;;
        *) echo "Unknown arg: $1" >&2; exit 1 ;;
    esac
done
RUNS="${RUNS:-1}"

mkdir -p "$OUT"
if [[ "$PROFILE" == "full" ]]; then
    ITERS_M1=100000; ITERS_M2=80000; REPS_M5=1500; QUICK_M4=""
else
    ITERS_M1=40000;  ITERS_M2=35000; REPS_M5=600;  QUICK_M4="--quick"
fi

if [[ "$TARGET" == "all" ]]; then
    MODS=(1 2 3 4 5 6 7 8 9 10)
else
    MODS=("$TARGET")
fi
TOTAL=${#MODS[@]}
DONE=0
T0=$(date +%s)

shm() { [[ -x "$CTL" ]] && "$CTL" "$@" >/dev/null 2>&1 || true; }

pin_ui_back() {
    for pat in k26c_viz_hdmi "web/server.py"; do
        for pid in $(pgrep -f "$pat" 2>/dev/null || true); do
            sudo taskset -apc 0-1 "$pid" >/dev/null 2>&1 || true
        done
    done
}

# Background 1 Hz elapsed ticker
TICKER_PID=""
(
    while true; do
        NOW=$(date +%s)
        EL=$((NOW - T0))
        shm --elapsed "$EL"
        sleep 1
    done
) &
TICKER_PID=$!

cleanup() {
    [[ -n "$TICKER_PID" ]] && kill "$TICKER_PID" >/dev/null 2>&1 || true
}
trap cleanup EXIT

if [[ "$TARGET" == "all" ]]; then
    shm --reset-mods
fi
shm --runner-state 1 --frontend-mode 3 --completed 0 --overall 0 \
    --core-modes 1,1,2,2,4,4 --phase "LIVE RUN ($PROFILE)" \
    --subtest "Initializing modules..." \
    --log "=== Live suite started (target=$TARGET, profile=$PROFILE) ==="

extract_summary() {
    local mod="$1" file="$2"
    python3 - "$mod" "$file" "$ROOT" <<'PY' 2>/dev/null || echo "Complete"
import json, sys
from pathlib import Path

mod = int(sys.argv[1])
p = Path(sys.argv[2])
root = Path(sys.argv[3])
if not p.is_file():
    print("No JSON file")
    raise SystemExit(0)
d = json.loads(p.read_text())

if mod == 1:
    by = {r["name"]: r for r in d.get("results", [])}
    hp = by.get("hp0_nc_noflush_hw_wr_16777216B", {}).get("bw_mbs", 0.0)
    acp = by.get("acp_push_64B_pl_aw_to_b", {}).get("stats", {}).get("p50_ns", 0.0)
    if acp <= 0.0:
        acp = by.get("acp_push_64B_e2e_l2warm", {}).get("stats", {}).get("p50_ns", 0.0)
    print(f"HP0 {hp:.0f} MB/s | ACP {acp:.0f} ns")
elif mod == 2:
    by = {r.get("mode", ""): r for r in d.get("results", [])}
    amp = by.get("amp_el1_lockdown_acp_l2", {}).get("stats", {}).get("p50_ns", 0.0)
    r5 = by.get("r5f_baremetal_tcm_k1", {}).get("stats", {}).get("p50_ns", 0.0)
    print(f"AMP {amp:.0f} ns | R5F {r5:.1f} ns")
elif mod == 3:
    ws = d.get("working_set", [])
    l1 = next((x["rand_ns"] for x in ws if x["bytes"] <= 16384), 0.0)
    l2 = next((x["rand_ns"] for x in ws if x["bytes"] >= 262144), 0.0)
    dd = next((x["rand_ns"] for x in ws if x["bytes"] >= 8388608), 0.0)
    print(f"L1 {l1:.1f} | L2 {l2:.1f} | DDR {dd:.0f} ns")
elif mod == 4:
    by = {r["name"]: r for r in d.get("results", [])}
    r5 = by.get("r5f_tcm_gic_100khz", {}).get("pl_irq_to_ack", {}).get("p50_ns", 0.0)
    el = by.get("el1_hardirq_100khz", {}).get("pl_irq_to_ack", {}).get("p50_ns", 0.0)
    print(f"R5F {r5:.0f} ns | EL1 {el/1000.0:.2f} us")
elif mod == 5:
    vs = d.get("variants", [])
    def k2_p50(lang_name):
        for v in vs:
            r = v.get("run", {})
            if r.get("lang") == lang_name and r.get("cores") == 1:
                for k in r.get("kernels", []):
                    if k.get("kernel") == "k2_matvec16":
                        return k.get("p50_ns", 0.0)
        return 0.0
    c99 = k2_p50("c99")
    neon = k2_p50("c11_neon_intrinsics")
    if c99 > 0 and neon > 0:
        print(f"NEON {neon:.0f} ns ({c99/neon:.1f}x vs C99)")
    else:
        print(f"{len(vs)} variants OK")
elif mod == 6:
    rs = d.get("results", [])
    ok_cnt = sum(1 for r in rs if r.get("run", {}).get("ieee_ok", True))
    print(f"{len(rs)} flag sets ({ok_cnt} IEEE OK)")
elif mod == 7:
    rs = d.get("results", [])
    big = [r for r in rs if r.get("bytes") == 4194304 and r.get("stages") == 64]
    if big:
        r = big[0]
        print(f"HLS {r.get('hls_hp1_e2e_us',0):.0f} vs 4C {r.get('a53_4c_neon_us',0):.0f} us")
    else:
        print("Roofline 64B-4MB OK")
elif mod == 8:
    by = {r["name"]: r for r in d.get("results", [])}
    p50 = by.get("el1_hardirq_100khz", {}).get("pl_irq_to_ack", {}).get("p50_ns", 0.0)
    mx = by.get("el1_hardirq_100khz", {}).get("pl_irq_to_ack", {}).get("max_ns", 0.0)
    base = root / "data/measured/20261224_k26c/mod08_frontend/PF0_clean_headless_irq.json"
    if base.is_file():
        bd = json.loads(base.read_text())
        bb = {r["name"]: r for r in bd.get("results", [])}
        bp = bb.get("el1_hardirq_100khz", {}).get("pl_irq_to_ack", {}).get("p50_ns", 0.0)
        print(f"PF3 {p50/1000:.2f} vs PF0 {bp/1000:.2f} us")
    else:
        print(f"PF3 p50 {p50/1000:.2f} / max {mx/1000:.2f} us")
elif mod == 9:
    im = d.get("interrupt_modes", [])
    fr = d.get("freertos_v10", [])
    fiq = next((x["p50_ns"] for x in im if "fiq" in x.get("mode", "")), 0.0)
    iq = next((x["p50_ns"] for x in fr if "isr_queue" in x.get("name", "")), 0.0)
    r51 = "R5F1 ON" if d.get("r5f1_present") else "R5F0"
    print(f"{r51} | FIQ {fiq:.0f} ns | RTOS {iq/1000:.2f} us")
elif mod == 10:
    mc = d.get("mixed_criticality_torture", [])
    th = d.get("thermal_soak_and_energy", {})
    tr = next((x["stats"]["max_ns"] for x in mc if x.get("name") == "el1_hardirq_100khz_torture"), 0.0)
    print(f"Soak {th.get('pwr_soak_avg_w',0):.2f}W | EL1 {tr/1000:.2f} us")
PY
}

run_one_mod() {
    local m="$1"
    local ov_start=$(( (DONE * 100) / TOTAL ))
    shm --module "$m" --overall "$ov_start" --mod-idx "$m" --mod-status 1 --mod-pct 5

    case "$m" in
      1)
        echo "=== [M01] PS-PL Datapaths (HPM0/1, ACP, HPC0, HP0, R5F LPD/BRAM) ==="
        shm --phase "01 PS-PL Datapaths" --subtest "Starting HPM/ACP/HPC0/HP0/R5F..." --paths 0x000B --mod-summary "Running..."
        sudo "$BIN/bench_ps_pl" --out "$OUT/mod01_ps_pl.json" --iters "$ITERS_M1" --cpu 3
        SUM=$(extract_summary 1 "$OUT/mod01_ps_pl.json")
        ;;
      2)
        echo "=== [M02] Core Scaling (1C/2C/4C), SMP vs Isol-RT vs AMP-EL1 vs R5F ==="
        shm --phase "02 Cores & OS" --subtest "RT Isolation & AMP EL1 + R5F" --paths 0x2008 --mod-summary "Running..."
        bash "$ROOT/os/scripts/setup_core_isolation.sh" rt
        sudo "$BIN/bench_cores_os" --out "$OUT/mod02_cores_rt.json" --bind affinity --mode-tag rt_isol --iters "$ITERS_M2"
        pin_ui_back
        SUM=$(extract_summary 2 "$OUT/mod02_cores_rt.json")
        ;;
      3)
        echo "=== [M03] Cache Hierarchy, Prefetcher, L2 Contention & False Sharing ==="
        shm --phase "03 Cache & Contention" --subtest "Working Set 4KB..32MB" --paths 0x2000 --mod-summary "Running..."
        sudo "$BIN/bench_cache" --out "$OUT/mod03_cache.json"
        SUM=$(extract_summary 3 "$OUT/mod03_cache.json")
        ;;
      4)
        echo "=== [M04] Dual-Domain IRQ Jitter (EL1 Hard-IRQ, UIO, R5F_0 TCM) ==="
        shm --phase "04 Dual-Domain IRQ" --subtest "100 kHz EL1 + R5F_0 GIC" --paths 0x0180 --mod-summary "Running..."
        bash "$ROOT/os/scripts/setup_core_isolation.sh" rt
        sudo "$BIN/bench_irq_jitter" --out "$OUT/mod04_irq.json" --tag live_pf3_rt $QUICK_M4
        SUM=$(extract_summary 4 "$OUT/mod04_irq.json")
        ;;
      5)
        echo "=== [M05] Language & Standard Comparison (C99..C23, C++11..23, NEON, ASM) ==="
        shm --phase "05 C/C++/NEON/ASM" --subtest "Compiling & timing 13 variants..." --paths 0x2000 --mod-summary "Running..."
        REPS="$REPS_M5" bash "$ROOT/benchmarks/05_lang_standards/run_lang_matrix.sh" "$OUT/mod05_lang.json"
        SUM=$(extract_summary 5 "$OUT/mod05_lang.json")
        ;;
      6)
        echo "=== [M06] Compiler Flag Matrix (GCC 13.3 + Clang & IEEE-754 Check) ==="
        shm --phase "06 Compiler Flags" --subtest "GCC & Clang optimizations..." --paths 0x2000 --mod-summary "Running..."
        bash "$ROOT/benchmarks/06_compiler_flags/run_flag_matrix.sh" "$OUT/mod06_flags.json"
        SUM=$(extract_summary 6 "$OUT/mod06_flags.json")
        ;;
      7)
        echo "=== [M07] Partitioning & Roofline Break-Even (A53 vs Vitis HLS) ==="
        shm --phase "07 Roofline & HLS" --subtest "HP1 Vitis HLS 64B..4MB" --paths 0x0060 --mod-summary "Running..."
        sudo "$BIN/bench_breakeven" --out "$OUT/mod07_breakeven.json"
        SUM=$(extract_summary 7 "$OUT/mod07_breakeven.json")
        ;;
      8)
        echo "=== [M08] Live PF3 Frontend Overhead (HDMI + Webserver active on cpu0-1) ==="
        shm --phase "08 Frontend Overhead" --subtest "Live PF3 vs PF0 Baseline" --paths 0x0088 --mod-summary "Measuring PF3..."
        sudo "$BIN/bench_ps_pl" --out "$OUT/mod08_pf3_live_ps_pl.json" --iters 30000 --cpu 3
        sudo "$BIN/bench_irq_jitter" --out "$OUT/mod08_pf3_live_irq.json" --tag PF3_live_ui --quick
        SUM=$(extract_summary 8 "$OUT/mod08_pf3_live_irq.json")
        # Restore M01 & M04 DONE badges after reusing their binaries for live PF3 measurement
        if [[ "$TARGET" == "all" ]]; then
            S1=$(extract_summary 1 "$OUT/mod01_ps_pl.json")
            S4=$(extract_summary 4 "$OUT/mod04_irq.json")
            shm --mod-idx 1 --mod-status 2 --mod-pct 100 --mod-summary "$S1"
            shm --mod-idx 4 --mod-status 2 --mod-pct 100 --mod-summary "$S4"
        fi
        ;;
      9)
        echo "=== [M09] Dual-R5F Split (R5F_0 + R5F_1) & FreeRTOS V10.6.1 ==="
        shm --phase "09 Dual-R5F & FreeRTOS" --subtest "Split R5F_0/1, FIQ, LPD-DMA & RTOS" --paths 0x4304 --mod-summary "Running..."
        K26C_SKIP_R5F_BUILD=1 bash "$ROOT/benchmarks/09_r5f_deep_dive/run_r5f_deep_dive.sh" "$OUT/mod09_r5f_deep.json"
        SUM=$(extract_summary 9 "$OUT/mod09_r5f_deep.json")
        ;;
      10)
        echo "=== [M10] Series Stress, All-Engines Torture, mlockall & Closed-Loop ==="
        shm --phase "10 Series Stress & QoS" --subtest "Torture, Page-Fault, Closed-Loop & Soak" --paths 0x31E8 --mod-summary "Running..."
        sudo "$BIN/bench_series_reliability" --out "$OUT/mod10_series_reliability.json" --soak-sec 4
        SUM=$(extract_summary 10 "$OUT/mod10_series_reliability.json")
        ;;
    esac

    DONE=$((DONE + 1))
    local ov_end=$(( (DONE * 100) / TOTAL ))
    shm --mod-idx "$m" --mod-status 2 --mod-pct 100 --mod-summary "$SUM" \
        --completed "$DONE" --overall "$ov_end" --log "[M0${m}] DONE -> $SUM"
    echo "[M0${m}] DONE -> $SUM"
}

for m in "${MODS[@]}"; do
    run_one_mod "$m"
done

shm --runner-state 2 --overall 100 --completed "$TOTAL" \
    --phase "BENCHMARKS COMPLETE" \
    --subtest "Results: data/measured/live_run" \
    --log "=== ALL ${TOTAL} MODULES COMPLETE ==="
echo "=== LIVE SUITE COMPLETE -> $OUT ==="
