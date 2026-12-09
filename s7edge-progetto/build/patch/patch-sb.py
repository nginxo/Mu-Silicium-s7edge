base = "/root/s7uefi/Mu-Silicium/Platforms/Samsung/hero2ltePkg/"
m = open(base + "Library/MemoryMapLib/MemoryMapLib.c").read()
if '"SBOOT UFS"' not in m:
    m = m.replace('  {"UFS HCI",', '  {"SBOOT UFS",          0xEF000000, 0x00200000, AddDev, MMAP_IO, UNCACHEABLE, MmIO,   NS_DEVICE},\n  {"UFS HCI",')
    open(base + "Library/MemoryMapLib/MemoryMapLib.c", "w").write(m)
print("ok")
