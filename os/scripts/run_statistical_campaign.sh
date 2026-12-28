#!/usr/bin/env bash
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# Statistical Multi-Run Campaign Harness (N = 100 independent runs) for Kria KV260 / K26C.
# Runs Modules 01..07, 09, 10 in clean PF0 headless mode with INA260 + AMS logging,
# caches M05/M06 binaries & A53 crystal clock once, updates SHM v3 live graphs per run,
# then runs PF3 (HDMI + Webserver isolated cpu0-1) repeated N times for Module 08.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
BIN="$ROOT/build"
RUNS=100
START_RUN=1
KEEP_UI=0
OUT="$ROOT/data/measured/20261224_k26c_stat_N100"
ITERS_M1="${ITERS_M1:-10000}"
ITERS_M2="${ITERS_M2:-10000}"
REPS_M5="${REPS_M5:-150}"

while [[ $# -gt 0 ]]; do
    case "$1" in
        --runs)      RUNS="$2"; shift 2 ;;
        --start-run) START_RUN="$2"; shift 2 ;;
        --out)       OUT="$2"; shift 2 ;;
        --keep-ui)   KEEP_UI=1; shift ;;
        *) echo "Unknown arg: $1" >&2; exit 1 ;;
    esac
done

mkdir -p "$OUT"
echo "=== K26C Statistical Campaign: Run ${START_RUN}..${RUNS} -> ${OUT} ==="

if [[ "$KEEP_UI" -eq 0 ]]; then
    bash "$ROOT/os/scripts/stop_perf_eaters.sh"
fi
bash "$ROOT/os/scripts/setup_core_isolation.sh" rt

# Ensure binaries & R5F firmwares are installed once (never re-install per loop!)
sudo install -m 0644 "$ROOT/firmware/r5f_deep/build/k26c_r5f0_deep.elf"   /lib/firmware/k26c_r5f0_deep.elf
sudo install -m 0644 "$ROOT/firmware/r5f_deep/build/k26c_r5f1_stress.elf" /lib/firmware/k26c_r5f1_stress.elf
sudo install -m 0644 "$ROOT/firmware/r5f_deep/build/k26c_r5f_lockstep.elf" /lib/firmware/k26c_r5f_lockstep.elf
sudo install -m 0644 "$ROOT/firmware/r5f_deep/build/k26c_r5f_freertos.elf" /lib/firmware/k26c_r5f_freertos.elf

# Calibrate A53 crystal clock once to skip 69x redundant 20ms waits per run
export K26C_A53_GHZ="1.334700"
export K26C_CACHE_BINS=1
export K26C_NO_SHM=1
export K26C_FAST_STAT=1
export K26C_FAST_FLAGS=1
export K26C_SKIP_R5F_BUILD=1

FLAG="/tmp/k26c_stat_stop_global"
rm -f "$FLAG"
python3 - "$OUT/sysfs_telemetry.csv" "$FLAG" <<'PY' &
import csv, glob, pathlib, sys, time
out_p, flag_p = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])
ina, ams = None, None
for d in sorted(glob.glob("/sys/class/hwmon/hwmon*")):
    try:
        nm = (pathlib.Path(d) / "name").read_text().strip().lower()
        if "ina260" in nm: ina = pathlib.Path(d)
        elif "ams" in nm: ams = pathlib.Path(d)
    except OSError:
        pass
def rf(p, s=1.0):
    try: return float(p.read_text().strip()) * s
    except Exception: return 0.0
t0 = time.monotonic()
t_off = 0.0
mode = "a" if (out_p.exists() and out_p.stat().st_size > 0) else "w"
if mode == "a":
    try:
        last_ln = out_p.read_text(errors="ignore").strip().splitlines()[-1]
        t_off = float(last_ln.split(",")[0]) + 1.0
    except Exception:
        t_off = 0.0
with out_p.open(mode, newline="") as fh:
    w = csv.writer(fh)
    if mode == "w":
        w.writerow(["t_s", "power_mw", "voltage_mv", "current_ma", "temp_lpd_c", "temp_fpd_c", "temp_pl_c"])
    while not flag_p.exists():
        w.writerow([
            f"{t_off + time.monotonic()-t0:.2f}",
            f"{rf(ina/'power1_input', 1e-3):.1f}" if ina else "0",
            f"{rf(ina/'in1_input', 1.0):.1f}" if ina else "0",
            f"{rf(ina/'curr1_input', 1.0):.1f}" if ina else "0",
            f"{rf(ams/'temp1_input', 1e-3):.2f}" if ams else "0",
            f"{rf(ams/'temp2_input', 1e-3):.2f}" if ams else "0",
            f"{rf(ams/'temp3_input', 1e-3):.2f}" if ams else "0",
        ])
        fh.flush()
        time.sleep(1.0)
PY
LOGGER_PID=$!
trap 'touch "$FLAG"; wait "$LOGGER_PID" 2>/dev/null || true; rm -f "$FLAG"' EXIT

T_START=$(date +%s)
for r in $(seq "$START_RUN" "$RUNS"); do
    RDIR=$(printf "%s/run_%03d" "$OUT" "$r")
    mkdir -p "$RDIR/mod08_frontend"
    t0=$(date +%s)

    sudo -E "$BIN/bench_ps_pl" --out "$RDIR/mod01_ps_pl.json" --iters "$ITERS_M1" --cpu 3 --fast >/dev/null
    sudo -E "$BIN/bench_cores_os" --out "$RDIR/mod02_cores_rt.json" --bind affinity --mode-tag rt_isol --iters "$ITERS_M2" >/dev/null
    sudo -E "$BIN/bench_cache" --out "$RDIR/mod03_cache.json" --fast >/dev/null
    sudo -E "$BIN/bench_irq_jitter" --out "$RDIR/mod04_irq_rt_idleoff.json" --tag "n${r}_rt" --fast >/dev/null
    REPS="$REPS_M5" bash "$ROOT/benchmarks/05_lang_standards/run_lang_matrix.sh" "$RDIR/mod05_lang.json" >/dev/null
    bash "$ROOT/benchmarks/06_compiler_flags/run_flag_matrix.sh" "$RDIR/mod06_flags.json" >/dev/null
    sudo -E "$BIN/bench_breakeven" --out "$RDIR/mod07_breakeven.json" --fast >/dev/null
    bash "$ROOT/benchmarks/09_r5f_deep_dive/run_r5f_deep_dive.sh" "$RDIR/mod09_r5f_deep.json" >/dev/null
    sudo -E "$BIN/bench_series_reliability" --out "$RDIR/mod10_series_reliability.json" --fast >/dev/null

    cp -f "$RDIR/mod01_ps_pl.json" "$RDIR/mod08_frontend/PF0_clean_headless_ps_pl.json"
    cp -f "$RDIR/mod04_irq_rt_idleoff.json" "$RDIR/mod08_frontend/PF0_clean_headless_irq.json"

    # Update live SHM v3 statistical comparison graphs every run!
    python3 "$ROOT/tools/update_shm_stats.py" "$OUT" "$RUNS" >/dev/null 2>&1 || true

    dt=$(( $(date +%s) - t0 ))
    tot=$(( $(date +%s) - T_START ))
    if [[ "$r" -le 3 ]] || (( r % 5 == 0 )) || [[ "$r" -eq "$RUNS" ]]; then
        echo "[STAT] Run ${r}/${RUNS} done in ${dt}s (elapsed=${tot}s)"
    fi
done

touch "$FLAG"
wait "$LOGGER_PID" 2>/dev/null || true
rm -f "$FLAG"
rm -rf /tmp/k26c_mod05 /tmp/k26c_mod06

# Start PF3 Live Cockpit UI (if not already running) and collect N repeated PF3 runs for Module 08
if [[ "$KEEP_UI" -eq 0 ]]; then
    echo "=== Starting PF3 Live Cockpit UI (HDMI 1080p + Webserver :8080) for M08 PF3 (N=${RUNS}) ==="
    bash "$ROOT/os/scripts/start_live_ui.sh"
    sleep 1.2
fi
for r in $(seq 1 "$RUNS"); do
    RDIR=$(printf "%s/run_%03d/mod08_frontend" "$OUT" "$r")
    sudo -E "$BIN/bench_ps_pl" --out "$RDIR/PF3_hdmi_web_isol_ps_pl.json" --iters 5000 --cpu 3 --fast >/dev/null
    sudo -E "$BIN/bench_irq_jitter" --out "$RDIR/PF3_hdmi_web_isol_irq.json" --tag "n${r}_pf3" --fast >/dev/null
    if (( r % 20 == 0 )) || [[ "$r" -eq "$RUNS" ]]; then
        echo "[STAT PF3] Run ${r}/${RUNS} done"
    fi
done

python3 "$ROOT/tools/update_shm_stats.py" "$OUT" "$RUNS" >/dev/null 2>&1 || true
cat > "$OUT/campaign_meta.json" <<EOF
{
  "runs": ${RUNS},
  "timestamp_utc": "$(date -u +%Y-%m-%dT%H:%M:%SZ)",
  "iters_m1": ${ITERS_M1},
  "iters_m2": ${ITERS_M2},
  "reps_m5": ${REPS_M5},
  "kernel": "$(uname -r)",
  "host": "$(hostname)",
  "total_elapsed_sec": $(( $(date +%s) - T_START ))
}
EOF
echo "=== STATISTICAL CAMPAIGN COMPLETE (N=${RUNS}, total=$(( $(date +%s) - T_START ))s) -> ${OUT} ==="
