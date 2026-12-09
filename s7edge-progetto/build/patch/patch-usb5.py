import shutil
d = "/root/s7uefi/Mu-Silicium/Platforms/Samsung/hero2ltePkg/Drivers/BringupTestDxe/"
shutil.copy("/mnt/c/Users/Giorgio Gandolfo/Downloads/s7 edge Windows Phone/sorgenti/usb/UsbGadget.c", d + "UsbGadget.c")

c = open(d + "BringupTest.c").read()
if "UsbGadgetInit" not in c:
    c = c.replace("STATIC BOOLEAN mProbed;", "extern UINT32 gUsbDbg[10];\nVOID UsbGadgetInit (VOID);\nSTATIC BOOLEAN mProbed;", 1)
    c = c.replace("DrawHexDigit (X0 + Nib * 80, Y0, mVal[Row] >> (28 - 4 * Nib));",
                  "DrawHexDigit (X0 + Nib * 80, Y0, gUsbDbg[Row] >> (28 - 4 * Nib));", 1)
    c = c.replace("    UsbProbe ();\n  }", "    mRows = 10;\n    UsbGadgetInit ();\n  }", 1)
    c = c.replace("#define RECOVERY_AFTER_TICKS 250  // 50 s at 200 ms",
                  "#define RECOVERY_AFTER_TICKS 600  // 120 s at 200 ms")
    open(d + "BringupTest.c", "w").write(c)

i = open(d + "BringupTestDxe.inf").read()
if "UsbGadget.c" not in i:
    i = i.replace("  BringupTest.c\n", "  BringupTest.c\n  UsbGadget.c\n")
    if "BaseMemoryLib" not in i:
        i = i.replace("  IoLib\n", "  IoLib\n  BaseMemoryLib\n")
    open(d + "BringupTestDxe.inf", "w").write(i)
print("ok")
