#!/usr/bin/env python3
"""b2pack — build a flashable OpenKuma image for the Onikuma B2 (JL701N/BR28).

The stock image is self-describing: a top-level directory (ENC 0xFFFF, offsets
0x000-0x1000) points at the app area (SFC-scrambled from 0x1000 with the chip's
key).  This tool keeps the stock boot layer verbatim, lays out our app and
resources with the same 32-byte directory entries, recomputes every header CRC
and re-scrambles the app area.

Layout produced (mirrors the stock image):

    0x000000  top dir: uboot.boot, isd_config.i, app_dir_head, key_mac
    0x001000  app_area_head (eoff=entry addr 0x6000100)
    0x001020  app sub-dir: app.bin, VM, PRCT, BTIF
    0x001120  app.bin
    ...       tone, cfg_tool.bin, eq_cfg_hw.bin, eq_cfg_h1..h3,
              p11_code.bin, p11_code_ex.bin (terminal)
    ...       VM (0x27300), BTIF (0x1000), key_mac (0x100)

Usage:
    python3 b2pack.py --stock ../dumps/stock.bin --key 0x36EF \
        --app app.bin --tone tone.cfg --eq eq_cfg_hw.bin \
        --out openkuma.bin [--verify]

Files not given on the command line are taken from the stock image, so a
minimal rebuild only needs --app and --out.
"""

import argparse
import struct
import sys
from pathlib import Path

ENT = "<HHIIBBH12s4s"
ENT_SIZE = 32
TOP_DIR = 0x0000
APP_DIR = 0x1000
SUB_DIR = 0x1020
APP_DATA = 0x1120
FLASH_SIZE = 0x100000
VM_LEN = 0x27300
BTIF_OFF_DEFAULT = 0xFEF00
BTIF_LEN = 0x1000
KEY_MAC_OFF = 0xFFF00
KEY_MAC_LEN = 0x100

# flags observed in the stock image
FL_APP_AREA = 0x83
FL_FILE = 0x82
FL_TONE = 0x83
FL_VM = 0x12
FL_PRCT = 0x92
FL_BTIF = 0x92


def crc16(data: bytes, crc: int = 0) -> int:
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
    return crc


def enc(buf: bytearray, off: int, size: int, key: int) -> int:
    for i in range(size):
        buf[off + i] ^= key & 0xFF
        key = ((key << 1) ^ (0x1021 if key & 0x8000 else 0)) & 0xFFFF
    return key


def sfc(buf: bytearray, off: int, size: int, base: int, key: int, blocksize: int = 32) -> None:
    for i in range(0, size, blocksize):
        enc(buf, off + i, min(size - i, blocksize), key ^ ((off + i - base) >> 2))


def entry(name: str, dcrc: int, eoff: int, esize: int, fl: int, rsv: int = 0xFF,
          idx: int = 0, tag: bytes = b"\xff\xff\xff\xff") -> bytes:
    raw = bytearray(struct.pack(ENT, 0, dcrc, eoff, esize, fl, rsv, idx,
                                name.encode()[:12].ljust(12, b"\xff"), tag[:4].ljust(4, b"\xff")))
    struct.pack_into("<H", raw, 0, crc16(bytes(raw[2:32])))
    return bytes(raw)


def parse_entry(buf: bytes, off: int) -> dict:
    hcrc, dcrc, eoff, esize, fl, rsv, idx, nm, tag = struct.unpack_from(ENT, buf, off)
    return dict(off=off, hcrc=hcrc, dcrc=dcrc, eoff=eoff, esize=esize, fl=fl,
                idx=idx, name=nm.split(b"\0")[0].split(b"\xff")[0].decode("ascii", "replace"),
                tag=tag, crc_ok=crc16(buf[off + 2:off + 32]) == hcrc)


def align(n: int, a: int = 0x20) -> int:
    return (n + a - 1) // a * a


def find_stock_file(desc: bytes, name_prefix: str):
    """Walk the resource chain of the descrambled stock image and return file bytes."""
    cur = APP_DIR
    for _ in range(48):
        e = parse_entry(desc, cur)
        if not e["name"] or e["esize"] in (0, 0xFFFFFFFF):
            return None
        if e["name"] == "app_area_hea":
            cur += e["esize"]
            continue
        if e["name"] == name_prefix:
            start = cur + e["eoff"]
            return bytes(desc[start:start + e["esize"]])
        if e["idx"]:
            return None
        cur += e["esize"]
    return None


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--stock", required=True, type=Path)
    ap.add_argument("--key", default="0x36EF")
    ap.add_argument("--app", required=True, type=Path)
    ap.add_argument("--tone", type=Path)
    ap.add_argument("--eq", type=Path)
    ap.add_argument("--cfg-tool", type=Path)
    ap.add_argument("--p11", type=Path)
    ap.add_argument("--p11-ex", type=Path)
    ap.add_argument("--out", required=True, type=Path)
    ap.add_argument("--drop", default="", help="comma-separated resource names to omit")
    ap.add_argument("--verify", action="store_true")
    a = ap.parse_args()

    key = int(a.key, 16) if isinstance(a.key, str) else a.key

    stock_raw = bytearray(a.stock.read_bytes())
    if len(stock_raw) < FLASH_SIZE:
        stock_raw += b"\xff" * (FLASH_SIZE - len(stock_raw))
    # descramble a working copy for extracting stock resources
    desc = bytearray(stock_raw)
    sfc(desc, APP_DIR, len(desc) - APP_DIR, APP_DIR, key)

    def pick(opt, name):
        if opt:
            return opt.read_bytes()
        data = find_stock_file(bytes(desc), name)
        if data is None:
            raise SystemExit(f"missing {name}: not given and not found in stock")
        return data

    app = a.app.read_bytes()
    tone = pick(a.tone, "tone")
    eq_cfg = pick(a.eq, "eq_cfg_hw.bi")
    cfg_tool = pick(a.cfg_tool, "cfg_tool.bin")
    p11 = pick(a.p11, "p11_code.bin")
    p11_ex = pick(a.p11_ex, "p11_code_ex.")

    # --- resources are laid out right after the app area ---
    res_start = APP_DATA + len(app)
    resources = [
        # (name, data, flags)
        ("tone", tone, FL_TONE),
        ("cfg_tool.bin", cfg_tool, FL_FILE),
        ("eq_cfg_hw.bi", eq_cfg, FL_FILE),
        ("eq_cfg_h1.bi", find_stock_file(bytes(desc), "eq_cfg_h1.bi"), FL_FILE),
        ("eq_cfg_h2.bi", find_stock_file(bytes(desc), "eq_cfg_h2.bi"), FL_FILE),
        ("eq_cfg_h3.bi", find_stock_file(bytes(desc), "eq_cfg_h3.bi"), FL_FILE),
        ("p11_code.bin", p11, FL_FILE),
        ("p11_code_ex.", p11_ex, FL_FILE),
    ]
    resources = [(n, d, f) for (n, d, f) in resources if d]
    drops = [x.strip() for x in (a.drop or "").split(",") if x.strip()]
    if drops:
        kept = []
        for (n, d, f) in resources:
            name = n.split(".")[0]
            if any(name == x or n == x for x in drops):
                print(f"  dropped        {n}")
                continue
            kept.append((n, d, f))
        resources = kept

    # --- compute end of resources, then VM / BTIF offsets ---
    # Entries are packed back-to-back: an entry's esize is exactly the distance to
    # the next entry (32-byte header + payload, no padding) so the loader's
    # "cur += esize" walk stays exact.
    cur = res_start
    for name, data, fl in resources:
        cur += ENT_SIZE + len(data)
    vm_off = align(cur, 0x100)
    btif_off = vm_off + VM_LEN
    if btif_off + BTIF_LEN > KEY_MAC_OFF:
        raise SystemExit(f"image overflow: btif ends 0x{btif_off + BTIF_LEN:x} > key_mac 0x{KEY_MAC_OFF:x}")

    img = bytearray(b"\xff" * FLASH_SIZE)
    # 1. boot layer verbatim: top dir, uboot.boot, isd_config.i
    img[0:APP_DIR] = stock_raw[0:APP_DIR]
    # 2. app area
    img[APP_DIR:APP_DIR + ENT_SIZE] = entry(
        "app_area_hea", 0xFFFF, 0x6000100, res_start - APP_DIR, FL_APP_AREA, rsv=0xFF)
    img[SUB_DIR:SUB_DIR + ENT_SIZE] = entry(
        "app.bin", 0xFFFF, APP_DATA - SUB_DIR,
        res_start - APP_DIR - (APP_DATA - SUB_DIR), FL_FILE, rsv=0xFF)
    img[SUB_DIR + ENT_SIZE:SUB_DIR + 2 * ENT_SIZE] = entry(
        "VM", 0xFFFF, vm_off, VM_LEN, FL_VM, rsv=0x80)
    img[SUB_DIR + 2 * ENT_SIZE:SUB_DIR + 3 * ENT_SIZE] = entry(
        "PRCT", 0xFFFF, 0, vm_off, FL_PRCT, rsv=0x82, tag=b"CODE")
    img[SUB_DIR + 3 * ENT_SIZE:SUB_DIR + 4 * ENT_SIZE] = entry(
        "BTIF", 0xFFFF, btif_off, BTIF_LEN, FL_BTIF, rsv=0x80, idx=1, tag=b"AUTO")
    img[APP_DATA:APP_DATA + len(app)] = app

    # 3. resource chain
    cur = res_start
    for i, (name, data, fl) in enumerate(resources):
        last = i == len(resources) - 1
        img[cur:cur + ENT_SIZE] = entry(name, 0xFFFF, ENT_SIZE, ENT_SIZE + len(data), fl,
                                        rsv=0xFF, idx=1 if last else 0)
        img[cur + ENT_SIZE:cur + ENT_SIZE + len(data)] = data
        cur += ENT_SIZE + len(data)

    # 4. VM and BTIF from stock, key_mac verbatim
    for name, dst, length in (("VM", vm_off, VM_LEN), ("BTIF", btif_off, BTIF_LEN)):
        data = find_stock_file(bytes(desc), name)
        if data:
            img[dst:dst + len(data)] = data[:length]
    img[KEY_MAC_OFF:KEY_MAC_OFF + KEY_MAC_LEN] = stock_raw[KEY_MAC_OFF:KEY_MAC_OFF + KEY_MAC_LEN]

    # 5. scramble the app area only. The stock image leaves key_mac at
    # 0xFFF00 in the clear (its bytes are 0xFF, and scrambling 0xFF cannot
    # produce 0xFF), so the scrambled range stops there.
    sfc(img, APP_DIR, KEY_MAC_OFF - APP_DIR, APP_DIR, key)

    # Hard rule: the boot layer must be byte-identical to the stock dump.
    # A corrupt uboot.boot is the one defect that can turn a bad app into a
    # dead device, so the packer refuses to produce such an image.
    if img[0:APP_DIR] != stock_raw[0:APP_DIR]:
        raise SystemExit("refusing to pack: boot layer differs from stock")
    print(f"  boot layer 0x0..0x{APP_DIR:x} identical to stock: True")

    a.out.write_bytes(img)
    print(f"wrote {a.out} ({len(img)} bytes)")
    print(f"  app.bin        {len(app):>9} B  @0x{APP_DATA:06x}")
    for name, data, _ in resources:
        print(f"  {name:<14} {len(data):>9} B")
    print(f"  resources      {cur - res_start:>9} B  @0x{res_start:06x}")
    print(f"  VM             {VM_LEN:>9} B  @0x{vm_off:06x}")
    print(f"  BTIF           {BTIF_LEN:>9} B  @0x{btif_off:06x}")
    print(f"  free before VM {vm_off - cur:>9} B")
    print(f"  BLAKE3         {__import__('hashlib').blake2b(img, digest_size=32).hexdigest()}" if False else "")

    if a.verify:
        chk = bytearray(img)
        sfc(chk, APP_DIR, KEY_MAC_OFF - APP_DIR, APP_DIR, key)
        chain = []
        c = APP_DIR
        while True:
            e = parse_entry(bytes(chk), c)
            if not e["name"] or e["esize"] in (0, 0xFFFFFFFF):
                break
            chain.append((e["name"], e["esize"], e["crc_ok"]))
            if e["name"] == "app_area_hea":
                sub = SUB_DIR
                for _ in range(8):
                    s = parse_entry(bytes(chk), sub)
                    if not s["name"] or s["name"].startswith("BTIF"):
                        chain.append((s["name"], s["esize"], s["crc_ok"]))
                        break
                    chain.append((s["name"], s["esize"], s["crc_ok"]))
                    sub += ENT_SIZE
            if e["idx"]:
                break
            c += e["esize"]
        ok = all(cr for _, _, cr in chain)
        print("  verify chain:")
        for n, s, cr in chain:
            print(f"    {n:<16} 0x{s:08x} crc={'ok' if cr else 'BAD'}")
        got = bytes(chk[APP_DATA:APP_DATA + len(app)])
        print(f"  app payload match: {got == app}")
        return 0 if ok and got == app else 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
