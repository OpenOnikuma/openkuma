#!/bin/bash
# Build OpenKuma firmware for the Onikuma B2 (JL701N / BR28) and pack a flash image.
#
#   ./build.sh            build + pack + manifest
#   ./build.sh --no-build reuse the existing sdk.elf/app.bin
#
# Outputs (build/):
#   openkuma-<ver>.bin   1 MiB flash image (B2 boot layer + OpenKuma app + resources)
#   openkuma-<ver>.json  manifest (sizes, areas, BLAKE3)
set -euo pipefail

ROOT="$(cd "$(dirname "$0")" && pwd)"
SDK="$ROOT/firmware/vendor/ac701n_soundbox_sdk/sdk"
TOOLS="$SDK/cpu/br28/tools"
OUT="$ROOT/build"
VERSION="${VERSION:-0.1.0}"
JOBS="${JOBS:-$(nproc)}"

mkdir -p "$OUT"

if [[ "${1:-}" != "--no-build" ]]; then
    echo "== build sdk.elf =="
    export PATH=/opt/jieli/pi32v2/bin:$PATH
    ulimit -n 8192 || true
    make -C "$SDK" -j"$JOBS"
    echo "== objcopy sections -> app.bin =="
    ( cd "$TOOLS" && ./postbuild.sh sdk.elf )
else
    echo "== reuse existing app.bin =="
fi

echo "== pack image =="
python3 "$ROOT/tools/b2pack.py" \
    --stock "$ROOT/dumps/stock.bin" --key 0x36EF \
    --app "$TOOLS/app.bin" \
    --tone "$TOOLS/tone.cfg" \
    --eq "$TOOLS/download/soundbox/eq_cfg_hw.bin" \
    --cfg-tool "$TOOLS/cfg_tool.bin" \
    --p11 "$TOOLS/p11_code.bin" \
    --out "$OUT/openkuma-$VERSION.bin" --verify

echo "== manifest =="
python3 - "$OUT/openkuma-$VERSION.bin" "$OUT/openkuma-$VERSION.json" "$VERSION" "$TOOLS" <<'PY'
import json, os, sys
sys.path.insert(0, os.path.join(os.path.dirname(__file__)))
img, out, ver, tools = sys.argv[1:5]
sys.path.insert(0, os.path.dirname(os.path.abspath(img)))
import importlib.util
spec = importlib.util.spec_from_file_location("b3", os.path.join(os.path.dirname(os.path.abspath(img)), "..", "tools", "blake3.py"))
b3 = importlib.util.module_from_spec(spec); spec.loader.exec_module(b3)
data = open(img, "rb").read()
app = open(os.path.join(tools, "app.bin"), "rb").read()
m = {
    "name": "OpenKuma",
    "version": ver,
    "device": "Onikuma B2 (JL701N/BR28, 1 MiB)",
    "flash_size": len(data),
    "app_size": len(app),
    "blake3": b3.blake3(data).hex(),
    "sha256": __import__("hashlib").sha256(data).hexdigest(),
    "areas": {
        "app": {"offset": 0x1120, "size": len(app)},
        "vm": {"offset": 0xc9200, "size": 0x27300},
        "btif": {"offset": 0xf0500, "size": 0x1000},
    },
    "features": [
        "10-band PEQ + multiband DRC + limiter",
        "RCSP control (EQ, ANC, key, tone, OTA)",
        "custom voice prompts (tone.cfg)",
        "multikey gestures",
        "ANC (1-mic experiment) + transparency",
        "OTA update support",
        "idle hiss fix (automute + DAC H1 + 24-bit)",
    ],
}
json.dump(m, open(out, "w"), indent=2)
print(json.dumps({"blake3": m["blake3"], "sha256": m["sha256"], "image": img}, indent=2))
PY

echo "== done =="
ls -la "$OUT/openkuma-$VERSION.bin" "$OUT/openkuma-$VERSION.json"
