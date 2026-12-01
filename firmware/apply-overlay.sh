#!/bin/bash
# Apply the OpenKuma overlay onto a fresh vendor SDK.
#
# The vendor SDK is never committed: clone/extract it, then overlay our files.
# This is what makes the firmware forkable — the only files we change are the
# ones listed under firmware/overlay/, and every one of them is here.
#
#   ./apply-overlay.sh /path/to/ac701n_soundbox_sdk/sdk
#
# Reverting is `git checkout .` inside the SDK, or re-extracting the archive.
set -euo pipefail

SDK="${1:-}"
HERE="$(cd "$(dirname "$0")" && pwd)"
OV="$HERE/overlay"

if [ -z "$SDK" ] || [ ! -d "$SDK/apps/soundbox" ]; then
    echo "usage: $0 <sdk-root>   (the directory that contains apps/, cpu/, include_lib/)" >&2
    exit 2
fi

echo "overlay -> $SDK"
( cd "$OV" && find . -type f -print0 ) | while IFS= read -r -d '' rel; do
    dst="$SDK/$rel"
    mkdir -p "$(dirname "$dst")"
    if [ -f "$dst" ] && cmp -s "$OV/$rel" "$dst"; then
        echo "  same     $rel"
    else
        cp "$OV/$rel" "$dst"
        echo "  patched  $rel"
    fi
done

echo
echo "patches"
if [ -d "$HERE/patches" ]; then
    for p in "$HERE"/patches/*.patch; do
        [ -e "$p" ] || continue
        if patch -d "$SDK" -p1 --dry-run -f -s < "$p" >/dev/null 2>&1; then
            patch -d "$SDK" -p1 -s < "$p"
            echo "  applied  $(basename "$p")"
        elif patch -d "$SDK" -p1 -R --dry-run -f -s < "$p" >/dev/null 2>&1; then
            echo "  already  $(basename "$p")"
        else
            echo "  FAILED   $(basename "$p") — apply by hand" >&2
            exit 1
        fi
    done
fi

echo
echo "done. build with:"
echo "  export PATH=/opt/jieli/pi32v2/bin:\$PATH"
echo "  make -C $SDK -j\$(nproc)"
echo "  $SDK/cpu/br28/tools/postbuild.sh $SDK/cpu/br28/tools/sdk.elf"
