#!/usr/bin/env python3
"""b2res - extract the factory resources from a device dump.

Everything the packer needs lives inside the dump: prompts, the EQ config, the
config tool and the p11 firmware blobs. Pulling them out here means the build
is reproducible from a single file the owner reads off their own device, and no
vendor data has to be redistributed.

    tools/b2res.py dumps/stock.bin build/res
"""
import struct
import sys
from pathlib import Path

BOOT_END = 0x1000
KEY_MAC = 0xFFF00
DEFAULT_KEY = 0x36EF


def enc(buf, off, size, key):
    for i in range(size):
        buf[off + i] ^= key & 0xFF
        key = ((key << 1) ^ (0x1021 if key & 0x8000 else 0)) & 0xFFFF


def sfc(buf, off, size, base, key, bs=32):
    for i in range(0, size, bs):
        enc(buf, off + i, min(size - i, bs), key ^ ((off + i - base) >> 2))


def names(name):
    """Map an archive name to the filename the packer expects."""
    fixed = {"app_area_hea": "app_area_head"}
    if name in fixed:
        return None                      # the app area is supplied separately
    if name.startswith("eq_cfg"):
        return name + "n" if not name.endswith(".bin") else name
    return name


def main(src, outdir, key=DEFAULT_KEY):
    data = bytearray(Path(src).read_bytes())
    sfc(data, BOOT_END, KEY_MAC - BOOT_END, BOOT_END, key)
    out = Path(outdir)
    out.mkdir(parents=True, exist_ok=True)

    cur = BOOT_END
    found = {}
    while cur + 32 <= len(data):
        h, dc, eoff, es, fl, rsv, idx, nm, tag = struct.unpack_from("<HHIIBBH12s4s", data, cur)
        name = nm.split(b"\0")[0].split(b"\xff")[0].decode("latin1")
        if not name or es in (0, 0xFFFFFFFF):
            break
        if not name.startswith("app_area"):
            payload = bytes(data[cur + eoff:cur + eoff + es - eoff])
            fn = names(name)
            if fn:
                (out / fn).write_bytes(payload)
                found[fn] = len(payload)
        cur += es
        if idx:
            break

    for fn, size in sorted(found.items()):
        print(f"  {fn:<22} {size:>7} B")
    print(f"{len(found)} resources -> {out}")


if __name__ == "__main__":
    if len(sys.argv) < 3:
        print(__doc__)
        sys.exit(2)
    key = int(sys.argv[3], 0) if len(sys.argv) > 3 else DEFAULT_KEY
    main(sys.argv[1], sys.argv[2], key)
