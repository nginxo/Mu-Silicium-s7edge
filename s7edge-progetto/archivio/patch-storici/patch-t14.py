p = "/root/s7uefi/Mu-Silicium/Platforms/Samsung/hero2ltePkg/Drivers/BringupTestDxe/BringupTest.c"
c = open(p).read()
c = c.replace("extern UINT32 gUsbDbg[24];", "extern UINT32 gUsbDbg[32];")
c = c.replace("UINT32 TouchKeyLed (BOOLEAN On);", "UINT32 TouchKeyLed (BOOLEAN On);\nUINT32 TouchKeyRail (VOID);")
# fps test: results to 24..28, with the trigger-mask experiment
a = c.index("STATIC\nVOID\nDisplayFpsTest (")
b = c.index("STATIC\nVOID\nRebootToRecovery (")
new = r'''STATIC
UINT32
CountFrames (
  VOID
  )
{
  UINT32 I;
  UINT32 Count = 0;

  MmioWrite32 (DECON_BASE + 0x48, 0xFFFFFFFF);
  for (I = 0; I < 10000; I++) {
    if ((MmioRead32 (DECON_BASE + 0x48) & (1U << 12)) != 0) {
      Count++;
      MmioWrite32 (DECON_BASE + 0x48, 1U << 12);
    }
    gBS->Stall (100);
  }
  return Count;
}

STATIC
VOID
DisplayFpsTest (
  VOID
  )
{
  UINT32 Trig;

  Trig = MmioRead32 (DECON_BASE + 0x70);
  gUsbDbg[26] = Trig;
  gUsbDbg[24] = CountFrames ();
  // experiment: drop the automatic trigger mask (bit 12) and count again
  MmioWrite32 (DECON_BASE + 0x70, Trig & ~(1U << 12));
  gUsbDbg[27] = MmioRead32 (DECON_BASE + 0x70);
  gUsbDbg[28] = CountFrames ();
  gUsbDbg[25] = MmioRead32 (DECON_BASE + 0x40);
}

'''
c = c[:a] + new + c[b:]
c = c.replace("if (!mFpsDone && mTick >= 70000) {", "if (!mFpsDone && mTick >= 60) {")
c = c.replace("if (mTick == 110000) {\n    gUsbDbg[22] = TouchKeyLed (TRUE);\n  }", "if (mTick == 100) {\n    gUsbDbg[29] = TouchKeyRail ();\n    gUsbDbg[30] = TouchKeyRail ();\n    gUsbDbg[22] = TouchKeyLed (TRUE);\n  }")
c = c.replace("if (mTick == 140000) {", "if (mTick == 150) {")
c = c.replace("#define RECOVERY_AFTER_TICKS 400", "#define RECOVERY_AFTER_TICKS 1500")
open(p, "w").write(c)
print("ok", "TouchKeyRail" in c, c.count("mTick == 100"), c.count("mTick >= 60"))
