import shutil
src = "/mnt/c/Users/Giorgio Gandolfo/Downloads/s7 edge Windows Phone/"
base = "/root/s7uefi/Mu-Silicium/Platforms/Samsung/hero2ltePkg/"
d = base + "Drivers/BringupTestDxe/"
shutil.copy(src + "Hsi2c.c", d + "Hsi2c.c")

m = open(base + "Library/MemoryMapLib/MemoryMapLib.c").read()
if '"HSI2C1"' not in m:
    m = m.replace('  {"UFS HCI",', '  {"HSI2C1",             0x13650000, 0x00001000, AddDev, MMAP_IO, UNCACHEABLE, MmIO,   NS_DEVICE},\n  {"UFS HCI",')
    open(base + "Library/MemoryMapLib/MemoryMapLib.c", "w").write(m)

i = open(d + "BringupTestDxe.inf").read()
if "Hsi2c.c" not in i:
    i = i.replace("  UsbGadget.c\n", "  UsbGadget.c\n  Hsi2c.c\n")
    open(d + "BringupTestDxe.inf", "w").write(i)

c = open(d + "BringupTest.c").read()
c = c.replace("extern UINT32 gUsbDbg[14];", "extern UINT32 gUsbDbg[18];")
c = c.replace("Row < 14; Row++", "Row < 18; Row++").replace("if (mRows < 14) {", "if (mRows < 18) {").replace("mRows = 14;", "mRows = 18;")
c = c.replace("X0 = 50 + (Row / 7) * 700;", "X0 = 50 + (Row / 9) * 700;")
c = c.replace("Y0 = 160 + (Row % 7) * 140;", "Y0 = 150 + (Row % 9) * 125;")
c = c.replace("CONST UINT32 W = 64, H = 128, T = 14;", "CONST UINT32 W = 56, H = 104, T = 12;")
c = c.replace("FillRect (X0 - 34, Y0, 18, 128, 0x0000FF00);", "FillRect (X0 - 34, Y0, 18, 104, 0x0000FF00);")
c = c.replace("FillRect (X0 - 34, Y0, 18, 128, 0x00FF8000);", "FillRect (X0 - 34, Y0, 18, 104, 0x00FF8000);")
c = c.replace("DrawHexDigit (X0 + Nib * 80, Y0,", "DrawHexDigit (X0 + Nib * 68, Y0,")
open(d + "BringupTest.c", "w").write(c)
print("ok")
