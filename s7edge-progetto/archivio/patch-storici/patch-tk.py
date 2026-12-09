import shutil
src = "/mnt/c/Users/Giorgio Gandolfo/Downloads/s7 edge Windows Phone/"
base = "/root/s7uefi/Mu-Silicium/Platforms/Samsung/hero2ltePkg/"
d = base + "Drivers/BringupTestDxe/"
shutil.copy(src + "TouchKey.c", d + "TouchKey.c")

m = open(base + "Library/MemoryMapLib/MemoryMapLib.c").read()
if '"GPIO PERIC1"' not in m:
    m = m.replace('  {"UFS HCI",', '  {"GPIO PERIC1",        0x14CC0000, 0x00001000, AddDev, MMAP_IO, UNCACHEABLE, MmIO,   NS_DEVICE},\n  {"UFS HCI",')
    open(base + "Library/MemoryMapLib/MemoryMapLib.c", "w").write(m)

i = open(d + "BringupTestDxe.inf").read()
if "TouchKey.c" not in i:
    i = i.replace("  Hsi2c.c\n", "  Hsi2c.c\n  TouchKey.c\n")
    open(d + "BringupTestDxe.inf", "w").write(i)

c = open(d + "BringupTest.c").read()
if "TouchKeyLed" not in c:
    c = c.replace("extern UINT32 gUsbDbg[22];", "extern UINT32 gUsbDbg[24];\nUINT32 TouchKeyLed (BOOLEAN On);")
    c = c.replace("Row < 22; Row++", "Row < 24; Row++").replace("if (mRows < 22) {", "if (mRows < 24) {").replace("mRows = 22;", "mRows = 24;")
    c = c.replace("X0 = 50 + (Row / 11) * 700;", "X0 = 50 + (Row / 12) * 700;")
    c = c.replace("Y0 = 150 + (Row % 11) * 125;", "Y0 = 150 + (Row % 12) * 125;")
    c = c.replace("  if (!mFpsDone && mTick >= 70) {",
                  "  if (mTick == 110) {\n    gUsbDbg[22] = TouchKeyLed (TRUE);\n  }\n  if (mTick == 140) {\n    gUsbDbg[23] = TouchKeyLed (FALSE);\n  }\n  if (!mFpsDone && mTick >= 70) {", 1)
    open(d + "BringupTest.c", "w").write(c)

u = open(d + "UsbGadget.c").read()
u = u.replace("UINT32 gUsbDbg[22];", "UINT32 gUsbDbg[24];")
open(d + "UsbGadget.c", "w").write(u)
print("ok")
