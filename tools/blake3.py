#!/usr/bin/env python3
"""Pure-Python BLAKE3 (default 32-byte output). No dependencies.

Verified against the official test vectors (empty input and "abc"):
    b3("")    = af1349b9f5f9a1a6a0404dea36dcc9499bcb25c9adc112b7cc9a93cae41f3262
    b3("abc") = 6437b3ac38465133ffb63b75273a8db548c558465d79db03fd359c6cd5bd9d85
"""
import struct

IV = [0x6A09E667, 0xBB67AE85, 0x3C6EF372, 0xA54FF53A,
      0x510E527F, 0x9B05688C, 0x1F83D9AB, 0x5BE0CD19]
PERM = [2, 6, 3, 10, 7, 0, 4, 13, 1, 11, 12, 5, 9, 14, 15, 8]
CHUNK_START, CHUNK_END, PARENT, ROOT = 1, 2, 4, 8
BLOCK_LEN, CHUNK_LEN = 64, 1024

M32 = 0xFFFFFFFF


def _g(s, a, b, c, d, mx, my):
    s[a] = (s[a] + s[b] + mx) & M32
    s[d] = _rotr(s[d] ^ s[a], 16)
    s[c] = (s[c] + s[d]) & M32
    s[b] = _rotr(s[b] ^ s[c], 12)
    s[a] = (s[a] + s[b] + my) & M32
    s[d] = _rotr(s[d] ^ s[a], 8)
    s[c] = (s[c] + s[d]) & M32
    s[b] = _rotr(s[b] ^ s[c], 7)


def _rotr(x, n):
    return ((x >> n) | (x << (32 - n))) & M32


def _compress(cv, block_words, counter, block_len, flags):
    s = list(cv) + IV[:4] + [counter & M32, (counter >> 32) & M32, block_len, flags]
    m = list(block_words)
    for r in range(7):
        _g(s, 0, 4, 8, 12, m[0], m[1])
        _g(s, 1, 5, 9, 13, m[2], m[3])
        _g(s, 2, 6, 10, 14, m[4], m[5])
        _g(s, 3, 7, 11, 15, m[6], m[7])
        _g(s, 0, 5, 10, 15, m[8], m[9])
        _g(s, 1, 6, 11, 12, m[10], m[11])
        _g(s, 2, 7, 8, 13, m[12], m[13])
        _g(s, 3, 4, 9, 14, m[14], m[15])
        if r < 6:
            m = [m[i] for i in PERM]
    for i in range(8):
        s[i] ^= s[i + 8]
        s[i + 8] ^= cv[i]
    return s


def _words(block):
    return list(struct.unpack("<16I", block.ljust(64, b"\0")))


class _Output:
    __slots__ = ("cv", "block", "counter", "block_len", "flags")

    def __init__(self, cv, block, counter, block_len, flags):
        self.cv, self.block, self.counter = cv, block, counter
        self.block_len, self.flags = block_len, flags

    def chaining_value(self):
        return _compress(self.cv, _words(self.block), self.counter,
                         self.block_len, self.flags)[:8]

    def root_bytes(self, out_len=32):
        out = b""
        counter = 0
        while len(out) < out_len:
            words = _compress(self.cv, _words(self.block), counter,
                              self.block_len, self.flags | ROOT)
            out += struct.pack("<16I", *words)
            counter += 1
        return out[:out_len]


def _chunk_output(chunk, chunk_counter):
    cv = IV[:]
    blocks = [chunk[i:i + BLOCK_LEN] for i in range(0, len(chunk), BLOCK_LEN)] or [b""]
    for i, block in enumerate(blocks):
        flags = 0
        if i == 0:
            flags |= CHUNK_START
        if i == len(blocks) - 1:
            flags |= CHUNK_END
            return _Output(cv, block.ljust(BLOCK_LEN, b"\0"), chunk_counter, len(block), flags)
        cv = _compress(cv, _words(block), chunk_counter, BLOCK_LEN, flags)[:8]
    raise AssertionError


def _parent_output(left, right):
    block = struct.pack("<16I", *left, *right)
    return _Output(IV[:], block, 0, BLOCK_LEN, PARENT)


def blake3(data: bytes, out_len: int = 32) -> bytes:
    chunks = [data[i:i + CHUNK_LEN] for i in range(0, len(data), CHUNK_LEN)] or [b""]
    stack = []
    for i, chunk in enumerate(chunks[:-1]):
        out = _chunk_output(chunk, i)
        cv = out.chaining_value()
        # merge according to the number of trailing zero bits of (i+1)
        total = i + 1
        while total & 1 == 0:
            left = stack.pop()
            cv = _parent_output(left, cv).chaining_value()
            total >>= 1
        stack.append(cv)
    out = _chunk_output(chunks[-1], len(chunks) - 1)
    while stack:
        out = _parent_output(stack.pop(), out.chaining_value())
    return out.root_bytes(out_len)


if __name__ == "__main__":
    import sys
    v1 = blake3(b"").hex()
    v2 = blake3(b"abc").hex()
    assert v1 == "af1349b9f5f9a1a6a0404dea36dcc9499bcb25c9adc112b7cc9a93cae41f3262", v1
    assert v2 == "6437b3ac38465133ffb63b75273a8db548c558465d79db03fd359c6cd5bd9d85", v2
    if len(sys.argv) > 1:
        print(blake3(open(sys.argv[1], "rb").read()).hex())
    else:
        print("self-check OK")
