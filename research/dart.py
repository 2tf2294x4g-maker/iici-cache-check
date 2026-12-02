"""Decode an Apple DART disk image (data fork) to a raw disk. Handles LZH ('best'), RLE ('fast') and stored blocks.

Usage: python3 dart.py IMAGE OUT.dsk
LZH is Okumura/Yoshizaki LZHUF with the history buffer cleared to zeros; each 20,960-byte block
(20,480 data + 480 tag bytes) is compressed on its own. Tag bytes are dropped.
Written for IIci Cache Check research, 2026-12-01. Standard library only."""
import struct, sys
N, F, TH = 4096, 60, 2
N_CHAR = 256 - TH + F; T = N_CHAR * 2 - 1; R = T - 1; MAX_FREQ = 0x8000
P_LEN = [3]+[4]*3+[5]*8+[6]*12+[7]*24+[8]*16
D_CODE = [0]*256; D_LEN = [0]*256
code = 0
for i, l in enumerate(P_LEN):
    for k in range(1 << (8 - l)): D_CODE[code+k] = i; D_LEN[code+k] = l
    code += 1 << (8 - l)
def lzhuf(src, outlen):
    pos = [0]; buf = [0, 0]   # getbuf, getlen
    def fill():
        while buf[1] <= 8:
            c = src[pos[0]] if pos[0] < len(src) else 0; pos[0] += 1
            buf[0] |= c << (8 - buf[1]); buf[1] += 8
    def bit():
        fill(); i = buf[0]; buf[0] = (buf[0] << 1) & 0xffff; buf[1] -= 1; return (i >> 15) & 1
    def byte():
        fill(); i = buf[0]; buf[0] = (buf[0] << 8) & 0xffff; buf[1] -= 8; return (i >> 8) & 0xff
    freq = [0]*(T+1); prnt = [0]*(T+N_CHAR); son = [0]*T
    for i in range(N_CHAR):
        freq[i] = 1; son[i] = i + T; prnt[i+T] = i
    i, j = 0, N_CHAR
    while j <= R:
        freq[j] = freq[i] + freq[i+1]; son[j] = i; prnt[i] = prnt[i+1] = j; i += 2; j += 1
    freq[T] = 0xffff; prnt[R] = 0
    def reconst():
        j = 0
        for i in range(T):
            if son[i] >= T:
                freq[j] = (freq[i] + 1) // 2; son[j] = son[i]; j += 1
        i, j = 0, N_CHAR
        while j < T:
            f = freq[i] + freq[i+1]; freq[j] = f
            k = j - 1
            while f < freq[k]: k -= 1
            k += 1
            freq[k+1:j+1] = freq[k:j]; freq[k] = f
            son[k+1:j+1] = son[k:j]; son[k] = i
            i += 2; j += 1
        for i in range(T):
            k = son[i]
            if k >= T: prnt[k] = i
            else: prnt[k] = prnt[k+1] = i
    def update(c):
        if freq[R] == MAX_FREQ: reconst()
        c = prnt[c+T]
        while True:
            freq[c] += 1; k = freq[c]; l = c + 1
            if k > freq[l]:
                l += 1
                while k > freq[l]: l += 1
                l -= 1
                freq[c] = freq[l]; freq[l] = k
                i = son[c]; prnt[i] = l
                if i < T: prnt[i+1] = l
                j = son[l]; son[l] = i; prnt[j] = c
                if j < T: prnt[j+1] = c
                son[c] = j; c = l
            c = prnt[c]
            if c == 0: break
    text = bytearray(N); r = N - F; out = bytearray()
    while len(out) < outlen:
        c = son[R]
        while c < T: c = son[c + bit()]
        c -= T; update(c)
        if c < 256:
            out.append(c); text[r] = c; r = (r + 1) & (N - 1)
        else:
            i = byte(); cc = D_CODE[i] << 6; j = D_LEN[i] - 2
            for _ in range(j): i = (i << 1) + bit()
            p = (r - (cc | (i & 0x3f)) - 1) & (N - 1)
            for k in range(c - 255 + TH):
                ch = text[(p + k) & (N - 1)]; out.append(ch); text[r] = ch; r = (r + 1) & (N - 1)
    return bytes(out[:outlen])
def rle(src, outlen):
    out = bytearray(); i = 0
    while len(out) < outlen and i + 1 < len(src):
        n = struct.unpack('>h', src[i:i+2])[0]; i += 2
        if n > 0: out += src[i:i+2*n]; i += 2*n
        elif n < 0:
            pat = src[i:i+4]; i += 4; out += pat * (-n)
        else: break
    return bytes(out[:outlen])
BLK = 20960
def decode(d):
    comp, dtype, kb = d[0], d[1], struct.unpack('>H', d[2:4])[0]
    nblk = 72 if kb > 800 else 40
    lens = struct.unpack('>%dH' % nblk, d[4:4+2*nblk]); o = 4 + 2*nblk
    data = bytearray(); tags = bytearray()
    for L in lens:
        if L == 0xffff: blk = d[o:o+BLK]; o += BLK
        elif comp == 1: blk = lzhuf(d[o:o+L], BLK); o += L
        elif comp == 0: blk = rle(d[o:o+2*L], BLK); o += 2*L
        else: blk = d[o:o+BLK]; o += BLK
        data += blk[:20480]; tags += blk[20480:]
    return bytes(data[:kb*1024])
if __name__ == '__main__':
    if len(sys.argv) != 3: sys.exit(__doc__)
    img = decode(open(sys.argv[1], 'rb').read()); open(sys.argv[2], 'wb').write(img); print(len(img), img[1024:1026])
