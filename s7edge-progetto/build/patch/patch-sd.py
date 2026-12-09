import re
base = "/root/s7uefi/Mu-Silicium/Platforms/Samsung/hero2ltePkg/"
m = open(base + "Library/MemoryMapLib/MemoryMapLib.c").read()
add = [("SDMMC2", "0x15740000", "0x00010000"), ("HSI2C0", "0x10550000", "0x00001000"), ("GPIO FSYS1", "0x15690000", "0x00001000"), ("CMU PERIC0", "0x13610000", "0x00010000"), ("CMU CCORE", "0x105B0000", "0x00010000"), ("GPIO CCORE", "0x105A0000", "0x00001000"), ("CMU FSYS0", "0x10E90000", "0x00010000"), ("CMU FSYS1", "0x156E0000", "0x00010000"), ("PMU2", "0x105D0000", "0x00010000")]
for name, a, s in add:
    if not re.search(r'\{"%s\s*",' % re.escape(name), m):
        m = m.replace('  {"UFS HCI",', '  {"%s", %s, %s, AddDev, MMAP_IO, UNCACHEABLE, MmIO,   NS_DEVICE},\n  {"UFS HCI",' % (name.ljust(20), a, s))
open(base + "Library/MemoryMapLib/MemoryMapLib.c", "w").write(m)
print("ok", m.count("AddDev"))
