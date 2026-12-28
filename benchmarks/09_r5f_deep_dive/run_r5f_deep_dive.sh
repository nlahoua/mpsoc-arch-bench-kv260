#!/usr/bin/env bash
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# Module 09 v3 Runner (CRASH-SAFE): Executes Cortex-R5F configuration axes on KV260
#   [09A] Dual-Core Split (R5F_0 deep + R5F_1 HPM0_LPD/OCM contention)
#   [09B] Authentic FreeRTOS Kernel V10.6.1 (taskYIELD, xQueue, 20 kHz ISR->Queue wakeup)
#   [09C] Lockstep 256 KB Unified TCM (ONLY if K26C_ALLOW_LOCKSTEP_DTBO_SWAP=1; NO runtime rmdir by default!)
# Crash-safety rules:
#   - NEVER calls configfs rmdir on an active xlnx,zynqmp-r5-remoteproc overlay!
#   - Guards every /dev/mem access to 0xFFEBF000 (R5F_1 BTCM) with /proc/iomem + state==running.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
OUT_JSON="${1:-$ROOT/data/measured/20261224_k26c/mod09_r5f_deep.json}"
PKG_DIR="$ROOT/hardware/package"
R5F_OVL="/sys/kernel/config/device-tree/overlays/k26c_r5f"
SPLIT_TMP="/tmp/mod09_split.json"
RTOS_TMP="/tmp/mod09_rtos.json"

mkdir -p "$(dirname "$OUT_JSON")"

find_rproc_by_name() {
    local target="$1"
    for rp in /sys/class/remoteproc/remoteproc*; do
        [[ -d "${rp}" ]] || continue
        local nm
        nm="$(cat "${rp}/name" 2>/dev/null || true)"
        if [[ "${nm}" == *"${target}"* ]]; then
            echo "${rp}"
            return 0
        fi
    done
    return 1
}

quiesce_pl_r5f_irq() {
    # Disable TB_IRQ(1) and ACK any pending pulse BEFORE stopping R5F_0 so remoteproc stop
    # never halts the CPU mid-ISR between GICC_IAR and GICC_EOIR!
    sudo python3 - <<'PY' >/dev/null 2>&1 || true
import ctypes, mmap, os, time
fd = os.open("/dev/mem", os.O_RDWR | os.O_SYNC)
tb = mmap.mmap(fd, 0x1000, mmap.MAP_SHARED, mmap.PROT_READ | mmap.PROT_WRITE, offset=0xA0010000)
arr = (ctypes.c_uint32 * 64).from_buffer(tb)
if arr[0] == 0x4B323654:
    arr[0x80 // 4] = 0  # TB_IRQ_CTRL(1) = 0 (stop generator)
    arr[0x90 // 4] = 1  # TB_IRQ_ACK(1)  = 1 (clear pending)
del arr; tb.close(); os.close(fd)
time.sleep(0.02)
PY
}

stop_rprocs_only() {
    quiesce_pl_r5f_irq
    for rp in /sys/class/remoteproc/remoteproc*; do
        if [[ -f "${rp}/state" ]] && [[ "$(cat "${rp}/state")" == "running" ]]; then
            echo stop | sudo tee "${rp}/state" >/dev/null 2>&1 || true
        fi
    done
    sleep 0.2
}

restore_default_r5f() {
    # SAFE restore via sysfs firmware swap ONLY (NEVER rmdir overlay at runtime!)
    quiesce_pl_r5f_irq
    local rp0 rp1
    rp0="$(find_rproc_by_name r5f_0 || true)"
    rp1="$(find_rproc_by_name r5f_1 || true)"
    if [[ -n "${rp0}" ]] && [[ -f /lib/firmware/k26c_r5f_bench.elf ]]; then
        [[ "$(cat "${rp0}/state" 2>/dev/null || true)" == "running" ]] && echo stop | sudo tee "${rp0}/state" >/dev/null 2>&1 || true
        echo k26c_r5f_bench.elf | sudo tee "${rp0}/firmware" >/dev/null 2>&1 || true
        echo start | sudo tee "${rp0}/state" >/dev/null 2>&1 || true
    fi
    if [[ -n "${rp1}" ]] && [[ -f /lib/firmware/k26c_r5f1_stress.elf ]]; then
        [[ "$(cat "${rp1}/state" 2>/dev/null || true)" == "running" ]] && echo stop | sudo tee "${rp1}/state" >/dev/null 2>&1 || true
        echo k26c_r5f1_stress.elf | sudo tee "${rp1}/firmware" >/dev/null 2>&1 || true
        echo start | sudo tee "${rp1}/state" >/dev/null 2>&1 || true
    fi
    sleep 0.25
    sudo python3 - <<'PY' >/dev/null 2>&1 || true
import mmap, os, pathlib, struct
def find_rp(target):
    for p in sorted(pathlib.Path("/sys/class/remoteproc").glob("remoteproc*")):
        nf = p / "name"
        if nf.is_file() and target in nf.read_text(errors="ignore"):
            return p
    return None
iomem = pathlib.Path("/proc/iomem").read_text(errors="ignore")
fd = os.open("/dev/mem", os.O_RDWR | os.O_SYNC)
try:
    rp0 = find_rp("r5f_0")
    if rp0 and "ffe20000.tcm_0b" in iomem and (rp0 / "state").read_text().strip() == "running":
        btcm0 = mmap.mmap(fd, 0x1000, mmap.MAP_SHARED, mmap.PROT_READ | mmap.PROT_WRITE, offset=0xFFE2F000)
        struct.pack_into("<I", btcm0, 0x20, 1)  # R5F_0 pl_probe_req = 1
        btcm0.close()
except Exception:
    pass
try:
    rp1 = find_rp("r5f_1")
    if rp1 and "ffeb0000.tcm_1b" in iomem and (rp1 / "state").read_text().strip() == "running":
        btcm1 = mmap.mmap(fd, 0x1000, mmap.MAP_SHARED, mmap.PROT_READ | mmap.PROT_WRITE, offset=0xFFEBF000)
        struct.pack_into("<I", btcm1, 0x18, 1)  # R5F_1 pl_probe_req = 1
        btcm1.close()
except Exception:
    pass
os.close(fd)
PY
}
trap restore_default_r5f EXIT

FAST_STAT="${K26C_FAST_STAT:-0}"
FAST_FLAG=""
SLEEP_RP="0.3"
if [[ "$FAST_STAT" == "1" ]]; then
    FAST_FLAG="--fast"
    SLEEP_RP="0.15"
fi

if [[ "$FAST_STAT" != "1" ]]; then
    echo "=== [09] Installing 4 R5F Deep-Dive Firmwares (incl. FreeRTOS V10.6.1) & Host Runner ==="
    if [[ "${K26C_SKIP_R5F_BUILD:-0}" != "1" ]]; then
        make -C "$ROOT/firmware/r5f_deep" clean all
    fi
    sudo install -m 0644 "$ROOT/firmware/r5f_deep/build/k26c_r5f0_deep.elf"   /lib/firmware/k26c_r5f0_deep.elf
    sudo install -m 0644 "$ROOT/firmware/r5f_deep/build/k26c_r5f1_stress.elf" /lib/firmware/k26c_r5f1_stress.elf
    sudo install -m 0644 "$ROOT/firmware/r5f_deep/build/k26c_r5f_lockstep.elf" /lib/firmware/k26c_r5f_lockstep.elf
    sudo install -m 0644 "$ROOT/firmware/r5f_deep/build/k26c_r5f_freertos.elf" /lib/firmware/k26c_r5f_freertos.elf
    cmake --build "$ROOT/build" --target bench_r5f_deep -j4
fi

# Ensure remoteproc overlay is loaded ONCE (never rmdir an active rf5ss overlay!)
sudo modprobe zynqmp_r5_remoteproc
if [[ ! -d "${R5F_OVL}" ]] && [[ ! -d /sys/class/remoteproc/remoteproc0 ]]; then
    echo "=== [09] Loading k26c-r5f-split2.dtbo (Dual-Core Split: R5F_0 + R5F_1) ==="
    dtc -@ -I dts -O dtb -o /tmp/k26c-r5f-split2.dtbo "${PKG_DIR}/k26c-r5f-split2.dtsi"
    sudo mkdir -p "${R5F_OVL}"
    sudo sh -c "cat /tmp/k26c-r5f-split2.dtbo > '${R5F_OVL}/dtbo'"
    sleep 0.5
fi

echo "=== [09A] Dual-Core Split Mode (R5F_0 deep + R5F_1 HPM0_LPD/OCM stress) ==="
stop_rprocs_only
RP0="$(find_rproc_by_name r5f_0 || true)"
RP1="$(find_rproc_by_name r5f_1 || true)"
if [[ -n "${RP0}" ]]; then
    echo k26c_r5f0_deep.elf | sudo tee "${RP0}/firmware" >/dev/null
    echo start | sudo tee "${RP0}/state" >/dev/null
fi
if [[ -n "${RP1}" ]]; then
    echo k26c_r5f1_stress.elf | sudo tee "${RP1}/firmware" >/dev/null
    echo start | sudo tee "${RP1}/state" >/dev/null
fi
sleep "$SLEEP_RP"
sudo "$ROOT/build/bench_r5f_deep" --phase split $FAST_FLAG --out "$SPLIT_TMP"

echo "=== [09B] Authentic FreeRTOS Kernel V10.6.1 on R5F_0 ==="
if [[ -n "${RP1}" ]]; then
    echo stop | sudo tee "${RP1}/state" >/dev/null 2>&1 || true
fi
if [[ -n "${RP0}" ]]; then
    echo stop | sudo tee "${RP0}/state" >/dev/null 2>&1 || true
    sleep 0.1
    echo k26c_r5f_freertos.elf | sudo tee "${RP0}/firmware" >/dev/null
    echo start | sudo tee "${RP0}/state" >/dev/null
    sleep "$SLEEP_RP"
fi
sudo "$ROOT/build/bench_r5f_deep" --phase freertos $FAST_FLAG --split-in "$SPLIT_TMP" --out "$RTOS_TMP"

echo "=== [09C] Lockstep 256 KB Unified TCM Mode ==="
if [[ "${K26C_ALLOW_LOCKSTEP_DTBO_SWAP:-0}" == "1" ]]; then
    echo "WARN: K26C_ALLOW_LOCKSTEP_DTBO_SWAP=1 requested (experimental runtime overlay swap)"
    stop_rprocs_only
    [[ -d "${R5F_OVL}" ]] && sudo rmdir "${R5F_OVL}" || true
    sleep 0.3
    dtc -@ -I dts -O dtb -o /tmp/k26c-r5f-lockstep.dtbo "${PKG_DIR}/k26c-r5f-lockstep.dtsi"
    sudo mkdir -p "${R5F_OVL}"
    if sudo sh -c "cat /tmp/k26c-r5f-lockstep.dtbo > '${R5F_OVL}/dtbo'"; then
        sleep 0.5
        RP_LS=$(ls -d /sys/class/remoteproc/remoteproc* 2>/dev/null | head -n 1 || true)
        if [[ -n "${RP_LS}" ]]; then
            echo k26c_r5f_lockstep.elf | sudo tee "${RP_LS}/firmware" >/dev/null
            echo start | sudo tee "${RP_LS}/state" >/dev/null || true
            sleep 0.3
        fi
    fi
else
    echo "INFO: Runtime rf5ss overlay swap disabled for crash safety (boot-time DTB required for Lockstep)."
fi
sudo "$ROOT/build/bench_r5f_deep" --phase lockstep --split-in "$RTOS_TMP" --out "$OUT_JSON"
echo "=== [09] Complete -> $OUT_JSON ==="
