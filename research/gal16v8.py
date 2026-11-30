"""GAL16V8 / ATF16V8B fuse-map decoder: prints the sum-of-products equations of a .jed file.

Standard GAL16V8 map: 64 product terms x 32 columns, XOR at 2048, AC1 at 2120, PT at 2128,
SYN 2192, AC0 2193. Column maps for simple and registered modes; complex mode not handled.
Used by decode_micron.py. Written for IIci Cache Check, 2026-11-30."""
import sys
REG = {2:0,3:4,4:8,5:12,6:16,7:20,8:24,9:28,19:2,18:6,17:10,16:14,15:18,14:22,13:26,12:30}
SIMPLE = {1:2,2:0,3:4,4:8,5:12,6:16,7:20,8:24,9:28,11:30,12:26,13:22,14:18,17:14,18:10,19:6}
def load(fn):
    t = open(fn,'rb').read().decode('latin1')
    bits = ''.join(c for c in t.split('*L0',1)[1].split('*',1)[0] if c in '01')
    assert len(bits) == 2194, len(bits)
    return bits
def decode(fn, names):
    b = load(fn)
    xor = b[2048:2056]; ac1 = b[2120:2128]; pt = b[2128:2192]; syn, ac0 = b[2192], b[2193]
    mode = {('1','0'):'simple',('1','1'):'complex',('0','1'):'registered'}[(syn,ac0)]
    cols = SIMPLE if mode=='simple' else REG
    colname = {}
    for pin,c in cols.items():
        n = names.get(pin, 'p%d'%pin)
        colname[c] = n; colname[c+1] = '!'+n
    print('%s: mode=%s XOR=%s AC1=%s' % (fn.split('/')[-1], mode, xor, ac1))
    def term(r):
        row = b[r*32:(r+1)*32]
        if pt[r] == '0': return None
        if row == '0'*32: return None
        lits = [colname.get(c,'c%d'%c) for c in range(32) if row[c]=='0']
        for c in range(0,32,2):
            if row[c]=='0' and row[c+1]=='0': return None   # x & !x = false
        return ' & '.join(lits) if lits else '1'
    for i in range(8):
        pin = 19 - i; n = names.get(pin,'p%d'%pin)
        rows = list(range(i*8, i*8+8))
        if mode=='simple':
            if ac1[i]=='1': print('  pin %d %s: input' % (pin,n)); continue
            kind, oe = 'comb', None
        else:
            if ac1[i]=='1': kind, oe = 'comb', term(rows[0]); rows = rows[1:]
            else: kind, oe = 'reg', 'pin11'
        terms = [t for t in (term(r) for r in rows) if t]
        pol = '' if xor[i]=='1' else '!'
        op = ':=' if kind=='reg' else '='
        if not terms and kind=='comb' and oe is None and mode!='simple':
            print('  pin %d %s: comb, OE never (input or unused)' % (pin,n)); continue
        print('  %s%s %s %s' % (pol, n, op, ('\n      # '.join(terms) if terms else '0')))
        if kind=='comb' and mode!='simple': print('      OE = %s' % oe)
