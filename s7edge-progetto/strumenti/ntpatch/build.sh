#!/bin/bash
set -e
cd "$(dirname "$0")"
clang --target=aarch64-linux-gnu ${KPARK:+-DPARK} -c smp-psci.S -o /tmp/stub.o
llvm-objcopy -O binary --only-section=.text /tmp/stub.o /tmp/stub.bin
python3 genkstub.py /tmp/stub.bin ../../sorgenti/smp/KStub.h
[ -f ../../out/nt/ntoskrnl.exe ] && python3 patch.py ../../out/nt/ntoskrnl.exe ../../out/nt/ntoskrnl-psci.exe /tmp/stub.bin "$1" || true
