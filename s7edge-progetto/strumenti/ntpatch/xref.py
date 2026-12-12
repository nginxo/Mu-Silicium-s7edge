#!/usr/bin/env python3
# xref.py ntoskrnl.exe RVA_TARGET : elenca le istruzioni di .text che formano l'indirizzo RVA_TARGET con adrp + add/ldr/str (xref semplici).
import struct, sys
d = open(sys.argv[1], 'rb').read()
tgt = int(sys.argv[2], 16)
pe = struct.unpack('<I', d[0x3c:0x40])[0]
ns = struct.unpack('<H', d[pe+6:pe+8])[0]; so = struct.unpack('<H', d[pe+20:pe+22])[0]
o = pe + 24 + so
text = None
for i in range(ns):
    n = d[o:o+8].rstrip(b'\0').decode(); vs, va, rs, rp = struct.unpack('<IIII', d[o+8:o+24]); o += 40
    if n == '.text': text = (va, vs, rp)
va, vs, rp = text
hits = []
adrp = {}
for off in range(0, vs, 4):
    w = struct.unpack('<I', d[rp+off:rp+off+4])[0]
    rva = va + off
    if (w & 0x9F000000) == 0x90000000:                      # adrp
        immlo = (w >> 29) & 3; immhi = (w >> 5) & 0x7FFFF
        imm = (immhi << 2) | immlo
        if imm & 0x100000: imm -= 0x200000
        page = ((rva >> 12) + imm) << 12
        adrp[w & 31] = (page, rva)
    elif (w & 0xFF800000) == 0x91000000:                     # add xd, xn, #imm12
        rn = (w >> 5) & 31; imm = (w >> 10) & 0xFFF
        if (w >> 22) & 1: imm <<= 12
        if rn in adrp and adrp[rn][0] + imm == tgt:
            hits.append((rva, 'add'))
    elif (w & 0xFFC00000) in (0xF9400000, 0xF9000000, 0xB9400000, 0xB9000000):   # ldr/str x/w imm
        rn = (w >> 5) & 31; sz = 8 if (w >> 30) & 1 else 4; imm = ((w >> 10) & 0xFFF) * sz
        if rn in adrp and adrp[rn][0] + imm == tgt:
            hits.append((rva, 'ldr/str'))
for h in hits:
    print('RVA 0x%X %s' % h)
