#!/bin/bash
# Wait for the old B2 pair (USB 4c4a, BR28 UBOOT1.00) and flash the given image.
# Never touches 3634 (the new pair's dongle).
set -u
IMG="${1:-/home/sehaxe/bulba-b2/build/openkuma-0.1.1.bin}"
LOADER=/home/sehaxe/bulba-b2/firmware/vendor/ac701n_soundbox_sdk/sdk/cpu/br28/tools/br28loader.bin
TOOL=/home/sehaxe/bulba-b2/tools/b2tool
LOG=/home/sehaxe/bulba-b2/build/flash-watch.log

log() { echo "[$(date -Is)] $*"; }

{
    log "watcher start, image=$IMG"
    for _ in $(seq 1 21600); do
        for sg in /sys/class/scsi_generic/sg*; do
            [ -e "$sg" ] || continue
            model=$(cat "$sg/device/model" 2>/dev/null | tr -d ' ')
            [ "${model#UBOOT}" = "$model" ] && continue

            dev="/dev/$(basename "$sg")"
            d=$(readlink -f "$sg/device")
            vid=""
            for _ in 1 2 3 4 5 6 7 8; do
                if [ -f "$d/idVendor" ]; then vid=$(cat "$d/idVendor"); break; fi
                d=$(dirname "$d")
            done
            if [ "$vid" != "4c4a" ]; then
                log "skip $dev ($model) vendor=$vid (not the old pair)"
                continue
            fi

            log "found $dev ($model) vendor=$vid serial=$(cat "$d/serial" 2>/dev/null) -> flashing"
            sudo "$TOOL" flashwrite "$IMG" "$LOADER" "$dev"
            rc=$?
            log "flashwrite rc=$rc"
            if [ $rc -eq 0 ]; then
                sleep 1
                sudo "$TOOL" reset "$LOADER" "$dev"
                log "reset rc=$?"
            fi
            log "done"
            exit $rc
        done
        sleep 1
    done
    log "timeout: no UBOOT device appeared (6 h)"
    exit 1
} >>"$LOG" 2>&1
