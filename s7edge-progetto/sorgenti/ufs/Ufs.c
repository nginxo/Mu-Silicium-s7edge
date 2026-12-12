/**
  Minimal polled, READ-ONLY UFS host driver for the Exynos 8890 HCI at 0x155A0000.
  S-Boot leaves the controller enabled (HCE=1, link up, UTRL at 0xEF002000) but puts the device to sleep with
  START STOP UNIT (power condition 3). We replace the transfer list with our own, wake the device and issue SCSI
  READ(10). Only commands below are ever sent: START STOP UNIT, TEST UNIT READY, READ CAPACITY(10), READ(10).

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Library/BaseMemoryLib.h>
#include <Library/CacheMaintenanceLib.h>
#include <Library/IoLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Protocol/BlockIo.h>
#include <Protocol/DevicePath.h>

#define UFS_BASE   0x155A0000UL
#define U_IS       0x20
#define U_HCS      0x30
#define U_UTRLBA   0x50
#define U_UTRLBAU  0x54
#define U_UTRLDBR  0x58
#define U_UTRLCLR  0x5C
#define U_UTRLRSR  0x60

#define DATA_SIZE  0x100000

STATIC UINT8   *mUtrl;
STATIC UINT8   *mUcd;
STATIC UINT8   *mData;
STATIC BOOLEAN mInit;
STATIC UINT32  mVariant;
STATIC UINT32  mBlk = 4096;

UINT32 gUfsDbg[8];
STATIC UINT64 mXferTicks;   // ticks between ringing the doorbell and completion (accumulated by the bench)

STATIC UINT64 UNow (VOID)
{
  UINT64 V;

  __asm__ volatile ("mrs %0, cntpct_el0" : "=r" (V));
  return V;
}

STATIC UINT32 R (UINTN O) { return MmioRead32 (UFS_BASE + O); }
STATIC VOID   W (UINTN O, UINT32 V) { MmioWrite32 (UFS_BASE + O, V); }

STATIC
VOID
Be32 (
  UINT8  *P,
  UINT32 V
  )
{
  P[0] = (UINT8)(V >> 24);
  P[1] = (UINT8)(V >> 16);
  P[2] = (UINT8)(V >> 8);
  P[3] = (UINT8)V;
}

UINT64
UfsDataAddr (
  VOID
  )
{
  return (UINT64)(UINTN)mData;
}

STATIC
INTN
UfsInit (
  VOID
  )
{
  EFI_PHYSICAL_ADDRESS A;
  UINT32               I;

  if (mInit) {
    return 0;
  }
  if ((R (0x34) & 1) == 0 || (R (U_HCS) & 0xF) != 0xF) {
    return -1;
  }
  A = 0xFFFFFFFF;
  if (EFI_ERROR (gBS->AllocatePages (AllocateMaxAddress, EfiBootServicesData, 1, &A))) {
    return -2;
  }
  mUtrl = (UINT8 *)(UINTN)A;
  A     = 0xFFFFFFFF;
  if (EFI_ERROR (gBS->AllocatePages (AllocateMaxAddress, EfiBootServicesData, 4, &A))) {
    return -2;
  }
  mUcd = (UINT8 *)(UINTN)A;
  A    = 0xFFFFFFFF;
  if (EFI_ERROR (gBS->AllocatePages (AllocateMaxAddress, EfiBootServicesData, DATA_SIZE / 4096, &A))) {
    return -2;
  }
  mData = (UINT8 *)(UINTN)A;
  ZeroMem (mUtrl, 4096);
  ZeroMem (mUcd, 4 * 4096);

  // stop the list S-Boot left running, then point the controller at ours
  W (U_UTRLRSR, 0);
  for (I = 0; I < 1000; I++) {
    gBS->Stall (10);
  }
  W (U_UTRLBA, (UINT32)(UINTN)mUtrl);
  W (U_UTRLBAU, 0);
  W (U_UTRLRSR, 1);
  W (U_IS, R (U_IS));
  mInit = TRUE;
  return 0;
}

// Variant 0: layout in bytes like S-Boot (resp at +0x400, PRDT at +0x800); variant 1: layout in dwords like Linux.
STATIC
INTN
UfsExec (
  UINT8   Lun,
  CONST UINT8 *Cdb,
  UINT32  Dir,
  UINT32  DataLen
  )
{
  UINT32 *D = (UINT32 *)mUtrl;
  UINT8  *C = mUcd;
  UINT32 I;
  UINT32 OcsWait;
  UINT64 XT0;
  STATIC CONST UINT32 Tab[6][4] = {
    // resp offset, prdt offset, DW6, DW7 value for one entry
    { 0x400, 0x800, 0x04000400, (0x800U << 16) | 1 },
    { 0x200, 0x400, ((0x200 / 4) << 16) | 0x80, ((0x400U / 4) << 16) | 1 },
    { 0x200, 0x400, (0x200U << 16) | 0x200, (0x400U << 16) | 16 },
    { 0x200, 0x400, (0x200U << 16) | 0x200, (0x400U << 16) | 128 },
    { 0x400, 0x800, 0x04000400, (0x800U << 16) | 16 },
    { 0x400, 0x800, 0x04000400, (0x800U << 16) | 128 }
  };
  UINT32 Resp = Tab[mVariant % 6][0];
  UINT32 Prd  = Tab[mVariant % 6][1];

  ZeroMem (mUcd, 4 * 4096);
  C[0]  = 0x01;
  C[1]  = (Dir == 2) ? 0x40 : 0x00;
  C[2]  = Lun;
  C[3]  = 0;
  Be32 (C + 12, DataLen);
  CopyMem (C + 16, Cdb, 16);

  D[0] = (Dir == 2 ? 0x04000000U : 0) | 0x01000000U;
  D[1] = 0;
  D[2] = 0x0F;
  D[3] = 0;
  D[4] = (UINT32)(UINTN)mUcd;
  D[5] = 0;
  {
    UINT32 Stride  = (mVariant == 3 || mVariant == 5) ? 128 : 16;
    UINT32 Entries = (DataLen + 4095) / 4096;
    UINT32 K;

    D[6] = Tab[mVariant % 6][2];
    D[7] = (DataLen != 0) ? ((Prd << 16) | (Entries * Stride)) : 0;
    if (mVariant < 2) {
      D[7] = (DataLen != 0) ? Tab[mVariant % 6][3] : 0;
    }
    if (DataLen != 0) {
      SetMem (mData, DataLen < 64 ? 64 : DataLen, 0xAA);
      WriteBackDataCacheRange (mData, DataLen < 64 ? 64 : DataLen);
      for (K = 0; K < Entries; K++) {
        UINT32 *P   = (UINT32 *)(mUcd + Prd + K * Stride);
        UINT32 Left = DataLen - K * 4096;

        P[0] = (UINT32)(UINTN)mData + K * 4096;
        P[1] = 0;
        P[2] = 0;
        P[3] = (Left > 4096 ? 4096 : Left) - 1;
      }
    }
  }
  WriteBackDataCacheRange (mUtrl, 64);
  WriteBackDataCacheRange (mUcd, 4 * 4096);

  W (U_IS, R (U_IS));
  XT0 = UNow ();
  W (U_UTRLDBR, 1);
  for (OcsWait = 0; OcsWait < 2000000; OcsWait++) {
    if ((R (U_UTRLDBR) & 1) == 0) {
      break;
    }
    gBS->Stall (1);
  }
  mXferTicks += UNow () - XT0;
  InvalidateDataCacheRange (mUtrl, 64);
  InvalidateDataCacheRange (mUcd, 4 * 4096);
  if (DataLen != 0) {
    InvalidateDataCacheRange (mData, DataLen);
  }
  gUfsDbg[0] = D[2];
  gUfsDbg[1] = R (U_IS);
  gUfsDbg[2] = C[Resp + 0] | (C[Resp + 6] << 8) | (C[Resp + 7] << 16);
  gUfsDbg[4] = ((C[Resp + 34 + 2] & 0xF) << 16) | (C[Resp + 34 + 12] << 8) | C[Resp + 34 + 13];
  gUfsDbg[5] = C[Resp + 10] << 8 | C[Resp + 11];
  gUfsDbg[3] = R (U_UTRLDBR);
  (void)I;
  if (OcsWait >= 2000000) {
    return -3;
  }
  if ((D[2] & 0xFF) != 0) {
    return -4;
  }
  return (INTN)C[Resp + 7];
}


// ---- Block IO sul disco UFS (LUN 0, sola lettura, blocchi da 4096 byte) ---------------------------------------------------------
// Pubblicato da "ufs bio". La GPT Samsung ha HeaderSize = 512 (non 92): come in Windows, in lettura l'intestazione viene corretta
// (HeaderSize = 92 e CRC32 ricalcolato) cosi' PartitionDxe e bootmgr la accettano. Sul disco non si scrive niente.
extern volatile UINT32 gPwBooting;   // Smp.c

STATIC EFI_GUID  mGuidUBio = EFI_BLOCK_IO_PROTOCOL_GUID;
STATIC EFI_GUID  mGuidUDp  = EFI_DEVICE_PATH_PROTOCOL_GUID;
STATIC EFI_HANDLE mUHandle;
STATIC UINT64    mULast;

STATIC
VOID
UPatchGpt (
  UINT8  *H
  )
{
  UINT32 Sz, Crc = 0;

  if (CompareMem (H, "EFI PART", 8) != 0) {
    return;
  }
  CopyMem (&Sz, H + 12, 4);
  if (Sz == 92) {
    return;
  }
  Sz = 92;
  CopyMem (H + 12, &Sz, 4);
  ZeroMem (H + 16, 4);
  gBS->CalculateCrc32 (H, 92, &Crc);
  CopyMem (H + 16, &Crc, 4);
}

STATIC EFI_STATUS EFIAPI UBioReset (IN EFI_BLOCK_IO_PROTOCOL *This, IN BOOLEAN Ext) { return EFI_SUCCESS; }

STATIC
EFI_STATUS
EFIAPI
UBioRead (
  IN EFI_BLOCK_IO_PROTOCOL  *This,
  IN UINT32                 MediaId,
  IN EFI_LBA                Lba,
  IN UINTN                  Size,
  OUT VOID                  *Buf
  )
{
  UINT8  *P = (UINT8 *)Buf;
  UINT64 L  = Lba;
  UINT64 Left;

  if (Buf == NULL || (Size % 4096) != 0) {
    return EFI_BAD_BUFFER_SIZE;
  }
  Left = Size / 4096;
  if (Left == 0) {
    return EFI_SUCCESS;
  }
  if (Lba + Left - 1 > mULast || Lba > 0xFFFFFFFFULL) {
    return EFI_INVALID_PARAMETER;
  }
  while (Left != 0) {
    UINT32 N = (Left > DATA_SIZE / 4096) ? (DATA_SIZE / 4096) : (UINT32)Left;
    UINT8  Cdb[16];
    UINT32 K;

    ZeroMem (Cdb, sizeof (Cdb));
    Cdb[0] = 0x28;
    Be32 (Cdb + 2, (UINT32)L);
    Cdb[7] = (UINT8)(N >> 8);
    Cdb[8] = (UINT8)N;
    if (UfsExec (0, Cdb, 2, N * 4096) != 0) {
      return EFI_DEVICE_ERROR;
    }
    CopyMem (P, mData, N * 4096);
    for (K = 0; K < N; K++) {
      if (L + K == 1 || L + K == mULast) {
        UPatchGpt (P + K * 4096);
      }
    }
    P    += N * 4096;
    L    += N;
    Left -= N;
  }
  if (gPwBooting) {
    MmioWrite32 (0x10020008, 0xFFFF);      // carezza al watchdog: il tick UEFI puo' non girare dentro bootmgr
  }
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
UBioWrite (
  IN EFI_BLOCK_IO_PROTOCOL  *This,
  IN UINT32                 MediaId,
  IN EFI_LBA                Lba,
  IN UINTN                  Size,
  IN VOID                   *Buf
  )
{
  return EFI_WRITE_PROTECTED;
}

STATIC EFI_STATUS EFIAPI UBioFlush (IN EFI_BLOCK_IO_PROTOCOL *This) { return EFI_SUCCESS; }

STATIC EFI_BLOCK_IO_MEDIA    mUMedia = { 1, FALSE, TRUE, FALSE, TRUE, FALSE, 4096, 8, 0 };
STATIC EFI_BLOCK_IO_PROTOCOL mUBio   = { EFI_BLOCK_IO_PROTOCOL_REVISION, &mUMedia, UBioReset, UBioRead, UBioWrite, UBioFlush };

typedef struct {
  VENDOR_DEVICE_PATH       Vendor;
  EFI_DEVICE_PATH_PROTOCOL End;
} U_DP;

STATIC U_DP mUDp = {
  {
    { HARDWARE_DEVICE_PATH, HW_VENDOR_DP, { sizeof (VENDOR_DEVICE_PATH), 0 } },
    { 0x7a3c19e4, 0x5b2d, 0x4c8f, { 0x9a, 0x61, 0x55, 0x46, 0x53, 0x45, 0x58, 0x59 } }
  },
  { END_DEVICE_PATH_TYPE, END_ENTIRE_DEVICE_PATH_SUBTYPE, { sizeof (EFI_DEVICE_PATH_PROTOCOL), 0 } }
};

// "ufs bio": sveglia il disco, legge la capacita' della LUN 0, pubblica il Block IO e collega i driver (partizioni, FAT).
// Out[0] = ultimo LBA, Out[1] = handle Block IO prima, Out[2] = dopo ConnectController (le partizioni ne aggiungono una per voce).
STATIC
INTN
UfsBioPublish (
  UINT32  *Out
  )
{
  UINT8      Cdb[16];
  INTN       Rc;
  UINT32     I;
  UINTN      N0 = 0, N1 = 0;
  EFI_HANDLE *Hb = NULL;

  if (mUHandle != NULL) {
    return 0;
  }
  Rc = UfsInit ();
  if (Rc != 0) {
    return Rc;
  }
  mVariant = 2;
  ZeroMem (Cdb, sizeof (Cdb));
  Cdb[0] = 0x1B;
  Cdb[4] = 0x10;                                   // START STOP UNIT: power condition 1 (active)
  UfsExec (0xD0, Cdb, 0, 0);
  for (I = 0; I < 10; I++) {
    ZeroMem (Cdb, sizeof (Cdb));
    if (UfsExec (0, Cdb, 0, 0) == 0) {
      break;
    }
    gBS->Stall (100000);
  }
  ZeroMem (Cdb, sizeof (Cdb));
  Cdb[0] = 0x25;
  Rc = UfsExec (0, Cdb, 2, 8);
  if (Rc != 0) {
    return Rc;
  }
  mULast = ((UINT32)mData[0] << 24) | ((UINT32)mData[1] << 16) | ((UINT32)mData[2] << 8) | mData[3];
  mBlk   = ((UINT32)mData[4] << 24) | ((UINT32)mData[5] << 16) | ((UINT32)mData[6] << 8) | mData[7];
  if (mBlk != 4096) {
    return -20;
  }
  mUMedia.LastBlock = mULast;
  Out[0] = (UINT32)mULast;
  gBS->LocateHandleBuffer (ByProtocol, &mGuidUBio, NULL, &N0, &Hb);
  if (Hb != NULL) {
    gBS->FreePool (Hb);
    Hb = NULL;
  }
  Out[1] = (UINT32)N0;
  if (EFI_ERROR (gBS->InstallMultipleProtocolInterfaces (&mUHandle, &mGuidUBio, &mUBio, &mGuidUDp, &mUDp, NULL))) {
    mUHandle = NULL;
    return -21;
  }
  gBS->ConnectController (mUHandle, NULL, NULL, TRUE);
  gBS->LocateHandleBuffer (ByProtocol, &mGuidUBio, NULL, &N1, &Hb);
  if (Hb != NULL) {
    gBS->FreePool (Hb);
  }
  Out[2] = (UINT32)N1;
  return 0;
}

// Op: 0 init, 1 ssu(A=power condition), 2 tur(A=lun), 3 cap(A=lun), 4 read(A=lun,B=lba,C=blocks), 5 variant(A)
// Out[0..3] results. Returns scsi status (>=0) or negative error.
INTN
UfsDo (
  UINT32 Op,
  UINT32 A,
  UINT32 B,
  UINT32 C,
  UINT32 *Out
  )
{
  UINT8  Cdb[16];
  INTN   Rc;
  UINT32 Blk;

  Out[0] = Out[1] = Out[2] = Out[3] = 0;
  if (Op == 5) {
    mVariant = A;
    return 0;
  }
  if (Op == 7) {
    Rc = UfsBioPublish (Out);
    return Rc;
  }
  Rc = UfsInit ();
  if (Op == 0 || Rc != 0) {
    Out[0] = R (U_HCS);
    Out[1] = (UINT32)(UINTN)mUtrl;
    Out[2] = (UINT32)(UINTN)mUcd;
    Out[3] = (UINT32)(UINTN)mData;
    return Rc;
  }
  ZeroMem (Cdb, sizeof (Cdb));
  if (Op == 1) {
    Cdb[0] = 0x1B;
    Cdb[4] = (UINT8)((A & 0xF) << 4);
    Rc = UfsExec (0xD0, Cdb, 0, 0);
  } else if (Op == 2) {
    Rc = UfsExec ((UINT8)A, Cdb, 0, 0);
  } else if (Op == 3) {
    Cdb[0] = 0x25;
    Rc = UfsExec ((UINT8)A, Cdb, 2, 8);
    if (Rc == 0) {
      Out[0] = (mData[0] << 24) | (mData[1] << 16) | (mData[2] << 8) | mData[3];
      Out[1] = (mData[4] << 24) | (mData[5] << 16) | (mData[6] << 8) | mData[7];
      mBlk   = Out[1];
    }
  } else if (Op == 4) {
    Blk = mBlk;
    if (C == 0) {
      C = 1;
    }
    if (C * Blk > DATA_SIZE) {
      C = DATA_SIZE / Blk;
    }
    Cdb[0] = 0x28;
    Be32 (Cdb + 2, B);
    Cdb[7] = (UINT8)(C >> 8);
    Cdb[8] = (UINT8)C;
    Rc = UfsExec ((UINT8)A, Cdb, 2, C * Blk);
    Out[0] = (UINT32)(UINTN)mData;
    Out[1] = C * Blk;
    Out[2] = mData[0] | (mData[1] << 8) | (mData[2] << 16) | ((UINT32)mData[3] << 24);
  } else if (Op == 6) {
    // bench (read only): A = LUN, B = first block, C = number of blocks; reads 1 MB at a time, times only the transfer
    UINT32 Done = 0;
    UINT32 Sum  = 0;
    UINT64 T0, Cal, Ticks = 0;
    UINT32 I;

    T0 = UNow ();
    gBS->Stall (20000);
    Cal = UNow () - T0;
    Blk = mBlk;
    Cdb[0] = 0x28;
    while (Done < C) {
      UINT32 N = (C - Done > DATA_SIZE / Blk) ? DATA_SIZE / Blk : (C - Done);
      UINT32 *P = (UINT32 *)mData;

      ZeroMem (Cdb, sizeof (Cdb));
      Cdb[0] = 0x28;
      Be32 (Cdb + 2, B + Done);
      Cdb[7] = (UINT8)(N >> 8);
      Cdb[8] = (UINT8)N;
      mXferTicks = 0;
      Rc = UfsExec ((UINT8)A, Cdb, 2, N * Blk);
      Ticks += mXferTicks;
      if (Rc != 0) {
        break;
      }
      for (I = 0; I < N * Blk / 4; I++) {
        Sum = ((Sum << 1) | (Sum >> 31)) ^ P[I];
      }
      Done += N;
    }
    Out[0] = (Cal != 0) ? (UINT32)((Ticks * 20000ULL) / Cal) : 0;   // microseconds spent transferring
    Out[1] = Sum;
    Out[2] = Done;
    Out[3] = (UINT32)Rc;
    return Rc;
  } else {
    return -9;
  }
  Out[3] = gUfsDbg[4];
  Out[2] = (Op == 4) ? gUfsDbg[0] : (Out[2] != 0 ? Out[2] : gUfsDbg[0]);
  if (Op == 4) {
    Out[1] = gUfsDbg[2];
  }
  return Rc;
}
