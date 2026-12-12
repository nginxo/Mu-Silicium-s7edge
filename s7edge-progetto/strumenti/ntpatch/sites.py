#!/usr/bin/env python3
# Disassembla il contorno dei punti dove ntoskrnl carica ID PSCI/SMCCC (movk ...,#0xC400/#0x8400, lsl #16).
import subprocess, sys
sites = [int(x, 16) for x in sys.argv[2:]]
for rva in sites:
    va = 0x140000000 + rva
    out = subprocess.run(['llvm-objdump', '-d', '--start-address=%d' % (va - 16), '--stop-address=%d' % (va + 12), sys.argv[1]],
                         capture_output=True, text=True).stdout.splitlines()
    print('== RVA', hex(rva))
    for l in out[6:]:
        print(l[:100])
