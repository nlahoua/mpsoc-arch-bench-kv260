#!/usr/bin/env bash
set -euo pipefail
cd ~/kv260_k26c_bench

echo "=== KMOD DMESG ==="
sudo dmesg | grep -E "kv260_bench" | tail -n 15 || true

echo "=== [1B] TEST KMOD GET_HW_STATUS + WB vs NC (via clock_gettime) ==="
cat > /tmp/check_wb_nc.c <<'CEOF'
#define _GNU_SOURCE
#include <fcntl.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include "kv260_bench_kmod.h"
static inline uint64_t ns(void){ struct timespec t; clock_gettime(CLOCK_MONOTONIC_RAW,&t); return t.tv_sec*1000000000ULL+t.tv_nsec; }
int main(void){
    cpu_set_t set; CPU_ZERO(&set); CPU_SET(3,&set); sched_setaffinity(0,sizeof(set),&set);
    int fd = open("/dev/kv260_bench_v2", O_RDWR|O_SYNC);
    if(fd<0){perror("open");return 1;}
    struct k26c_hw_status st;
    if(ioctl(fd, K26C_IOC_GET_HW_STATUS, &st)==0){
        printf("pmu_mask=0x%x lpd_slcr_apu=0x%08x afi_fs=0x%08x afifm0=0x%08x/0x%08x afifm2=0x%08x/0x%08x uci=%u coh=0x%x\n",
            st.pmu_enabled_mask, st.lpd_slcr_apu_val, st.fpd_afi_fs_val,
            st.afifm0_rdctrl_val, st.afifm0_wrctrl_val, st.afifm2_rdctrl_val, st.afifm2_wrctrl_val,
            st.uci_enabled, st.coherency_write_ok);
    }
    struct k26c_buf_req w={0,K26C_BUF_WB_CACHEABLE,1048576,0}, n={1,K26C_BUF_NC_COHERENT,1048576,0};
    ioctl(fd, K26C_IOC_ALLOC_BUF, &w);
    ioctl(fd, K26C_IOC_ALLOC_BUF, &n);
    volatile uint64_t *wb = mmap(NULL,w.size,PROT_READ|PROT_WRITE,MAP_SHARED,fd,K26C_MMAP_SLOT0_OFF);
    volatile uint64_t *nc = mmap(NULL,n.size,PROT_READ|PROT_WRITE,MAP_SHARED,fd,K26C_MMAP_SLOT1_OFF);
    size_t lines = 262144/64, step = 8, iters = 200000;
    for(size_t i=0;i<lines;i++){ wb[i*step]=((i+1)%lines)*step; nc[i*step]=((i+1)%lines)*step; }
    size_t idx=0; for(size_t i=0;i<lines;i++) idx=wb[idx];
    uint64_t t0=ns(); for(size_t i=0;i<iters;i++) idx=wb[idx]; uint64_t t1=ns();
    double wb_ns=(double)(t1-t0)/iters;
    idx=0; for(size_t i=0;i<lines;i++) idx=nc[idx];
    t0=ns(); for(size_t i=0;i<iters;i++) idx=nc[idx]; t1=ns();
    double nc_ns=(double)(t1-t0)/iters;
    printf("WB_CACHEABLE 256KB chase: %.2f ns/access (phys=0x%llx)\n", wb_ns, (unsigned long long)w.phys_addr);
    printf("NC_COHERENT  256KB chase: %.2f ns/access (phys=0x%llx)\n", nc_ns, (unsigned long long)n.phys_addr);
    struct k26c_cache_req cm={0,K26C_CM_CLEAN_INVAL,0,65536,0};
    if(ioctl(fd,K26C_IOC_CACHE_MAINT,&cm)==0) printf("DC CIVAC 64KB = %llu cyc\n",(unsigned long long)cm.cycles);
    /* Also check if EL0 PMU read works right after ioctl */
    ioctl(fd, K26C_IOC_PMU_REENABLE);
    uint64_t c0=0,c1=0;
    __asm__ volatile("isb; mrs %0, pmccntr_el0" : "=r"(c0));
    __asm__ volatile("isb; mrs %0, pmccntr_el0" : "=r"(c1));
    printf("PMCCNTR_EL0 direct EL0 OK: delta=%llu cyc\n", (unsigned long long)(c1-c0));
    return 0;
}
CEOF
gcc -O2 -Ihardware/driver /tmp/check_wb_nc.c -o /tmp/check_wb_nc
sudo /tmp/check_wb_nc || echo "check_wb_nc exited $?"

echo "=== [2/4] Build & Boot Cortex-R5F_0 TCM ==="
(cd firmware/r5f && make)
sudo cp -f firmware/r5f/build/k26c_r5f_bench.elf /lib/firmware/k26c_r5f_bench.elf
dtc -@ -I dts -O dtb -o /tmp/k26c-r5f.dtbo hardware/package/k26c-r5f.dtsi
sudo modprobe zynqmp_r5_remoteproc
OVL=/sys/kernel/config/device-tree/overlays/k26c_r5f
if [[ -d "$OVL" ]]; then
    for rp in /sys/class/remoteproc/remoteproc*; do
        [[ -f "$rp/state" ]] && [[ "$(cat "$rp/state")" == "running" ]] && echo stop | sudo tee "$rp/state" >/dev/null || true
    done
    sudo rmdir "$OVL"
fi
sudo mkdir -p "$OVL"
sudo sh -c "cat /tmp/k26c-r5f.dtbo > $OVL/dtbo"
sleep 0.4
RP=$(ls -d /sys/class/remoteproc/remoteproc* | head -n 1)
echo k26c_r5f_bench.elf | sudo tee "$RP/firmware" >/dev/null
echo start | sudo tee "$RP/state" >/dev/null
sleep 0.2
echo "  R5F state: $(cat "$RP/state")"
sudo python3 - <<'PY'
import ctypes, mmap, os, time
fd = os.open("/dev/mem", os.O_RDWR | os.O_SYNC)
mm = mmap.mmap(fd, 4096, mmap.MAP_SHARED, mmap.PROT_READ | mmap.PROT_WRITE, offset=0xFFE2F000)
p = ctypes.cast(ctypes.addressof(ctypes.c_char.from_buffer(mm)), ctypes.POINTER(ctypes.c_uint32))
v0 = [p[i] for i in range(8)]
time.sleep(0.5)
v1 = [p[i] for i in range(8)]
mm.close(); os.close(fd)
est = ((v1[3] - v0[3]) & 0xFFFFFFFF) / 0.5 / 1e6
print(f"  MBOX0: magic=0x{v0[0]:08X} hb={v0[2]} ccnt={v0[3]} pl={v0[4]}")
print(f"  MBOX1: magic=0x{v1[0]:08X} hb={v1[2]} ccnt={v1[3]} pl={v1[4]} est_MHz={est:.2f}")
assert v0[0] == 0x4B323652 and v1[2] > v0[2], "R5F mailbox check failed!"
print("  PASS: Cortex-R5F_0 TCM live & verified!")
PY
echo stop | sudo tee "$RP/state" >/dev/null

echo "=== [3/4] Verify HDMI 1080p Mali-400 3D Capture ==="
bash os/scripts/stop_perf_eaters.sh
SHOT_DIR=~/kv260_k26c_bench/data/measured/20261224_k26c/shots
mkdir -p "$SHOT_DIR"
LD_LIBRARY_PATH="$HOME/mali-test/lib" ./engine/k26c_viz_hdmi --capture-shots "$SHOT_DIR" --refresh 50 --vsync 2
ls -lh "$SHOT_DIR"

echo "=== [4/4] Verify Three.js Webserver ==="
python3 web/server.py --port 8080 --hz 20 >/tmp/k26c_web.log 2>&1 &
WPID=$!
sleep 2.0
curl -sf http://127.0.0.1:8080/api/state | head -c 500; echo
curl -sfI http://127.0.0.1:8080/vendor/three.min.js | head -n 5
kill "$WPID" >/dev/null 2>&1 || true
wait "$WPID" >/dev/null 2>&1 || true
echo "=== DONE ==="
