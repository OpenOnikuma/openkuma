#!/bin/bash
# Cross-compile the OpenKuma DSP layer for pi32v2 and report its flash cost.
# Proves the layer is portable to the target without touching the firmware image.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
CC="${CC:-/opt/jieli/pi32v2/bin/clang}"
OUT="$HERE/../build/target"
mkdir -p "$OUT"
CFLAGS="-target pi32v2 -mcpu=r3 -isystem /home/sehaxe/bulba-b2/toolchain/jieli-linux-toolchains-20260730.1/pi32v2/include -Oz -ffunction-sections -fdata-sections -std=c11"
total=0
for f in ok_core ok_peq ok_peq_f32 ok_peq_dsp ok_presets ok_dsp ok_rcsp; do
    "$CC" $CFLAGS -c "$HERE/$f.c" -o "$OUT/$f.o"
    sz=$(/opt/jieli/pi32v2/bin/objdump -h "$OUT/$f.o" | awk '/\.text|\.rodata|\.data/ {s+=strtonum("0x"$3)} END{print s+0}')
    printf "  %-14s %6d B\n" "$f" "$sz"
    total=$((total+sz))
done
printf "  %-14s %6d B (%.1f KB) shipped\n" "total" "$total" "$(echo "scale=2; $total/1024" | bc)"
printf "  ok_fit is host/app-side only (needs pow/log; fitting runs off-device)\n"
