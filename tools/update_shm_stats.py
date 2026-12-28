#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""Populate /dev/shm/kv260_bench_state v3 statistical comparison graphs from run_001..run_NNN."""
from __future__ import annotations

import ctypes
import json
import math
import mmap
import os
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "web"))
import server  # noqa: E402


def _load(p: Path):
    if not p.is_file():
        return None
    try:
        return json.loads(p.read_text(encoding="utf-8", errors="replace"))
    except Exception:
        return None


def _by_name(lst, key="name"):
    return {x.get(key): x for x in (lst or []) if isinstance(x, dict)}


def _calc(vals: list[float]):
    c = [float(v) for v in vals if v is not None and v > 0.0 and math.isfinite(float(v))]
    if not c:
        return 0.0, 0.0, 0.0, 0.0
    mu = sum(c) / len(c)
    sd = math.sqrt(sum((v - mu) ** 2 for v in c) / (len(c) - 1)) if len(c) > 1 else 0.0
    return mu, sd, min(c), max(c)


def push_stats_to_shm(stat_root: Path, run_total: int = 100) -> None:
    run_dirs = sorted(p for p in stat_root.glob("run_*") if p.is_dir())
    if not run_dirs:
        return
    # 0=HPM0 p50, 1=ACP64 p50, 2=EL1 IRQ p50, 3=EL1 IRQ Max, 4=AMP EL1, 5=R5F0 IRQ p50, 6=FreeRTOS ISR->Q, 7=PL HLS 64B 1stg
    arch_vals: list[list[float]] = [[] for _ in range(8)]
    series: list[list[float]] = [[] for _ in range(4)]

    for rd in run_dirs[-100:]:
        d1 = _load(rd / "mod01_ps_pl.json")
        hpm0 = acp64 = 0.0
        if d1:
            bn = _by_name(d1.get("results"))
            hpm0 = float((bn.get("hpm0_fpd_mmio_rd32") or {}).get("stats", {}).get("p50_ns", 0.0))
            acp64 = float((bn.get("acp_push_64B_e2e_l2warm") or {}).get("stats", {}).get("p50_ns", 0.0))
            if hpm0 > 0:
                arch_vals[0].append(hpm0)
            if acp64 > 0:
                arch_vals[1].append(acp64)

        d2 = _load(rd / "mod02_cores_rt.json")
        if d2:
            bm = _by_name(d2.get("results"), key="mode")
            amp = float((bm.get("amp_el1_lockdown_acp_l2") or {}).get("stats", {}).get("p50_ns", 0.0))
            if amp > 0:
                arch_vals[4].append(amp)

        d4 = _load(rd / "mod04_irq_rt_idleoff.json")
        el1_mx = r5_mx = 0.0
        if d4:
            bn = _by_name(d4.get("results"))
            el1_p50 = float((bn.get("el1_hardirq_100khz") or {}).get("pl_irq_to_ack", {}).get("p50_ns", 0.0))
            el1_mx = float((bn.get("el1_hardirq_100khz") or {}).get("pl_irq_to_ack", {}).get("max_ns", 0.0))
            r5_p50 = float((bn.get("r5f_tcm_gic_100khz") or {}).get("pl_irq_to_ack", {}).get("p50_ns", 0.0))
            r5_mx = float((bn.get("r5f_tcm_gic_100khz") or {}).get("pl_irq_to_ack", {}).get("max_ns", 0.0))
            if el1_p50 > 0:
                arch_vals[2].append(el1_p50)
            if el1_mx > 0:
                arch_vals[3].append(el1_mx)
            if r5_p50 > 0:
                arch_vals[5].append(r5_p50)

        d9 = _load(rd / "mod09_r5f_deep.json")
        if d9:
            fr = _by_name(d9.get("freertos_v10"))
            rtos = float((fr.get("freertos_v10_isr_queue_wakeup") or {}).get("p50_ns", 0.0))
            if rtos > 0:
                arch_vals[6].append(rtos)

        d10 = _load(rd / "mod10_series_reliability.json")
        if d10:
            cl = _by_name(d10.get("closed_loop_turnaround"))
            hls = float((cl.get("cl_pl_hls_hp1_64b_1stg") or {}).get("stats", {}).get("p50_ns", 0.0))
            if hls > 0:
                arch_vals[7].append(hls)

        series[0].append(acp64)
        series[1].append(hpm0)
        series[2].append(el1_mx)
        series[3].append(r5_mx)

    mm, shm = server.open_shm()
    shm.stat_run_cur = len(run_dirs)
    shm.stat_run_total = max(run_total, len(run_dirs))
    for i in range(8):
        mu, sd, mn, mx = _calc(arch_vals[i])
        shm.stat_arch_mean[i] = mu
        shm.stat_arch_sd[i] = sd
        shm.stat_arch_min[i] = mn
        shm.stat_arch_max[i] = mx
    for tr in range(4):
        for k in range(100):
            shm.stat_series[tr][k] = series[tr][k] if k < len(series[tr]) else 0.0
    shm.seq = (shm.seq + 1) & 0xFFFFFFFF
    del shm
    mm.close()


if __name__ == "__main__":
    p = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "data/measured/20261224_k26c_stat_N100"
    tot = int(sys.argv[2]) if len(sys.argv) > 2 else 100
    push_stats_to_shm(p, tot)
    print(f"[update_shm_stats] Updated SHM from {p} (total={tot})")
