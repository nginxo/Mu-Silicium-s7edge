p = "/root/s7uefi/Mu-Silicium/Platforms/Samsung/hero2ltePkg/Drivers/BringupTestDxe/BringupTest.c"
c = open(p).read()
if "MARK2" not in c:
    c = c.replace("  UINTN  Row;\n  UINT32 Bit;\n  UINT32 Value;\n",
                  "  UINTN  Row;\n  UINT32 Bit;\n  UINT32 Value;\n\n  FillRect (60, 600, 30, 30, 0x00FF00FF); // MARK2: UsbProbe entered\n", 1)
    c = c.replace("  if (!mProbed && mTick >= 20) {",
                  "  if (mTick == 10) {\n    FillRect (20, 600, 30, 30, 0x000000FF); // MARK1: tick 10 reached\n  }\n  if (!mProbed && mTick >= 20) {", 1)
    open(p, "w").write(c)
print("ok")
