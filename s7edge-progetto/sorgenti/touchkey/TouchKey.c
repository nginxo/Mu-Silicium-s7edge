/**
  Bit-banged I2C on GPIO pins (no controller needed). Buses:
   0: gpd1[2]=SDA gpd1[3]=SCL  (hsi2c1)  -> MAX77854 MUIC at 0x25 (and the main PMIC at 0x33)
   1: gpd1[4]=SDA gpd1[5]=SCL  (hsi2c9)  -> S2MPB02 sub PMIC at 0x59 (touch-key 3.3 V rail: reg 0x2D bit 7)
   2: gpe5[2]=SDA gpe5[3]=SCL  (gpio i2c) -> ABOV MC96FT16xx touch keys at 0x20
  Touch-key backlight: write 0x10 / 0x20 to register 0x00.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Library/IoLib.h>
#include <Library/UefiBootServicesTableLib.h>

typedef struct {
  UINTN  Con;
  UINTN  Dat;
  UINT32 Sda;
  UINT32 Scl;
} BITBUS;

STATIC BITBUS mBus[5] = {
  { 0x136D0040UL, 0x136D0044UL, 2, 3 },
  { 0x136D0040UL, 0x136D0044UL, 4, 5 },
  { 0x14CC0020UL, 0x14CC0024UL, 2, 3 },
  { 0x105A0000UL, 0x105A0004UL, 0, 1 },
  { 0x136D0040UL, 0x136D0044UL, 0, 1 }      // 4: gpd1[0]=SDA gpd1[1]=SCL -> amplificatore MAX98506 a 0x31 (e 0x34)
};

STATIC UINTN  mSavedAddr[8];
STATIC UINT32 mSavedVal[8];
STATIC UINT32 mSavedN;

STATIC VOID SaveCon (UINTN Addr)
{
  UINT32 I;

  for (I = 0; I < mSavedN; I++) {
    if (mSavedAddr[I] == Addr) {
      return;
    }
  }
  if (mSavedN < 8) {
    mSavedAddr[mSavedN] = Addr;
    mSavedVal[mSavedN]  = MmioRead32 (Addr);
    mSavedN++;
  }
}

// Give every pin bank we touched back the function S-Boot had set (it keeps the state across a warm reset).
VOID
PinsRestore (
  VOID
  )
{
  UINT32 I;

  for (I = 0; I < mSavedN; I++) {
    MmioWrite32 (mSavedAddr[I], mSavedVal[I]);
  }
}

STATIC VOID PinLow (BITBUS *B, UINT32 Pin)
{
  SaveCon (B->Con);
  MmioAnd32 (B->Dat, ~(1U << Pin));
  MmioAndThenOr32 (B->Con, ~(0xFU << (Pin * 4)), 1U << (Pin * 4));
}

STATIC VOID PinRelease (BITBUS *B, UINT32 Pin)
{
  SaveCon (B->Con);
  MmioAnd32 (B->Con, ~(0xFU << (Pin * 4)));
}

STATIC VOID SclHigh (BITBUS *B)
{
  UINT32 I;

  PinRelease (B, B->Scl);
  for (I = 0; I < 2000 && ((MmioRead32 (B->Dat) >> B->Scl) & 1) == 0; I++) {
    gBS->Stall (2);
  }
}

STATIC UINT32 PinRead (BITBUS *B, UINT32 Pin)
{
  return (MmioRead32 (B->Dat) >> Pin) & 1;
}

STATIC UINT32 mDlyUs = 6;
STATIC UINT32 mTen = 0;

VOID BitI2cSetTen (UINT32 On) { mTen = On; }

VOID BitI2cSetDelay (UINT32 Us) { mDlyUs = Us; }

STATIC VOID Dly (VOID) { gBS->Stall (mDlyUs); }

STATIC VOID Start (BITBUS *B)
{
  PinRelease (B, B->Sda); SclHigh (B); Dly ();
  PinLow (B, B->Sda); Dly ();
  PinLow (B, B->Scl); Dly ();
}

STATIC VOID Stop (BITBUS *B)
{
  PinLow (B, B->Sda); Dly ();
  SclHigh (B); Dly ();
  PinRelease (B, B->Sda); Dly ();
}

STATIC UINT32 WriteByte (BITBUS *B, UINT8 V)
{
  UINT32 I;
  UINT32 Ack;

  for (I = 0; I < 8; I++) {
    if ((V & 0x80) != 0) {
      PinRelease (B, B->Sda);
    } else {
      PinLow (B, B->Sda);
    }
    V <<= 1;
    Dly ();
    SclHigh (B); Dly ();
    PinLow (B, B->Scl); Dly ();
  }
  PinRelease (B, B->Sda); Dly ();
  SclHigh (B); Dly ();
  Ack = (PinRead (B, B->Sda) == 0) ? 1 : 0;
  PinLow (B, B->Scl); Dly ();
  return Ack;
}

STATIC UINT8 ReadByte (BITBUS *B, BOOLEAN Ack)
{
  UINT32 I;
  UINT8  V = 0;

  PinRelease (B, B->Sda);
  for (I = 0; I < 8; I++) {
    Dly ();
    SclHigh (B); Dly ();
    V = (UINT8)((V << 1) | PinRead (B, B->Sda));
    PinLow (B, B->Scl);
  }
  if (Ack) {
    PinLow (B, B->Sda);
  } else {
    PinRelease (B, B->Sda);
  }
  Dly ();
  SclHigh (B); Dly ();
  PinLow (B, B->Scl); Dly ();
  PinRelease (B, B->Sda);
  return V;
}

// 0 on success; negative: -1 address nack, -2 register nack, -3 read address nack.
INTN
BitI2cRead (
  UINT32 Bus,
  UINT8  Addr,
  UINT8  Reg,
  UINT8  *Out,
  UINT32 Len
  )
{
  BITBUS *B;

  if (Bus >= 5) {
    return -9;
  }
  B = &mBus[Bus];
  UINT32 I;

  Start (B);
  if (WriteByte (B, mTen ? (UINT8)(0xF0 | ((Addr >> 7) & 6)) : (UINT8)(Addr << 1)) == 0) {
    Stop (B);
    return -1;
  }
  if (mTen && WriteByte (B, (UINT8)Addr) == 0) {
    Stop (B);
    return -1;
  }
  if (WriteByte (B, Reg) == 0) {
    Stop (B);
    return -2;
  }
  Start (B);
  if (WriteByte (B, mTen ? (UINT8)(0xF1 | ((Addr >> 7) & 6)) : (UINT8)((Addr << 1) | 1)) == 0) {
    Stop (B);
    return -3;
  }
  for (I = 0; I < Len; I++) {
    Out[I] = ReadByte (B, I + 1 < Len);
  }
  Stop (B);
  return 0;
}

INTN
BitI2cWrite (
  UINT32 Bus,
  UINT8  Addr,
  UINT8  Reg,
  UINT8  Val
  )
{
  BITBUS *B;

  if (Bus >= 5) {
    return -9;
  }
  B = &mBus[Bus];

  Start (B);
  if (WriteByte (B, mTen ? (UINT8)(0xF0 | ((Addr >> 7) & 6)) : (UINT8)(Addr << 1)) == 0) {
    Stop (B);
    return -1;
  }
  if (mTen && WriteByte (B, (UINT8)Addr) == 0) {
    Stop (B);
    return -1;
  }
  if (WriteByte (B, Reg) == 0 || WriteByte (B, Val) == 0) {
    Stop (B);
    return -2;
  }
  Stop (B);
  return 0;
}

INTN MuicBitRead (UINT8 Reg, UINT8 *Out, UINT32 Len) { return BitI2cRead (0, 0x25, Reg, Out, Len); }
INTN MuicBitWrite (UINT8 Reg, UINT8 Val) { return BitI2cWrite (0, 0x25, Reg, Val); }

// Gives power to the key controller (s2mpb02 LDO16) when it is off; returns the register value seen.
UINT32
TouchKeyRail (
  VOID
  )
{
  UINT8 V = 0;

  if (BitI2cRead (1, 0x59, 0x2D, &V, 1) != 0) {
    return 0xE0;
  }
  if ((V & 0x7F) == 0x6C && (V & 0x80) == 0) {
    BitI2cWrite (1, 0x59, 0x2D, (UINT8)(V | 0x80));
    gBS->Stall (150000);
  }
  return V;
}

// Bit n of the result: ack of address (0), register (1), value (2).
UINT32
TouchKeyLed (
  BOOLEAN On
  )
{
  BITBUS *B = &mBus[2];
  UINT32 R = 0;

  Start (B);
  R |= WriteByte (B, 0x20 << 1) << 0;
  R |= WriteByte (B, 0x00) << 1;
  R |= WriteByte (B, On ? 0x10 : 0x20) << 2;
  Stop (B);
  return R;
}

VOID AudioRestore (VOID);

// Put the SD rails back to the state S-Boot leaves them in (S-Boot may stall otherwise).
VOID SdPinRestore (VOID);

VOID
SdRailsOff (
  VOID
  )
{
  AudioRestore ();   // il reset del codec audio torna com'era (attivo)
  if (mSavedN == 0) {
    return;   // no pin was ever touched: nothing to give back
  }
  BitI2cSetTen (0);
  BitI2cWrite (1, 0x59, 0x2F, 0x58);
  BitI2cWrite (3, 0x66, 0x3B, 0x00);
  PinsRestore ();
  SdPinRestore ();
}
