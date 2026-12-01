#!/bin/bash
# OpenKuma post-build: produce app.bin from sdk.elf (Linux, no Windows tools).
set -euo pipefail

TOOLS_DIR="$(cd "$(dirname "$0")" && pwd)"
cd "$TOOLS_DIR"

ELF="${1:-sdk.elf}"
OBJCOPY="${OBJCOPY:-/opt/jieli/pi32v2/bin/objcopy}"
OBJDUMP="${OBJDUMP:-/opt/jieli/pi32v2/bin/objdump}"
OBJSIZEDUMP="${OBJSIZEDUMP:-/opt/jieli/pi32v2/bin/objsizedump}"

# Section order must match the vendor download.bat.
SECTIONS=(.text .data .data_code .overlay_aec .overlay_aac .overlay_aptx .common .ps_ram_data_code)

have_section() {
    "$OBJDUMP" -h "$ELF" | grep -qE "^[[:space:]]*[0-9]+[[:space:]]+$1[[:space:]]"
}

rm -f app.bin
parts=()
for s in "${SECTIONS[@]}"; do
    if have_section "$s"; then
        out="$(echo "$s" | sed 's/^\.//').bin"
        "$OBJCOPY" -O binary -j "$s" "$ELF" "$out"
        parts+=("$out")
    fi
done

cat "${parts[@]}" > app.bin

"$OBJDUMP" -h "$ELF" > sdk.sections.txt
"$OBJSIZEDUMP" -lite -skip-zero -enable-dbg-info "$ELF" 2>/dev/null | sort -k 1 > symbol_tbl.txt || true

printf 'app.bin sections:\n'
for p in "${parts[@]}"; do printf '  %-20s %8d\n' "$p" "$(stat -c%s "$p")"; done
printf '  %-20s %8d\n' "app.bin" "$(stat -c%s app.bin)"
