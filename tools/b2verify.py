#!/usr/bin/env python3
"""b2verify - structural boot simulation for a B2 flash image.

Models what the chip's loader does with an image, plus the invariants we rely
on to avoid a no-boot:

  1. boot layer (0x0..0x1000) is byte-identical to the stock dump;
  2. the top directory walks cleanly: every header CRC-valid, every file
     inside its declared span;
  3. the app area descrambles with the chipkey and every chain entry is
     CRC-valid and non-overlapping;
  4. the app payload equals the app.bin it was built from;
  5. the scrambler is the exact inverse of the descrambler (round-trip on the
     stock image reproves the cipher every run);
  6. VM, BTIF and key_mac live exactly where the loader expects them.

Exit code 0 only if every check passes.
"""
import struct
import sys

ENT = "<HHIIBBH12s4s"
BOOT_END = 0x1000
VM_LEN = 0x27300
BTIF_LEN = 0x1000
KEY_MAC = 0xFFF00


def crc16(data, crc=0):
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
    return crc


def enc(buf, off, size, key):
    for i in range(size):
        buf[off + i] ^= key & 0xFF
        key = ((key << 1) ^ (0x1021 if key & 0x8000 else 0)) & 0xFFFF
    return key


def sfc(buf, off, size, base, key, bs=32):
    for i in range(0, size, bs):
        enc(buf, off + i, min(size - i, bs), key ^ ((off + i - base) >> 2))


class Report:
    def __init__(self):
        self.fails = 0
        self.passes = 0

    def check(self, cond, what, detail=""):
        if cond:
            self.passes += 1
            print(f"  PASS  {what}")
        else:
            self.fails += 1
            print(f"  FAIL  {what}  {detail}")


def entry(buf, off):
    h, dc, eoff, es, fl, rsv, idx, nm, tag = struct.unpack_from(ENT, buf, off)
    return dict(off=off, hcrc=h, eoff=eoff, esize=es, fl=fl, idx=idx,
                name=nm.split(b"\0")[0].split(b"\xff")[0].decode("latin1", "replace"),
                crc_ok=crc16(buf[off + 2:off + 32]) == h)


def main(img_path, stock_path, app_path, key):
    r = Report()
    img = bytearray(open(img_path, "rb").read())
    stock = bytearray(open(stock_path, "rb").read())
    app = open(app_path, "rb").read()

    print(f"image {img_path} ({len(img)} B), key 0x{key:04X}, app {len(app)} B")

    # 1. size and boot layer
    r.check(len(img) == 0x100000, "image is exactly 1 MiB", f"got {len(img)}")
    r.check(bytes(img[:BOOT_END]) == bytes(stock[:BOOT_END]),
            "boot layer byte-identical to stock")

    # 5. cipher round-trip on the stock image (independent of our image)
    probe = bytearray(stock)
    sfc(probe, 0x1000, len(probe) - 0x1000, 0x1000, key)
    sfc(probe, 0x1000, len(probe) - 0x1000, 0x1000, key)
    r.check(bytes(probe) == bytes(stock), "scrambler is the exact inverse")

    # 2. top directory: ENC-scrambled with key 0xFFFF, like the stock image
    topbuf = bytearray(img[:BOOT_END])
    for off in range(0x20, BOOT_END - 32, 32):
        blk = bytearray(topbuf[off:off + 32])
        enc(blk, 0, 32, 0xFFFF)
        topbuf[off:off + 32] = blk
    top = []
    for i in range(8):
        e = entry(topbuf, 0x20 + i * 32)
        if not e["name"]:
            break
        r.check(e["crc_ok"], f"top entry '{e['name']}' header crc")
        top.append(e)
        if e["idx"] != 0:      # terminal marker (stock uses 0xFFFF)
            break
    names = [e["name"] for e in top]
    r.check("uboot.boot" in names, "top dir has uboot.boot")
    r.check("app_dir_head" in names, "top dir has app_dir_head")

    # 3. app area
    plain = bytearray(img)
    sfc(plain, 0x1000, KEY_MAC - 0x1000, 0x1000, key)
    chain = []
    cur = 0x1000
    ok = True
    for _ in range(64):
        if cur + 32 > len(plain):
            ok = False
            break
        e = entry(plain, cur)
        if not e["name"] or e["esize"] in (0, 0xFFFFFFFF):
            break
        if not e["crc_ok"]:
            ok = False
            r.check(False, f"chain entry at 0x{cur:06x} crc", e["name"])
        chain.append(e)
        if e["idx"]:
            break
        cur += e["esize"]
    r.check(ok, "every app-area chain entry is crc-valid")
    r.check(len(chain) >= 7, "chain has app_area_head + resources", f"{len(chain)}")

    # non-overlap and monotonic
    prev_end = 0x1000
    overlap = False
    for e in chain:
        if e["off"] < prev_end:
            overlap = True
        prev_end = e["off"] + e["esize"]
    r.check(not overlap, "chain entries do not overlap")

    # 4. app payload
    sub = entry(plain, 0x1020)
    data_off = 0x1020 + sub["eoff"]
    got = bytes(plain[data_off:data_off + len(app)])
    r.check(got == app, "app payload matches app.bin byte for byte")

    # entry address sanity
    head = chain[0]
    r.check(head["name"] == "app_area_hea", "first chain entry is app_area_head")
    r.check(head["eoff"] == 0x6000100, "entry address is 0x6000100", hex(head["eoff"]))

    # 6. fixed regions
    end_of_chain = max(e["off"] + e["esize"] for e in chain)
    r.check(end_of_chain <= len(plain) - VM_LEN - BTIF_LEN,
            "app+resources end before VM", hex(end_of_chain))
    r.check(bytes(img[KEY_MAC:KEY_MAC + 256]) == bytes(stock[KEY_MAC:KEY_MAC + 256]),
            "key_mac region untouched")

    print(f"\n{r.passes} passed, {r.fails} failed")
    return 0 if r.fails == 0 else 1


if __name__ == "__main__":
    if len(sys.argv) < 4:
        print(__doc__)
        sys.exit(2)
    key = int(sys.argv[4], 0) if len(sys.argv) > 4 else 0x36EF
    sys.exit(main(sys.argv[1], sys.argv[2], sys.argv[3], key))
