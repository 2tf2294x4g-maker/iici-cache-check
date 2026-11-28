#!/usr/bin/env python3
"""Wrap a raw 1.44 MB (or 800 KB) disk image as a DiskCopy 4.2 image."""
import struct, sys
src, dst = sys.argv[1], sys.argv[2]
data = open(src, "rb").read()
fmt = {1474560: (3, 0x02), 819200: (1, 0x22), 409600: (0, 0x12)}[len(data)]
s = 0
for i in range(0, len(data), 2):
    s = (s + ((data[i] << 8) | data[i + 1])) & 0xFFFFFFFF
    s = ((s >> 1) | ((s & 1) << 31)) & 0xFFFFFFFF
name = b"Cache Check"
hdr = bytes([len(name)]) + name.ljust(63, b"\0")
hdr += struct.pack(">IIIIBBH", len(data), 0, s, 0, fmt[0], fmt[1], 0x0100)
open(dst, "wb").write(hdr + data)
