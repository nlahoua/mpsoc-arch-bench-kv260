#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""Zero-dependency HTTP + RFC-6455 WebSocket server for KV260/K26C Live Cockpit UI.

Reads /dev/shm/kv260_bench_state (K26cTelemetryShm v3, 3376 bytes) at 20 Hz,
broadcasts JSON over WebSocket to all connected browsers, synchronizes interactive
3D camera/explode updates back to HDMI 1080p Mali-400, and exposes REST/WS endpoints
to start/stop live benchmark runs pinned to isolated cpu2-3 + Dual R5F_0/1.
"""
from __future__ import annotations

import argparse
import asyncio
import base64
import ctypes
import glob
import hashlib
import json
import mimetypes
import mmap
import os
import signal
import struct
import time
from collections import deque
from pathlib import Path
from typing import Deque, Optional, Set

WS_GUID = "258EAFA5-E914-47DA-95AB-C5AB0DC85B11"
SHM_FILE = "/dev/shm/kv260_bench_state"
SHM_MAGIC = 0x4B323656
SHM_VERSION = 3
PPM_BINS = 48
NUM_CORES = 6
NUM_MODULES = 10
LIVE_LOG_LINES = 4
STAT_MAX_RUNS = 100
STAT_ARCH_CNT = 8
ROOT_DIR = Path(__file__).resolve().parent.parent


class K26cTelemetryShm(ctypes.Structure):
    _fields_ = [
        ("magic", ctypes.c_uint32),
        ("version", ctypes.c_uint32),
        ("seq", ctypes.c_uint32),
        ("active_module", ctypes.c_uint32),
        ("active_paths", ctypes.c_uint32),
        ("progress_pct", ctypes.c_uint32),
        ("frontend_mode", ctypes.c_uint32),
        ("phase_label", ctypes.c_char * 64),
        ("subtest_label", ctypes.c_char * 64),
        ("core_mode", ctypes.c_uint32 * NUM_CORES),
        ("core_load_pct", ctypes.c_float * NUM_CORES),
        ("core_freq_mhz", ctypes.c_float * NUM_CORES),
        ("throughput_mbs", ctypes.c_float),
        ("lat_p50_ns", ctypes.c_float),
        ("lat_p99_ns", ctypes.c_float),
        ("lat_p9999_ns", ctypes.c_float),
        ("lat_max_ns", ctypes.c_float),
        ("irq_jitter_max_us", ctypes.c_float),
        ("l1_miss_pct", ctypes.c_float),
        ("l2_miss_pct", ctypes.c_float),
        ("l2_occupancy_hint", ctypes.c_float),
        ("power_w", ctypes.c_float),
        ("voltage_v", ctypes.c_float),
        ("current_a", ctypes.c_float),
        ("temp_lpd_c", ctypes.c_float),
        ("temp_fpd_c", ctypes.c_float),
        ("temp_pl_c", ctypes.c_float),
        ("hist_x_ns", ctypes.c_float * PPM_BINS),
        ("hist_ccdf", ctypes.c_float * PPM_BINS),
        ("cam_yaw_deg", ctypes.c_float),
        ("cam_pitch_deg", ctypes.c_float),
        ("cam_dist", ctypes.c_float),
        ("explode_factor", ctypes.c_float),
        ("cam_seq", ctypes.c_uint32),
        ("timestamp_ns", ctypes.c_uint64),
        # v2 Live Test-Runner State
        ("runner_state", ctypes.c_uint32),
        ("overall_progress_pct", ctypes.c_uint32),
        ("elapsed_sec", ctypes.c_uint32),
        ("total_modules", ctypes.c_uint32),
        ("completed_modules", ctypes.c_uint32),
        ("log_seq", ctypes.c_uint32),
        ("mod_status", ctypes.c_uint32 * NUM_MODULES),
        ("mod_progress", ctypes.c_float * NUM_MODULES),
        ("mod_summary", (ctypes.c_char * 48) * NUM_MODULES),
        ("live_log", (ctypes.c_char * 80) * LIVE_LOG_LINES),
        # v3 N=100 Statistical Comparison Graphs
        ("stat_run_cur", ctypes.c_uint32),
        ("stat_run_total", ctypes.c_uint32),
        ("stat_arch_mean", ctypes.c_float * STAT_ARCH_CNT),
        ("stat_arch_sd", ctypes.c_float * STAT_ARCH_CNT),
        ("stat_arch_min", ctypes.c_float * STAT_ARCH_CNT),
        ("stat_arch_max", ctypes.c_float * STAT_ARCH_CNT),
        ("stat_series", (ctypes.c_float * STAT_MAX_RUNS) * 4),
        ("reserved", ctypes.c_uint32 * 8),
    ]


def _cstr(raw) -> str:
    if isinstance(raw, (bytes, bytearray)):
        b = bytes(raw)
    elif hasattr(raw, "value"):
        b = bytes(raw.value)
    else:
        b = bytes(raw)
    return b.split(b"\x00", 1)[0].decode("utf-8", errors="ignore")


def push_shm_log(s: K26cTelemetryShm, msg: str) -> None:
    clean = msg.replace("\r", "").replace("\n", " ").strip()
    if not clean:
        return
    enc = clean.encode("utf-8", errors="ignore")[:79]
    for i in range(LIVE_LOG_LINES - 1):
        s.live_log[i].value = s.live_log[i + 1].value
    s.live_log[LIVE_LOG_LINES - 1].value = enc
    s.log_seq = (s.log_seq + 1) & 0xFFFFFFFF
    s.seq = (s.seq + 1) & 0xFFFFFFFF


class SysfsSampler:
    def __init__(self) -> None:
        self.ina_dir: Optional[Path] = None
        self.ams_dir: Optional[Path] = None
        self.prev_cpu = None
        for d in sorted(glob.glob("/sys/class/hwmon/hwmon*")):
            try:
                name = Path(d, "name").read_text().strip().lower()
                if "ina260" in name:
                    self.ina_dir = Path(d)
                elif "ams" in name:
                    self.ams_dir = Path(d)
            except OSError:
                pass

    def _rf(self, p: Path, scale: float = 1.0) -> float:
        try:
            return float(p.read_text().strip()) * scale
        except Exception:
            return 0.0

    def sample_into(self, shm: K26cTelemetryShm) -> None:
        if self.ina_dir:
            pw = self._rf(self.ina_dir / "power1_input", 1e-6)
            if pw > 0.01:
                shm.power_w = pw
            vv = self._rf(self.ina_dir / "in1_input", 1e-3)
            if vv > 0.1:
                shm.voltage_v = vv
            ca = self._rf(self.ina_dir / "curr1_input", 1e-3)
            if ca > 0.01:
                shm.current_a = ca
        if self.ams_dir:
            tl = self._rf(self.ams_dir / "temp1_input", 1e-3)
            tf = self._rf(self.ams_dir / "temp2_input", 1e-3)
            tp = self._rf(self.ams_dir / "temp3_input", 1e-3)
            if tl > 1.0:
                shm.temp_lpd_c = tl
            if tf > 1.0:
                shm.temp_fpd_c = tf
            if tp > 1.0:
                shm.temp_pl_c = tp
        try:
            cur = {}
            for line in Path("/proc/stat").read_text().splitlines():
                parts = line.split()
                if len(parts) >= 5 and parts[0].startswith("cpu") and parts[0][3:].isdigit():
                    idx = int(parts[0][3:])
                    nums = [int(x) for x in parts[1:]]
                    idle = nums[3] + (nums[4] if len(nums) > 4 else 0)
                    cur[idx] = (idle, sum(nums))
            if self.prev_cpu is not None:
                for idx in range(4):
                    if idx in cur and idx in self.prev_cpu:
                        dt = cur[idx][1] - self.prev_cpu[idx][1]
                        di = cur[idx][0] - self.prev_cpu[idx][0]
                        if dt > 0:
                            shm.core_load_pct[idx] = max(0.0, min(100.0, 100.0 * (dt - di) / dt))
                    f = self._rf(Path(f"/sys/devices/system/cpu/cpu{idx}/cpufreq/scaling_cur_freq"), 1e-3)
                    if f > 0:
                        shm.core_freq_mhz[idx] = f
            self.prev_cpu = cur
        except OSError:
            pass
        rp_map = {}
        for p in Path("/sys/class/remoteproc").glob("remoteproc*"):
            try:
                nm = (p / "name").read_text().strip()
                if "r5f_0" in nm:
                    rp_map[0] = p
                elif "r5f_1" in nm:
                    rp_map[1] = p
            except OSError:
                pass
        for r in range(2):
            rp = rp_map.get(r)
            if rp is None:
                shm.core_mode[4 + r] = 0
                shm.core_load_pct[4 + r] = 0.0
                shm.core_freq_mhz[4 + r] = 0.0
                continue
            try:
                st = (rp / "state").read_text().strip()
                if st == "running":
                    fw = (rp / "firmware").read_text().strip() if (rp / "firmware").is_file() else ""
                    if "freertos" in fw:
                        shm.core_mode[4 + r] = 5
                    elif "lockstep" in fw:
                        shm.core_mode[4 + r] = 6
                    else:
                        shm.core_mode[4 + r] = 4
                    shm.core_freq_mhz[4 + r] = 381.07
                    busy = shm.active_module in (1, 2, 4, 9, 10)
                    shm.core_load_pct[4 + r] = (88.0 if r == 0 else 72.0) if busy else 14.0
                else:
                    shm.core_mode[4 + r] = 0
                    shm.core_load_pct[4 + r] = 0.0
                    shm.core_freq_mhz[4 + r] = 0.0
            except OSError:
                shm.core_mode[4 + r] = 0
                shm.core_load_pct[4 + r] = 0.0
                shm.core_freq_mhz[4 + r] = 0.0


def shm_to_dict(s: K26cTelemetryShm, runner_active: bool = False,
                console_tail: Optional[list[str]] = None) -> dict:
    return {
        "seq": int(s.seq),
        "module": int(s.active_module),
        "paths": int(s.active_paths),
        "progress": int(s.progress_pct),
        "frontend_mode": int(s.frontend_mode),
        "phase": _cstr(s.phase_label),
        "subtest": _cstr(s.subtest_label),
        "runner_state": int(s.runner_state),
        "runner_active": bool(runner_active),
        "overall_progress": int(s.overall_progress_pct),
        "elapsed_sec": int(s.elapsed_sec),
        "total_modules": int(s.total_modules or NUM_MODULES),
        "completed_modules": int(s.completed_modules),
        "log_seq": int(s.log_seq),
        "mod_status": [int(s.mod_status[i]) for i in range(NUM_MODULES)],
        "mod_progress": [round(float(s.mod_progress[i]), 1) for i in range(NUM_MODULES)],
        "mod_summary": [_cstr(s.mod_summary[i]) for i in range(NUM_MODULES)],
        "live_log": [_cstr(s.live_log[i]) for i in range(LIVE_LOG_LINES)],
        "console_tail": list(console_tail) if console_tail is not None else [],
        "core_mode": [int(s.core_mode[i]) for i in range(NUM_CORES)],
        "core_load": [round(float(s.core_load_pct[i]), 1) for i in range(NUM_CORES)],
        "core_freq": [round(float(s.core_freq_mhz[i]), 1) for i in range(NUM_CORES)],
        "bw_mbs": round(float(s.throughput_mbs), 2),
        "p50_ns": round(float(s.lat_p50_ns), 1),
        "p99_ns": round(float(s.lat_p99_ns), 1),
        "p9999_ns": round(float(s.lat_p9999_ns), 1),
        "max_ns": round(float(s.lat_max_ns), 1),
        "irq_jit_us": round(float(s.irq_jitter_max_us), 3),
        "l1_miss": round(float(s.l1_miss_pct), 2),
        "l2_miss": round(float(s.l2_miss_pct), 2),
        "power_w": round(float(s.power_w), 3),
        "voltage_v": round(float(s.voltage_v), 2),
        "current_a": round(float(s.current_a), 3),
        "temp_lpd": round(float(s.temp_lpd_c), 1),
        "temp_fpd": round(float(s.temp_fpd_c), 1),
        "temp_pl": round(float(s.temp_pl_c), 1),
        "hist_x": [round(float(s.hist_x_ns[i]), 1) for i in range(PPM_BINS)],
        "hist_y": [float(s.hist_ccdf[i]) for i in range(PPM_BINS)],
        "stat_run_cur": int(s.stat_run_cur),
        "stat_run_total": int(s.stat_run_total),
        "stat_arch_mean": [round(float(s.stat_arch_mean[i]), 1) for i in range(STAT_ARCH_CNT)],
        "stat_arch_sd": [round(float(s.stat_arch_sd[i]), 1) for i in range(STAT_ARCH_CNT)],
        "stat_arch_min": [round(float(s.stat_arch_min[i]), 1) for i in range(STAT_ARCH_CNT)],
        "stat_arch_max": [round(float(s.stat_arch_max[i]), 1) for i in range(STAT_ARCH_CNT)],
        "stat_series": [[round(float(s.stat_series[tr][k]), 1) for k in range(STAT_MAX_RUNS)] for tr in range(4)],
        "cam": {
            "yaw": round(float(s.cam_yaw_deg), 2),
            "pitch": round(float(s.cam_pitch_deg), 2),
            "dist": round(float(s.cam_dist), 2),
            "explode": round(float(s.explode_factor), 2),
            "seq": int(s.cam_seq),
        },
    }


def open_shm() -> tuple[mmap.mmap, K26cTelemetryShm]:
    size = ctypes.sizeof(K26cTelemetryShm)
    try:
        fd = os.open(SHM_FILE, os.O_RDWR)
    except FileNotFoundError:
        fd = os.open(SHM_FILE, os.O_CREAT | os.O_RDWR, 0o666)
        try:
            os.fchmod(fd, 0o666)
        except OSError:
            pass
    os.ftruncate(fd, size)
    mm = mmap.mmap(fd, size, mmap.MAP_SHARED, mmap.PROT_READ | mmap.PROT_WRITE)
    os.close(fd)
    s = K26cTelemetryShm.from_buffer(mm)
    if s.magic != SHM_MAGIC or s.version != SHM_VERSION:
        ctypes.memset(ctypes.addressof(s), 0, size)
        s.magic = SHM_MAGIC
        s.version = SHM_VERSION
        s.frontend_mode = 3
        s.runner_state = 0
        s.total_modules = NUM_MODULES
        s.active_paths = (1 << 3) | (1 << 7) | (1 << 9)
        s.phase_label = b"K26C READY"
        s.subtest_label = b"Waiting for benchmark start (HDMI + Web UI)"
        s.core_mode[:] = [1, 1, 2, 2, 4, 4]
        s.core_freq_mhz[4] = 381.07
        s.core_freq_mhz[5] = 381.07
        s.cam_yaw_deg = 28.0
        s.cam_pitch_deg = 30.0
        s.cam_dist = 7.05
        s.explode_factor = 0.85
        for i in range(NUM_MODULES):
            s.mod_status[i] = 0
            s.mod_summary[i].value = b"Waiting..."
        push_shm_log(s, "Webserver ready - PF3 (UI cpu0-1, RT cpu2-3 + Dual R5F)")
    return mm, s


def ws_encode_text(text: str) -> bytes:
    payload = text.encode("utf-8")
    n = len(payload)
    if n < 126:
        return bytes([0x81, n]) + payload
    if n < 65536:
        return struct.pack("!BBH", 0x81, 126, n) + payload
    return struct.pack("!BBQ", 0x81, 127, n) + payload


class BenchWebServer:
    def __init__(self, static_dir: Path, mm: mmap.mmap, shm: K26cTelemetryShm) -> None:
        self.static_dir = static_dir.resolve()
        self.mm = mm
        self.shm = shm
        self.clients: Set[asyncio.StreamWriter] = set()
        self.sampler = SysfsSampler()
        self.runner_proc: Optional[asyncio.subprocess.Process] = None
        self.runner_task: Optional[asyncio.Task] = None
        self.console_tail: Deque[str] = deque(maxlen=80)
        self.last_target = "all"
        self.last_profile = "live"

    def _runner_active(self) -> bool:
        return self.runner_proc is not None and self.runner_proc.returncode is None

    async def start_run(self, target: str = "all", profile: str = "live", runs: int = 1) -> dict:
        target = str(target).strip().lower()
        profile = str(profile).strip().lower()
        runs = max(1, min(100, int(runs or 1)))
        if target not in {"all", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10"}:
            return {"ok": False, "error": f"Invalid target: {target}"}
        if profile not in {"live", "full"}:
            profile = "live"
        if self._runner_active():
            return {"ok": False, "error": "A benchmark run is already active"}

        if runs > 1 and target == "all":
            script = ROOT_DIR / "os" / "scripts" / "run_statistical_campaign.sh"
            cmd_args = ["bash", str(script), "--runs", str(runs), "--keep-ui"]
        else:
            script = ROOT_DIR / "os" / "scripts" / "run_live_suite.sh"
            cmd_args = ["bash", str(script), "--target", target, "--profile", profile, "--runs", str(runs)]
        if not script.is_file():
            return {"ok": False, "error": f"Runner script not found: {script}"}

        self.last_target = target
        self.last_profile = f"{profile}_N{runs}" if runs > 1 else profile
        self.shm.stat_run_cur = 0
        self.shm.stat_run_total = runs
        self.console_tail.clear()
        self.console_tail.append(f"[web] Starting {script.name} (target={target}, runs=N={runs}, profile={profile})")
        push_shm_log(self.shm, f"[WEB] Starting N={runs} target={target} ({profile})")

        proc = await asyncio.create_subprocess_exec(
            *cmd_args,
            stdout=asyncio.subprocess.PIPE,
            stderr=asyncio.subprocess.STDOUT,
            cwd=str(ROOT_DIR),
            start_new_session=True,
        )
        self.runner_proc = proc
        self.runner_task = asyncio.create_task(self._watch_runner(proc))
        return {"ok": True, "pid": proc.pid, "target": target, "profile": profile, "runs": runs}

    async def _watch_runner(self, proc: asyncio.subprocess.Process) -> None:
        assert proc.stdout is not None
        try:
            while True:
                line = await proc.stdout.readline()
                if not line:
                    break
                txt = line.decode("utf-8", errors="replace").rstrip("\r\n")
                if txt:
                    self.console_tail.append(txt)
                    if txt.startswith("===") or txt.startswith("[M0") or "COMPLETE" in txt or "ERROR" in txt:
                        push_shm_log(self.shm, txt[:78])
            rc = await proc.wait()
            msg = f"[web] Run finished (rc={rc})"
            self.console_tail.append(msg)
            if self.shm.runner_state == 1:
                self.shm.runner_state = 2 if rc == 0 else 3
                push_shm_log(self.shm, msg)
        except asyncio.CancelledError:
            pass
        finally:
            if self.runner_proc is proc:
                self.runner_proc = None

    async def stop_run(self) -> dict:
        proc = self.runner_proc
        if proc is None or proc.returncode is not None:
            return {"ok": True, "stopped": False, "msg": "No active run"}
        try:
            os.killpg(os.getpgid(proc.pid), signal.SIGTERM)
        except ProcessLookupError:
            pass
        try:
            await asyncio.wait_for(proc.wait(), timeout=3.0)
        except asyncio.TimeoutError:
            try:
                os.killpg(os.getpgid(proc.pid), signal.SIGKILL)
            except ProcessLookupError:
                pass
        self.shm.runner_state = 3
        self.shm.subtest_label = b"Stopped by user"
        push_shm_log(self.shm, "[WEB] Benchmark run stopped")
        self.console_tail.append("[web] Sent SIGTERM -> stopped")
        return {"ok": True, "stopped": True}

    async def _send_json(self, writer: asyncio.StreamWriter, code: int, obj: dict) -> None:
        status_txt = {200: "OK", 400: "Bad Request", 404: "Not Found", 409: "Conflict"}.get(code, "OK")
        body = json.dumps(obj).encode("utf-8")
        writer.write(
            f"HTTP/1.1 {code} {status_txt}\r\nContent-Type: application/json\r\n"
            f"Content-Length: {len(body)}\r\nCache-Control: no-cache\r\n"
            "Connection: close\r\n\r\n".encode("utf-8") + body
        )
        await writer.drain()
        writer.close()

    async def handle_client(self, reader: asyncio.StreamReader, writer: asyncio.StreamWriter) -> None:
        try:
            raw = await asyncio.wait_for(reader.readuntil(b"\r\n\r\n"), timeout=10.0)
        except Exception:
            writer.close()
            return
        head = raw.decode("iso-8859-1", errors="replace").split("\r\n")
        if not head:
            writer.close()
            return
        parts = head[0].split()
        if len(parts) < 2:
            writer.close()
            return
        method = parts[0].upper()
        path = parts[1].split("?", 1)[0]
        headers = {}
        for line in head[1:]:
            if ":" in line:
                k, v = line.split(":", 1)
                headers[k.strip().lower()] = v.strip()

        body_bytes = b""
        if method == "POST":
            cl = int(headers.get("content-length", "0") or "0")
            if 0 < cl <= 65536:
                try:
                    body_bytes = await asyncio.wait_for(reader.readexactly(cl), timeout=5.0)
                except Exception:
                    body_bytes = b""

        if path == "/ws" and headers.get("upgrade", "").lower() == "websocket":
            key = headers.get("sec-websocket-key", "")
            accept = base64.b64encode(hashlib.sha1((key + WS_GUID).encode()).digest()).decode()
            resp = (
                "HTTP/1.1 101 Switching Protocols\r\n"
                "Upgrade: websocket\r\n"
                "Connection: Upgrade\r\n"
                f"Sec-WebSocket-Accept: {accept}\r\n\r\n"
            )
            writer.write(resp.encode())
            await writer.drain()
            self.clients.add(writer)
            try:
                await self._ws_recv_loop(reader)
            finally:
                self.clients.discard(writer)
                writer.close()
            return

        if path == "/api/state":
            await self._send_json(writer, 200, shm_to_dict(self.shm, self._runner_active(), list(self.console_tail)))
            return

        if path == "/api/run/status":
            await self._send_json(writer, 200, {
                "runner_active": self._runner_active(),
                "runner_state": int(self.shm.runner_state),
                "target": self.last_target,
                "profile": self.last_profile,
                "overall_progress": int(self.shm.overall_progress_pct),
                "completed_modules": int(self.shm.completed_modules),
                "elapsed_sec": int(self.shm.elapsed_sec),
                "active_module": int(self.shm.active_module),
                "phase": _cstr(self.shm.phase_label),
                "subtest": _cstr(self.shm.subtest_label),
                "mod_status": [int(self.shm.mod_status[i]) for i in range(NUM_MODULES)],
                "mod_progress": [round(float(self.shm.mod_progress[i]), 1) for i in range(NUM_MODULES)],
                "mod_summary": [_cstr(self.shm.mod_summary[i]) for i in range(NUM_MODULES)],
                "console_tail": list(self.console_tail),
            })
            return

        if path == "/api/stats":
            for cand in (
                ROOT_DIR / "data" / "processed" / "statistical_summary_N100.json",
                ROOT_DIR / "data" / "processed" / "statistical_summary.json",
            ):
                if cand.is_file():
                    try:
                        await self._send_json(writer, 200, json.loads(cand.read_text(encoding="utf-8")))
                        return
                    except Exception:
                        pass
            await self._send_json(writer, 200, {
                "runs": int(self.shm.stat_run_cur),
                "run_total": int(self.shm.stat_run_total),
                "metrics": {},
            })
            return

        if path == "/api/run/start" and method == "POST":
            try:
                payload = json.loads(body_bytes.decode("utf-8")) if body_bytes else {}
            except Exception:
                payload = {}
            res = await self.start_run(
                str(payload.get("target", "all")),
                str(payload.get("profile", "live")),
                int(payload.get("runs", 1) or 1),
            )
            await self._send_json(writer, 200 if res.get("ok") else 409, res)
            return

        if path == "/api/run/stop" and method == "POST":
            res = await self.stop_run()
            await self._send_json(writer, 200, res)
            return

        if path == "/api/hdmi.ppm":
            ppm = Path("/tmp/k26c_hdmi_live.ppm")
            if ppm.is_file():
                data = ppm.read_bytes()
                writer.write(
                    f"HTTP/1.1 200 OK\r\nContent-Type: image/x-portable-pixmap\r\n"
                    f"Content-Length: {len(data)}\r\nCache-Control: no-cache\r\n"
                    "Connection: close\r\n\r\n".encode() + data
                )
                await writer.drain()
                writer.close()
                return
            writer.write(b"HTTP/1.1 404 Not Found\r\nContent-Length: 9\r\nConnection: close\r\n\r\nNot Found")
            await writer.drain()
            writer.close()
            return

        # Static file serve
        rel = "index.html" if path in ("/", "") else path.lstrip("/")
        fpath = (self.static_dir / rel).resolve()
        if not str(fpath).startswith(str(self.static_dir)) or not fpath.is_file():
            writer.write(b"HTTP/1.1 404 Not Found\r\nContent-Length: 9\r\nConnection: close\r\n\r\nNot Found")
            await writer.drain()
            writer.close()
            return
        ctype, _ = mimetypes.guess_type(str(fpath))
        ctype = ctype or "application/octet-stream"
        data = fpath.read_bytes()
        writer.write(
            f"HTTP/1.1 200 OK\r\nContent-Type: {ctype}\r\nContent-Length: {len(data)}\r\n"
            "Cache-Control: no-cache\r\nConnection: close\r\n\r\n".encode() + data
        )
        await writer.drain()
        writer.close()

    async def _ws_recv_loop(self, reader: asyncio.StreamReader) -> None:
        while True:
            try:
                hdr = await reader.readexactly(2)
            except Exception:
                return
            opcode = hdr[0] & 0x0F
            masked = (hdr[1] & 0x80) != 0
            length = hdr[1] & 0x7F
            if opcode == 8:
                return
            if length == 126:
                length = struct.unpack("!H", await reader.readexactly(2))[0]
            elif length == 127:
                length = struct.unpack("!Q", await reader.readexactly(8))[0]
            mask = await reader.readexactly(4) if masked else b""
            data = bytearray(await reader.readexactly(length))
            if masked:
                for i in range(length):
                    data[i] ^= mask[i & 3]
            if opcode == 1:
                try:
                    msg = json.loads(data.decode("utf-8"))
                    if "cam" in msg:
                        c = msg["cam"]
                        if "yaw" in c:
                            self.shm.cam_yaw_deg = float(c["yaw"])
                        if "pitch" in c:
                            self.shm.cam_pitch_deg = float(c["pitch"])
                        if "dist" in c:
                            self.shm.cam_dist = float(c["dist"])
                        if "explode" in c:
                            self.shm.explode_factor = float(c["explode"])
                        if c.get("auto"):
                            self.shm.cam_seq = 0
                        else:
                            self.shm.cam_seq = (self.shm.cam_seq + 1) & 0xFFFFFFFF
                    if "paths" in msg:
                        self.shm.active_paths = int(msg["paths"])
                    if msg.get("cmd") == "start":
                        asyncio.create_task(self.start_run(str(msg.get("target", "all")), str(msg.get("profile", "live"))))
                    elif msg.get("cmd") == "stop":
                        asyncio.create_task(self.stop_run())
                except Exception:
                    pass

    async def broadcast_loop(self, hz: float = 20.0) -> None:
        period = 1.0 / hz
        tick = 0
        while True:
            if tick % 5 == 0:
                self.sampler.sample_into(self.shm)
            if self.clients:
                tail = list(self.console_tail)[-30:]
                frame = ws_encode_text(json.dumps(shm_to_dict(self.shm, self._runner_active(), tail)))
                dead = []
                for w in list(self.clients):
                    try:
                        w.write(frame)
                        await w.drain()
                    except Exception:
                        dead.append(w)
                for w in dead:
                    self.clients.discard(w)
            tick += 1
            await asyncio.sleep(period)


async def run_server(host: str, port: int, static_dir: Path, hz: float) -> None:
    mm, shm = open_shm()
    app = BenchWebServer(static_dir, mm, shm)
    srv = await asyncio.start_server(app.handle_client, host, port)
    print(f"[k26c_web] Listening on http://{host}:{port} ({hz:.0f} Hz WS, SHM={ctypes.sizeof(K26cTelemetryShm)}B)", flush=True)
    async with srv:
        await asyncio.gather(srv.serve_forever(), app.broadcast_loop(hz))


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--host", default="0.0.0.0")
    ap.add_argument("--port", type=int, default=8080)
    ap.add_argument("--hz", type=float, default=20.0)
    ap.add_argument("--static", default=str(Path(__file__).resolve().parent / "static"))
    args = ap.parse_args()
    try:
        asyncio.run(run_server(args.host, args.port, Path(args.static), args.hz))
    except KeyboardInterrupt:
        pass
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
