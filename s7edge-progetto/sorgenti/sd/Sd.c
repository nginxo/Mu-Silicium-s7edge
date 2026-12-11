/**
  Minimal polled READ-ONLY Synopsys DesignWare MMC (dwmmc2 at 0x15740000) driver for the microSD slot.
  Commands sent: CMD0, 8, 55, ACMD41, 2, 3, 7, 16, 17 only (no writes).

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Library/BaseMemoryLib.h>
#include <Library/IoLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Protocol/BlockIo.h>
#include <Protocol/DevicePath.h>
#include <Protocol/SimpleFileSystem.h>
#include <Protocol/DriverBinding.h>
#include <Protocol/DiskIo.h>
#include <Protocol/ComponentName2.h>
#include <Guid/FileInfo.h>
#include <Guid/FileSystemInfo.h>

#define SD_BASE   0x15740000UL
#define GPA3_CON  0x10580060UL
#define GPA3_DAT  0x10580064UL

#define CMD_RESP      (1U << 6)
#define CMD_LONG      (1U << 7)
#define CMD_CRC       (1U << 8)
#define CMD_DATA      (1U << 9)
#define CMD_WAIT      (1U << 13)
#define CMD_INIT      (1U << 15)
#define CMD_UPD_CLK   (1U << 21)
#define CMD_START     (1U << 31)
#define CMD_AUTOSTOP  (1U << 12)
#define CMD_WRITE     (1U << 10)

INTN ExFatSelfTest (UINT32 Op, UINT32 A, UINT32 *Out);
VOID BitI2cSetDelay (UINT32 Us);
VOID BitI2cSetTen (UINT32 On);
INTN BitI2cWrite (UINT32 Bus, UINT8 Addr, UINT8 Reg, UINT8 Val);

STATIC UINT8  mBuf[4096] __attribute__ ((aligned (64)));
STATIC UINT32 mRca;
STATIC UINT32 mFifoOff = 0x200;
STATIC UINT32 mGpaCon;
STATIC UINT32 mGpaDat;
STATIC BOOLEAN mGpaSaved;
STATIC BOOLEAN mHc;
STATIC UINT32 mCsd[4];
STATIC UINT32 mCsdOk;

STATIC UINT64 Now (VOID)
{
  UINT64 V;

  __asm__ volatile ("mrs %0, cntpct_el0" : "=r" (V));
  return V;
}

UINT32 gSdDbg[8];

STATIC UINT32 R (UINTN O) { return MmioRead32 (SD_BASE + O); }
STATIC VOID   W (UINTN O, UINT32 V) { MmioWrite32 (SD_BASE + O, V); }

STATIC
INTN
WaitStart (
  VOID
  )
{
  UINT32 I;

  for (I = 0; I < 20000; I++) {
    if ((R (0x2C) & CMD_START) == 0) {
      return 0;
    }
    gBS->Stall (10);
  }
  return -1;
}

STATIC
INTN
Cmd (
  UINT32 Idx,
  UINT32 Arg,
  UINT32 Flags,
  UINT32 *Resp
  )
{
  UINT32 I;
  UINT32 Rint;

  W (0x44, 0xFFFFFFFF);
  W (0x28, Arg);
  W (0x2C, Idx | Flags | CMD_WAIT | CMD_START);
  if (WaitStart () != 0) {
    gSdDbg[1] = R (0x44);
    return -1;
  }
  for (I = 0; I < 50000; I++) {
    Rint = R (0x44);
    if ((Rint & (1U << 2)) != 0) {
      break;
    }
    gBS->Stall (10);
  }
  gSdDbg[1] = Rint;
  if ((Rint & (1U << 2)) == 0) {
    return -2;
  }
  if ((Rint & (1U << 8)) != 0) {
    return -3;
  }
  if ((Rint & ((1U << 1) | (1U << 6) | (1U << 7))) != 0 && (Flags & CMD_CRC) != 0) {
    return -4;
  }
  if (Resp != NULL) {
    Resp[0] = R (0x30);
    Resp[1] = R (0x34);
    Resp[2] = R (0x38);
    Resp[3] = R (0x3C);
  }
  return 0;
}

STATIC
INTN
UpdateClock (
  VOID
  )
{
  W (0x2C, CMD_UPD_CLK | CMD_WAIT | CMD_START);
  return WaitStart ();
}


// ---------------------------------------------------------------------------------------------------------------------
// IDMAC (internal DMA, 64-bit address mode: HCON[27]=1 => 32-byte descriptors) + Block IO
// ---------------------------------------------------------------------------------------------------------------------
#define DMA_BYTES   (256 * 1024)
#define DMA_BLOCKS  (DMA_BYTES / 512)
#define CMU_MMC2_DIV 0x10570480UL

typedef struct {
  UINT32 D0, D1, D2, D3, D4, D5, D6, D7;
} IDMAC64;

INTN SdDo (UINT32 Op, UINT32 A, UINT32 B, UINT32 C, UINT32 *Out);

STATIC UINT8   mDma[DMA_BYTES] __attribute__ ((aligned (4096)));
STATIC IDMAC64 mDesc[DMA_BYTES / 4096] __attribute__ ((aligned (64)));
STATIC UINT64  mCal;
STATIC UINT32  mDmaFifoth = 0x401F0020;
STATIC UINT32  mDmaBmod   = 0x82;
STATIC UINT32  mCmuDiv;
STATIC BOOLEAN mCmuSaved;
STATIC UINT32  mCapBlocks;
STATIC BOOLEAN mCardUp;
STATIC EFI_HANDLE mBioHandle;

STATIC VOID CacheOp (UINTN Addr, UINTN Len, BOOLEAN Inv)
{
  UINTN P = Addr & ~(UINTN)63;
  UINTN E = Addr + Len;

  for ( ; P < E; P += 64) {
    if (Inv) {
      __asm__ volatile ("dc civac, %0" :: "r" (P) : "memory");
    } else {
      __asm__ volatile ("dc cvac, %0" :: "r" (P) : "memory");
    }
  }
  __asm__ volatile ("dsb sy" ::: "memory");
}

// Wait until the bits of CTRL (or BMOD) selected by Mask clear by themselves.
STATIC VOID WaitClear (UINTN Off, UINT32 Mask)
{
  UINT32 I;

  for (I = 0; I < 1000 && (R (Off) & Mask) != 0; I++) {
    gBS->Stall (10);
  }
}

// Switch the card (ACMD6) and the controller (CTYPE) between 1-bit and 4-bit.
// Writes only work on a 1-bit bus on this board (4-bit writes give DCRC/EBE; reads are fine) - see vault/11-da-testare.md.
STATIC
INTN
SdBusWidth (
  BOOLEAN Wide
  )
{
  UINT32 Resp[4];
  INTN   Rc;

  Rc = Cmd (55, mRca, CMD_RESP | CMD_CRC, Resp);
  if (Rc != 0) {
    return Rc;
  }
  Rc = Cmd (6, Wide ? 2 : 0, CMD_RESP | CMD_CRC, Resp);
  if (Rc == 0) {
    W (0x18, Wide ? 1 : 0);
  }
  return Rc;
}

STATIC BOOLEAN mWrEn;     // card writes are refused until `sd wen 1`
STATIC BOOLEAN mIgnoreW;  // debug: `sd wen 2` ignores data-error flags on writes

// Transfer Blocks (<= DMA_BLOCKS) between the card and mDma with the internal DMA. Write: mDma -> card (needs mWrEn).
STATIC
INTN
SdDmaXfer (
  UINT32  Lba,
  UINT32  Blocks,
  BOOLEAN Write,
  UINT32  *Us
  )
{
  UINT32  Bytes = Blocks * 512;
  UINT32  N     = (Bytes + 4095) / 4096;
  UINT32  I;
  UINT32  Resp[4];
  UINT64  T0;
  UINT64  Addr;
  UINT64  Next;
  INTN    Rc;
  UINT32  Rint = 0;
  BOOLEAN Narrowed;

  if (Blocks == 0 || Blocks > DMA_BLOCKS) {
    return -50;
  }
  if (Write && !mWrEn) {
    return -54;
  }
  Narrowed = FALSE;
  if (Write && (R (0x18) & 1) != 0) {
    if (SdBusWidth (FALSE) != 0) {
      return -57;
    }
    Narrowed = TRUE;
  }
  for (I = 0; I < N; I++) {
    UINT32 Len = (Bytes - I * 4096 > 4096) ? 4096 : (Bytes - I * 4096);

    Addr = (UINT64)(UINTN)mDma + (UINT64)I * 4096;
    Next = (UINT64)(UINTN)&mDesc[I + 1];
    mDesc[I].D0 = (1U << 31) | (1U << 1) | (1U << 4) | (I == 0 ? (1U << 3) : 0);   // OWN | DIC | CH | FD
    mDesc[I].D1 = 0;
    mDesc[I].D2 = Len;
    mDesc[I].D3 = 0;
    mDesc[I].D4 = (UINT32)Addr;
    mDesc[I].D5 = (UINT32)(Addr >> 32);
    mDesc[I].D6 = (UINT32)Next;
    mDesc[I].D7 = (UINT32)(Next >> 32);
  }
  mDesc[N - 1].D0 = (mDesc[N - 1].D0 & ~((1U << 4) | (1U << 1))) | (1U << 2);       // last: LD, no CH/DIC
  CacheOp ((UINTN)mDesc, N * sizeof (IDMAC64), FALSE);
  CacheOp ((UINTN)mDma, Bytes, !Write);   // read: invalidate stale lines; write: push our data out to RAM

  W (0x1C, 512);
  W (0x20, Bytes);
  W (0x00, R (0x00) | 6);              // FIFO reset + DMA reset
  WaitClear (0x00, 6);
  W (0x80, 1);                         // IDMAC software reset
  WaitClear (0x80, 1);
  W (0x4C, mDmaFifoth);                // default: msize 64, rx wmark 63, tx wmark 32 (as Linux for 512-byte blocks)
  W (0x00, R (0x00) | (1U << 25) | (1U << 5));   // USE_IDMAC | DMA_ENABLE
  W (0x94, 0);
  W (0x90, 0xFFFFFFFF);
  Addr = (UINT64)(UINTN)mDesc;
  W (0x88, (UINT32)Addr);
  W (0x8C, (UINT32)(Addr >> 32));
  W (0x80, mDmaBmod);                  // default: IDMAC enable + fixed burst
  W (0x84, 1);                         // poll demand

  if (mCal == 0) {
    T0   = Now ();
    gBS->Stall (20000);
    mCal = Now () - T0;
  }
  T0 = Now ();
  Rc = Write ? Cmd (25, Lba, CMD_RESP | CMD_CRC | CMD_DATA | CMD_WRITE | CMD_AUTOSTOP, Resp)
             : Cmd (18, Lba, CMD_RESP | CMD_CRC | CMD_DATA | CMD_AUTOSTOP, Resp);
  if (Rc == 0) {
    for (I = 0; I < 400000; I++) {
      Rint = R (0x44);
      if ((Rint & (1U << 3)) != 0) {
        break;
      }
      gBS->Stall (5);
    }
    if ((Rint & (1U << 3)) == 0) {
      Rc = -51;
    } else if (!(Write && mIgnoreW) && (Rint & ((1U << 7) | (1U << 9) | (1U << 12) | (1U << 13) | (1U << 15))) != 0) {
      Rc = -52;
    }
  }
  if (Us != NULL) {
    *Us = (mCal != 0) ? (UINT32)(((Now () - T0) * 20000ULL) / mCal) : 0;
  }
  gSdDbg[2] = Rint;
  gSdDbg[3] = R (0x90);
  gSdDbg[4] = R (0x00);    // CTRL
  gSdDbg[5] = R (0x80);    // BMOD
  gSdDbg[6] = R (0x98);    // DSCADDRL (descriptor being processed)
  gSdDbg[7] = R (0xA0);    // BUFADDRL (buffer being written)

  W (0x80, 0);
  W (0x00, R (0x00) & ~((1U << 25) | (1U << 5)));
  W (0x00, R (0x00) | 6);
  WaitClear (0x00, 6);
  W (0x4C, 0x003F0000);
  if (!Write) {
    CacheOp ((UINTN)mDma, Bytes, TRUE);
  } else if (Rc == 0) {
    // wait until the card has finished programming (CMD13: READY_FOR_DATA and state = tran)
    for (I = 0; I < 300000; I++) {
      if (Cmd (13, mRca, CMD_RESP | CMD_CRC, Resp) == 0 && (Resp[0] & 0x100) != 0 && ((Resp[0] >> 9) & 0xF) == 4) {
        break;
      }
      gBS->Stall (10);
    }
    if (I == 300000) {
      Rc = -53;
    }
  }
  if (Narrowed) {
    if (SdBusWidth (TRUE) != 0 && Rc == 0) {
      Rc = -58;
    }
  }
  return Rc;
}

STATIC INTN SdDmaRead  (UINT32 Lba, UINT32 Blocks, UINT32 *Us) { return SdDmaXfer (Lba, Blocks, FALSE, Us); }
STATIC INTN SdDmaWrite (UINT32 Lba, UINT32 Blocks, UINT32 *Us) { return SdDmaXfer (Lba, Blocks, TRUE, Us); }

STATIC UINT32 SdSmuBypass (VOID);

// Flags (debug): 1 = stay on a 1-bit bus, 2 = no high-speed switch, 4 = keep the identification clock.
// Power the slot and bring the card to 4-bit high-speed 50 MHz.
STATIC
INTN
SdBringup (
  UINT32 Flags
  )
{
  UINT32 Out[4];
  INTN   Rc;

  BitI2cSetDelay (30);
  BitI2cSetTen (0);
  BitI2cWrite (1, 0x59, 0x2F, 0x58);
  BitI2cWrite (3, 0x66, 0x3B, 0xE8);
  BitI2cWrite (1, 0x59, 0x2F, 0xD8);
  if (!mCmuSaved) {
    mCmuDiv   = MmioRead32 (CMU_MMC2_DIV);
    mCmuSaved = TRUE;
  }
  MmioWrite32 (CMU_MMC2_DIV, 0);       // S-Boot leaves the card clock 16x too slow
  SdDo (0, 0xFA, 0, 0, Out);
  Rc = SdDo (1, 0, 0, 0, Out);
  if (Rc != 0) {
    return -100 + Rc;
  }
  SdDo (5, 0, 0, 0, Out);
  mCapBlocks = Out[0] * 2048;          // MB -> 512-byte blocks
  if ((Flags & 1) == 0) {
    Rc = SdDo (6, 0, 0, 0, Out);
    if (Rc != 0) {
      return -200 + Rc;
    }
  }
  if ((Flags & 4) == 0) {
    SdDo (8, 4, 0, 0, Out);
    if ((Flags & 2) == 0) {
      SdDo (7, 0, 0, 0, Out);
      SdDo (8, 2, 0, 0, Out);
    }
  }
  SdSmuBypass ();                      // let the IDMAC write RAM (memory-protection unit of the controller)
  mCardUp = TRUE;
  return 0;
}

// Secure monitor call (same convention as the vendor kernel's exynos_smc()).
STATIC UINT64 Smc (UINT64 Id, UINT64 A1, UINT64 A2, UINT64 A3)
{
  register UINT64 X0 __asm__ ("x0") = Id;
  register UINT64 X1 __asm__ ("x1") = A1;
  register UINT64 X2 __asm__ ("x2") = A2;
  register UINT64 X3 __asm__ ("x3") = A3;

  __asm__ volatile ("dsb sy\n\tsmc #0" : "+r" (X0) : "r" (X1), "r" (X2), "r" (X3) : "memory");
  return X0;
}

// Open the controller's memory-protection unit (the vendor kernel's dw_mci_exynos_cfg_smu) so the IDMAC may write RAM.
STATIC BOOLEAN mSmuSaved;
STATIC UINT32  mSmuOrig[4];

STATIC
UINT32
SdSmuBypass (
  VOID
  )
{
  UINT64 Ret;

  if (!mSmuSaved) {
    mSmuOrig[0] = MmioRead32 (SD_BASE + 0x1200);
    mSmuOrig[1] = MmioRead32 (SD_BASE + 0x1204);
    mSmuOrig[2] = MmioRead32 (SD_BASE + 0x120C);
    mSmuOrig[3] = MmioRead32 (SD_BASE + 0x180);
    mSmuSaved   = TRUE;
  }
  Ret = Smc (0xC2001810, 8, 0x15741000, 0);          // SMC_CMD_FMP, FMP_SECURITY, EMMC2_FMP, FMP_DESC_OFF

  MmioWrite32 (SD_BASE + 0x1200, 0);                 // MPSBEGIN0
  MmioWrite32 (SD_BASE + 0x1204, 0xFFFFFFFF);        // MPSEND0
  MmioWrite32 (SD_BASE + 0x120C, 0xF1);              // MPSCTRL0: secure/non-secure read+write + valid (BYPASS)
  MmioOr32    (SD_BASE + 0x180, 0x80);               // HS400_DQS_EN |= AXI_NON_BLOCKING_WR
  return (UINT32)Ret;
}

// Read Blocks (<= 0x10000) from Lba into Dest with the CPU draining the 64-bit FIFO (CMD18 + auto stop). 0 or negative.
STATIC
INTN
SdPioRead (
  UINT32 Lba,
  UINT32 Blocks,
  UINT8  *Dest
  )
{
  UINT32 I;
  UINT32 Resp[4];
  UINT32 Words = 0;
  UINT32 Total = Blocks * 64;
  UINT32 Idle  = 0;
  INTN   Rc;

  W (0x1C, 512);
  W (0x20, Blocks * 512);
  W (0x00, R (0x00) | 2);
  for (I = 0; I < 1000 && (R (0x00) & 2) != 0; I++) {
    gBS->Stall (10);
  }
  Rc = Cmd (18, Lba, CMD_RESP | CMD_CRC | CMD_DATA | CMD_AUTOSTOP, Resp);
  if (Rc != 0) {
    return Rc;
  }
  while (Words < Total && Idle < 4000000) {
    if (((R (0x48) >> 17) & 0x1FFF) != 0) {
      UINT32 Lo = MmioRead32 (SD_BASE + 0x200);
      UINT32 Hi = MmioRead32 (SD_BASE + 0x204);

      CopyMem (Dest + (UINTN)Words * 8, &Lo, 4);
      CopyMem (Dest + (UINTN)Words * 8 + 4, &Hi, 4);
      Words++;
      Idle = 0;
    } else {
      Idle++;
    }
  }
  return (Words == Total) ? 0 : -70;
}

STATIC EFI_STATUS EFIAPI BioReset (IN EFI_BLOCK_IO_PROTOCOL *This, IN BOOLEAN Ext)
{
  return EFI_SUCCESS;
}

STATIC EFI_STATUS EFIAPI BioRead (IN EFI_BLOCK_IO_PROTOCOL *This, IN UINT32 MediaId, IN EFI_LBA Lba, IN UINTN Size, OUT VOID *Buf)
{
  UINTN       Blocks;
  EFI_TPL     Old;
  UINT8       *P = Buf;

  if (Buf == NULL || (Size % 512) != 0) {
    return EFI_BAD_BUFFER_SIZE;
  }
  if (Size == 0) {
    return EFI_SUCCESS;
  }
  Blocks = Size / 512;
  if (Lba + Blocks > mCapBlocks || !mCardUp) {
    return mCardUp ? EFI_INVALID_PARAMETER : EFI_NO_MEDIA;
  }
  Old = gBS->RaiseTPL (TPL_NOTIFY);
  while (Blocks != 0) {
    UINT32 N = (Blocks > DMA_BLOCKS) ? DMA_BLOCKS : (UINT32)Blocks;

    if (SdDmaRead ((UINT32)Lba, N, NULL) == 0) {
      CopyMem (P, mDma, (UINTN)N * 512);
    } else if (SdPioRead ((UINT32)Lba, N, P) != 0) {   // fall back to the CPU-driven path
      gBS->RestoreTPL (Old);
      return EFI_DEVICE_ERROR;
    }
    P      += (UINTN)N * 512;
    Lba    += N;
    Blocks -= N;
  }
  gBS->RestoreTPL (Old);
  return EFI_SUCCESS;
}

STATIC EFI_STATUS EFIAPI BioWrite (IN EFI_BLOCK_IO_PROTOCOL *This, IN UINT32 MediaId, IN EFI_LBA Lba, IN UINTN Size, IN VOID *Buf)
{
  UINTN   Blocks;
  EFI_TPL Old;
  UINT8   *P = Buf;

  if (!mWrEn) {
    return EFI_WRITE_PROTECTED;   // writes only after `sd wen 1`
  }
  if (Buf == NULL || (Size % 512) != 0) {
    return EFI_BAD_BUFFER_SIZE;
  }
  Blocks = Size / 512;
  if (!mCardUp || Lba + Blocks > mCapBlocks) {
    return mCardUp ? EFI_INVALID_PARAMETER : EFI_NO_MEDIA;
  }
  Old = gBS->RaiseTPL (TPL_NOTIFY);
  while (Blocks != 0) {
    UINT32 N = (Blocks > DMA_BLOCKS) ? DMA_BLOCKS : (UINT32)Blocks;

    CopyMem (mDma, P, (UINTN)N * 512);
    if (SdDmaWrite ((UINT32)Lba, N, NULL) != 0) {
      gBS->RestoreTPL (Old);
      return EFI_DEVICE_ERROR;
    }
    P      += (UINTN)N * 512;
    Lba    += N;
    Blocks -= N;
  }
  gBS->RestoreTPL (Old);
  return EFI_SUCCESS;
}

STATIC EFI_STATUS EFIAPI BioFlush (IN EFI_BLOCK_IO_PROTOCOL *This)
{
  return EFI_SUCCESS;
}

STATIC EFI_BLOCK_IO_MEDIA mBioMedia = {
  1,        // MediaId
  TRUE,     // RemovableMedia
  TRUE,     // MediaPresent
  FALSE,    // LogicalPartition
  TRUE,     // ReadOnly
  FALSE,    // WriteCaching
  512,      // BlockSize
  4,        // IoAlign
  0,        // LastBlock (filled in at mount)
};

STATIC EFI_BLOCK_IO_PROTOCOL mBio = {
  EFI_BLOCK_IO_PROTOCOL_REVISION,
  &mBioMedia,
  BioReset,
  BioRead,
  BioWrite,
  BioFlush
};

typedef struct {
  VENDOR_DEVICE_PATH       Vendor;
  EFI_DEVICE_PATH_PROTOCOL End;
} SD_DP;

STATIC SD_DP mDp = {
  {
    { HARDWARE_DEVICE_PATH, HW_VENDOR_DP, { sizeof (VENDOR_DEVICE_PATH), 0 } },
    { 0x7a1c5e41, 0x1b2d, 0x4f43, { 0x9c, 0x01, 0x15, 0x74, 0x00, 0x00, 0x53, 0x44 } }
  },
  { END_DEVICE_PATH_TYPE, END_ENTIRE_DEVICE_PATH_SUBTYPE, { sizeof (EFI_DEVICE_PATH_PROTOCOL), 0 } }
};

STATIC EFI_GUID mBioGuid = EFI_BLOCK_IO_PROTOCOL_GUID;
STATIC EFI_GUID mDpGuid  = EFI_DEVICE_PATH_PROTOCOL_GUID;

// Op: 0 power (gpio+reset+clock, A = divider), 1 card init, 2 read block A into buffer, 3 raw cmd (A=idx,B=arg,C=flags)
INTN
SdDo (
  UINT32 Op,
  UINT32 A,
  UINT32 B,
  UINT32 C,
  UINT32 *Out
  )
{
  UINT32 I;
  UINT32 Resp[4];
  INTN   Rc;

  Out[0] = Out[1] = Out[2] = Out[3] = 0;
  if (Op == 0) {
    if (!mGpaSaved) {
      mGpaCon   = MmioRead32 (GPA3_CON);
      mGpaDat   = MmioRead32 (GPA3_DAT);
      mGpaSaved = TRUE;
    }
    MmioAndThenOr32 (GPA3_CON, ~(0xFU << 28), 1U << 28);
    MmioOr32 (GPA3_DAT, 1U << 7);
    gBS->Stall (50000);
    W (0x04, 1);
    W (0x00, 0x7);
    for (I = 0; I < 1000 && (R (0x00) & 7) != 0; I++) {
      gBS->Stall (10);
    }
    W (0x18, 0);   // 1-bit bus
    mCsdOk = 0;
    W (0x10, 0);
    UpdateClock ();
    W (0x08, A);
    W (0x0C, 0);
    W (0x14, 0xFFFFFF40);
    W (0x18, 0);
    W (0x1C, 512);
    W (0x10, 1);
    Rc = UpdateClock ();
    mFifoOff = (R (0x6C) >= 0x240A) ? 0x200 : 0x100;
    Out[0] = R (0x50);
    Out[1] = R (0x6C);
    Out[2] = R (0x48);
    Out[3] = R (0x9C);
    return Rc;
  }
  if (Op == 1) {
    Rc = Cmd (0, 0, CMD_INIT, NULL);
    Out[0] = (UINT32)Rc;
    gBS->Stall (5000);
    Rc = Cmd (8, 0x1AA, CMD_RESP | CMD_CRC, Resp);
    mHc = (Rc == 0 && (Resp[0] & 0xFFF) == 0x1AA);
    Out[1] = (UINT32)Rc;
    for (I = 0; I < 200; I++) {
      Rc = Cmd (55, 0, CMD_RESP | CMD_CRC, Resp);
      if (Rc != 0) {
        break;
      }
      Rc = Cmd (41, 0x40FF8000, CMD_RESP, Resp);
      if (Rc != 0) {
        break;
      }
      if ((Resp[0] & 0x80000000U) != 0) {
        break;
      }
      gBS->Stall (10000);
    }
    Out[2] = Resp[0];
    if (Rc != 0 || (Resp[0] & 0x80000000U) == 0) {
      return -10 + Rc;
    }
    Rc = Cmd (2, 0, CMD_RESP | CMD_LONG | CMD_CRC, Resp);
    if (Rc != 0) {
      return -20 + Rc;
    }
    Out[3] = Resp[3];
    Rc = Cmd (3, 0, CMD_RESP | CMD_CRC, Resp);
    if (Rc != 0) {
      return -30 + Rc;
    }
    mRca = Resp[0] & 0xFFFF0000U;
    if (Cmd (9, mRca, CMD_RESP | CMD_LONG | CMD_CRC, mCsd) == 0) {
      mCsdOk = 1;
    }
    Rc = Cmd (7, mRca, CMD_RESP | CMD_CRC, Resp);
    if (Rc != 0) {
      return -40 + Rc;
    }
    Rc = Cmd (16, 512, CMD_RESP | CMD_CRC, Resp);
    return Rc;
  }
  if (Op == 2) {
    ZeroMem (mBuf, 512);
    W (0x1C, 512);
    W (0x20, 512);
    W (0x00, R (0x00) | 2);
    for (I = 0; I < 1000 && (R (0x00) & 2) != 0; I++) {
      gBS->Stall (10);
    }
    Rc = Cmd (17, A, CMD_RESP | CMD_CRC | CMD_DATA, Resp);
    for (I = 0; I < 20000; I++) {
      if ((R (0x44) & ((1U << 5) | (1U << 3))) != 0) {
        break;
      }
      gBS->Stall (10);
    }
    Out[0] = (UINT32)(UINTN)mBuf;
    Out[1] = Resp[0];
    Out[2] = R (0x44);
    Out[3] = R (0x48);
    return Rc;
  }
  if (Op == 4) {
    // The FIFO is 64 bits wide (HCON[9:7]=2): one entry = 8 bytes, a 512-byte block = 64 entries. Read it with 64-bit accesses.
    UINT32 Words = 0;
    UINT64 W64;

    for (I = 0; I < 200000 && Words < B; I++) {
      if (((R (0x48) >> 17) & 0x1FFF) != 0) {
        // The entry is popped when its HIGH half (A+4) is read: read low half first, then high half.
        W64  = MmioRead32 (SD_BASE + A);
        W64 |= (UINT64)MmioRead32 (SD_BASE + A + 4) << 32;
        CopyMem (mBuf + (Words & 63) * 8, &W64, 8);
        Words++;
      } else {
        gBS->Stall (5);
      }
    }
    Out[0] = (UINT32)(UINTN)mBuf;
    Out[1] = Words;
    Out[2] = R (0x44);
    Out[3] = R (0x48);
    return 0;
  }
  if (Op == 5) {
    // card info: capacity in MB (CSD v2), RCA, CSD structure + TRAN_SPEED
    UINT32 Cs = mCsd[2] & 0x3F;
    UINT32 Sz = (Cs << 16) | (mCsd[1] >> 16);

    Out[0] = (mCsd[3] >> 30) == 1 ? (Sz + 1) / 2 : 0;
    Out[1] = mRca;
    Out[2] = (mCsd[3] >> 30);
    Out[3] = (mCsd[3] >> 0) & 0xFF;   // TRAN_SPEED (bits 103:96 -> low byte of resp[3] shifted) kept raw for reference
    return mCsdOk ? 0 : -1;
  }
  if (Op == 6) {
    // ACMD6: 4-bit bus
    Rc = Cmd (55, mRca, CMD_RESP | CMD_CRC, Resp);
    if (Rc != 0) {
      return -10 + Rc;
    }
    Rc = Cmd (6, 2, CMD_RESP | CMD_CRC, Resp);
    Out[0] = Resp[0];
    if (Rc == 0) {
      W (0x18, 1);
    }
    return Rc;
  }
  if (Op == 7) {
    // CMD6 switch to high speed (group 1 function 1), read the 64-byte status
    UINT32 Words = 0;
    UINT64 W64;

    W (0x1C, 64);
    W (0x20, 64);
    W (0x00, R (0x00) | 2);
    for (I = 0; I < 1000 && (R (0x00) & 2) != 0; I++) {
      gBS->Stall (10);
    }
    Rc = Cmd (6, 0x80FFFFF1, CMD_RESP | CMD_CRC | CMD_DATA, Resp);
    for (I = 0; I < 200000 && Words < 8; I++) {
      if (((R (0x48) >> 17) & 0x1FFF) != 0) {
        W64  = MmioRead32 (SD_BASE + 0x200);
        W64 |= (UINT64)MmioRead32 (SD_BASE + 0x204) << 32;
        CopyMem (mBuf + Words * 8, &W64, 8);
        Words++;
      } else {
        gBS->Stall (5);
      }
    }
    W (0x1C, 512);
    Out[0] = Words;
    Out[1] = mBuf[16] & 0xF;        // function selected in group 1 (1 = high speed accepted)
    Out[2] = R (0x44);
    Out[3] = Resp[0];
    return Rc;
  }
  if (Op == 8) {
    // set card clock: A = CLKDIV register (clock = 200 MHz / (2 * A))
    W (0x10, 0);
    UpdateClock ();
    W (0x08, A);
    Rc = UpdateClock ();
    W (0x10, 1);
    UpdateClock ();
    Out[0] = R (0x08);
    Out[1] = R (0x9C);
    return Rc;
  }
  if (Op == 9) {
    // read B blocks from LBA A (CMD18 + auto stop), drain the FIFO, report time (us) and a checksum
    UINT32 Words  = 0;
    UINT32 Total  = B * 64;
    UINT32 Sum    = 0;
    UINT64 T0, T1, W64, Cal;

    W (0x1C, 512);
    W (0x20, B * 512);
    W (0x00, R (0x00) | 2);
    for (I = 0; I < 1000 && (R (0x00) & 2) != 0; I++) {
      gBS->Stall (10);
    }
    // cntfrq_el0 is empty on this SoC: calibrate the counter against Stall() (20 ms)
    T0  = Now ();
    gBS->Stall (20000);
    Cal = Now () - T0;
    T0 = Now ();
    Rc = Cmd (18, A, CMD_RESP | CMD_CRC | CMD_DATA | CMD_AUTOSTOP, Resp);
    if (Rc == 0) {
      UINT32 Idle = 0;

      while (Words < Total && Idle < 4000000) {
        if (((R (0x48) >> 17) & 0x1FFF) != 0) {
          UINT32 Lo = MmioRead32 (SD_BASE + 0x200);
          UINT32 Hi = MmioRead32 (SD_BASE + 0x204);

          W64  = Lo | ((UINT64)Hi << 32);
          Sum  = ((Sum << 1) | (Sum >> 31)) ^ Lo;
          Sum  = ((Sum << 1) | (Sum >> 31)) ^ Hi;
          if (Words < 64) {
            CopyMem (mBuf + Words * 8, &W64, 8);
          }
          Words++;
          Idle = 0;
        } else {
          Idle++;
        }
      }
    }
    T1 = Now ();
    Out[0] = (Cal != 0) ? (UINT32)(((T1 - T0) * 20000ULL) / Cal) : 0;   // microseconds
    Out[1] = Sum;
    Out[2] = Words;
    Out[3] = R (0x44);
    return Rc;
  }
  if (Op == 10) {
    // DMA benchmark: read B blocks from LBA A in chunks, time only the transfers, checksum like the PIO bench
    UINT32 Done = 0;
    UINT32 Sum  = 0;
    UINT64 Us   = 0;

    while (Done < B) {
      UINT32 N = (B - Done > DMA_BLOCKS) ? DMA_BLOCKS : (B - Done);
      UINT32 T = 0;
      UINT32 *P = (UINT32 *)mDma;

      Rc = SdDmaRead (A + Done, N, &T);
      if (Rc != 0) {
        Out[0] = (UINT32)Us;
        Out[1] = Sum;
        Out[2] = Done;
        Out[3] = gSdDbg[2];
        return Rc;
      }
      Us += T;
      for (I = 0; I < N * 128; I++) {
        Sum = ((Sum << 1) | (Sum >> 31)) ^ P[I];
      }
      Done += N;
    }
    Out[0] = (UINT32)Us;
    Out[1] = Sum;
    Out[2] = Done;
    Out[3] = gSdDbg[3];
    return 0;
  }
  if (Op == 11) {
    // DMA read of B (<= 0x200) blocks at LBA A into the buffer; returns its address
    UINT32 T = 0;

    Rc = SdDmaRead (A, B, &T);
    Out[0] = (UINT32)(UINTN)mDma;
    Out[1] = T;
    Out[2] = gSdDbg[2];
    Out[3] = gSdDbg[3];
    return Rc;
  }
  if (Op == 20) {
    // fs: find the FAT volume labelled S7DEV through the firmware's SimpleFileSystem and read README.TXT.
    // Out: [0] 1 if found, [1] file size, [2] first four bytes of README.TXT, [3] number of file-system handles
    STATIC EFI_GUID SfsGuid  = EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID;
    STATIC EFI_GUID FsiGuid  = EFI_FILE_SYSTEM_INFO_ID;
    STATIC EFI_GUID FiGuid   = EFI_FILE_INFO_ID;
    EFI_HANDLE      *H = NULL;
    UINTN           Cnt = 0;
    UINTN           K;

    if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &SfsGuid, NULL, &Cnt, &H))) {
      Cnt = 0;
    }
    Out[3] = (UINT32)Cnt;
    for (K = 0; K < Cnt; K++) {
      EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Sfs;
      EFI_FILE_PROTOCOL               *Root;
      EFI_FILE_PROTOCOL               *F;
      UINT8                           Info[256];
      UINTN                           Sz = sizeof (Info);
      EFI_FILE_SYSTEM_INFO            *Fsi = (EFI_FILE_SYSTEM_INFO *)Info;

      if (EFI_ERROR (gBS->HandleProtocol (H[K], &SfsGuid, (VOID **)&Sfs)) || EFI_ERROR (Sfs->OpenVolume (Sfs, &Root))) {
        continue;
      }
      if (!EFI_ERROR (Root->GetInfo (Root, &FsiGuid, &Sz, Info)) &&
          Fsi->VolumeLabel[0] == L'S' && Fsi->VolumeLabel[1] == L'7' && Fsi->VolumeLabel[2] == L'D' &&
          Fsi->VolumeLabel[3] == L'E' && Fsi->VolumeLabel[4] == L'V') {
        Out[0] = 1;
        if (!EFI_ERROR (Root->Open (Root, &F, L"README.TXT", EFI_FILE_MODE_READ, 0))) {
          UINT8 Buf[8];
          UINTN Len = 4;

          Sz = sizeof (Info);
          if (!EFI_ERROR (F->GetInfo (F, &FiGuid, &Sz, Info))) {
            Out[1] = (UINT32)((EFI_FILE_INFO *)Info)->FileSize;
          }
          if (!EFI_ERROR (F->Read (F, &Len, Buf)) && Len == 4) {
            Out[2] = Buf[0] | (Buf[1] << 8) | (Buf[2] << 16) | ((UINT32)Buf[3] << 24);
          }
          F->Close (F);
        }
        Root->Close (Root);
        break;
      }
      Root->Close (Root);
    }
    if (H != NULL) {
      gBS->FreePool (H);
    }
    return 0;
  }
  if (Op == 21) {
    // census of the firmware's storage stack: Out = [driver bindings, DiskIo handles, BlockIo handles, SimpleFileSystem handles]
    STATIC EFI_GUID G0 = EFI_DRIVER_BINDING_PROTOCOL_GUID;
    STATIC EFI_GUID G1 = EFI_DISK_IO_PROTOCOL_GUID;
    STATIC EFI_GUID G2 = EFI_BLOCK_IO_PROTOCOL_GUID;
    STATIC EFI_GUID G3 = EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID;
    EFI_GUID        *Gs[4];
    UINT32          Q;

    Gs[0] = &G0; Gs[1] = &G1; Gs[2] = &G2; Gs[3] = &G3;
    for (Q = 0; Q < 4; Q++) {
      EFI_HANDLE *H = NULL;
      UINTN      Cnt = 0;

      if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, Gs[Q], NULL, &Cnt, &H))) {
        Cnt = 0;
      }
      Out[Q] = (UINT32)Cnt;
      if (H != NULL) {
        gBS->FreePool (H);
      }
    }
    return 0;
  }
  if (Op == 22) {
    // ask every driver binding whether it supports our block device: Out = [bindings, supporting, status nibbles 0..7, status nibbles 8..15]
    STATIC EFI_GUID DbGuid = EFI_DRIVER_BINDING_PROTOCOL_GUID;
    EFI_HANDLE      *H = NULL;
    UINTN           Cnt = 0;
    UINTN           K;
    UINT32          Ok = 0;

    if (mBioHandle == NULL || EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &DbGuid, NULL, &Cnt, &H))) {
      return -62;
    }
    for (K = 0; K < Cnt; K++) {
      EFI_DRIVER_BINDING_PROTOCOL *Db;
      EFI_STATUS                  St;
      UINT32                      Code;

      if (EFI_ERROR (gBS->HandleProtocol (H[K], &DbGuid, (VOID **)&Db))) {
        continue;
      }
      St   = Db->Supported (Db, mBioHandle, NULL);
      Code = (St == EFI_SUCCESS) ? 0 : (St == EFI_UNSUPPORTED) ? 1 : (St == EFI_ALREADY_STARTED) ? 2 : (St == EFI_ACCESS_DENIED) ? 3 : 15;
      if (St == EFI_SUCCESS) {
        Ok++;
      }
      if (K < 8) {
        Out[2] |= Code << (K * 4);
      } else if (K < 16) {
        Out[3] |= Code << ((K - 8) * 4);
      }
    }
    Out[0] = (UINT32)Cnt;
    Out[1] = Ok;
    if (H != NULL) {
      gBS->FreePool (H);
    }
    return 0;
  }
  if (Op == 23) {
    // fw: create TEST.TXT on the S7DEV volume through the firmware's FAT driver (exercises WriteBlocks), then read it back.
    // Needs `sd wen 1`. Out: [0] create/write status, [1] bytes read back, [2] 1 if the content matches, [3] flush/close status
    STATIC EFI_GUID SfsGuid2 = EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID;
    STATIC EFI_GUID FsiGuid2 = EFI_FILE_SYSTEM_INFO_ID;
    STATIC CHAR8    Msg[]    = "S7 edge: scrittura via FAT del firmware OK.\r\n";
    EFI_HANDLE      *H = NULL;
    UINTN           Cnt = 0;
    UINTN           K;
    EFI_FILE_PROTOCOL *Root = NULL;

    if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &SfsGuid2, NULL, &Cnt, &H))) {
      return -63;
    }
    for (K = 0; K < Cnt && Root == NULL; K++) {
      EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Sfs;
      EFI_FILE_PROTOCOL               *R0;
      UINT8                           Info[256];
      UINTN                           Sz = sizeof (Info);
      EFI_FILE_SYSTEM_INFO            *Fsi = (EFI_FILE_SYSTEM_INFO *)Info;

      if (EFI_ERROR (gBS->HandleProtocol (H[K], &SfsGuid2, (VOID **)&Sfs)) || EFI_ERROR (Sfs->OpenVolume (Sfs, &R0))) {
        continue;
      }
      if (!EFI_ERROR (R0->GetInfo (R0, &FsiGuid2, &Sz, Info)) && Fsi->VolumeLabel[0] == L'S' && Fsi->VolumeLabel[1] == L'7' && Fsi->VolumeLabel[2] == L'D') {
        Root = R0;
      } else {
        R0->Close (R0);
      }
    }
    if (H != NULL) {
      gBS->FreePool (H);
    }
    if (Root == NULL) {
      return -64;
    }
    {
      EFI_FILE_PROTOCOL *F;
      EFI_STATUS        St;
      UINTN             Len = sizeof (Msg) - 1;
      UINT8             Rd[80];

      St = Root->Open (Root, &F, L"TEST.TXT", EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE | EFI_FILE_MODE_CREATE, 0);
      if (!EFI_ERROR (St)) {
        St = F->Write (F, &Len, Msg);
        Out[3] = (UINT32)F->Flush (F);
        F->Close (F);
      }
      Out[0] = (UINT32)St;
      Root->Close (Root);
      Root = NULL;
      // read it back through a fresh open of the volume
      if (!EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &SfsGuid2, NULL, &Cnt, &H))) {
        for (K = 0; K < Cnt; K++) {
          EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Sfs;
          EFI_FILE_PROTOCOL               *R1;
          EFI_FILE_PROTOCOL               *F1;

          if (EFI_ERROR (gBS->HandleProtocol (H[K], &SfsGuid2, (VOID **)&Sfs)) || EFI_ERROR (Sfs->OpenVolume (Sfs, &R1))) {
            continue;
          }
          if (!EFI_ERROR (R1->Open (R1, &F1, L"TEST.TXT", EFI_FILE_MODE_READ, 0))) {
            UINTN N = sizeof (Rd);

            if (!EFI_ERROR (F1->Read (F1, &N, Rd))) {
              Out[1] = (UINT32)N;
              Out[2] = (N == sizeof (Msg) - 1 && CompareMem (Rd, Msg, N) == 0) ? 1 : 0;
            }
            F1->Close (F1);
          }
          R1->Close (R1);
        }
        gBS->FreePool (H);
      }
    }
    return 0;
  }
  if (Op == 17) {
    // write enable: A = 1 allows card writes (Block IO becomes read/write), 0 locks them again
    mWrEn = (A != 0);
    mIgnoreW = (A == 2);
    mBioMedia.ReadOnly = !mWrEn;
    Out[0] = mWrEn;
    return 0;
  }
  if (Op == 18) {
    // write B blocks (<= 0x200) from the RAM buffer mDma to LBA A; the host loads the data with `adb push file /ram/ADDR`
    UINT32 T = 0;
    UINT32 Sum = 0;
    UINT32 *P = (UINT32 *)mDma;

    if (!mCardUp || A + B > mCapBlocks) {
      return -55;
    }
    for (I = 0; I < B * 128; I++) {
      Sum = ((Sum << 1) | (Sum >> 31)) ^ P[I];
    }
    Rc = SdDmaWrite (A, B, &T);
    Out[0] = (UINT32)(UINTN)mDma;
    Out[1] = T;
    Out[2] = Sum;
    Out[3] = gSdDbg[2];
    return Rc;
  }
  if (Op == 19) {
    // self-test: pattern (seed C) -> write B blocks at LBA A -> read back with DMA and with the CPU path, compare
    UINT32 *P = (UINT32 *)mDma;
    UINT32 X;
    UINT32 Bad = 0;
    UINT32 First = 0xFFFFFFFF;
    UINT32 T = 0;

    if (!mCardUp || A + B > mCapBlocks || B == 0 || B > DMA_BLOCKS) {
      return -55;
    }
    for (I = 0; I < B * 128; I++) {
      X = (I + 1) * 0x9E3779B1U ^ (C * 0x85EBCA6BU) ^ (A + (I >> 7));
      X ^= X >> 15;
      P[I] = X * 0x2C1B3C6DU;
    }
    Rc = SdDmaWrite (A, B, &T);
    if (Rc != 0) {
      Out[0] = 1; Out[1] = T; Out[2] = gSdDbg[2]; Out[3] = 0;
      return Rc;
    }
    ZeroMem (mDma, (UINTN)B * 512);
    CacheOp ((UINTN)mDma, (UINTN)B * 512, FALSE);
    Rc = SdDmaRead (A, B, NULL);
    if (Rc != 0) {
      Out[0] = 2;
      return Rc;
    }
    for (I = 0; I < B * 128; I++) {
      X = (I + 1) * 0x9E3779B1U ^ (C * 0x85EBCA6BU) ^ (A + (I >> 7));
      X ^= X >> 15;
      if (P[I] != X * 0x2C1B3C6DU) {
        Bad++;
        if (First == 0xFFFFFFFF) {
          First = I;
        }
      }
    }
    // independent check of the first block with the CPU-driven read
    {
      UINT8 Tmp[512];

      if (SdPioRead (A, 1, Tmp) == 0) {
        UINT32 *Q = (UINT32 *)Tmp;

        for (I = 0; I < 128; I++) {
          X = (I + 1) * 0x9E3779B1U ^ (C * 0x85EBCA6BU) ^ A;
          X ^= X >> 15;
          if (Q[I] != X * 0x2C1B3C6DU) {
            Bad += 0x10000;
            break;
          }
        }
      } else {
        Bad += 0x20000;
      }
    }
    Out[0] = Bad;      // 0 = all good (bit 16: CPU path mismatch, bit 17: CPU read failed)
    Out[1] = First;
    Out[2] = T;
    Out[3] = B * 128;
    return Bad == 0 ? 0 : -56;
  }
  if (Op == 16) {
    Out[0] = SdSmuBypass ();
    Out[1] = MmioRead32 (SD_BASE + 0x120C);   // MPSCTRL0
    Out[2] = MmioRead32 (SD_BASE + 0x1204);   // MPSEND0
    Out[3] = MmioRead32 (SD_BASE + 0x1010);   // MPSECURITY
    return 0;
  }
  if (Op == 15) {
    mDmaFifoth = A;
    mDmaBmod   = B;
    Out[0] = A;
    Out[1] = B;
    return 0;
  }
  if (Op == 14) {
    Out[0] = gSdDbg[4];
    Out[1] = gSdDbg[5];
    Out[2] = gSdDbg[6];
    Out[3] = gSdDbg[7];
    return 0;
  }
  if (Op == 12) {
    // mount: full bring-up + install EFI_BLOCK_IO_PROTOCOL (read-only) on a new handle; self-test reads LBA 2 through it
    if (!mCardUp) {
      Rc = SdBringup (A);
      if (Rc != 0) {
        Out[0] = (UINT32)Rc;
        return Rc;
      }
    }
    mBioMedia.LastBlock = (mCapBlocks != 0) ? (mCapBlocks - 1) : 0;
    if (mBioHandle == NULL) {
      EFI_STATUS St = gBS->InstallMultipleProtocolInterfaces (&mBioHandle, &mBioGuid, &mBio, &mDpGuid, &mDp, NULL);

      if (EFI_ERROR (St)) {
        Out[0] = (UINT32)St;
        return -60;
      }
    }
    Out[0] = (UINT32)mBioMedia.LastBlock;
    {
      UINT8 Tmp[1024];
      EFI_STATUS St = mBio.ReadBlocks (&mBio, 1, 2, 1024, Tmp);

      Out[1] = (UINT32)St;
      Out[2] = Tmp[56] | (Tmp[57] << 8);    // ext4 magic 0xEF53 if the card holds an ext4 filesystem
      Out[3] = (UINT32)(UINTN)mBioHandle;
    }
    return 0;
  }
  if (Op == 13) {
    // connect: let the firmware bind its drivers (partition, file systems) to the new block device
    EFI_STATUS St;

    if (mBioHandle == NULL) {
      return -61;
    }
    St = gBS->ConnectController (mBioHandle, NULL, NULL, TRUE);
    Out[0] = (UINT32)St;
    return 0;
  }
  if (Op == 24) {
    // xt: prova del driver exFAT (vedi ExFat.c): A = prova, B = argomento
    return ExFatSelfTest (A, B, Out);
  }
  if (Op == 3) {
    Rc = Cmd (A, B, C, Resp);
    Out[0] = Resp[0];
    Out[1] = Resp[1];
    Out[2] = R (0x44);
    return Rc;
  }
  return -9;
}

// Automatic bring-up at boot (called once from the debug timer): rails + card + Block IO + firmware FAT binding.
// Read-only (writes stay off until `sd wen 1`). Returns 0 = volume mounted; <0 = no card / failure (nothing is left half-open).
// gSdAuto: 0 not tried, else (stage << 16) | (UINT16)code. Stage 1 = mount, 2 = connect, 3 = done.
UINT32 gSdAuto;

INTN
SdAutoMount (
  VOID
  )
{
  UINT32 Out[4];
  INTN   Rc;

  Rc = SdDo (12, 0, 0, 0, Out);
  if (Rc != 0) {
    gSdAuto = (1 << 16) | (UINT16)Rc;
    return Rc;
  }
  Rc = SdDo (13, 0, 0, 0, Out);
  gSdAuto = (3 << 16) | (UINT16)Out[0];
  return Rc;
}

VOID
SdPinRestore (
  VOID
  )
{
  if (mSmuSaved) {
    MmioWrite32 (SD_BASE + 0x120C, mSmuOrig[2]);   // close the memory-protection window again
    MmioWrite32 (SD_BASE + 0x1204, mSmuOrig[1]);
    MmioWrite32 (SD_BASE + 0x1200, mSmuOrig[0]);
    MmioWrite32 (SD_BASE + 0x180, mSmuOrig[3]);
  }
  if (mCmuSaved) {
    MmioWrite32 (CMU_MMC2_DIV, mCmuDiv);   // give S-Boot back its slow card clock
  }
  // Touch the controller only if the card was ever initialised (clock may be gated otherwise: bus hang).
  if (!mGpaSaved) {
    return;
  }
  MmioWrite32 (GPA3_DAT, mGpaDat);
  MmioWrite32 (GPA3_CON, mGpaCon);
  W (0x10, 0);
  W (0x04, 0);
}
