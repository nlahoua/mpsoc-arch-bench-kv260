#!/usr/bin/env bash
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# Install & load k26c-arch-bench PL overlay, kv260_bench_kmod.ko, and Cortex-R5F_0 firmware
set -euo pipefail

PKG_DIR="${1:-$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)}"
APP_NAME="k26c-arch-bench"
FW_DIR="/lib/firmware/xilinx/${APP_NAME}"
R5F_OVL="/sys/kernel/config/device-tree/overlays/k26c_r5f"

echo "=== [1/5] Compile DTBOs ==="
dtc -@ -I dts -O dtb -o "${PKG_DIR}/${APP_NAME}.dtbo" "${PKG_DIR}/${APP_NAME}.dtsi"
dtc -@ -I dts -O dtb -o "${PKG_DIR}/k26c-r5f.dtbo" "${PKG_DIR}/k26c-r5f.dtsi"
dtc -@ -I dts -O dtb -o "${PKG_DIR}/k26c-r5f-split2.dtbo" "${PKG_DIR}/k26c-r5f-split2.dtsi"

echo "=== [2/5] Install PL Firmware & R5F ELFs ==="
sudo mkdir -p "${FW_DIR}"
sudo install -m 0644 "${PKG_DIR}/${APP_NAME}.bit.bin" "${FW_DIR}/${APP_NAME}.bit.bin"
sudo install -m 0644 "${PKG_DIR}/${APP_NAME}.dtbo"    "${FW_DIR}/${APP_NAME}.dtbo"
sudo install -m 0644 "${PKG_DIR}/shell.json"          "${FW_DIR}/shell.json"
if [[ -f "${PKG_DIR}/k26c_r5f_bench.elf" ]]; then
    sudo install -m 0644 "${PKG_DIR}/k26c_r5f_bench.elf" /lib/firmware/k26c_r5f_bench.elf
fi
if [[ -f "${PKG_DIR}/k26c_r5f1_stress.elf" ]]; then
    sudo install -m 0644 "${PKG_DIR}/k26c_r5f1_stress.elf" /lib/firmware/k26c_r5f1_stress.elf
fi

echo "=== [3/5] Load uio_pdrv_genirq & ${APP_NAME} via xmutil ==="
sudo rmmod kv260_bench_kmod_v2 >/dev/null 2>&1 || true
sudo modprobe uio_pdrv_genirq of_id=generic-uio
sudo xmutil unloadapp >/dev/null 2>&1 || true
sudo xmutil loadapp "${APP_NAME}"
sleep 0.3
for u in /dev/uio*; do
    [[ -e "${u}" ]] && sudo chmod 0666 "${u}" || true
done

echo "=== [4/5] Load kv260_bench_kmod.ko ==="
if [[ -f "${PKG_DIR}/kv260_bench_kmod.ko" ]]; then
    sudo rmmod kv260_bench_kmod >/dev/null 2>&1 || true
    sudo insmod "${PKG_DIR}/kv260_bench_kmod.ko" k26c_probe_pl=1
    sudo chmod 0666 /dev/kv260_bench || true
fi

echo "=== [5/5] Start Dual Cortex-R5F (R5F_0 + R5F_1 Split Mode, crash-safe) ==="
if [[ -f /lib/firmware/k26c_r5f_bench.elf ]]; then
    sudo modprobe zynqmp_r5_remoteproc
    # Load k26c-r5f-split2.dtbo ONCE per boot (NEVER rmdir an active rf5ss overlay at runtime!)
    if [[ ! -d "${R5F_OVL}" ]] && [[ ! -d /sys/class/remoteproc/remoteproc0 ]]; then
        sudo mkdir -p "${R5F_OVL}"
        sudo sh -c "cat '${PKG_DIR}/k26c-r5f-split2.dtbo' > '${R5F_OVL}/dtbo'"
        sleep 0.5
    fi
    # Resolve strictly by /sys/class/remoteproc/remoteproc*/name (configfs overlays can invert indices!)
    RP0=""
    RP1=""
    for r in /sys/class/remoteproc/remoteproc*; do
        [[ -d "${r}" ]] || continue
        rname="$(cat "${r}/name" 2>/dev/null || true)"
        if [[ "${rname}" == *r5f_0* ]]; then RP0="${r}"; fi
        if [[ "${rname}" == *r5f_1* ]]; then RP1="${r}"; fi
    done
    if [[ -n "${RP0}" ]]; then
        [[ "$(cat "${RP0}/state" 2>/dev/null || true)" == "running" ]] && echo stop | sudo tee "${RP0}/state" >/dev/null || true
        echo k26c_r5f_bench.elf | sudo tee "${RP0}/firmware" >/dev/null
        echo start | sudo tee "${RP0}/state" >/dev/null
    fi
    if [[ -n "${RP1}" ]] && [[ -f /lib/firmware/k26c_r5f1_stress.elf ]]; then
        [[ "$(cat "${RP1}/state" 2>/dev/null || true)" == "running" ]] && echo stop | sudo tee "${RP1}/state" >/dev/null || true
        echo k26c_r5f1_stress.elf | sudo tee "${RP1}/firmware" >/dev/null
        echo start | sudo tee "${RP1}/state" >/dev/null
    fi
    sleep 0.25
    echo "  R5F_0 (${RP0:-none}) state: $([[ -n "${RP0}" ]] && cat "${RP0}/state" 2>/dev/null || echo n/a)"
    echo "  R5F_1 (${RP1:-none}) state: $([[ -n "${RP1}" ]] && cat "${RP1}/state" 2>/dev/null || echo n/a)"
    sudo python3 - <<'PY'
import mmap, os, pathlib, struct, time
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
        btcm = mmap.mmap(fd, 0x1000, mmap.MAP_SHARED, mmap.PROT_READ | mmap.PROT_WRITE, offset=0xFFE2F000)
        ipc  = mmap.mmap(fd, 0x4000, mmap.MAP_SHARED, mmap.PROT_READ | mmap.PROT_WRITE, offset=0xA0040000)
        magic = struct.unpack_from("<I", btcm, 0x00)[0]
        struct.pack_into("<I", btcm, 0x20, 1)  # R5F_0 g_mbox.pl_probe_req = 1
        time.sleep(0.1)
        pl_ok = struct.unpack_from("<I", btcm, 0x10)[0]
        ipc_magic = struct.unpack_from("<I", ipc, 0x0100)[0]  # offsetof(K26cIpcShm, r5f) == 0x0100
        print(f"  R5F_0 BTCM magic=0x{magic:08x}, pl_present={pl_ok}, IPC BRAM r5f.magic=0x{ipc_magic:08x}")
        btcm.close(); ipc.close()
    else:
        print("  R5F_0 probe skipped (r5f_0 not running or tcm_0b absent)")
except Exception as e:
    print(f"  R5F_0 probe skipped: {e}")
try:
    rp1 = find_rp("r5f_1")
    if rp1 and "ffeb0000.tcm_1b" in iomem and (rp1 / "state").read_text().strip() == "running":
        btcm1 = mmap.mmap(fd, 0x1000, mmap.MAP_SHARED, mmap.PROT_READ | mmap.PROT_WRITE, offset=0xFFEBF000)
        m1 = struct.unpack_from("<I", btcm1, 0x00)[0]
        struct.pack_into("<I", btcm1, 0x18, 1)  # R5F_1 pl_probe_req = 1
        print(f"  R5F_1 BTCM magic=0x{m1:08x}")
        btcm1.close()
    else:
        print("  R5F_1 probe skipped (tcm_1b not active in /proc/iomem or r5f_1 not running)")
except Exception as e:
    print(f"  R5F_1 probe skipped: {e}")
os.close(fd)
PY
fi

echo "=== FPGA & UIO Summary ==="
cat /sys/class/fpga_manager/fpga0/state
for u in /sys/class/uio/uio*; do
    [[ -f "${u}/name" ]] && echo "  $(basename "${u}"): $(cat "${u}/name")"
done
