#!/usr/bin/env bash
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# Cleanly stops ALL background UI & system services (gdm3, kria-dashboard, HDMI 3D viz, Three.js webserver)
# so definitive baseline benchmarks run uncontaminated.
set -euo pipefail
echo "[stop_perf_eaters] Stopping gdm3, kria-dashboard, k26c_viz_hdmi, web/server.py..."
sudo systemctl stop gdm3 >/dev/null 2>&1 || true
sudo snap stop kria-dashboard >/dev/null 2>&1 || true
sudo pkill -f k26c_viz_hdmi >/dev/null 2>&1 || true
sudo pkill -f "web/server.py" >/dev/null 2>&1 || true
sleep 0.5
echo "[stop_perf_eaters] All frontends stopped."
