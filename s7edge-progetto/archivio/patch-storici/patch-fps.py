p = "/root/s7uefi/Mu-Silicium/Platforms/Samsung/hero2ltePkg/Drivers/BringupTestDxe/BringupTest.c"
c = open(p).read()
if "DisplayFpsTest" not in c:
    c = c.replace("extern UINT32 gUsbDbg[18];", "extern UINT32 gUsbDbg[22];")
    c = c.replace("Row < 18; Row++", "Row < 22; Row++").replace("if (mRows < 18) {", "if (mRows < 22) {").replace("mRows = 18;", "mRows = 22;")
    c = c.replace("X0 = 50 + (Row / 9) * 700;", "X0 = 50 + (Row / 11) * 700;")
    c = c.replace("Y0 = 150 + (Row % 9) * 125;", "Y0 = 150 + (Row % 11) * 125;")
    fps = r'''
#define DECON_BASE   0x13960000
STATIC BOOLEAN mFpsDone;

STATIC
VOID
DisplayFpsTest (
  VOID
  )
{
  UINT32 I;
  UINT32 Count = 0;
  UINT32 Drawn = 0;
  UINT32 Raw = 0;
  UINT32 W;

  gUsbDbg[21] = MmioRead32 (DECON_BASE + 0x40);
  MmioWrite32 (DECON_BASE + 0x48, 0xFFFFFFFF);
  for (I = 0; I < 10000; I++) {
    Raw = MmioRead32 (DECON_BASE + 0x48);
    if ((Raw & (1U << 12)) != 0) {
      Count++;
      MmioWrite32 (DECON_BASE + 0x48, 1U << 12);
    }
    gBS->Stall (100);
  }
  gUsbDbg[18] = Count;
  gUsbDbg[20] = Raw;

  MmioWrite32 (DECON_BASE + 0x48, 1U << 12);
  for (I = 0; I < 1000000 && Drawn < 1000; ) {
    W = 0;
    while ((MmioRead32 (DECON_BASE + 0x48) & (1U << 12)) == 0 && W < 400) {
      gBS->Stall (100);
      W++;
    }
    MmioWrite32 (DECON_BASE + 0x48, 1U << 12);
    FillRect (100 + (Drawn * 16) % 900, 1900, 300, 300, 0x0000FF00 + (Drawn & 0xFF));
    Drawn++;
    I += (W + 1) * 100;
    if (I >= 1000000) {
      break;
    }
  }
  gUsbDbg[19] = Drawn;
}
'''
    c = c.replace("STATIC\nVOID\nRebootToRecovery (", fps + "\nSTATIC\nVOID\nRebootToRecovery (", 1)
    c = c.replace("  if (!mProbed && mTick >= 20) {", "  if (!mFpsDone && mTick >= 70) {\n    mFpsDone = TRUE;\n    DisplayFpsTest ();\n  }\n  if (!mProbed && mTick >= 20) {", 1)
    open(p, "w").write(c)

u = "/root/s7uefi/Mu-Silicium/Platforms/Samsung/hero2ltePkg/Drivers/BringupTestDxe/UsbGadget.c"
s = open(u).read()
s = s.replace("UINT32 gUsbDbg[18];", "UINT32 gUsbDbg[22];")
open(u, "w").write(s)
print("ok")
