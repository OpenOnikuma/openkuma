# OpenKuma

Open firmware and tooling for the Onikuma B2 headset (JieLi JL701N / BR28,
1 MiB SPI flash, USB VID:PID `4c4a:4155`).

Two rules shape everything here:

1. **The boot layer is never written.** `0x0..0x1000` (uboot.boot, isd_config,
   key_mac) is copied verbatim from a stock dump into every image, and the packer
   refuses to emit an image where it differs. The ROM's UBOOT therefore always
   stays reachable.
2. **No optional feature runs before the core is alive.** Audio, BT, keys and
   USB come up first; modules are probed after, initialised one per pass, and
   killed by their own budget if they misbehave.

## Layout

| Path | What |
|---|---|
| `src/` | kernel/shell logic in portable C, plus `oksim` (host emulator) |
| `firmware/overlay/` | the only vendor SDK files we change, by SDK-relative path |
| `firmware/apply-overlay.sh` | applies the overlay to a fresh SDK |
| `tools/b2tool.c` | USB dump / write / verify / reset, no dependencies |
| `tools/b2pack.py` | flash-image builder with boot-layer protection |
| `tools/blake3.py` | BLAKE3, verified against the official test vectors |
| `build.sh` | SDK → `app.bin` → 1 MiB image → manifest |
| `docs/ARCH.md` | architecture, safety mechanisms, measured numbers |
| `docs/FIRMWARE.md` | what is in the image, what it gives, what is missing |

## Build

```bash
# host: kernel/shell logic, no hardware needed
make -C src test          # 48 073 assertions

# firmware
export PATH=/opt/jieli/pi32v2/bin:$PATH
./firmware/apply-overlay.sh <path-to-ac701n_soundbox_sdk>/sdk
./build.sh
```

Output: `build/openkuma-<version>.bin` (1 MiB image) and a JSON manifest with
sizes, area map and BLAKE3.

## Flash

```bash
# device must be in UBOOT (BR28 UBOOT1.00, VID 4c4a)
sudo ./tools/b2tool dump dumps/before.bin 0x100000     # backup first
sudo ./tools/b2tool flashwrite build/openkuma-<ver>.bin
sudo ./tools/b2tool reset
```

Always keep a stock dump: `flashwrite dumps/stock.bin` restores the device.

## License

Our code: Apache-2.0. The vendor SDK is not distributed here; fetch it from
JieLi and apply `firmware/overlay`. Nothing in `firmware/overlay/` reimplements
vendor code — it only configures the board and fixes a Linux filename-case bug.
