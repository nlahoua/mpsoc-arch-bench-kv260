#!/usr/bin/env bash
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# Module 08: Quantitative Live UI & System Service Overhead Evaluation
# Compares:
#   PF0: Clean Headless (gdm3, kria-dashboard, HDMI 3D, Webserver ALL OFF)
#   PF1: Three.js Webserver (20 Hz WS) ON
#   PF2: HDMI 1080p Mali-400 3D + Three.js Webserver ON (unpinned Linux SMP)
#   PF3: HDMI 1080p Mali-400 3D + Three.js Webserver pinned to cpu0-1 (RT isolated on cpu2-3 + R5F)
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
OUT_DIR="${1:-$ROOT/data/measured/latest/mod08_frontend}"
BIN_DIR="${2:-$ROOT/build}"
mkdir -p "$OUT_DIR"

cleanup_viz() {
    sudo pkill -f k26c_viz_hdmi >/dev/null 2>&1 || true
    sudo pkill -f "web/server.py" >/dev/null 2>&1 || true
    sleep 0.5
}
trap cleanup_viz EXIT

run_pf() {
    local tag="$1"
    echo "=== [Module 08] Running $tag ==="
    python3 "$ROOT/analysis/logger.py" --scenario "$tag" --run-id "$tag" --duration-sec 20 --sample-hz 2 --out-dir "$OUT_DIR" &
    local lpid=$!
    sleep 1.0
    sudo "$BIN_DIR/bench_ps_pl" --out "$OUT_DIR/${tag}_ps_pl.json" --iters 50000 --cpu 3
    sudo "$BIN_DIR/bench_irq_jitter" --out "$OUT_DIR/${tag}_irq.json" --tag "$tag" --quick
    wait "$lpid" || true
}

bash "$ROOT/os/scripts/stop_perf_eaters.sh"
bash "$ROOT/os/scripts/setup_core_isolation.sh" rt
run_pf "PF0_clean_headless"

# PF1: Three.js Webserver ON
python3 "$ROOT/web/server.py" --port 8080 --hz 20 >"$OUT_DIR/web_pf1.log" 2>&1 &
sleep 1.0
run_pf "PF1_webserver_only"
cleanup_viz

# PF2: HDMI 3D + Webserver unpinned SMP
bash "$ROOT/os/scripts/setup_core_isolation.sh" smp
python3 "$ROOT/web/server.py" --port 8080 --hz 20 >"$OUT_DIR/web_pf2.log" 2>&1 &
sudo env LD_LIBRARY_PATH="/home/ubuntu/mali-test/lib" "$ROOT/engine/k26c_viz_hdmi" --refresh 50 --vsync 2 >"$OUT_DIR/hdmi_pf2.log" 2>&1 &
sleep 1.5
run_pf "PF2_hdmi_web_smp"
cleanup_viz

# PF3: HDMI 3D + Webserver pinned to cpu0-1, benchmarks on isolated cpu2-3 + R5F
bash "$ROOT/os/scripts/setup_core_isolation.sh" rt
taskset -c 0-1 python3 "$ROOT/web/server.py" --port 8080 --hz 20 >"$OUT_DIR/web_pf3.log" 2>&1 &
sudo env LD_LIBRARY_PATH="/home/ubuntu/mali-test/lib" taskset -c 0-1 "$ROOT/engine/k26c_viz_hdmi" --refresh 50 --vsync 2 >"$OUT_DIR/hdmi_pf3.log" 2>&1 &
sleep 1.5
run_pf "PF3_hdmi_web_isol"

# Also capture verified 1080p Mali-400 screenshots!
cleanup_viz
mkdir -p "$OUT_DIR/shots"
sudo env LD_LIBRARY_PATH="/home/ubuntu/mali-test/lib" "$ROOT/engine/k26c_viz_hdmi" --capture-shots "$OUT_DIR/shots" --refresh 50 --vsync 2 || true
echo "[08_frontend_overhead] Complete -> $OUT_DIR"
