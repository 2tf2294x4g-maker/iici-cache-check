"""Decode a Disk Copy 6 NDIF image (data fork + resource fork with 'bcem') into a raw disk image.

Usage: python3 ndif.py IMAGE.img IMAGE.rsrc OUT.dsk
IMAGE.rsrc is the image's resource fork as a plain file (for example a PC Exchange RESOURCE.FRK
entry, or IMAGE.img/..namedfork/rsrc on macOS). Chunk types: 0/1 zero, 2 raw, 0x80/0x83 ADC.
Written for IIci Cache Check research, 2026-12-01. Standard library only."""
import struct, sys
def resources(rf):
    doff, moff = struct.unpack('>II', rf[:8])
    m = rf[moff:]
    tl = struct.unpack('>H', m[24:26])[0]
    t = m[tl:]; n = struct.unpack('>H', t[:2])[0] + 1
    out = {}
    for i in range(n):
        typ, cnt, ref = struct.unpack('>4sHH', t[2+i*8:10+i*8])
        for j in range(cnt + 1):
            rid, nm, attr_off = struct.unpack('>hhI', t[ref+j*12:ref+j*12+8])
            o = doff + (attr_off & 0xFFFFFF)
            ln = struct.unpack('>I', rf[o:o+4])[0]
            out[(typ.decode('mac_roman'), rid)] = rf[o+4:o+4+ln]
    return out
def adc(src):
    out = bytearray(); i = 0
    while i < len(src):
        b = src[i]
        if b & 0x80:
            n = (b & 0x7f) + 1; out += src[i+1:i+1+n]; i += 1 + n
        elif b & 0x40:
            n = (b & 0x3f) + 4; off = (src[i+1] << 8 | src[i+2]) + 1; i += 3
            for _ in range(n): out.append(out[-off])
        else:
            n = ((b >> 2) & 0xf) + 3; off = ((b & 3) << 8 | src[i+1]) + 1; i += 2
            for _ in range(n): out.append(out[-off])
    return bytes(out)
def decode(data, rf):
    r = resources(rf)
    bcem = [v for (t, i), v in r.items() if t == 'bcem'][0]
    nblocks = struct.unpack('>I', bcem[68:72])[0]
    nch = struct.unpack('>I', bcem[124:128])[0]
    img = bytearray(nblocks * 512)
    for k in range(nch):
        c = bcem[128+k*12:140+k*12]
        start = int.from_bytes(c[0:3], 'big'); typ = c[3]
        off, ln = struct.unpack('>II', c[4:12])
        if typ == 0xff: break
        if typ in (0, 1): continue
        if typ == 2: chunk = data[off:off+ln]
        elif typ in (0x80, 0x83): chunk = adc(data[off:off+ln])
        else: raise ValueError('chunk type %x' % typ)
        img[start*512:start*512+len(chunk)] = chunk
    return bytes(img), bcem[4:4+1+bcem[4]][1:].decode('mac_roman'), sum(struct.unpack('>I', bcem[128+k*12+8:140+k*12])[0] for k in range(nch))
if __name__ == '__main__':
    if len(sys.argv) != 4: sys.exit(__doc__)
    d = open(sys.argv[1], 'rb').read(); rf = open(sys.argv[2], 'rb').read()
    img, name, _ = decode(d, rf); open(sys.argv[3], 'wb').write(img); print(name, len(img))
