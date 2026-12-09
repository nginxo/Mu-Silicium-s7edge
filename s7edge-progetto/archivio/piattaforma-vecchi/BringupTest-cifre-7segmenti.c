/**
  hero2lte bring-up display, timer and keypad probe.

  Draws directly into the S-Boot framebuffer so it does not depend on the
  console being initialized yet.  A periodic event proves the GIC/timer path
  and repeated DECON refresh.  A key notify proves the keypad reaches ConIn.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Library/CacheMaintenanceLib.h>
#include <Library/IoLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Protocol/GraphicsOutput.h>
#include <Protocol/SimpleTextInEx.h>

#define TIMER_X       20
#define TIMER_Y       20
#define TIMER_SIZE    120
#define KEY_X         20
#define KEY_Y         180
#define KEY_WIDTH     720
#define KEY_HEIGHT    120
#define COUNT_X       20
#define COUNT_Y       340
#define COUNT_STEP    36
#define COUNT_MAX     20

// Exynos 8890 PMU: Samsung reboot reason (sec_reboot.c) then software reset.
#define PMU_BASE            0x105C0000
#define PMU_SWRESET         0x0400
#define PMU_INFORM2         0x0808
#define PMU_INFORM3         0x080C
#define REASON_RECOVERY     0x12345674
#define RECOVERY_AFTER_TICKS 1500  // 80 s at 200 ms

STATIC EFI_GRAPHICS_OUTPUT_PROTOCOL     *mGop;
STATIC EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL *mConInEx;
STATIC BOOLEAN                           mKeyNotifyDone;
STATIC EFI_EVENT                         mTimer;
STATIC UINT32                            mTick;
STATIC UINT32                            mKeyCount;
STATIC UINT32                            mKeyExpire;

STATIC EFI_KEY_DATA mKeyData[] = {
  { { SCAN_UP,   0 }, { 0, 0 } },
  { { SCAN_DOWN, 0 }, { 0, 0 } },
  { { SCAN_ESC,  0 }, { 0, 0 } },
  { { SCAN_NULL, CHAR_CARRIAGE_RETURN }, { 0, 0 } }
};

STATIC
VOID
FillRect (
  IN UINT32 X,
  IN UINT32 Y,
  IN UINT32 Width,
  IN UINT32 Height,
  IN UINT32 Color
  )
{
  UINT32 *FrameBuffer;
  UINT32  MaxX;
  UINT32  MaxY;
  UINTN   Stride;
  UINT32  Row;

  if (mGop == NULL || mGop->Mode == NULL || mGop->Mode->Info == NULL) {
    return;
  }

  FrameBuffer = (UINT32 *)(UINTN)mGop->Mode->FrameBufferBase;
  MaxX        = mGop->Mode->Info->HorizontalResolution;
  MaxY        = mGop->Mode->Info->VerticalResolution;
  Stride      = mGop->Mode->Info->PixelsPerScanLine;
  if (X >= MaxX || Y >= MaxY) {
    return;
  }
  if (X + Width > MaxX) {
    Width = MaxX - X;
  }
  if (Y + Height > MaxY) {
    Height = MaxY - Y;
  }

  for (Row = 0; Row < Height; Row++) {
    UINT32 *Line = FrameBuffer + (Y + Row) * Stride + X;
    UINTN   Index;

    for (Index = 0; Index < Width; Index++) {
      Line[Index] = Color;
    }
    WriteBackDataCacheRange (Line, Width * sizeof (UINT32));
  }
}

#define USB_BASE      0x15400000
#define USBPHY_BASE   0x15500000

extern UINT32 gUsbDbg[32];
UINT32 TouchKeyLed (BOOLEAN On);
UINT32 TouchKeyRail (VOID);
UINT32 TouchKeyRail (VOID);
VOID UsbGadgetInit (VOID);
STATIC BOOLEAN mProbed;
STATIC UINTN   mRows;

STATIC CONST UINT8 mSeg[16] = {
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
  CONST UINT32 W = 56, H = 104, T = 12;
  UINT8        S = mSeg[Digit & 0xF];
  UINT32       Col = 0x00606060;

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

  for (Row = 0; Row < 24; Row++) {
    X0 = 50 + (Row / 12) * 700;
    Y0 = 150 + (Row % 12) * 125;
    if (Row < mRows) {
      FillRect (X0 - 34, Y0, 18, 104, 0x0000FF00);
      for (Nib = 0; Nib < 8; Nib++) {
        DrawHexDigit (X0 + Nib * 68, Y0, gUsbDbg[Row] >> (28 - 4 * Nib));
      }
    } else if (Row == mRows) {
      FillRect (X0 - 34, Y0, 18, 104, 0x00FF8000);
    }
  }
}

#define WDT_BASE   0x10020000
#define RUNFLAG    (PMU_BASE + 0x81C)
#define RUNMAGIC   0xB0071A60
VOID SdRailsOff (VOID);
STATIC BOOLEAN mWdtArmed;

STATIC
VOID
WdtArm (
  VOID
  )
{
  // Hang safety net: a previous run that never cleared the flag ended in a hang + watchdog reset.
  if (MmioRead32 (RUNFLAG) == RUNMAGIC) {
    MmioWrite32 (RUNFLAG, 0);
    MmioWrite32 (PMU_BASE + PMU_INFORM2, 0x12345678);
    MmioWrite32 (PMU_BASE + PMU_INFORM3, REASON_RECOVERY);
    MmioWrite32 (PMU_BASE + PMU_SWRESET, 1);
    for (;;) {
    }
  }
  MmioWrite32 (RUNFLAG, RUNMAGIC);
  MmioWrite32 (PMU_BASE + PMU_INFORM2, 0x12345678);
  MmioWrite32 (PMU_BASE + PMU_INFORM3, REASON_RECOVERY);
  MmioAnd32 (PMU_BASE + 0x408, ~(1U << 24));
  MmioAnd32 (PMU_BASE + 0x40C, ~(1U << 24));
  MmioWrite32 (WDT_BASE + 0x04, 0x8000);
  MmioWrite32 (WDT_BASE + 0x08, 0x8000);
  MmioWrite32 (WDT_BASE + 0x00, (0xFFU << 8) | (3U << 3) | (1U << 5) | 1U);
  mWdtArmed = TRUE;
}

STATIC
VOID
WdtPet (
  VOID
  )
{
  if (mWdtArmed) {
    MmioWrite32 (WDT_BASE + 0x08, 0x8000);
  }
}


#define DECON_BASE   0x13960000
STATIC BOOLEAN mFpsDone;

STATIC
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

STATIC
VOID
RebootToRecovery (
  VOID
  )
{
  SdRailsOff ();
  MmioWrite32 (RUNFLAG, 0);
  MmioWrite32 (PMU_BASE + PMU_INFORM2, 0x12345678);
  MmioWrite32 (PMU_BASE + PMU_INFORM3, REASON_RECOVERY);
  MmioWrite32 (PMU_BASE + PMU_SWRESET, 1);
  for (;;) {
  }
}

STATIC
EFI_STATUS
EFIAPI
KeyNotify (
  IN EFI_KEY_DATA *KeyData
  )
{
  UINT32 Color = 0x00FFFF00; // Yellow: any other key.

  switch (KeyData->Key.ScanCode) {
    case SCAN_UP:
      Color = 0x00FF0000; // Red
      break;
    case SCAN_DOWN:
      Color = 0x0000FF00; // Green
      break;
    case SCAN_ESC:
      Color = 0x000000FF; // Blue (home)
      break;
    case SCAN_NULL:
      if (KeyData->Key.UnicodeChar == CHAR_CARRIAGE_RETURN) {
        Color = 0x00FFFFFF; // White (power)
      }
      break;
    default:
      break;
  }

  FillRect (KEY_X, KEY_Y, KEY_WIDTH, KEY_HEIGHT, Color);
  mKeyExpire = mTick + 10;
  mKeyCount++;
  if (mKeyCount <= COUNT_MAX) {
    FillRect (COUNT_X + (mKeyCount - 1) * COUNT_STEP, COUNT_Y, 30, 30, 0x00FFFFFF);
  }
  return EFI_SUCCESS;
}

STATIC
VOID
EnsureKeyNotify (
  VOID
  )
{
  EFI_STATUS Status;
  UINTN      Index;
  VOID       *Handle;

  if (mKeyNotifyDone) {
    return;
  }

  Status = gBS->LocateProtocol (&gEfiSimpleTextInputExProtocolGuid, NULL, (VOID **)&mConInEx);
  if (EFI_ERROR (Status)) {
    return;
  }

  mKeyNotifyDone = TRUE;
  for (Index = 0; Index < ARRAY_SIZE (mKeyData); Index++) {
    mConInEx->RegisterKeyNotify (mConInEx, &mKeyData[Index], KeyNotify, &Handle);
  }
}

STATIC
VOID
EFIAPI
TimerTick (
  IN EFI_EVENT Event,
  IN VOID     *Context
  )
{
  UINT32 Color;
  UINT32 Drawn;

  if (mGop == NULL) {
    if (EFI_ERROR (gBS->LocateProtocol (&gEfiGraphicsOutputProtocolGuid, NULL, (VOID **)&mGop))) {
      return;
    }
  }

  mTick++;
  if (!mWdtArmed) {
    WdtArm ();
  }
  WdtPet ();
  EnsureKeyNotify ();

  if (mTick == 10) {
    FillRect (20, 600, 30, 30, 0x000000FF); // MARK1: tick 10 reached
  }
  if (mTick == 100) {
    gUsbDbg[29] = TouchKeyRail ();
    gUsbDbg[30] = TouchKeyRail ();
    gUsbDbg[22] = TouchKeyLed (TRUE);
  }
  if (mTick == 150) {
    gUsbDbg[23] = TouchKeyLed (FALSE);
  }
  if (!mFpsDone && mTick >= 60) {
    mFpsDone = TRUE;
    DisplayFpsTest ();
  }
  if (!mProbed && mTick >= 20) {
    mProbed = TRUE;
    mRows = 24;
    UsbGadgetInit ();
  }

  if (mProbed) {
    DrawProbe ();
  }

  if (mTick >= RECOVERY_AFTER_TICKS - 10) {
    FillRect (20, 500, 720, 60, 0x00FF8000); // orange: reboot to recovery imminent
  }
  if (mTick >= RECOVERY_AFTER_TICKS) {
    RebootToRecovery ();
  }

  // Alternate every five ticks (one second at 200 ms) to prove timer ticks
  // and repeated framebuffer refresh.
  Color = ((mTick / 5) & 1) != 0 ? 0x0000FFFF : 0x00FF00FF;
  FillRect (TIMER_X, TIMER_Y, TIMER_SIZE, TIMER_SIZE, Color);

  if (mKeyExpire != 0 && mTick >= mKeyExpire) {
    FillRect (KEY_X, KEY_Y, KEY_WIDTH, KEY_HEIGHT, 0);
    mKeyExpire = 0;
  }

  // Repaint the key counter in case BDS cleared the screen after the key.
  Drawn = mKeyCount < COUNT_MAX ? mKeyCount : COUNT_MAX;
  if (Drawn != 0) {
    FillRect (COUNT_X, COUNT_Y, Drawn * COUNT_STEP - 6, 30, 0x00FFFFFF);
  }
}

EFI_STATUS
EFIAPI
BringupTestEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE *SystemTable
  )
{
  EFI_STATUS Status;

  gBS->LocateProtocol (&gEfiGraphicsOutputProtocolGuid, NULL, (VOID **)&mGop);

  Status = gBS->CreateEvent (
                  EVT_TIMER | EVT_NOTIFY_SIGNAL,
                  TPL_CALLBACK,
                  TimerTick,
                  NULL,
                  &mTimer
                  );
  if (EFI_ERROR (Status)) {
    return EFI_SUCCESS;
  }

  Status = gBS->SetTimer (mTimer, TimerPeriodic, 2000000);
  if (EFI_ERROR (Status)) {
    gBS->CloseEvent (mTimer);
    return EFI_SUCCESS;
  }

  return EFI_SUCCESS;
}
