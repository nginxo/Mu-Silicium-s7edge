import shutil
src = "/mnt/c/Users/Giorgio Gandolfo/Downloads/s7 edge Windows Phone/"
base = "/root/s7uefi/Mu-Silicium/Platforms/Samsung/hero2ltePkg/"
shutil.copy(src + "sorgenti/touchkey/TouchKey.c", base + "Drivers/BringupTestDxe/TouchKey.c")
m = open(base + "Library/MemoryMapLib/MemoryMapLib.c").read()
if '"GPIO PERIC0"' not in m:
    m = m.replace('  {"UFS HCI",', '  {"GPIO PERIC0",        0x136D0000, 0x00001000, AddDev, MMAP_IO, UNCACHEABLE, MmIO,   NS_DEVICE},\n  {"UFS HCI",')
    open(base + "Library/MemoryMapLib/MemoryMapLib.c", "w").write(m)
print("ok")
