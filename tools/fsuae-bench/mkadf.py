#!/usr/bin/python3 -I
# mkadf.py BOOT.bin OUT.adf -- an 880 KB ADF whose boot block is BOOT.bin,
# with the boot block checksum filled in (longword sum with carry, then
# complemented, stored at offset 4).
import struct, sys
b = bytearray(open(sys.argv[1], "rb").read())
assert len(b) <= 1024, "boot block code longer than 1024 bytes"
b += bytes(1024 - len(b))
def ck(b):
    s = 0
    for i in range(0, 1024, 4):
        s += struct.unpack(">I", b[i:i + 4])[0]
        if s > 0xffffffff:
            s = (s & 0xffffffff) + 1
    return s
struct.pack_into(">I", b, 4, (~ck(b)) & 0xffffffff)
assert ck(b) == 0xffffffff
open(sys.argv[2], "wb").write(b + bytes(901120 - 1024))
