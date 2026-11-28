#!/usr/bin/env python3
"""Set the Finder hasBundle flag in a MacBinary file and fix the header CRC."""
import sys

def crc16_xmodem(data):
    crc = 0
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) if crc & 0x8000 else (crc << 1)
            crc &= 0xFFFF
    return crc

path = sys.argv[1]
d = bytearray(open(path, "rb").read())
old = (d[124] << 8) | d[125]
d73 = d[73]; d[73] &= ~0x20 & 0xFF
had_crc = old != 0 and crc16_xmodem(d[:124]) == old
d[73] = d73 | 0x20
if had_crc:                        # header carries a CRC: keep it valid
    c = crc16_xmodem(d[:124])
    d[124], d[125] = c >> 8, c & 0xFF
open(path, "wb").write(d)
