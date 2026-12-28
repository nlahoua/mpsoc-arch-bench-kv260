#!/usr/bin/env bash
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# Turnkey launcher for the synchronized 1080p HDMI + Three.js Webserver Live Cockpit UI.
# Runs UI strictly on cpu0-1 (PF3 core-partitioned mode), leaving cpu2-3 + R5F_0 isolated for RT benchmarks.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
DIST="$ROOT/hardware/package/dist"
MALI_LIB="/home/ubuntu/mali-test/lib"
PORT="${PORT:-8080}"

if [[ ! -e /dev/kv260_bench ]]; then
    echo "[start_live_ui] /dev/kv260_bench missing -> loading overlay, kmod & R5F_0 firmware..."
    if [[ -f "$ROOT/hardware/driver/kv260_bench_kmod.ko" && ! -f "$DIST/kv260_bench_kmod.ko" ]]; then
        cp -f "$ROOT/hardware/driver/kv260_bench_kmod.ko" "$DIST/"
    fi
    if [[ -f "$ROOT/firmware/r5f_baremetal/build/k26c_r5f_bench.elf" && ! -f "$DIST/k26c_r5f_bench.elf" ]]; then
        cp -f "$ROOT/firmware/r5f_baremetal/build/k26c_r5f_bench.elf" "$DIST/"
    fi
    if [[ -f "$ROOT/firmware/r5f_deep/build/k26c_r5f1_stress.elf" && ! -f "$DIST/k26c_r5f1_stress.elf" ]]; then
        cp -f "$ROOT/firmware/r5f_deep/build/k26c_r5f1_stress.elf" "$DIST/"
    fi
    bash "$ROOT/hardware/package/install_on_kv260.sh" "$DIST"
fi

echo "[start_live_ui] Stopping desktop/old UI processes..."
bash "$ROOT/os/scripts/stop_perf_eaters.sh"
bash "$ROOT/os/scripts/setup_core_isolation.sh" rt

if [[ -e /dev/shm/kv260_bench_state ]]; then
    sudo chmod 0666 /dev/shm/kv260_bench_state || true
fi
if [[ -x "$ROOT/build/k26c_shm_ctl" ]]; then
    "$ROOT/build/k26c_shm_ctl" --init
    sudo chmod 0666 /dev/shm/kv260_bench_state || true
fi

echo "[start_live_ui] Launching 1080p HDMI Mali-400 Cockpit on cpu0-1..."
nohup sudo env LD_LIBRARY_PATH="$MALI_LIB" taskset -c 0-1 \
    "$ROOT/engine/k26c_viz_hdmi" --refresh 50 --vsync 2 --live-shot /tmp/k26c_hdmi_live.ppm \
    >/tmp/k26c_hdmi.log 2>&1 < /dev/null &
HDMI_PID=$!

echo "[start_live_ui] Launching Three.js Webserver on 0.0.0.0:${PORT} (cpu0-1, 20 Hz WS)..."
nohup taskset -c 0-1 python3 "$ROOT/web/server.py" --host 0.0.0.0 --port "$PORT" --hz 20 \
    >/tmp/k26c_web.log 2>&1 < /dev/null &
WEB_PID=$!

sleep 1.6
if kill -0 "$WEB_PID" 2>/dev/null && curl -sf "http://127.0.0.1:${PORT}/api/state" >/dev/null; then
    echo "[start_live_ui] Webserver READY -> http://192.168.137.2:${PORT} (PID=$WEB_PID)"
else
    echo "[start_live_ui] ERROR: Webserver failed! Log:" >&2
    cat /tmp/k26c_web.log >&2 || true
    exit 1
fi

if pgrep -f k26c_viz_hdmi >/dev/null 2>&1; then
    echo "[start_live_ui] HDMI 1080p Cockpit READY (launcher PID=$HDMI_PID)"
    head -n 8 /tmp/k26c_hdmi.log || true
else
    echo "[start_live_ui] WARN: k26c_viz_hdmi exited! Log:" >&2
    cat /tmp/k26c_hdmi.log >&2 || true
fi
