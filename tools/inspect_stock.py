#!/usr/bin/env python3
"""Inspect the B2 stock dump: decrypt the top-level dir and app-area chain."""
import struct
import sys

ENT = "<HHIIBBH12s4s"


def jl_crc16(data, crc=0x0000):
    for b in data:
        crc ^= (b << 8)
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if (crc & 0x8000) else (crc << 1) & 0xFFFF
    return crc


def jl_enc_cipher(buff, off, size, key=0xFFFF):
    for i in range(size):
        buff[off + i] ^= key & 0xFF
        key = ((key << 1) ^ (0x1021 if key & 0x8000 else 0)) & 0xFFFF
    return key


def jl_sfc_cipher(buff, off, size, base, key, blocksize=32):
    for i in range(0, size, blocksize):
        jl_enc_cipher(buff, off + i, min(size - i, blocksize), key ^ ((off + i - base) >> 2))


def unpack32(b):
    hcrc, dcrc, eoff, esize, fl, rsv, idx, nm, tag = struct.unpack_from(ENT, b, 0)
    return dict(hcrc=hcrc, dcrc=dcrc, eoff=eoff, esize=esize, fl=fl, rsv=rsv, idx=idx,
                name=nm.split(b"\0")[0].decode("ascii", "replace"),
                tag=tag.hex())


def top_entry(buf, off, key):
    b = bytearray(buf[off:off + 32])
    jl_enc_cipher(b, 0, 32, key)
    return unpack32(bytes(b))


def main(path, key):
    raw = bytearray(open(path, "rb").read())
    print(f"image {len(raw)} bytes, chipkey 0x{key:04X}")
    app_dir = None
    for i in range(16):
        off = 0x20 + i * 32
        e = top_entry(raw, off, key)
        ok = jl_crc16(bytes(bytearray(raw[off:off+32]))[2:32]) == e["hcrc"]
        print(f"  top[{i}] @0x{off:04x} name={e['name']!r:20} eoff=0x{e['eoff']:06x} "
              f"esize=0x{e['esize']:06x} fl=0x{e['fl']:02x} idx={e['idx']} crc_ok={ok}")
        if e["name"] == "app_dir_head":
            app_dir = e["eoff"]
        if e["idx"]:
            break
    if app_dir is None:
        print("no app_dir_head found")
        return 1

    print(f"\napp_dir_head eoff=0x{app_dir:06x}, descrambling {len(raw)-app_dir} bytes")
    jl_sfc_cipher(raw, app_dir, len(raw) - app_dir, app_dir, key)

    print("\napp-area chain:")
    cur = app_dir
    for _ in range(32):
        e = unpack32(bytes(raw[cur:cur + 32]))
        if not e["name"] or not e["esize"] or e["esize"] == 0xFFFFFFFF:
            break
        crc_ok = jl_crc16(bytes(raw[cur + 2:cur + 32])) == e["hcrc"]
        print(f"  @0x{cur:06x} {e['name']!r:24} esize=0x{e['esize']:06x} "
              f"eoff=0x{e['eoff']:06x} fl=0x{e['fl']:02x} idx={e['idx']} crc_ok={crc_ok}")
        if e["idx"]:
            break
        cur += e["esize"]
    open(path + ".descrambled", "wb").write(raw)
    print(f"\nwrote {path}.descrambled")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1], int(sys.argv[2], 16) if len(sys.argv) > 2 else 0xFFFF))
