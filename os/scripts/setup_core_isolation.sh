#!/usr/bin/env bash
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# Configures Linux SMP vs Partitioned RT-Linux vs cpuidle ON/OFF & CPU hotplug
set -euo pipefail
MODE="${1:-rt}"

case "$MODE" in
  smp)
    echo "[isolation] Restoring standard Linux SMP (all CPUs online, cpuidle ON, default RT runtime)"
    for c in 1 2 3; do
      [[ -f /sys/devices/system/cpu/cpu${c}/online ]] && echo 1 | sudo tee /sys/devices/system/cpu/cpu${c}/online >/dev/null || true
    done
    echo 950000 | sudo tee /proc/sys/kernel/sched_rt_runtime_us >/dev/null || true
    for s in /sys/devices/system/cpu/cpu*/cpuidle/state*/disable; do
      [[ -f "$s" ]] && echo 0 | sudo tee "$s" >/dev/null || true
    done
    ;;
  rt)
    echo "[isolation] Applying RT tuning: performance governor, sched_rt_runtime_us=-1, cpuidle OFF on cpu2-3, IRQs -> cpu0-1"
    echo -1 | sudo tee /proc/sys/kernel/sched_rt_runtime_us >/dev/null || true
    for g in /sys/devices/system/cpu/cpu*/cpufreq/scaling_governor; do
      [[ -f "$g" ]] && echo performance | sudo tee "$g" >/dev/null || true
    done
    for c in 2 3; do
      for s in /sys/devices/system/cpu/cpu${c}/cpuidle/state*/disable; do
        [[ -f "$s" ]] && echo 1 | sudo tee "$s" >/dev/null || true
      done
    done
    # Pin movable IRQs (e.g. eth0, USB, MMC) to cpu0-1
    for f in /proc/irq/*/smp_affinity_list; do
      irq=$(basename "$(dirname "$f")")
      [[ "$irq" == "default_smp_affinity" ]] && continue
      echo "0-1" | sudo tee "$f" >/dev/null 2>&1 || true
    done
    ;;
  hotplug-1)
    echo 0 | sudo tee /sys/devices/system/cpu/cpu1/online >/dev/null || true
    echo 0 | sudo tee /sys/devices/system/cpu/cpu2/online >/dev/null || true
    echo 0 | sudo tee /sys/devices/system/cpu/cpu3/online >/dev/null || true
    ;;
  hotplug-2)
    echo 1 | sudo tee /sys/devices/system/cpu/cpu1/online >/dev/null || true
    echo 0 | sudo tee /sys/devices/system/cpu/cpu2/online >/dev/null || true
    echo 0 | sudo tee /sys/devices/system/cpu/cpu3/online >/dev/null || true
    ;;
  hotplug-4)
    for c in 1 2 3; do echo 1 | sudo tee /sys/devices/system/cpu/cpu${c}/online >/dev/null || true; done
    ;;
  *)
    echo "Usage: $0 {smp|rt|hotplug-1|hotplug-2|hotplug-4}" >&2
    exit 1
    ;;
esac
