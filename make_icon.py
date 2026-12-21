#!/usr/bin/env python3
"""Turn slomacuser's icons (icon/IIci-Cache-icons-3.rsrc) into Rez source
for the build: icon.r.

The .rsrc file is the raw resource fork of the icon file slomacuser sent: one
icon per cache card, plus "Unknown", "No card installed" and the control
panel's own icon. That one (ICN#, icl4, icl8, ics#, ics4, ics8) becomes ID
-4064: the Finder, the startup row and the About box show it. The cards keep
only their 32x32 sizes and get IDs -4060 and up (CARDS below); cachecheck.c
shows the one that matches the card it finds.
Two more resources are made from the panel's icon:
  'ICON' - the black-and-white 32x32 picture, the fallback for the About box
  'cicn' - the 256-colour picture with its mask, which the Dialog Manager
           draws in the About box's Icon item on a colour Mac

usage: make_icon.py [out.r]   (default icon.r)"""
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, "icon", "IIci-Cache-icons-3.rsrc")
ID = -4064
PANEL = -4065           # the panel's own icon (-4064 in the file is the same, crossed
                        # out: see CARDS)
# ID in the .rsrc file -> ID in the panel. Keep in step with the kIcon... list
# in cachecheck.c. Some are only shown when picked from the pop-up menu: nobody
# has run the panel with a Technology Works card yet, the two PowerCache boards
# differ only in colour, and Bolle's clone should measure like the Micron.
CARDS = {
    150: -4060,         # unknown
    151: -4059,         # no card installed
    129: -4058,         # DayStar FastCache 64K
    130: -4057,         # Micron Xceed 128K
    136: -4056,         # ATTO Cache C1
    133: -4055,         # DayStar PowerCache (dark board)
    132: -4054,         # DayStar PowerCache (green board), by hand only
    131: -4053,         # Technology Works 64K, by hand only
    128: -4052,         # Apple IIci Cache Card
    134: -4051,         # Bolle's Micron clone, by hand only
    135: -4050,         # Technology Works 64K, newer board, by hand only
    -4064: -4049,       # the panel's own icon crossed out: this Mac is not a IIci
}
FAMILY = ("ICN#", "icl4", "icl8", "ics#", "ics4", "ics8")


def read_resources(fork):
    """{(type, id): data} from a raw Mac resource fork."""
    data_off, map_off = struct.unpack(">II", fork[:8])
    tl_off, nl_off = struct.unpack(">HH", fork[map_off + 24:map_off + 28])
    tl = map_off + tl_off
    ntypes = struct.unpack(">H", fork[tl:tl + 2])[0] + 1
    res = {}
    for i in range(ntypes):
        t, n, ref = struct.unpack(">4sHH", fork[tl + 2 + 8 * i:tl + 10 + 8 * i])
        for j in range(n + 1):
            e = tl + ref + 12 * j
            rid, _name, attr_off = struct.unpack(">hhI", fork[e:e + 8])
            off = data_off + (attr_off & 0xFFFFFF)
            ln = struct.unpack(">I", fork[off:off + 4])[0]
            res[(t.decode("mac_roman"), rid)] = fork[off + 4:off + 4 + ln]
    return res


def mac_clut8():
    """The standard Macintosh 256-colour palette, as 16-bit RGB."""
    lv = (0xFF, 0xCC, 0x99, 0x66, 0x33, 0x00)
    pal = [(r, g, b) for r in lv for g in lv for b in lv][:215]
    ramp = (0xEE, 0xDD, 0xBB, 0xAA, 0x88, 0x77, 0x55, 0x44, 0x22, 0x11)
    pal += [(v, 0, 0) for v in ramp] + [(0, v, 0) for v in ramp]
    pal += [(0, 0, v) for v in ramp] + [(v, v, v) for v in ramp] + [(0, 0, 0)]
    return [tuple(c * 257 for c in rgb) for rgb in pal]


def make_cicn(icn, icl8):
    """'cicn' from the ICN# (picture + mask) and the icl8 pixels: an 8-bit
    PixMap with a colour table holding only the colours the icon uses."""
    used = sorted(set(icl8))
    remap = {c: i for i, c in enumerate(used)}
    pixels = bytes(remap[c] for c in icl8)
    clut = mac_clut8()
    bounds = struct.pack(">hhhh", 0, 0, 32, 32)
    pixmap = (struct.pack(">IH", 0, 0x8000 | 32) + bounds +
              struct.pack(">hhIIIhhhhIII", 0, 0, 0, 0x00480000, 0x00480000,
                          0, 8, 1, 8, 0, 0, 0))
    mask_bm = struct.pack(">IH", 0, 4) + bounds
    icon_bm = struct.pack(">IH", 0, 4) + bounds
    ctab = struct.pack(">IHH", 0, 0, len(used) - 1)
    for i, c in enumerate(used):
        ctab += struct.pack(">HHHH", i, *clut[c])
    assert len(pixmap) == 50
    return (pixmap + mask_bm + icon_bm + struct.pack(">I", 0) +
            icn[128:256] + icn[:128] + ctab + pixels)


def rez_data(rtype, rid, data, per_line=32, attrs=""):
    h = data.hex().upper()
    lines = [f'\t$"{h[i:i + per_line * 2]}"' for i in range(0, len(h), per_line * 2)]
    return f"data '{rtype}' ({rid}{attrs}) {{\n" + "\n".join(lines) + "\n};\n\n"


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else "icon.r"
    res = read_resources(open(SRC, "rb").read())
    fam = {t: res[(t, PANEL)] for t in FAMILY}
    sizes = {"ICN#": 256, "icl4": 512, "icl8": 1024, "ics#": 64, "ics4": 128, "ics8": 256}
    for t, n in sizes.items():
        if len(fam[t]) != n:
            sys.exit(f"{t} is {len(fam[t])} bytes, expected {n}")
    with open(out, "w") as f:
        f.write("/* generated by make_icon.py from icon/IIci-Cache-icons-3.rsrc\n"
                "   icons by slomacuser - do not edit, regenerate instead */\n\n")
        for t in FAMILY:
            f.write(rez_data(t, ID, fam[t]))
        f.write(rez_data("ICON", ID, fam["ICN#"][:128]))
        f.write(rez_data("cicn", ID, make_cicn(fam["ICN#"], fam["icl8"])))
        for src, dst in CARDS.items():
            for t in ("ICN#", "icl4", "icl8"):
                f.write(rez_data(t, dst, res[(t, src)], attrs=", purgeable"))
    print(f"{out}: icon {PANEL} -> {ID} (plus ICON and cicn), {len(CARDS)} card icons")


if __name__ == "__main__":
    main()
