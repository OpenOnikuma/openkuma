#!/bin/sh
# Full verification gate: host suite, firmware build, pack, boot structure.
set -e
cd "$(dirname "$0")/.."

echo "== host suite =="
make -C src test | tail -1

SDK=firmware/vendor/ac701n_soundbox_sdk/sdk
APP=$SDK/cpu/br28/tools/app.bin

echo "== firmware build =="
export PATH=/opt/jieli/pi32v2/bin:$PATH
ulimit -n 8192
rm -f "$SDK/cpu/br28/tools/sdk.elf"
set +e
make -C "$SDK" -j8 >/dev/null 2>&1
set -e
test -f "$SDK/cpu/br28/tools/sdk.elf" || { echo "build failed"; exit 1; }
(cd "$SDK/cpu/br28/tools" && ./postbuild.sh sdk.elf | grep "app.bin +[0-9]")

echo "== factory resources from the dump =="
python3 tools/b2res.py dumps/stock.bin build/res | tail -1

echo "== pack =="
python3 tools/b2pack.py --stock dumps/stock.bin --key 0x36EF \
  --app "$APP" \
  --tone build/res/tone \
  --eq build/res/eq_cfg_hw.bin \
  --cfg-tool build/res/cfg_tool.bin \
  --p11 build/res/p11_code.bin \
  --drop eq_cfg_h1,eq_cfg_h2,eq_cfg_h3,p11_code_ex \
  --out build/openkuma.bin --verify | tail -2

echo "== boot structure =="
python3 tools/b2verify.py build/openkuma.bin dumps/stock.bin "$APP" | tail -2
echo "== ok =="
