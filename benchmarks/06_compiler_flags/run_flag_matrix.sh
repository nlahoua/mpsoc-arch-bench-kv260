#!/usr/bin/env bash
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# Module 06: Compiler Flag Evaluation Matrix (GCC 13.3 + Clang) + Safety Validation
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
OUT_JSON="${1:-$ROOT/mod06_flags.json}"
CACHE_BINS="${K26C_CACHE_BINS:-0}"
NO_SHM="${K26C_NO_SHM:-0}"
BUILD="/tmp/k26c_mod06"
mkdir -p "$BUILD"

SRCS="$ROOT/flag_bench.c $ROOT/../common/kernels_ref.c"
SHM_CTL="$ROOT/../../build/k26c_shm_ctl"
COMBO_IDX=0
COMBO_TOTAL=30

echo '{' > "$OUT_JSON"
echo '  "module":"06_compiler_flags",' >> "$OUT_JSON"
echo '  "results":[' >> "$OUT_JSON"
FIRST=1

test_combo() {
    local cc="$1" label="$2" flags="$3"
    if ! command -v "$cc" >/dev/null 2>&1; then return 0; fi
    COMBO_IDX=$((COMBO_IDX + 1))
    local pct=$(( (COMBO_IDX * 100) / COMBO_TOTAL ))
    [[ "$pct" -gt 99 ]] && pct=99
    if [[ "$NO_SHM" != "1" && -x "$SHM_CTL" ]]; then
        "$SHM_CTL" --module 6 --paths 0x2000 --progress "$pct" \
            --phase "06 Compiler Flags" --subtest "${cc} ${flags}" \
            --mod-idx 6 --mod-status 1 --mod-pct "$pct" \
            --mod-summary "${cc} ${label}..." >/dev/null 2>&1 || true
    fi
    local bin="$BUILD/f_${cc}_${label}"
    if [[ "$CACHE_BINS" != "1" ]] || [[ ! -x "$bin" ]]; then
        if ! $cc $flags -DFLAG_LABEL="\"${cc}_${label}\"" $SRCS -lm -o "$bin" 2>/dev/null; then
            echo "  [06] SKIP $cc $label (compile failed)"
            return 0
        fi
    fi
    local sz line
    sz=$(size "$bin" | awk 'NR==2{print $1}')
    line=$(taskset -c 3 "$bin")
    if [[ "$FIRST" -eq 0 ]]; then echo "," >> "$OUT_JSON"; fi
    FIRST=0
    echo "    {\"compiler\":\"$cc\",\"flag_set\":\"$label\",\"flags\":\"$flags\",\"text_bytes\":$sz,\"run\":$line}" >> "$OUT_JSON"
    local ns_val
    ns_val=$(echo "$line" | sed -n 's/.*"mean_ns":\([0-9.]*\).*/\1/p' | head -n1)
    [[ -z "$ns_val" ]] && ns_val=$(echo "$line" | sed -n 's/.*"k1_ns":\([0-9.]*\).*/\1/p' | head -n1)
    if [[ "$NO_SHM" != "1" && -x "$SHM_CTL" ]]; then
        "$SHM_CTL" --mod-idx 6 --mod-status 1 --mod-pct "$pct" \
            --mod-summary "${cc} ${label}: ${sz}B" \
            --log "[M06] ${cc} ${label} (${sz}B) OK" >/dev/null 2>&1 || true
        [[ -n "$ns_val" ]] && "$SHM_CTL" --p50 "$ns_val" >/dev/null 2>&1 || true
    fi
    echo "  [06] $cc $label OK (text=${sz}B)"
}

for cc in gcc clang; do
    test_combo "$cc" "O0"             "-O0"
    test_combo "$cc" "O1"             "-O1"
    test_combo "$cc" "O2"             "-O2"
    test_combo "$cc" "O3"             "-O3"
    test_combo "$cc" "Os"             "-Os"
    test_combo "$cc" "Ofast"          "-Ofast"
    test_combo "$cc" "O2_mcpu_a53"    "-O2 -mcpu=cortex-a53"
    test_combo "$cc" "O3_mcpu_a53"    "-O3 -mcpu=cortex-a53 -mtune=cortex-a53"
    if [[ "$cc" == "gcc" ]]; then
        test_combo "$cc" "O2_treevec"     "-O2 -ftree-vectorize -mcpu=cortex-a53"
    else
        test_combo "$cc" "O2_vec"         "-O2 -fvectorize -mcpu=cortex-a53"
    fi
    test_combo "$cc" "O3_unroll"      "-O3 -funroll-loops -mcpu=cortex-a53"
    test_combo "$cc" "O3_inline"      "-O3 -finline-functions -mcpu=cortex-a53"
    test_combo "$cc" "O3_lto"         "-O3 -flto -mcpu=cortex-a53"
    test_combo "$cc" "O3_align64"     "-O3 -falign-functions=64 -falign-loops=64 -mcpu=cortex-a53"
    test_combo "$cc" "O3_nostrict"    "-O3 -fno-strict-aliasing -mcpu=cortex-a53"
    test_combo "$cc" "O3_openmp"      "-O3 -fopenmp -mcpu=cortex-a53"
done

echo '  ]' >> "$OUT_JSON"
echo '}' >> "$OUT_JSON"
if [[ "$CACHE_BINS" != "1" ]]; then rm -rf "$BUILD"; fi
echo "[06_compiler_flags] Wrote $OUT_JSON"
