#!/usr/bin/env bash
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# Module 05: Compile & run C99..C23, C++11..C++23 (Zero-Cost vs Dynamic OOP), NEON Intrinsics & AArch64 ASM
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
OUT_JSON="${1:-$ROOT/mod05_lang.json}"
CACHE_BINS="${K26C_CACHE_BINS:-0}"
NO_SHM="${K26C_NO_SHM:-0}"
BUILD="/tmp/k26c_mod05"
mkdir -p "$BUILD"

COMMON_C="$ROOT/../common/stats_ppm.c"
COMMON_O="$BUILD/stats_ppm.o"
SHM_CTL="$ROOT/../../build/k26c_shm_ctl"
REPS="${REPS:-1500}"
FLAGS="-O3 -mcpu=cortex-a53 -pthread"
LIBS="-lm"
if [[ "$CACHE_BINS" != "1" ]] || [[ ! -f "$COMMON_O" ]]; then
    gcc -std=c11 $FLAGS -c "$COMMON_C" -o "$COMMON_O"
fi

echo "{" > "$OUT_JSON"
echo '  "module":"05_lang_standards",' >> "$OUT_JSON"
echo '  "variants":[' >> "$OUT_JSON"
FIRST=1
VAR_IDX=0
VAR_TOTAL=13

run_variant() {
    local label="$1" bin="$2"
    local text_sz
    text_sz=$(size "$bin" | awk 'NR==2{print $1}')
    VAR_IDX=$((VAR_IDX + 1))
    local pct=$(( (VAR_IDX * 100) / VAR_TOTAL ))
    local last_p50="0"
    for c in 1 2 4; do
        local line
        line=$(taskset -c 0-$((c-1)) "$bin" --cores "$c" --reps "$REPS")
        if [[ "$FIRST" -eq 0 ]]; then echo "," >> "$OUT_JSON"; fi
        FIRST=0
        echo "    {\"text_bytes\":$text_sz,\"run\":$line}" >> "$OUT_JSON"
        local p50
        p50=$(echo "$line" | sed -n 's/.*"p50_ns":\([0-9.]*\).*/\1/p' | head -n1)
        [[ -n "$p50" ]] && last_p50="$p50"
        if [[ "$NO_SHM" != "1" && -x "$SHM_CTL" ]]; then
            "$SHM_CTL" --module 5 --paths 0x2000 --progress "$pct" \
                --phase "05 C/C++/NEON/ASM" --subtest "$label (${c}C)" \
                --p50 "$last_p50" --mod-idx 5 --mod-status 1 --mod-pct "$pct" \
                --mod-summary "$label ${c}C: ${last_p50} ns" >/dev/null 2>&1 || true
        fi
    done
    if [[ "$NO_SHM" != "1" && -x "$SHM_CTL" ]]; then
        "$SHM_CTL" --log "[M05] $label (${text_sz}B): p50=${last_p50} ns" >/dev/null 2>&1 || true
    fi
    echo "  [05] $label (text=${text_sz}B) OK"
}

for std in c99 c11 c17 c2x; do
    lbl="$std"; [[ "$std" == "c2x" ]] && lbl="c23"
    if [[ "$CACHE_BINS" != "1" ]] || [[ ! -x "$BUILD/b_$lbl" ]]; then
        gcc -std="$std" $FLAGS -DLANG_LABEL="\"$lbl\"" "$ROOT/lang_bench_c.c" "$COMMON_C" $LIBS -o "$BUILD/b_$lbl"
    fi
    run_variant "$lbl" "$BUILD/b_$lbl"
done

if [[ "$CACHE_BINS" != "1" ]] || [[ ! -x "$BUILD/b_neon_intr" ]]; then
    gcc -std=c11 $FLAGS -DUSE_NEON_INTRINSICS -DLANG_LABEL='"c11_neon_intrinsics"' \
        "$ROOT/lang_bench_c.c" "$COMMON_C" $LIBS -o "$BUILD/b_neon_intr"
fi
run_variant "c11_neon_intrinsics" "$BUILD/b_neon_intr"

if [[ "$CACHE_BINS" != "1" ]] || [[ ! -x "$BUILD/b_neon_asm" ]]; then
    gcc -std=c11 $FLAGS -DUSE_NEON_ASM -DLANG_LABEL='"aarch64_neon_asm"' \
        "$ROOT/lang_bench_c.c" "$ROOT/lang_neon_asm.S" "$COMMON_C" $LIBS -o "$BUILD/b_neon_asm"
fi
run_variant "aarch64_neon_asm" "$BUILD/b_neon_asm"

for std in c++11 c++14 c++17 c++20 c++23; do
    lbl="${std/c++/cpp}_zerocost"
    if [[ "$CACHE_BINS" != "1" ]] || [[ ! -x "$BUILD/b_$lbl" ]]; then
        g++ -std="$std" $FLAGS -fno-exceptions -fno-rtti -DLANG_LABEL="\"$lbl\"" \
            "$ROOT/lang_bench_cpp.cpp" "$COMMON_O" $LIBS -o "$BUILD/b_$lbl"
    fi
    run_variant "$lbl" "$BUILD/b_$lbl"
done

for std in c++17 c++23; do
    lbl="${std/c++/cpp}_dynamic_oop"
    if [[ "$CACHE_BINS" != "1" ]] || [[ ! -x "$BUILD/b_$lbl" ]]; then
        g++ -std="$std" $FLAGS -DDYNAMIC_OOP -DLANG_LABEL="\"$lbl\"" \
            "$ROOT/lang_bench_cpp.cpp" "$COMMON_O" $LIBS -o "$BUILD/b_$lbl"
    fi
    run_variant "$lbl" "$BUILD/b_$lbl"
done

echo '  ]' >> "$OUT_JSON"
echo '}' >> "$OUT_JSON"
if [[ "$CACHE_BINS" != "1" ]]; then rm -rf "$BUILD"; fi
echo "[05_lang_standards] Wrote $OUT_JSON"
