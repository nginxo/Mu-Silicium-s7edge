p = "/root/s7uefi/Mu-Silicium/Platforms/Samsung/hero2ltePkg/Drivers/BringupTestDxe/BringupTest.c"
c = open(p).read()
if "mVal[" not in c:
    old_start = c.index("STATIC BOOLEAN mProbed;")
    old_end = c.index("STATIC\nVOID\nRebootToRecovery (")
    new = r'''STATIC BOOLEAN mProbed;
STATIC UINT32  mVal[ARRAY_SIZE (mProbe)];
STATIC UINTN   mRows;

STATIC
VOID
DrawProbe (
  VOID
  )
{
  UINTN  Row;
  UINT32 Bit;

  for (Row = 0; Row < mRows; Row++) {
    FillRect (20, 650 + Row * 44, 30, 30, 0x0000FF00);
    for (Bit = 0; Bit < 32; Bit++) {
      FillRect (70 + Bit * 40, 650 + Row * 44, 34, 30, ((mVal[Row] >> (31 - Bit)) & 1) != 0 ? 0x00FFFFFF : 0x00505050);
    }
  }
  if (mRows < ARRAY_SIZE (mProbe)) {
    FillRect (20, 650 + mRows * 44, 30, 30, 0x00FF8000); // orange: read in progress / hung here
  }
}

STATIC
VOID
UsbProbe (
  VOID
  )
{
  for (mRows = 0; mRows < ARRAY_SIZE (mProbe); ) {
    DrawProbe ();
    mVal[mRows] = MmioRead32 (mProbe[mRows].Addr);
    mRows++;
  }
}

'''
    c = c[:old_start] + new + c[old_end:]
    c = c.replace("  if (mTick >= RECOVERY_AFTER_TICKS - 10) {",
                  "  if (mProbed) {\n    DrawProbe ();\n  }\n\n  if (mTick >= RECOVERY_AFTER_TICKS - 10) {", 1)
    open(p, "w").write(c)
print("ok")
