#!/usr/bin/env python3
# genkstub.py stub.bin KStub.h : trasforma lo stub assemblato in un array C per l'UEFI (patch del kernel in memoria).
import struct, sys
stub = bytearray(open(sys.argv[1], 'rb').read())
CAVE, SMC = 0x5590B0, 0x200258
ph = stub.find(struct.pack('<I', 0x14000000)); assert ph >= 0 and ph % 4 == 0
off = ((SMC + 4) - (CAVE + ph)) // 4
stub[ph:ph+4] = struct.pack('<I', 0x14000000 | (off & 0x3FFFFFF))
branch = 0x14000000 | (((CAVE - SMC) // 4) & 0x3FFFFFF)
while len(stub) % 4: stub.append(0)
w = struct.unpack('<%dI' % (len(stub)//4), bytes(stub))
with open(sys.argv[2], 'w') as f:
    f.write('// generato da strumenti/ntpatch/genkstub.py: NON modificare a mano\n')
    f.write('#define KSTUB_CAVE_RVA 0x%X\n#define KSTUB_SMC_RVA 0x%X\n#define KSTUB_BRANCH 0x%08XU\n#define KSTUB_WORDS %d\n' % (CAVE, SMC, branch, len(w)))
    f.write('STATIC CONST UINT32 mKStub[KSTUB_WORDS] = {\n' + ',\n'.join('  0x%08XU' % x for x in w) + '\n};\n')
print('KStub.h: %d parole, branch 0x%08X' % (len(w), branch))
