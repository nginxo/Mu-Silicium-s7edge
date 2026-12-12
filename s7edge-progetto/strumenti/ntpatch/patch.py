#!/usr/bin/env python3
# patch.py ntoskrnl-originale.exe ntoskrnl-psci.exe stub.bin
# Sostituisce "smc #0" (RVA 0x200258, routine SMCCC) con un salto allo stub, messo nel padding in coda a .text.
import struct, sys
src, dst, stubf = sys.argv[1:4]
nohook = len(sys.argv) > 4 and sys.argv[4] == 'nohook'
nohdr = len(sys.argv) > 4 and sys.argv[4] == 'nohdr'
d = bytearray(open(src, 'rb').read())
stub = bytearray(open(stubf, 'rb').read())
pe = struct.unpack('<I', d[0x3c:0x40])[0]
ns = struct.unpack('<H', d[pe+6:pe+8])[0]; so = struct.unpack('<H', d[pe+20:pe+22])[0]
o = pe + 24 + so
secs = {}
for i in range(ns):
    n = d[o:o+8].rstrip(b'\0').decode(); vs, va, rs, rp = struct.unpack('<IIII', d[o+8:o+24]); secs[n] = (va, vs, rp, rs); o += 40
va, vs, rp, rs = secs['.text']
SMC_RVA = 0x200258
smc_raw = rp + (SMC_RVA - va)
assert struct.unpack('<I', d[smc_raw:smc_raw+4])[0] == 0xD4000003, 'smc non trovato'
cave_raw = (rp + vs + 15) & ~15
cave_rva = va + (cave_raw - rp)
cave_end = rp + rs
assert cave_raw + len(stub) <= cave_end, 'cave troppo piccola: servono %d, ci sono %d' % (len(stub), cave_end - cave_raw)
assert all(b == 0 for b in d[cave_raw:cave_raw+len(stub)]), 'cave non vuota'
# sostituisce il placeholder "b" dello stub (0x14000000) con il salto di ritorno a SMC_RVA+4
ph = stub.find(struct.pack('<I', 0x14000000))
assert ph >= 0 and ph % 4 == 0
ret_rva = SMC_RVA + 4
off = (ret_rva - (cave_rva + ph)) // 4
stub[ph:ph+4] = struct.pack('<I', 0x14000000 | (off & 0x3FFFFFF))
d[cave_raw:cave_raw+len(stub)] = stub
# allarga VirtualSize di .text fino alla fine dello stub: il loader mappa solo VirtualSize, non il padding del file
sh = pe + 24 + so
for i in range(ns):
    if not nohdr and d[sh+40*i:sh+40*i+8].rstrip(b'\0') == b'.text':
        struct.pack_into('<I', d, sh+40*i+8, (cave_raw + len(stub) - rp + 15) & ~15)
off = (cave_rva - SMC_RVA) // 4
if not nohook:
    d[smc_raw:smc_raw+4] = struct.pack('<I', 0x14000000 | (off & 0x3FFFFFF))
open(dst, 'wb').write(d)
print('stub %d byte a RVA 0x%x (raw 0x%x); smc a RVA 0x%x -> b stub' % (len(stub), cave_rva, cave_raw, SMC_RVA))
