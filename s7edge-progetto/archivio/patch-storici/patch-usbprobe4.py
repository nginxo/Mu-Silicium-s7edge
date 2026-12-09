p = "/root/s7uefi/Mu-Silicium/Platforms/Samsung/hero2ltePkg/Drivers/BringupTestDxe/BringupTest.c"
c = open(p).read()
if "DrawHexDigit" not in c:
    a = c.index("STATIC\nVOID\nDrawProbe (")
    b = c.index("STATIC\nVOID\nUsbProbe (")
    new = r'''STATIC CONST UINT8 mSeg[16] = {
  0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F, 0x77, 0x7C, 0x39, 0x5E, 0x79, 0x71
};

STATIC
VOID
DrawHexDigit (
  IN UINT32 X,
  IN UINT32 Y,
  IN UINT32 Digit
  )
{
  CONST UINT32 W = 64, H = 128, T = 14;
  UINT8        S = mSeg[Digit & 0xF];
  UINT32       Col = 0x00FFFFFF;

  FillRect (X, Y, W, H, 0x00000000);
  if (S & 0x01) FillRect (X + T, Y, W - 2 * T, T, Col);
  if (S & 0x02) FillRect (X + W - T, Y + T, T, H / 2 - T, Col);
  if (S & 0x04) FillRect (X + W - T, Y + H / 2, T, H / 2 - T, Col);
  if (S & 0x08) FillRect (X + T, Y + H - T, W - 2 * T, T, Col);
  if (S & 0x10) FillRect (X, Y + H / 2, T, H / 2 - T, Col);
  if (S & 0x20) FillRect (X, Y + T, T, H / 2 - T, Col);
  if (S & 0x40) FillRect (X + T, Y + H / 2 - T / 2, W - 2 * T, T, Col);
}

STATIC
VOID
DrawProbe (
  VOID
  )
{
  UINTN  Row;
  UINT32 Nib;
  UINT32 X0;
  UINT32 Y0;

  for (Row = 0; Row < ARRAY_SIZE (mProbe); Row++) {
    X0 = 50 + (Row / 5) * 700;
    Y0 = 650 + (Row % 5) * 170;
    if (Row < mRows) {
      FillRect (X0 - 34, Y0, 18, 128, 0x0000FF00);
      for (Nib = 0; Nib < 8; Nib++) {
        DrawHexDigit (X0 + Nib * 80, Y0, mVal[Row] >> (28 - 4 * Nib));
      }
    } else if (Row == mRows) {
      FillRect (X0 - 34, Y0, 18, 128, 0x00FF8000);
    }
  }
}

'''
    c = c[:a] + new + c[b:]
    open(p, "w").write(c)
print("ok")
