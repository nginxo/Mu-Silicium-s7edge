/**
  Minimal DWC3 device-mode gadget for the Exynos 8890 (hero2lte), polled.

  Enumerates as a single ADB-class interface and answers just enough of the
  ADB protocol (CNXN, OPEN reboot:*) to let `adb reboot recovery` work.
  Register sequence follows the Samsung 3.18 dwc3 driver.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Library/BaseMemoryLib.h>
#include <Library/CacheMaintenanceLib.h>
#include <Library/IoLib.h>
#include <Library/UefiBootServicesTableLib.h>

#define USB_BASE         0x15400000UL
#define PMU_BASE         0x105C0000UL
#define PHY_BASE         0x15500000UL

#define R_GCTL           0xC110
#define R_GUCTL          0xC12C
#define R_GUSB2PHYCFG0   0xC200
#define R_GUSB3PIPECTL0  0xC2C0
#define R_GEVNTADRLO     0xC400
#define R_GEVNTADRHI     0xC404
#define R_GEVNTSIZ       0xC408
#define R_GEVNTCOUNT     0xC40C
#define R_DCFG           0xC700
#define R_DCTL           0xC704
#define R_DEVTEN         0xC708
#define R_DSTS           0xC70C
#define R_DALEPENA       0xC720
#define R_DEPCMDPAR2(n)  (0xC800 + (n) * 0x10)
#define R_DEPCMDPAR1(n)  (0xC804 + (n) * 0x10)
#define R_DEPCMDPAR0(n)  (0xC808 + (n) * 0x10)
#define R_DEPCMD(n)      (0xC80C + (n) * 0x10)

#define DCTL_RUN_STOP    (1U << 31)
#define DCTL_CSFTRST     (1U << 30)
#define DCTL_KEEP_CONN   (1U << 19)
#define DSTS_DEVCTRLHLT  (1U << 22)
#define CMD_ACT          (1U << 10)

#define CMD_SETEPCONFIG  0x01
#define CMD_SETXFERRES   0x02
#define CMD_SETSTALL     0x04
#define CMD_STARTXFER    0x06
#define CMD_STARTCFG     0x09

#define TRB_HWO          (1U << 0)
#define TRB_LST          (1U << 1)
#define TRB_ISP_IMI      (1U << 10)
#define TRB_IOC          (1U << 11)
#define TRBCTL_NORMAL    (1U << 4)
#define TRBCTL_SETUP     (2U << 4)
#define TRBCTL_STATUS2   (3U << 4)
#define TRBCTL_STATUS3   (4U << 4)
#define TRBCTL_DATA      (5U << 4)

#define EV_XFERCOMPLETE  1
#define EV_XFERNOTREADY  3

#define EVLEN            0x400
#define OFF_EVT          0x0000
#define OFF_TRB0         0x1000
#define OFF_SETUP        0x1040
#define OFF_CTRL         0x1100
#define OFF_TRBOUT       0x1400
#define OFF_TRBIN        0x1440
#define OFF_BUFOUT       0x2000
#define OFF_BUFIN        0x3000
#define BUFOUT_SIZE      4096

#define ST_SETUP         0
#define ST_DATA          1
#define ST_STATUS        2
#define NX_COMPLETE      0
#define NX_NRDY_DATA     1
#define NX_NRDY_STATUS   2

#define USB_VID          0x04E8
#define USB_PID          0x6860

typedef struct {
  UINT32 Bpl;
  UINT32 Bph;
  UINT32 Size;
  UINT32 Ctrl;
} TRB;

typedef struct {
  UINT32 Cmd;
  UINT32 Arg0;
  UINT32 Arg1;
  UINT32 Len;
  UINT32 Check;
  UINT32 Magic;
} AMSG;

UINT32 gUsbDbg[32];
UINT32 gAdbMsgCount;   // messaggi ADB ricevuti (schermo di debug)
UINT32 gAdbLastCmd;    // ultimo comando ADB (4 caratteri ASCII, little endian)
extern UINT32 gDbgPage; // pagina dello schermo di debug (0-based), definita in BringupTest.c
extern UINT32 gDbgScale; // ingrandimento del testo (3..8), definita in BringupTest.c

INTN Hsi2cReadReg (UINT32 Addr, UINT8 Reg, UINT8 *Out, UINT32 Len);
INTN Hsi2cWriteReg (UINT32 Addr, UINT8 Reg, UINT8 Val);
VOID Hsi2cInit (UINTN Base);
INTN BitI2cRead (UINT32 Bus, UINT8 Addr, UINT8 Reg, UINT8 *Out, UINT32 Len);
INTN BitI2cWrite (UINT32 Bus, UINT8 Addr, UINT8 Reg, UINT8 Val);
VOID BitI2cSetDelay (UINT32 Us);
VOID BitI2cSetTen (UINT32 On);
VOID SdRailsOff (VOID);
INTN RdDo (UINT32 Op, CONST CHAR16 *Name, UINT32 A, UINT32 B, UINT32 *Out);
INTN PwDo (UINT32 Op, UINT32 A, UINT32 *Out);
INTN PwBoot (CONST CHAR16 *Name, UINT32 Mode, UINT32 *Out);
INTN UfsDo (UINT32 Op, UINT32 A, UINT32 B, UINT32 C, UINT32 *Out);
INTN SdDo (UINT32 Op, UINT32 A, UINT32 B, UINT32 C, UINT32 *Out);
INTN AudioDo (UINT32 Op, UINT32 A, UINT32 B, UINT32 C, UINT32 *Out);
INTN MuicBitRead (UINT8 Reg, UINT8 *Out, UINT32 Len);
INTN MuicBitWrite (UINT8 Reg, UINT8 Val);

STATIC UINT8   *mMem;
STATIC UINT32  mPa;
STATIC UINT32  mEvPos;
STATIC UINT32  mState;
STATIC UINT32  mNext;
STATIC BOOLEAN mThreeStage;
STATIC BOOLEAN mExpectIn;
STATIC BOOLEAN mBusy[2];
STATIC BOOLEAN mInBusy;
STATIC BOOLEAN mConfigured;
STATIC UINT32  mReplyLen;
STATIC UINT32  mEvCount;
STATIC UINT32  mStateReads;
STATIC UINT32  mHistA;
STATIC UINT32  mHistB;
STATIC UINT32  mOutCount;
STATIC UINT32  mRxState;
STATIC AMSG    mRxHdr;
STATIC UINT32  mTxStage;
STATIC INT32   mPendingReboot = -1;
STATIC EFI_EVENT mTimer;
STATIC BOOLEAN mInPoll;

STATIC CONST UINT8 mDevDesc[18] = {
  18, 1, 0x00, 0x02, 0, 0, 0, 64, USB_VID & 0xFF, USB_VID >> 8, USB_PID & 0xFF, USB_PID >> 8, 0x00, 0x01, 1, 2, 3, 1
};
STATIC CONST UINT8 mCfgDesc[32] = {
  9, 2, 32, 0, 1, 1, 0, 0x80, 250,
  9, 4, 0, 0, 2, 0xFF, 0x42, 1, 0,
  7, 5, 0x81, 2, 0x00, 0x02, 0,
  7, 5, 0x01, 2, 0x00, 0x02, 0
};
STATIC CONST UINT8 mQualDesc[10] = { 10, 6, 0x00, 0x02, 0, 0, 0, 64, 1, 0 };
STATIC CONST CHAR8 *mStr[3] = { "Silicium", "hero2lte UEFI", "S7EDGEUEFI0001" };

STATIC UINT32 Rd (UINTN O) { return MmioRead32 (USB_BASE + O); }
STATIC VOID   Wr (UINTN O, UINT32 V) { MmioWrite32 (USB_BASE + O, V); }

STATIC TRB *Trb0 (VOID) { return (TRB *)(mMem + OFF_TRB0); }

STATIC
INTN
DepCmd (
  UINT32 Ep,
  UINT32 Cmd,
  UINT32 P0,
  UINT32 P1,
  UINT32 P2
  )
{
  UINT32 I;
  UINT32 V;

  Wr (R_DEPCMDPAR2 (Ep), P2);
  Wr (R_DEPCMDPAR1 (Ep), P1);
  Wr (R_DEPCMDPAR0 (Ep), P0);
  Wr (R_DEPCMD (Ep), Cmd | CMD_ACT);
  for (I = 0; I < 2000; I++) {
    V = Rd (R_DEPCMD (Ep));
    if ((V & CMD_ACT) == 0) {
      if ((V & (1U << 15)) != 0) {
        gUsbDbg[9] = (Ep << 8) | (Cmd & 0xFF) | 0x10000;
        return -1;
      }
      return 0;
    }
    gBS->Stall (2);
  }
  gUsbDbg[9] = (Ep << 8) | (Cmd & 0xFF) | 0x20000;
  return -2;
}

STATIC
VOID
PrepTrb (
  TRB    *T,
  UINT32 Addr,
  UINT32 Len,
  UINT32 Type
  )
{
  T->Bpl  = Addr;
  T->Bph  = 0;
  T->Size = Len;
  T->Ctrl = Type | TRB_HWO | TRB_LST | TRB_IOC | TRB_ISP_IMI;
  WriteBackDataCacheRange (T, sizeof (TRB));
}

STATIC
VOID
StartXfer (
  UINT32 Ep,
  UINT32 TrbPa
  )
{
  DepCmd (Ep, CMD_STARTXFER, 0, TrbPa, 0);
}

STATIC
VOID
Ep0Start (
  UINT32 Ep
  )
{
  if (mBusy[Ep]) {
    return;
  }
  StartXfer (Ep, mPa + OFF_TRB0);
  mBusy[Ep] = TRUE;
  mNext     = NX_COMPLETE;
}

STATIC
VOID
OutStart (
  VOID
  )
{
  PrepTrb (Trb0 (), mPa + OFF_SETUP, 8, TRBCTL_SETUP);
  Ep0Start (0);
}

STATIC
VOID
SetEpCfg (
  UINT32  Ep,
  UINT32  Type,
  UINT32  Mps,
  BOOLEAN Ignore
  )
{
  UINT32 P0 = (Type << 1) | (Mps << 3);
  UINT32 P1 = (1U << 8) | (1U << 10) | (Ep << 25);

  if (Ignore) {
    P0 |= 1U << 31;
  }
  if ((Ep & 1) != 0) {
    P0 |= (Ep >> 1) << 17;
  }
  if (Type != 0) {
    P1 |= 1U << 9;
  }
  DepCmd (Ep, CMD_SETEPCONFIG, P0, P1, 0);
}

STATIC
VOID
StallRestart (
  VOID
  )
{
  DepCmd (0, CMD_SETSTALL, 0, 0, 0);
  mBusy[0] = FALSE;
  mBusy[1] = FALSE;
  mState   = ST_SETUP;
  OutStart ();
}

STATIC
VOID
UsbReboot (
  UINT32 Mode
  )
{
  BitI2cSetTen (0);
  SdRailsOff ();
  gBS->Stall (20000);
  MmioWrite32 (PMU_BASE + 0x81C, 0);
  MmioWrite32 (PMU_BASE + 0x808, 0x12345678);
  MmioWrite32 (PMU_BASE + 0x80C, 0x12345670 | Mode);
  MmioWrite32 (PMU_BASE + 0x400, 1);
  for (;;) {
  }
}

STATIC
VOID
StartOut (
  VOID
  )
{
  TRB *T = (TRB *)(mMem + OFF_TRBOUT);

  PrepTrb (T, mPa + OFF_BUFOUT, BUFOUT_SIZE, TRBCTL_NORMAL);
  StartXfer (2, mPa + OFF_TRBOUT);
}

#define QN 64

typedef struct {
  UINT32 Cmd;
  UINT32 A0;
  UINT32 A1;
  UINT32 Len;
  UINT8  Pay[4096];
} TXMSG;

STATIC TXMSG   mQ[QN];
STATIC UINT32  mQH;
STATIC UINT32  mQT;

STATIC
VOID
TxKick (
  VOID
  )
{
  TRB    *T = (TRB *)(mMem + OFF_TRBIN);
  TXMSG  *M;
  AMSG   *H;
  UINT32 I;
  UINT32 Sum = 0;

  if (mInBusy) {
    return;
  }
  if (mTxStage == 0) {
    if (mQH == mQT) {
      if (mPendingReboot >= 0) {
        UsbReboot ((UINT32)mPendingReboot);
      }
      return;
    }
    M = &mQ[mQH];
    H = (AMSG *)(mMem + OFF_BUFIN);
    for (I = 0; I < M->Len; I++) {
      mMem[OFF_BUFIN + 0x100 + I] = M->Pay[I];
      Sum += M->Pay[I];
    }
    H->Cmd   = M->Cmd;
    H->Arg0  = M->A0;
    H->Arg1  = M->A1;
    H->Len   = M->Len;
    H->Check = Sum;
    H->Magic = ~M->Cmd;
    WriteBackDataCacheRange (mMem + OFF_BUFIN, 0x1200);
    PrepTrb (T, mPa + OFF_BUFIN, sizeof (AMSG), TRBCTL_NORMAL);
    StartXfer (3, mPa + OFF_TRBIN);
    mTxStage = 1;
    mInBusy  = TRUE;
    return;
  }
  M = &mQ[mQH];
  PrepTrb (T, mPa + OFF_BUFIN + 0x100, M->Len, TRBCTL_NORMAL);
  StartXfer (3, mPa + OFF_TRBIN);
  mInBusy = TRUE;
}

STATIC
VOID
TxDone (
  VOID
  )
{
  mInBusy = FALSE;
  if (mTxStage == 1 && mQ[mQH].Len != 0) {
    mTxStage = 2;
  } else {
    mTxStage = 0;
    mQH      = (mQH + 1) % QN;
  }
  TxKick ();
}

STATIC
VOID
SendMsg (
  UINT32      Cmd,
  UINT32      Arg0,
  UINT32      Arg1,
  CONST VOID  *Pay,
  UINT32      PayLen
  )
{
  TXMSG *M;

  if (((mQT + 1) % QN) == mQH) {
    return;
  }
  if (PayLen > sizeof (M->Pay)) {
    PayLen = sizeof (M->Pay);
  }
  M       = &mQ[mQT];
  M->Cmd  = Cmd;
  M->A0   = Arg0;
  M->A1   = Arg1;
  M->Len  = PayLen;
  if (PayLen != 0) {
    CopyMem (M->Pay, Pay, PayLen);
  }
  mQT = (mQT + 1) % QN;
  TxKick ();
}

STATIC
UINT32
Hex (
  CHAR8  *O,
  UINT32 V,
  UINT32 Digits
  )
{
  UINT32 I;

  for (I = 0; I < Digits; I++) {
    UINT32 N = (V >> (4 * (Digits - 1 - I))) & 0xF;
    O[I] = (CHAR8)(N < 10 ? '0' + N : 'a' + N - 10);
  }
  return Digits;
}

STATIC
UINT32
ParseNum (
  CONST CHAR8 **P,
  CONST CHAR8 *End
  )
{
  UINT32 V = 0;
  CONST CHAR8 *S = *P;

  while (S < End && *S == ' ') {
    S++;
  }
  if (S + 1 < End && S[0] == '0' && (S[1] == 'x' || S[1] == 'X')) {
    S += 2;
  }
  while (S < End) {
    CHAR8 C = *S;
    if (C >= '0' && C <= '9') {
      V = (V << 4) | (UINT32)(C - '0');
    } else if (C >= 'a' && C <= 'f') {
      V = (V << 4) | (UINT32)(C - 'a' + 10);
    } else if (C >= 'A' && C <= 'F') {
      V = (V << 4) | (UINT32)(C - 'A' + 10);
    } else {
      break;
    }
    S++;
  }
  *P = S;
  return V;
}

STATIC
VOID
Say (
  UINT32      Id,
  UINT32      Host,
  CONST CHAR8 *S
  )
{
  UINT32 L = 0;

  while (S[L] != 0) {
    L++;
  }
  SendMsg (0x45545257, Id, Host, S, L);
}

STATIC
VOID
ShellCmd (
  CONST CHAR8 *C,
  UINT32      Len,
  UINT32      Host
  )
{
  CONST CHAR8 *End = C + Len;
  CHAR8       Line[96];
  UINT32      N;
  UINT32      A;
  UINT32      V;
  UINT32      I;

  while (C < End && *C == ' ') {
    C++;
  }
  if (End - C >= 4 && CompareMem (C, "peek", 4) == 0) {
    C += 4;
    A = ParseNum (&C, End) & ~3U;
    N = ParseNum (&C, End);
    if (N == 0) {
      N = 1;
    }
    if (N > 64) {
      N = 64;
    }
    for (I = 0; I < N; I += 4) {
      UINT32 K = 0;
      UINT32 J;

      K += Hex (Line + K, A + I * 4, 8);
      Line[K++] = ':';
      for (J = 0; J < 4 && I + J < N; J++) {
        Line[K++] = ' ';
        K += Hex (Line + K, MmioRead32 (A + (I + J) * 4), 8);
      }
      Line[K++] = '\n';
      Line[K]   = 0;
      Say (1, Host, Line);
    }
  } else if (End - C >= 4 && CompareMem (C, "poke", 4) == 0) {
    C += 4;
    A = ParseNum (&C, End) & ~3U;
    V = ParseNum (&C, End);
    MmioWrite32 (A, V);
    Say (1, Host, "ok\n");
  } else if (End - C >= 3 && CompareMem (C, "dbg", 3) == 0) {
    for (I = 0; I < ARRAY_SIZE (gUsbDbg); I++) {
      UINT32 K = 0;
      K += Hex (Line + K, I, 2);
      Line[K++] = ' ';
      K += Hex (Line + K, gUsbDbg[I], 8);
      Line[K++] = '\n';
      Line[K]   = 0;
      Say (1, Host, Line);
    }
  } else if (End - C >= 2 && CompareMem (C, "sd", 2) == 0 && (End - C == 2 || C[2] == ' ')) {
    UINT32 Out[4];
    UINT32 Op = 99;
    INTN   Rc;
    UINT32 A1;
    UINT32 B1;
    UINT32 C1;
    UINT32 K = 0;

    C += 2;
    while (C < End && *C == ' ') {
      C++;
    }
    if (End - C >= 3 && CompareMem (C, "pwr", 3) == 0) {
      Op = 0;
    } else if (End - C >= 4 && CompareMem (C, "init", 4) == 0) {
      Op = 1;
    } else if (End - C >= 2 && CompareMem (C, "rd", 2) == 0) {
      Op = 2;
    } else if (End - C >= 3 && CompareMem (C, "cmd", 3) == 0) {
      Op = 3;
    } else if (End - C >= 4 && CompareMem (C, "fifo", 4) == 0) {
      Op = 4;
    } else if (End - C >= 4 && CompareMem (C, "info", 4) == 0) {
      Op = 5;
    } else if (End - C >= 3 && CompareMem (C, "bus", 3) == 0) {
      Op = 6;
    } else if (End - C >= 2 && CompareMem (C, "hs", 2) == 0) {
      Op = 7;
    } else if (End - C >= 3 && CompareMem (C, "clk", 3) == 0) {
      Op = 8;
    } else if (End - C >= 5 && CompareMem (C, "bench", 5) == 0) {
      Op = 9;
    } else if (End - C >= 6 && CompareMem (C, "dbench", 6) == 0) {
      Op = 10;
    } else if (End - C >= 5 && CompareMem (C, "dread", 5) == 0) {
      Op = 11;
    } else if (End - C >= 5 && CompareMem (C, "mount", 5) == 0) {
      Op = 12;
    } else if (End - C >= 7 && CompareMem (C, "connect", 7) == 0) {
      Op = 13;
    } else if (End - C >= 5 && CompareMem (C, "state", 5) == 0) {
      Op = 14;
    } else if (End - C >= 4 && CompareMem (C, "dcfg", 4) == 0) {
      Op = 15;
    } else if (End - C >= 3 && CompareMem (C, "smu", 3) == 0) {
      Op = 16;
    } else if (End - C >= 6 && CompareMem (C, "census", 6) == 0) {
      Op = 21;
    } else if (End - C >= 5 && CompareMem (C, "probe", 5) == 0) {
      Op = 22;
    } else if (End - C >= 2 && CompareMem (C, "fw", 2) == 0) {
      Op = 23;
    } else if (End - C >= 2 && CompareMem (C, "fs", 2) == 0) {
      Op = 20;
    } else if (End - C >= 3 && CompareMem (C, "wen", 3) == 0) {
      Op = 17;
    } else if (End - C >= 5 && CompareMem (C, "wtest", 5) == 0) {
      Op = 19;
    } else if (End - C >= 2 && CompareMem (C, "xt", 2) == 0) {
      Op = 24;
    } else if (End - C >= 2 && CompareMem (C, "wr", 2) == 0) {
      Op = 18;
    }
    while (C < End && *C != ' ') {
      C++;
    }
    A1 = ParseNum (&C, End);
    B1 = ParseNum (&C, End);
    C1 = ParseNum (&C, End);
    Rc = SdDo (Op, A1, B1, C1, Out);
    K += Hex (Line + K, (UINT32)Rc, 8);
    for (I = 0; I < 4; I++) {
      Line[K++] = ' ';
      K += Hex (Line + K, Out[I], 8);
    }
    Line[K++] = '\n';
    Line[K]   = 0;
    Say (1, Host, Line);
  } else if (End - C >= 2 && CompareMem (C, "rd", 2) == 0 && (End - C == 2 || C[2] == ' ')) {
    // rd load \PERCORSO | rd stat | rd free | rd ck MiB_inizio MiB | rd fs   (numeri in esadecimale)
    UINT32 Out[4];
    UINT32 Op = 99;
    INTN   Rc;
    UINT32 A1;
    UINT32 B1;
    UINT32 K = 0;
    CHAR16 Name[120];

    Name[0] = 0;
    C += 2;
    while (C < End && *C == ' ') {
      C++;
    }
    if (End - C >= 4 && CompareMem (C, "load", 4) == 0) {
      UINT32 Q = 0;

      Op = 0;
      C += 4;
      while (C < End && *C == ' ') {
        C++;
      }
      while (C < End && *C > ' ' && Q < 118) {
        Name[Q++] = (CHAR16)(UINT8)*C++;
      }
      Name[Q] = 0;
    } else if (End - C >= 4 && CompareMem (C, "stat", 4) == 0) {
      Op = 1;
    } else if (End - C >= 4 && CompareMem (C, "free", 4) == 0) {
      Op = 2;
    } else if (End - C >= 2 && CompareMem (C, "ck", 2) == 0) {
      Op = 3;
      C += 2;
    } else if (End - C >= 2 && CompareMem (C, "fs", 2) == 0) {
      Op = 4;
    }
    A1 = ParseNum (&C, End);
    B1 = ParseNum (&C, End);
    Out[0] = Out[1] = Out[2] = Out[3] = 0;
    Rc = RdDo (Op, Name, A1, B1, Out);
    K += Hex (Line + K, (UINT32)Rc, 8);
    for (I = 0; I < 4; I++) {
      Line[K++] = ' ';
      K += Hex (Line + K, Out[I], 8);
    }
    Line[K++] = '\n';
    Line[K]   = 0;
    Say (1, Host, Line);
  } else if (End - C >= 2 && CompareMem (C, "pw", 2) == 0 && (End - C == 2 || C[2] == ' ')) {
    // pw el | pw gic | pw ver | pw feat ID | pw aff MPIDR | pw on MPIDR   (esadecimale)
    UINT32 Out[4];
    UINT32 Op = 99;
    INTN   Rc;
    UINT32 A1;
    UINT32 K = 0;

    C += 2;
    while (C < End && *C == ' ') {
      C++;
    }
    if (End - C >= 2 && CompareMem (C, "el", 2) == 0) {
      Op = 0;
    } else if (End - C >= 3 && CompareMem (C, "gic", 3) == 0) {
      Op = 1;
    } else if (End - C >= 3 && CompareMem (C, "ver", 3) == 0) {
      Op = 2;
    } else if (End - C >= 4 && CompareMem (C, "feat", 4) == 0) {
      Op = 3;
      C += 4;
    } else if (End - C >= 3 && CompareMem (C, "aff", 3) == 0) {
      Op = 4;
      C += 3;
    } else if (End - C >= 2 && CompareMem (C, "on", 2) == 0) {
      Op = 5;
      C += 2;
    } else if (End - C >= 4 && CompareMem (C, "acpi", 4) == 0) {
      Op = 6;
      C += 4;
    } else if (End - C >= 3 && CompareMem (C, "pmu", 3) == 0) {
      Op = 7;
      C += 3;
    } else if (End - C >= 4 && CompareMem (C, "park", 4) == 0) {
      Op = 8;
      C += 4;
    } else if (End - C >= 2 && CompareMem (C, "fs", 2) == 0) {
      Op = 12;
      C += 2;
    } else if (End - C >= 4 && CompareMem (C, "mmap", 4) == 0) {
      Op = 11;
      C += 4;
    } else if (End - C >= 3 && CompareMem (C, "kbc", 3) == 0) {
      Op = 10;
      C += 3;
    } else if (End - C >= 4 && CompareMem (C, "wake", 4) == 0) {
      Op = 9;
      C += 4;
    }
    if (End - C >= 4 && CompareMem (C, "boot", 4) == 0) {
      // pw boot [m] PERCORSO   (m = 0/1 modo FADT, ff = non parcheggiare)  -  usa '/' al posto di '\\'
      CHAR16 Nm[120];
      UINT32 Q = 0;
      UINT32 Md = 1;

      C += 4;
      while (C < End && *C == ' ') {
        C++;
      }
      {
        // modo = da 1 a 3 cifre esadecimali seguite da spazio (es. "4", "c", "1c")
        UINT32 Nd = 0, V = 0;
        CONST CHAR8 *D = C;

        while (D < End && Nd < 4) {
          UINT32 X;
          if (*D >= '0' && *D <= '9') {
            X = (UINT32)(*D - '0');
          } else if (*D >= 'a' && *D <= 'f') {
            X = (UINT32)(*D - 'a' + 10);
          } else {
            break;
          }
          V = (V << 4) | X;
          Nd++;
          D++;
        }
        if (Nd >= 1 && Nd <= 4 && D < End && *D == ' ') {
          Md = V;
          C = D + 1;
        }
      }
      while (C < End && *C > ' ' && Q < 118) {
        Nm[Q++] = (*C == '/') ? L'\\' : (CHAR16)(UINT8)*C;
        C++;
      }
      Nm[Q] = 0;
      Out[0] = Out[1] = Out[2] = Out[3] = 0;
      Rc = PwBoot (Nm, Md, Out);
      goto PwPrint;
    }
    A1 = ParseNum (&C, End);
    Out[0] = Out[1] = Out[2] = Out[3] = 0;
    Rc = PwDo (Op, A1, Out);
  PwPrint:
    K += Hex (Line + K, (UINT32)Rc, 8);
    for (I = 0; I < 4; I++) {
      Line[K++] = ' ';
      K += Hex (Line + K, Out[I], 8);
    }
    Line[K++] = '\n';
    Line[K]   = 0;
    Say (1, Host, Line);
  } else if (End - C >= 3 && CompareMem (C, "ufs", 3) == 0) {
    UINT32 Out[4];
    UINT32 Op = 99;
    INTN   Rc;
    UINT32 A1;
    UINT32 B1;
    UINT32 C1;
    UINT32 K = 0;

    C += 3;
    while (C < End && *C == ' ') {
      C++;
    }
    if (End - C >= 4 && CompareMem (C, "init", 4) == 0) {
      Op = 0;
    } else if (End - C >= 3 && CompareMem (C, "ssu", 3) == 0) {
      Op = 1;
    } else if (End - C >= 3 && CompareMem (C, "tur", 3) == 0) {
      Op = 2;
    } else if (End - C >= 3 && CompareMem (C, "cap", 3) == 0) {
      Op = 3;
    } else if (End - C >= 2 && CompareMem (C, "rd", 2) == 0) {
      Op = 4;
    } else if (End - C >= 3 && CompareMem (C, "bio", 3) == 0) {
      Op = 7;
    } else if (End - C >= 5 && CompareMem (C, "bench", 5) == 0) {
      Op = 6;
    } else if (End - C >= 1 && C[0] == 'v') {
      Op = 5;
    }
    while (C < End && *C != ' ') {
      C++;
    }
    A1 = ParseNum (&C, End);
    B1 = ParseNum (&C, End);
    C1 = ParseNum (&C, End);
    Rc = UfsDo (Op, A1, B1, C1, Out);
    K += Hex (Line + K, (UINT32)Rc, 8);
    for (I = 0; I < 4; I++) {
      Line[K++] = ' ';
      K += Hex (Line + K, Out[I], 8);
    }
    Line[K++] = '\n';
    Line[K]   = 0;
    Say (1, Host, Line);
  } else if (End - C >= 3 && CompareMem (C, "aud", 3) == 0) {
    UINT32 Out[4];
    UINT32 Op = 99;
    INTN   Rc;
    UINT32 A1;
    UINT32 B1;
    UINT32 C1;
    UINT32 K = 0;

    C += 3;
    while (C < End && *C == ' ') {
      C++;
    }
    if (End - C >= 4 && CompareMem (C, "init", 4) == 0) {
      Op = 0;
    } else if (End - C >= 2 && CompareMem (C, "id", 2) == 0) {
      Op = 1;
    } else if (End - C >= 2 && CompareMem (C, "rd", 2) == 0) {
      Op = 2;
    } else if (End - C >= 2 && CompareMem (C, "wr", 2) == 0) {
      Op = 3;
    } else if (End - C >= 4 && CompareMem (C, "beep", 4) == 0) {
      Op = 8;
    } else if (End - C >= 3 && CompareMem (C, "amp", 3) == 0) {
      Op = 9;
    } else if (End - C >= 3 && CompareMem (C, "spk", 3) == 0) {
      Op = 10;
    } else if (End - C >= 6 && CompareMem (C, "clkoff", 6) == 0) {
      Op = 7;
    } else if (End - C >= 3 && CompareMem (C, "clk", 3) == 0) {
      Op = 5;
    } else if (End - C >= 4 && CompareMem (C, "tone", 4) == 0) {
      Op = 6;
    } else if (End - C >= 3 && CompareMem (C, "off", 3) == 0) {
      Op = 4;
    }
    while (C < End && *C != ' ') {
      C++;
    }
    A1 = ParseNum (&C, End);
    B1 = ParseNum (&C, End);
    C1 = ParseNum (&C, End);
    Rc = AudioDo (Op, A1, B1, C1, Out);
    K += Hex (Line + K, (UINT32)Rc, 8);
    for (I = 0; I < 4; I++) {
      Line[K++] = ' ';
      K += Hex (Line + K, Out[I], 8);
    }
    Line[K++] = '\n';
    Line[K]   = 0;
    Say (1, Host, Line);
  } else if (End - C >= 4 && CompareMem (C, "page", 4) == 0) {
    C += 4;
    A = ParseNum (&C, End);
    gDbgPage = (A > 0) ? (UINT32)(A - 1) : 0;
    Say (1, Host, "ok\n");
  } else if (End - C >= 5 && CompareMem (C, "scale", 5) == 0) {
    C += 5;
    A = ParseNum (&C, End);
    gDbgScale = (UINT32)A;
    Say (1, Host, "ok\n");
  } else if (End - C >= 3 && CompareMem (C, "fps", 3) == 0) {
    UINT32 K = 0;
    UINT32 Cnt = 0;

    MmioWrite32 (0x13960048, 0xFFFFFFFF);
    for (I = 0; I < 10000; I++) {
      if ((MmioRead32 (0x13960048) & (1U << 12)) != 0) {
        Cnt++;
        MmioWrite32 (0x13960048, 1U << 12);
      }
      gBS->Stall (100);
    }
    K += Hex (Line + K, Cnt, 8);
    Line[K++] = '\n';
    Line[K]   = 0;
    Say (1, Host, Line);
  } else if (End - C >= 2 && CompareMem (C, "hr", 2) == 0) {
    UINT8  Buf[16];
    UINT32 Base;
    UINT32 Ad;
    UINT32 Rg;
    INTN   Rc;
    UINT32 K = 0;

    C += 2;
    Base = ParseNum (&C, End);
    Ad   = ParseNum (&C, End);
    Rg   = ParseNum (&C, End);
    N    = ParseNum (&C, End);
    if (N == 0 || N > 16) {
      N = 1;
    }
    Hsi2cInit (Base);
    Rc = Hsi2cReadReg (Ad, (UINT8)Rg, Buf, N);
    K += Hex (Line + K, (UINT32)Rc, 8);
    for (I = 0; Rc == 0 && I < N; I++) {
      Line[K++] = ' ';
      K += Hex (Line + K, Buf[I], 2);
    }
    if (Rc != 0) {
      UINT32 Off[6] = { 0x24, 0x44, 0x4C, 0x30, 0x50, 0x28 };
      for (I = 0; I < 6; I++) {
        Line[K++] = ' ';
        K += Hex (Line + K, MmioRead32 (Base + Off[I]), 8);
      }
    }
    Line[K++] = '\n';
    Line[K]   = 0;
    Say (1, Host, Line);
  } else if (End - C >= 4 && CompareMem (C, "iten", 4) == 0) {
    C += 4;
    BitI2cSetTen (ParseNum (&C, End));
    Say (1, Host, "ok\n");
  } else if (End - C >= 4 && CompareMem (C, "idly", 4) == 0) {
    C += 4;
    BitI2cSetDelay (ParseNum (&C, End));
    Say (1, Host, "ok\n");
  } else if (End - C >= 2 && CompareMem (C, "ir", 2) == 0) {
    UINT8  Buf[16];
    UINT32 Bus;
    UINT32 Ad;
    UINT32 Rg;
    INTN   Rc;

    C += 2;
    Bus = ParseNum (&C, End);
    Ad  = ParseNum (&C, End);
    Rg  = ParseNum (&C, End);
    N   = ParseNum (&C, End);
    if (N == 0 || N > 16) {
      N = 1;
    }
    Rc = BitI2cRead (Bus & 7, (UINT8)Ad, (UINT8)Rg, Buf, N);
    {
      UINT32 K = 0;
      K += Hex (Line + K, (UINT32)Rc, 8);
      for (I = 0; Rc == 0 && I < N; I++) {
        Line[K++] = ' ';
        K += Hex (Line + K, Buf[I], 2);
      }
      Line[K++] = '\n';
      Line[K]   = 0;
      Say (1, Host, Line);
    }
  } else if (End - C >= 2 && CompareMem (C, "iw", 2) == 0) {
    UINT32 Bus;
    UINT32 Ad;
    UINT32 Rg;
    INTN   Rc;

    C += 2;
    Bus = ParseNum (&C, End);
    Ad  = ParseNum (&C, End);
    Rg  = ParseNum (&C, End);
    V   = ParseNum (&C, End);
    Rc  = BitI2cWrite (Bus & 7, (UINT8)Ad, (UINT8)Rg, (UINT8)V);
    {
      UINT32 K = 0;
      K += Hex (Line + K, (UINT32)Rc, 8);
      Line[K++] = '\n';
      Line[K]   = 0;
      Say (1, Host, Line);
    }
  } else if (End - C >= 8 && CompareMem (C, "recovery", 8) == 0) {
    mPendingReboot = 4;
    Say (1, Host, "reboot recovery\n");
  } else if (End - C >= 8 && CompareMem (C, "download", 8) == 0) {
    mPendingReboot = 1;
    Say (1, Host, "reboot download\n");
  } else {
    Say (1, Host, "comandi: peek ADDR [N] poke ADDR VAL dbg fps ir BUS ADDR REG [N] iw BUS ADDR REG VAL idly US recovery download\n");
  }
  SendMsg (0x45534C43, 0, Host, NULL, 0);
}

// ---- ADB "sync:" service mapped on RAM: adb push f /ram/0xADDR ; adb pull /ram/0xADDR/0xLEN f ----
#define SY_STAT 0x54415453
#define SY_SEND 0x444E4553
#define SY_RECV 0x56434552
#define SY_DATA 0x41544144
#define SY_DONE 0x454E4F44
#define SY_OKAY 0x59414B4F
#define SY_FAIL 0x4C494146
#define SY_QUIT 0x54495551

STATIC BOOLEAN mSyncOn;
STATIC UINT32  mSyncHost;
STATIC UINT32  mSyncSt;        // 0 header, 1 path, 2 data, 3 header-less skip
STATIC UINT8   mSyncHdr[8];
STATIC UINT32  mSyncHdrN;
STATIC UINT32  mSyncId;
STATIC UINT32  mSyncLeft;
STATIC CHAR8   mSyncPath[128];
STATIC UINT32  mSyncPathN;
STATIC UINT64  mPushAddr;
STATIC BOOLEAN mPullOn;
STATIC UINT64  mPullAddr;
STATIC UINT64  mPullLeft;

STATIC UINT32 Le32 (CONST UINT8 *P) { return P[0] | (P[1] << 8) | (P[2] << 16) | ((UINT32)P[3] << 24); }

STATIC
VOID
SyPut32 (
  UINT8  *P,
  UINT32 V
  )
{
  P[0] = (UINT8)V;
  P[1] = (UINT8)(V >> 8);
  P[2] = (UINT8)(V >> 16);
  P[3] = (UINT8)(V >> 24);
}

STATIC
UINT64
ParsePath (
  CONST CHAR8 *P,
  UINT64      *Len
  )
{
  UINT64 A = 0;

  *Len = 0;
  if (CompareMem (P, "/ram/", 5) != 0) {
    return 0;
  }
  P += 5;
  if (P[0] == '0' && (P[1] == 'x' || P[1] == 'X')) {
    P += 2;
  }
  for (;; P++) {
    CHAR8 C = *P;
    if (C >= '0' && C <= '9') {
      A = (A << 4) | (UINT64)(C - '0');
    } else if (C >= 'a' && C <= 'f') {
      A = (A << 4) | (UINT64)(C - 'a' + 10);
    } else if (C >= 'A' && C <= 'F') {
      A = (A << 4) | (UINT64)(C - 'A' + 10);
    } else {
      break;
    }
  }
  if (*P == '/') {
    UINT64 L = 0;
    P++;
    if (P[0] == '0' && (P[1] == 'x' || P[1] == 'X')) {
      P += 2;
    }
    for (;; P++) {
      CHAR8 C = *P;
      if (C >= '0' && C <= '9') {
        L = (L << 4) | (UINT64)(C - '0');
      } else if (C >= 'a' && C <= 'f') {
        L = (L << 4) | (UINT64)(C - 'a' + 10);
      } else if (C >= 'A' && C <= 'F') {
        L = (L << 4) | (UINT64)(C - 'A' + 10);
      } else {
        break;
      }
    }
    *Len = L;
  }
  return A;
}

STATIC
VOID
SyReply (
  UINT32     Id,
  UINT32     V,
  CONST VOID *Data,
  UINT32     DataLen
  )
{
  UINT8 B[8 + 4096];

  SyPut32 (B, Id);
  SyPut32 (B + 4, V);
  if (DataLen != 0) {
    CopyMem (B + 8, Data, DataLen);
  }
  SendMsg (0x45545257, 1, mSyncHost, B, 8 + DataLen);
}

STATIC
VOID
SyNextChunk (
  VOID
  )
{
  UINT8  B[8 + 4096];
  UINT32 N;

  if (!mPullOn) {
    return;
  }
  if (mPullLeft == 0) {
    mPullOn = FALSE;
    SyPut32 (B, SY_DONE);
    SyPut32 (B + 4, 0);
    SendMsg (0x45545257, 1, mSyncHost, B, 8);
    return;
  }
  N = (mPullLeft > 4000) ? 4000 : (UINT32)mPullLeft;
  SyPut32 (B, SY_DATA);
  SyPut32 (B + 4, N);
  CopyMem (B + 8, (VOID *)(UINTN)mPullAddr, N);
  mPullAddr += N;
  mPullLeft -= N;
  SendMsg (0x45545257, 1, mSyncHost, B, 8 + N);
}

STATIC
VOID
SyRequestDone (
  VOID
  )
{
  UINT64 Len;
  UINT64 A;
  UINT8  St[12];

  mSyncPath[mSyncPathN < sizeof (mSyncPath) ? mSyncPathN : sizeof (mSyncPath) - 1] = 0;
  A = ParsePath (mSyncPath, &Len);
  if (mSyncId == SY_STAT) {
    SyPut32 (St, Len != 0 ? 0x81A4 : 0);
    SyPut32 (St + 4, (UINT32)Len);
    SyPut32 (St + 8, 0);
    SyReply (SY_STAT, Len != 0 ? 0x81A4 : 0, St + 4, 8);
  } else if (mSyncId == SY_SEND) {
    mPushAddr = A;
    gUsbDbg[28] = (UINT32)A;
  } else if (mSyncId == SY_RECV) {
    mPullOn   = TRUE;
    mPullAddr = A;
    mPullLeft = Len;
    SyNextChunk ();
  }
}

STATIC
VOID
SyFeed (
  CONST UINT8 *D,
  UINT32      N
  )
{
  while (N != 0) {
    if (mSyncSt == 0) {
      mSyncHdr[mSyncHdrN++] = *D++;
      N--;
      if (mSyncHdrN == 8) {
        mSyncHdrN = 0;
        mSyncId   = Le32 (mSyncHdr);
        mSyncLeft = Le32 (mSyncHdr + 4);
        if (mSyncId == SY_STAT || mSyncId == SY_SEND || mSyncId == SY_RECV) {
          mSyncSt    = 1;
          mSyncPathN = 0;
          if (mSyncLeft == 0) {
            mSyncSt = 0;
            SyRequestDone ();
          }
        } else if (mSyncId == SY_DATA) {
          mSyncSt = (mSyncLeft != 0) ? 2 : 0;
        } else if (mSyncId == SY_DONE) {
          SyReply (SY_OKAY, 0, NULL, 0);
        } else if (mSyncId == SY_QUIT) {
          mSyncOn = FALSE;
        }
      }
    } else if (mSyncSt == 1) {
      UINT32 K = (N < mSyncLeft) ? N : mSyncLeft;
      UINT32 I;

      for (I = 0; I < K; I++) {
        if (mSyncPathN < sizeof (mSyncPath) - 1) {
          mSyncPath[mSyncPathN++] = (CHAR8)D[I];
        }
      }
      D += K;
      N -= K;
      mSyncLeft -= K;
      if (mSyncLeft == 0) {
        mSyncSt = 0;
        SyRequestDone ();
      }
    } else {
      UINT32 K = (N < mSyncLeft) ? N : mSyncLeft;

      CopyMem ((VOID *)(UINTN)mPushAddr, D, K);
      WriteBackDataCacheRange ((VOID *)(UINTN)mPushAddr, K);
      mPushAddr += K;
      D += K;
      N -= K;
      mSyncLeft -= K;
      if (mSyncLeft == 0) {
        mSyncSt = 0;
      }
    }
  }
}

STATIC
VOID
AdbDispatch (
  AMSG        *H,
  CONST UINT8 *Pay
  )
{
  CONST CHAR8 *Banner = "device::ro.product.name=hero2lte;ro.product.model=UEFI;ro.product.device=hero2lte;features=cmd";
  UINT32      L = 0;

  gUsbDbg[11] = H->Cmd;
  gAdbMsgCount++;
  gAdbLastCmd = H->Cmd;
  if (H->Cmd == 0x4E584E43) {
    while (Banner[L] != 0) {
      L++;
    }
    SendMsg (0x4E584E43, 0x01000000, 4096, Banner, L + 1);
  } else if (H->Cmd == 0x4E45504F) {
    if (Pay != NULL && H->Len >= 7 && CompareMem (Pay, "reboot:", 7) == 0) {
      CONST CHAR8 *Arg = (CONST CHAR8 *)Pay + 7;
      if (H->Len >= 15 && CompareMem (Arg, "recovery", 8) == 0) {
        mPendingReboot = 4;
      } else if (H->Len >= 15 && CompareMem (Arg, "download", 8) == 0) {
        mPendingReboot = 1;
      } else {
        mPendingReboot = 0;
      }
      SendMsg (0x59414B4F, 1, H->Arg0, NULL, 0);
    } else if (Pay != NULL && H->Len >= 5 && CompareMem (Pay, "sync:", 5) == 0) {
      mSyncOn    = TRUE;
      mSyncHost  = H->Arg0;
      mSyncSt    = 0;
      mSyncHdrN  = 0;
      mPullOn    = FALSE;
      SendMsg (0x59414B4F, 1, H->Arg0, NULL, 0);
    } else if (Pay != NULL && H->Len >= 6 && CompareMem (Pay, "shell:", 6) == 0) {
      SendMsg (0x59414B4F, 1, H->Arg0, NULL, 0);
      ShellCmd ((CONST CHAR8 *)Pay + 6, H->Len - 6, H->Arg0);
    } else {
      SendMsg (0x45534C43, 0, H->Arg0, NULL, 0);
    }
  } else if (H->Cmd == 0x45545257 && mSyncOn) {
    if (Pay != NULL) {
      SyFeed (Pay, H->Len);
    }
    SendMsg (0x59414B4F, 1, H->Arg0, NULL, 0);
  } else if (H->Cmd == 0x59414B4F && mSyncOn && mPullOn) {
    SyNextChunk ();
  } else if (H->Cmd == 0x45534C43) {
    mSyncOn = FALSE;
    mPullOn = FALSE;
    SendMsg (0x45534C43, 0, H->Arg0, NULL, 0);
  }
}

STATIC
VOID
OnBulkOut (
  VOID
  )
{
  TRB          *T = (TRB *)(mMem + OFF_TRBOUT);
  UINT32       Remain;
  UINT32       Got;
  CONST UINT8  *B = mMem + OFF_BUFOUT;

  InvalidateDataCacheRange ((VOID *)T, sizeof (TRB));
  Remain = T->Size & 0xFFFFFF;
  Got    = BUFOUT_SIZE - Remain;
  InvalidateDataCacheRange (mMem + OFF_BUFOUT, BUFOUT_SIZE);
  mOutCount++;
  gUsbDbg[10] = (mOutCount << 16) | (Got & 0xFFFF);

  if (mRxState == 0 && Got >= sizeof (AMSG)) {
    CopyMem (&mRxHdr, B, sizeof (AMSG));
    if (mRxHdr.Len == 0) {
      AdbDispatch (&mRxHdr, NULL);
    } else if (Got >= sizeof (AMSG) + mRxHdr.Len) {
      AdbDispatch (&mRxHdr, B + sizeof (AMSG));
    } else {
      mRxState = 1;
    }
  } else if (mRxState == 1) {
    mRxState = 0;
    AdbDispatch (&mRxHdr, B);
  }
  StartOut ();
}

STATIC
VOID
EnableBulk (
  VOID
  )
{
  SetEpCfg (2, 2, 512, FALSE);
  SetEpCfg (3, 2, 512, FALSE);
  Wr (R_DALEPENA, Rd (R_DALEPENA) | (1U << 2) | (1U << 3));
  mConfigured = TRUE;
  StartOut ();
}

STATIC
INTN
StdRequest (
  CONST UINT8 *S
  )
{
  UINT8  Bm = S[0];
  UINT8  Rq = S[1];
  UINT32 V  = S[2] | (S[3] << 8);
  UINT32 Len = S[6] | (S[7] << 8);
  UINT8  *C = mMem + OFF_CTRL;
  CONST UINT8 *Src = NULL;
  UINT32 N = 0;
  UINT32 I;

  if ((Bm & 0x60) != 0) {
    return -1;
  }
  switch (Rq) {
    case 6:
      switch (V >> 8) {
        case 1:
          Src = mDevDesc; N = 18;
          break;
        case 2:
          Src = mCfgDesc; N = 32;
          break;
        case 6:
          Src = mQualDesc; N = 10;
          break;
        case 3:
          if ((V & 0xFF) == 0) {
            C[0] = 4; C[1] = 3; C[2] = 9; C[3] = 4;
            N = 4;
          } else if ((V & 0xFF) <= 3) {
            CONST CHAR8 *Str = mStr[(V & 0xFF) - 1];
            for (I = 0; Str[I] != 0; I++) {
              C[2 + I * 2] = (UINT8)Str[I];
              C[3 + I * 2] = 0;
            }
            C[0] = (UINT8)(2 + I * 2);
            C[1] = 3;
            N    = 2 + I * 2;
          } else {
            return -1;
          }
          break;
        default:
          return -1;
      }
      if (Src != NULL) {
        CopyMem (C, Src, N);
      }
      break;
    case 5: {
      UINT32 D = Rd (R_DCFG);
      Wr (R_DCFG, (D & ~(0x7FU << 3)) | ((V & 0x7F) << 3));
      return 0;
    }
    case 9:
      if (V == 1 && !mConfigured) {
        EnableBulk ();
      }
      return 0;
    case 8:
      C[0] = mConfigured ? 1 : 0;
      N    = 1;
      break;
    case 0:
      C[0] = 0; C[1] = 0;
      N = 2;
      break;
    case 1:
    case 3:
    case 11:
      return 0;
    case 10:
      C[0] = 0;
      N    = 1;
      break;
    default:
      return -1;
  }

  if ((Bm & 0x80) == 0) {
    return 0;
  }
  if (Len == 0) {
    return 0;
  }
  if (N > Len) {
    N = Len;
  }
  mReplyLen = N;
  return (INTN)N;
}

STATIC
VOID
InspectSetup (
  VOID
  )
{
  UINT8  S[8];
  UINT32 Len;
  INTN   Ret;

  InvalidateDataCacheRange (mMem + OFF_SETUP, 64);
  CopyMem (S, mMem + OFF_SETUP, 8);
  gUsbDbg[10] = S[0] | (S[1] << 8) | (S[2] << 16) | (S[3] << 24);
  gUsbDbg[11] = S[4] | (S[5] << 8) | (S[6] << 16) | (S[7] << 24);
  Len = S[6] | (S[7] << 8);
  if (Len == 0) {
    mThreeStage = FALSE;
    mExpectIn   = FALSE;
    mNext       = NX_NRDY_STATUS;
  } else {
    mThreeStage = TRUE;
    mExpectIn   = (S[0] & 0x80) != 0;
    mNext       = NX_NRDY_DATA;
  }

  mReplyLen = 0;
  Ret = StdRequest (S);
  if (Ret < 0) {
    StallRestart ();
    return;
  }
  if (Ret > 0 && mExpectIn) {
    WriteBackDataCacheRange (mMem + OFF_CTRL, 0x100);
    mState = ST_DATA;
    PrepTrb (Trb0 (), mPa + OFF_CTRL, mReplyLen, TRBCTL_DATA);
    Ep0Start (1);
  } else if (Len != 0) {
    StallRestart ();
  }
}

STATIC
VOID
Ep0Event (
  UINT32 Ep,
  UINT32 Type,
  UINT32 Status
  )
{
  if (Type == EV_XFERCOMPLETE) {
    mBusy[Ep] = FALSE;
    if (mState == ST_SETUP) {
      InspectSetup ();
    } else if (mState == ST_DATA) {
      mNext = NX_NRDY_STATUS;
    } else {
      mState = ST_SETUP;
      OutStart ();
    }
  } else if (Type == EV_XFERNOTREADY) {
    if (Status == 2 && mNext == NX_NRDY_STATUS) {
      mState = ST_STATUS;
      PrepTrb (Trb0 (), mPa + OFF_CTRL, 0, mThreeStage ? TRBCTL_STATUS3 : TRBCTL_STATUS2);
      Ep0Start (Ep);
    }
  }
}

STATIC
VOID
HandleEvent (
  UINT32 Ev
  )
{
  UINT32 Type;
  UINT32 Ep;
  UINT32 D;
  UINT32 I;

  {
    UINT32 Code = ((Ev & 1) != 0) ? (0xD0 | ((Ev >> 8) & 0xF)) : ((((Ev >> 1) & 0xF) << 4) | ((Ev >> 6) & 0xF));
    mHistB = (mHistB << 8) | (mHistA >> 24);
    mHistA = (mHistA << 8) | Code;
    gUsbDbg[7] = mHistB;
    gUsbDbg[8] = mHistA;
  }
  gUsbDbg[2] = Ev;
  mEvCount++;
  gUsbDbg[3] = mEvCount;

  if ((Ev & 1) != 0) {
    Type = (Ev >> 8) & 0xF;
    if (Type == 1) {
      D = Rd (R_DCFG);
      Wr (R_DCFG, D & ~(0x7FU << 3));
      mConfigured = FALSE;
    } else if (Type == 2) {
      D = Rd (R_DSTS) & 7;
      gUsbDbg[1] = Rd (R_DSTS);
      DepCmd (0, CMD_STARTCFG, 0, 0, 0);
      for (I = 0; I < 8; I++) {
        DepCmd (I, CMD_SETXFERRES, 1, 0, 0);
      }
      SetEpCfg (0, 0, D == 2 ? 8 : 64, TRUE);
      SetEpCfg (1, 0, D == 2 ? 8 : 64, TRUE);
      Wr (R_DALEPENA, 3);
      mBusy[0] = FALSE;
      mBusy[1] = FALSE;
      mState   = ST_SETUP;
      mConfigured = FALSE;
      OutStart ();
    }
    return;
  }

  Ep = (Ev >> 1) & 0x1F;
  if (Ep < 2) {
    Ep0Event (Ep, (Ev >> 6) & 0xF, (Ev >> 12) & 0xF);
  } else if (Ep == 2 && ((Ev >> 6) & 0xF) == EV_XFERCOMPLETE) {
    OnBulkOut ();
  } else if (Ep == 3 && ((Ev >> 6) & 0xF) == EV_XFERCOMPLETE) {
    TxDone ();
  }
}

STATIC
VOID
EFIAPI
UsbPoll (
  IN EFI_EVENT Event,
  IN VOID     *Context
  )
{
  UINT32 Count;

  if (mInPoll) {
    return;
  }
  mInPoll = TRUE;
  Count   = Rd (R_GEVNTCOUNT) & 0xFFFC;
  gUsbDbg[1] = Rd (R_DSTS);
  gUsbDbg[4] = (mState << 16) | (mNext << 8) | (mConfigured ? 1 : 0);
  gUsbDbg[16] = Rd (R_DALEPENA);
  gUsbDbg[17] = Rd (R_DCFG);
  gUsbDbg[20] = Rd (R_DCTL);
  gUsbDbg[21] = Rd (R_GUSB2PHYCFG0);
  gUsbDbg[10] = Rd (0xC100);
  gUsbDbg[11] = Rd (0xC104);
  // GETEPSTATE of ep0 OUT, about once a second
  if (mEvCount >= 8 && (mStateReads++ % 500) == 0) {
    DepCmd (0, 3, 0, 0, 0);
    gUsbDbg[15] = Rd (R_DEPCMDPAR2 (0));
  }
  InvalidateDataCacheRange (mMem + OFF_TRB0, 64);
  gUsbDbg[5] = ((TRB *)(mMem + OFF_TRB0))->Ctrl;
  gUsbDbg[6] = ((TRB *)(mMem + OFF_TRB0))->Size;
  if (Count != 0) {
    InvalidateDataCacheRange (mMem + OFF_EVT, EVLEN);
    while (Count != 0) {
      HandleEvent (*(volatile UINT32 *)(mMem + OFF_EVT + mEvPos));
      mEvPos = (mEvPos + 4) % EVLEN;
      Count -= 4;
      Wr (R_GEVNTCOUNT, 4);
    }
  }
  mInPoll = FALSE;
}


STATIC
VOID
MuicProbe (
  VOID
  )
{
  UINT8   B[15];
  UINT8   C4 = 0;
  INTN    Ret;
  BOOLEAN UsedBit = FALSE;

  gUsbDbg[14] = 0xB0000001;
  Hsi2cInit (0x13650000);
  gUsbDbg[14] = 0xB0000002;
  Ret = Hsi2cReadReg (0x25, 0x00, B, 15);
  if (Ret != 0) {
    gUsbDbg[14] = 0xE1000000 | (UINT32)(Ret & 0xFFFF);
    Ret = MuicBitRead (0x00, B, 15);
    if (Ret != 0) {
      gUsbDbg[14] = 0xE2000000 | (UINT32)(Ret & 0xFFFF);
      return;
    }
    gUsbDbg[14] = 0xB1000000;
    MuicBitRead (0x16, &C4, 1);
    UsedBit = TRUE;
  } else {
    Hsi2cReadReg (0x25, 0x16, &C4, 1);
  }
  gUsbDbg[15] = ((UINT32)B[4] << 24) | ((UINT32)B[5] << 16) | ((UINT32)B[6] << 8) | B[7];
  gUsbDbg[16] = ((UINT32)B[10] << 24) | ((UINT32)B[11] << 16) | ((UINT32)B[12] << 8) | B[13];
  gUsbDbg[17] = ((UINT32)B[0] << 24) | ((UINT32)B[14] << 16) | ((UINT32)C4 << 8);
  gUsbDbg[14] = 0xB0000003;
  if (B[12] != 0x49) {
    if (UsedBit) {
      MuicBitWrite (0x0C, 0x49);
      gBS->Stall (2000);
      MuicBitRead (0x0C, B, 1);
      gUsbDbg[14] = 0xB1000004 | ((UINT32)B[0] << 8);
    } else {
      Hsi2cWriteReg (0x25, 0x0C, 0x49);
      gBS->Stall (2000);
      Ret = Hsi2cReadReg (0x25, 0x0C, B, 1);
      gUsbDbg[14] = 0xB0000004 | ((UINT32)B[0] << 8);
    }
  }
}

VOID
UsbGadgetInit (
  VOID
  )
{
  EFI_PHYSICAL_ADDRESS Addr = 0xFFFFFFFF;
  UINT32               Gctl;
  UINT32               P2;
  UINT32               P3;
  UINT32               Guctl;
  UINT32               I;
  UINT32               V;

  if (EFI_ERROR (gBS->AllocatePages (AllocateMaxAddress, EfiBootServicesData, 16, &Addr))) {
    gUsbDbg[0] = 0xE0000001;
    return;
  }
  mMem = (UINT8 *)(UINTN)Addr;
  mPa  = (UINT32)Addr;
  ZeroMem (mMem, 16 * 4096);
  WriteBackDataCacheRange (mMem, 16 * 4096);

  gUsbDbg[0] = 0xA0000001;
  MuicProbe ();
  gUsbDbg[12] = MmioRead32 (PHY_BASE + 0x10);
  gUsbDbg[13] = MmioRead32 (PMU_BASE + 0x704);
  MmioWrite32 (PMU_BASE + 0x704, MmioRead32 (PMU_BASE + 0x704) | 1);
  {
    UINT32 Pr;

    Pr = MmioRead32 (PHY_BASE + 0x34);
    Pr |= (1U << 13) | (1U << 12) | (1U << 11) | (1U << 10);
    Pr &= ~(1U << 9);
    MmioWrite32 (PHY_BASE + 0x34, Pr);
    gBS->Stall (500);
    MmioWrite32 (PHY_BASE + 0x34, MmioRead32 (PHY_BASE + 0x34) | (1U << 9));
    gBS->Stall (500);
  }
  gUsbDbg[18] = MmioRead32 (PHY_BASE + 0x10);
  gUsbDbg[19] = MmioRead32 (PHY_BASE + 0x0C);
  {
    // Samsung 3.18 samsung_exynos_cal_usb3phy_enable(), version 01_0_1, 26 MHz diff-internal reference
    UINT32 Cr = MmioRead32 (PHY_BASE + 0x10);
    UINT32 P0 = MmioRead32 (PHY_BASE + 0x1C);
    UINT32 R0 = MmioRead32 (PHY_BASE + 0x14);
    UINT32 Pp = MmioRead32 (PHY_BASE + 0x0C);

    Cr |= (1U << 1);
    Cr &= ~(3U << 2);
    Cr |= (4U << 2);
    Cr &= ~(0x3FU << 5);
    Cr |= (2U << 5);
    Cr &= ~1U;
    Cr &= ~(1U << 31);
    Cr |= (1U << 4) | (1U << 19);
    P0 &= ~(1U << 31);
    Cr &= ~(0x7FU << 11);
    Cr |= (0x60U << 11);
    Cr &= ~(1U << 18);
    R0 &= ~(0x1FFU << 23);
    R0 |= (0x108U << 23);
    Cr |= (1U << 20);
    R0 &= ~(7U << 20);
    Pp |= (1U << 4);
    MmioWrite32 (PHY_BASE + 0x1C, P0);
    MmioWrite32 (PHY_BASE + 0x14, R0);
    MmioWrite32 (PHY_BASE + 0x0C, Pp);
    MmioWrite32 (PHY_BASE + 0x10, Cr);
    gBS->Stall (10);
    Cr &= ~(1U << 1);
    MmioWrite32 (PHY_BASE + 0x10, Cr);
    MmioWrite32 (PHY_BASE + 0x28, MmioRead32 (PHY_BASE + 0x28) & ~((1U << 2) | (1U << 3)));
    gBS->Stall (500);
    gUsbDbg[18] = MmioRead32 (PHY_BASE + 0x10);
    gUsbDbg[19] = MmioRead32 (PHY_BASE + 0x14);
  }
  MmioWrite32 (PHY_BASE + 0x04, MmioRead32 (PHY_BASE + 0x04) | (1U << 7) | (1U << 8));
  {
    UINT32 Pu = MmioRead32 (PHY_BASE + 0x08);

    Pu &= ~((1U << 0) | (1U << 1) | (1U << 2) | (1U << 3) | (1U << 4));
    Pu |= (1U << 6) | (1U << 9) | (1U << 10);
    MmioWrite32 (PHY_BASE + 0x08, Pu);
  }
  gBS->Stall (1000);
  {
    // HS tune and frame adjust, values of the Samsung 3.18 driver for the 8890 DRD PHY
    UINT32 L = MmioRead32 (PHY_BASE + 0x04);
    UINT32 T = MmioRead32 (PHY_BASE + 0x1C);

    L = (L & ~(0x3FU << 1)) | (0x20U << 1);
    MmioWrite32 (PHY_BASE + 0x04, L);
    T &= ~((0xFU << 22) | (3U << 20) | (3U << 18) | (1U << 17) | (3U << 15) | (3U << 13) | (0xFU << 9) | (7U << 6) | (7U << 3) | 7U);
    T |= (0xBU << 22) | (3U << 20) | (2U << 18) | (3U << 15) | (3U << 9) | (7U << 6) | (4U << 3);
    MmioWrite32 (PHY_BASE + 0x1C, T);
    gUsbDbg[13] = MmioRead32 (PHY_BASE + 0x1C);
  }
  gUsbDbg[12] = MmioRead32 (PHY_BASE + 0x08);

  Gctl  = Rd (R_GCTL);
  P2    = Rd (R_GUSB2PHYCFG0);
  P3    = Rd (R_GUSB3PIPECTL0);
  Guctl = Rd (R_GUCTL);

  Wr (R_DCTL, Rd (R_DCTL) | DCTL_CSFTRST);
  for (I = 0; I < 5000; I++) {
    if ((Rd (R_DCTL) & DCTL_CSFTRST) == 0) {
      break;
    }
    gBS->Stall (10);
  }
  gUsbDbg[0] = (I >= 5000) ? 0xE0000002 : 0xA0000002;

  Wr (R_GCTL, ((Gctl & ~((3U << 12) | (1U << 11))) | (2U << 12)) | 1U);
  Wr (R_GUSB2PHYCFG0, P2 & ~((1U << 31) | (1U << 6) | (1U << 8)));
  Wr (R_GUSB3PIPECTL0, P3 & ~(1U << 31));
  Wr (R_GUCTL, Guctl);

  Wr (R_GEVNTADRLO, mPa + OFF_EVT);
  Wr (R_GEVNTADRHI, 0);
  Wr (R_GEVNTSIZ, EVLEN);
  Wr (R_GEVNTCOUNT, 0);
  mEvPos = 0;

  V = Rd (R_DCFG);
  Wr (R_DCFG, V & ~(7U | (0x7FU << 3)));

  DepCmd (0, CMD_STARTCFG, 0, 0, 0);
  for (I = 0; I < 8; I++) {
    DepCmd (I, CMD_SETXFERRES, 1, 0, 0);
  }
  SetEpCfg (0, 0, 64, FALSE);
  SetEpCfg (1, 0, 64, FALSE);
  Wr (R_DALEPENA, Rd (R_DALEPENA) | 3);
  gUsbDbg[0] = 0xA0000003;

  mState = ST_SETUP;
  OutStart ();

  Wr (R_DEVTEN, (1U << 0) | (1U << 1) | (1U << 2) | (1U << 3) | (1U << 4) | (1U << 9) | (1U << 10) | (1U << 11));

  V = Rd (R_DCTL);
  V &= ~DCTL_KEEP_CONN;
  Wr (R_DCTL, V | DCTL_RUN_STOP);
  for (I = 0; I < 5000; I++) {
    if ((Rd (R_DSTS) & DSTS_DEVCTRLHLT) == 0) {
      break;
    }
    gBS->Stall (10);
  }
  gUsbDbg[0] = (I >= 5000) ? 0xE0000004 : 0xA0000004;
  gUsbDbg[1] = Rd (R_DSTS);

  if (!EFI_ERROR (gBS->CreateEvent (EVT_TIMER | EVT_NOTIFY_SIGNAL, TPL_CALLBACK, UsbPoll, NULL, &mTimer))) {
    gBS->SetTimer (mTimer, TimerPeriodic, 10000);
  }
}
