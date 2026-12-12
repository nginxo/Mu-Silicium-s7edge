#!/usr/bin/env python3
# blxref.py ntoskrnl.exe RVA...: elenca i "bl" verso gli RVA dati.
import struct, sys
d = open(sys.argv[1], 'rb').read()
tg = [int(x, 16) for x in sys.argv[2:]]
pe = struct.unpack('<I', d[0x3c:0x40])[0]
ns = struct.unpack('<H', d[pe+6:pe+8])[0]; so = struct.unpack('<H', d[pe+20:pe+22])[0]
o = pe + 24 + so
for i in range(ns):
    n = d[o:o+8].rstrip(b'\0').decode(); vs, va, rs, rp = struct.unpack('<IIII', d[o+8:o+24]); o += 40
    if n not in ('.text', 'PAGE', 'INIT', 'PAGELK'): continue
    for off in range(0, min(vs, rs), 4):
        w = struct.unpack('<I', d[rp+off:rp+off+4])[0]
        if (w >> 26) == 0x25:
            im = w & 0x3FFFFFF
            if im & 0x2000000: im -= 0x4000000
            if va + off + im * 4 in tg:
                print('%s RVA 0x%X -> 0x%X' % (n, va + off, va + off + im * 4))
