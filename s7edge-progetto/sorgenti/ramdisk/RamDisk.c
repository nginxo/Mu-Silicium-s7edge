/**
  RAM disk caricato da un file della microSD (o di qualunque volume con SimpleFileSystem: FAT32, exFAT).
  `rd load \PERCORSO.IMG` copia il file in RAM a pezzi da 8 MiB, uno per tick del timer (cosi' adb, il watchdog e lo schermo
  continuano a girare), poi lo espone come EFI_BLOCK_IO (512 byte/blocco, lettura e scrittura in RAM) e lancia ConnectController:
  il firmware trova GPT/MBR, FAT, exFAT dentro l'immagine come su un disco vero. E' la strada per WinPE: bootmgfw.efi + boot.wim
  da un disco in RAM (vault\07-windows.md). La memoria viene da AllocatePages: usa anche la RAM alta (0x880000000) se serve.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/IoLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Protocol/BlockIo.h>
#include <Protocol/DevicePath.h>
#include <Protocol/SimpleFileSystem.h>
#include <Guid/FileInfo.h>
#include <Guid/FileSystemInfo.h>

#define RD_CHUNK   (8u * 1024u * 1024u)
#define RD_CNTFRQ  26000000ULL            // cntfrq_el0 e' vuoto su questo SoC: 26 MHz (device tree del kernel Samsung)

enum { RD_IDLE = 0, RD_LOADING = 1, RD_READY = 2, RD_ERROR = 3 };

STATIC UINT32            mState;
STATIC UINT8             *mBase;
STATIC UINT64            mSize;           // byte del file (multiplo di 512: il resto e' azzerato)
STATIC UINT64            mFileSize;
STATIC UINT64            mDone;
STATIC UINTN             mPages;
STATIC UINT64            mT0, mT1;
STATIC UINT32            mErr;
STATIC EFI_FILE_PROTOCOL *mFile;
STATIC EFI_HANDLE        mHandle;
STATIC UINT32            mDbg[4];                 // diagnostica di rd load: [0] indice volume, [1] FileInfo.Size, [2] FileSize basso, [3] attributi

STATIC EFI_GUID mGuidSfs = EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID;
STATIC EFI_GUID mGuidBio = EFI_BLOCK_IO_PROTOCOL_GUID;
STATIC EFI_GUID mGuidDp  = EFI_DEVICE_PATH_PROTOCOL_GUID;
STATIC EFI_GUID mGuidFi  = EFI_FILE_INFO_ID;
STATIC EFI_GUID mGuidFsi = EFI_FILE_SYSTEM_INFO_ID;

STATIC
UINT64
Cnt (
  VOID
  )
{
  UINT64 V;

  __asm__ volatile ("isb\n\tmrs %0, cntpct_el0" : "=r" (V) :: "memory");
  return V;
}

// ---- Block IO sul buffer in RAM -------------------------------------------------------------------------------------
extern volatile UINT32 gPwBooting;   // Smp.c
STATIC EFI_STATUS EFIAPI BioReset (IN EFI_BLOCK_IO_PROTOCOL *This, IN BOOLEAN Ext)
{
  return EFI_SUCCESS;
}

STATIC EFI_STATUS EFIAPI BioRead (IN EFI_BLOCK_IO_PROTOCOL *This, IN UINT32 MediaId, IN EFI_LBA Lba, IN UINTN Size, OUT VOID *Buf)
{
  if (Buf == NULL || (Size % 512) != 0) {
    return EFI_BAD_BUFFER_SIZE;
  }
  if (mState != RD_READY) {
    return EFI_NO_MEDIA;
  }
  if (Lba * 512 + Size > mSize) {
    return EFI_INVALID_PARAMETER;
  }
  CopyMem (Buf, mBase + Lba * 512, Size);
  if (gPwBooting) {      // traccia per capire fin dove arriva bootmgr
    MmioWrite32 (0x105C0810, (UINT32)Lba & 0x0FFFFFFF);   // INFORM4 = ultimo LBA letto (nibble alto 0 = nessun evento)
    MmioWrite32 (0x10020008, 0xFFFF);                 // carezza al watchdog (il tick puo' non girare dentro bootmgr)
  }
  return EFI_SUCCESS;
}

STATIC EFI_STATUS EFIAPI BioWrite (IN EFI_BLOCK_IO_PROTOCOL *This, IN UINT32 MediaId, IN EFI_LBA Lba, IN UINTN Size, IN VOID *Buf)
{
  if (Buf == NULL || (Size % 512) != 0) {
    return EFI_BAD_BUFFER_SIZE;
  }
  if (mState != RD_READY) {
    return EFI_NO_MEDIA;
  }
  if (Lba * 512 + Size > mSize) {
    return EFI_INVALID_PARAMETER;
  }
  CopyMem (mBase + Lba * 512, Buf, Size);
  if (gPwBooting) {
    MmioWrite32 (0x105C0810, 0x08000000U | ((UINT32)Lba & 0x07FFFFFF));     // bit 27 = scrittura
    MmioWrite32 (0x10020008, 0xFFFF);
  }
  return EFI_SUCCESS;
}

STATIC EFI_STATUS EFIAPI BioFlush (IN EFI_BLOCK_IO_PROTOCOL *This)
{
  return EFI_SUCCESS;
}

STATIC EFI_BLOCK_IO_MEDIA mMedia = { 1, FALSE, TRUE, FALSE, FALSE, FALSE, 512, 8, 0 };
STATIC EFI_BLOCK_IO_PROTOCOL mBio = { EFI_BLOCK_IO_PROTOCOL_REVISION, &mMedia, BioReset, BioRead, BioWrite, BioFlush };

typedef struct {
  VENDOR_DEVICE_PATH       Vendor;
  EFI_DEVICE_PATH_PROTOCOL End;
} RD_DP;

STATIC RD_DP mDp = {
  {
    { HARDWARE_DEVICE_PATH, HW_VENDOR_DP, { sizeof (VENDOR_DEVICE_PATH), 0 } },
    { 0x5d0e41a7, 0x2f1c, 0x4b6a, { 0x8e, 0x33, 0x52, 0x41, 0x4d, 0x44, 0x49, 0x53 } }
  },
  { END_DEVICE_PATH_TYPE, END_ENTIRE_DEVICE_PATH_SUBTYPE, { sizeof (EFI_DEVICE_PATH_PROTOCOL), 0 } }
};

// ---- caricamento ------------------------------------------------------------------------------------------------------
STATIC
VOID
Fail (
  UINT32 Code
  )
{
  mErr   = Code;
  mState = RD_ERROR;
  if (mFile != NULL) {
    mFile->Close (mFile);
    mFile = NULL;
  }
  if (mBase != NULL) {
    gBS->FreePages ((EFI_PHYSICAL_ADDRESS)(UINTN)mBase, mPages);
    mBase = NULL;
  }
}

STATIC
INTN
RdLoad (
  CONST CHAR16 *Name
  )
{
  EFI_HANDLE *H = NULL;
  UINTN      N = 0;
  UINTN      K;
  EFI_STATUS St;
  UINT8      Info[1024];
  UINTN      Sz;
  EFI_PHYSICAL_ADDRESS Addr;

  if (mState == RD_LOADING || mState == RD_READY) {
    return -1;                              // prima `rd free`
  }
  mState = RD_IDLE;
  mErr   = 0;
  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &mGuidSfs, NULL, &N, &H))) {
    return -2;
  }
  St = EFI_NOT_FOUND;
  for (K = 0; K < N && mFile == NULL; K++) {
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Sfs;
    EFI_FILE_PROTOCOL               *Root;

    if (EFI_ERROR (gBS->HandleProtocol (H[K], &mGuidSfs, (VOID **)&Sfs)) || EFI_ERROR (Sfs->OpenVolume (Sfs, &Root))) {
      continue;
    }
    St = Root->Open (Root, &mFile, (CHAR16 *)Name, EFI_FILE_MODE_READ, 0);
    if (EFI_ERROR (St)) {
      mFile = NULL;
    }
    Root->Close (Root);
  }
  gBS->FreePool (H);
  if (mFile == NULL) {
    mErr = (UINT32)St;
    return -3;
  }
  Sz = sizeof (Info);
  if (EFI_ERROR (mFile->GetInfo (mFile, &mGuidFi, &Sz, Info))) {
    Fail (0x10);
    return -4;
  }
  mFileSize = ((EFI_FILE_INFO *)Info)->FileSize;
  mDbg[0] = (UINT32)K;
  mDbg[1] = (UINT32)((EFI_FILE_INFO *)Info)->Size;
  mDbg[2] = (UINT32)mFileSize;
  mDbg[3] = (UINT32)((EFI_FILE_INFO *)Info)->Attribute;
  if (mFileSize < 4096) {
    Fail (0x11);
    return -5;
  }
  mSize  = (mFileSize + 511) & ~511ULL;
  mPages = (UINTN)((mSize + 4095) >> 12);
  St = gBS->AllocatePages (AllocateAnyPages, EfiBootServicesData, mPages, &Addr);
  if (EFI_ERROR (St)) {
    mErr = (UINT32)St;
    Fail ((UINT32)St);
    return -6;
  }
  mBase = (UINT8 *)(UINTN)Addr;
  ZeroMem (mBase + (mSize - 512), 512);       // coda dell'ultimo blocco azzerata
  mDone  = 0;
  mT0    = Cnt ();
  mState = RD_LOADING;
  return 0;
}

STATIC
VOID
RdFinish (
  VOID
  )
{
  EFI_STATUS St;

  mFile->Close (mFile);
  mFile = NULL;
  mT1   = Cnt ();
  mMedia.LastBlock = (mSize / 512) - 1;
  mState = RD_READY;
  mHandle = NULL;
  St = gBS->InstallMultipleProtocolInterfaces (&mHandle, &mGuidBio, &mBio, &mGuidDp, &mDp, NULL);
  if (EFI_ERROR (St)) {
    Fail ((UINT32)St);
    return;
  }
  gBS->ConnectController (mHandle, NULL, NULL, TRUE);   // partizioni + file system dentro l'immagine
}

// Chiamata a ogni tick del timer di debug: un pezzo da 8 MiB per volta.
VOID
RdPoll (
  VOID
  )
{
  UINTN      N;
  EFI_STATUS St;

  if (mState != RD_LOADING) {
    return;
  }
  N = (mFileSize - mDone > RD_CHUNK) ? RD_CHUNK : (UINTN)(mFileSize - mDone);
  St = mFile->Read (mFile, &N, mBase + mDone);
  if (EFI_ERROR (St) || N == 0) {
    Fail (EFI_ERROR (St) ? (UINT32)St : 0x12);
    return;
  }
  mDone += N;
  if (mDone >= mFileSize) {
    RdFinish ();
  }
}

STATIC
VOID
RdFree (
  VOID
  )
{
  if (mState == RD_READY && mHandle != NULL) {
    gBS->DisconnectController (mHandle, NULL, NULL);
    gBS->UninstallMultipleProtocolInterfaces (mHandle, &mGuidBio, &mBio, &mGuidDp, &mDp, NULL);
    mHandle = NULL;
  }
  if (mFile != NULL) {
    mFile->Close (mFile);
    mFile = NULL;
  }
  if (mBase != NULL) {
    gBS->FreePages ((EFI_PHYSICAL_ADDRESS)(UINTN)mBase, mPages);
    mBase = NULL;
  }
  mState = RD_IDLE;
}

STATIC
UINT32
Ck32 (
  UINT32      S,
  CONST UINT8 *D,
  UINTN       N
  )
{
  UINTN I;

  for (I = 0; I + 4 <= N; I += 4) {
    UINT32 W = (UINT32)D[I] | ((UINT32)D[I + 1] << 8) | ((UINT32)D[I + 2] << 16) | ((UINT32)D[I + 3] << 24);

    S = ((S << 1) | (S >> 31)) ^ W;
  }
  if (I < N) {
    UINT32 W = 0;
    UINTN  J;

    for (J = 0; I + J < N; J++) {
      W |= (UINT32)D[I + J] << (8 * J);
    }
    S = ((S << 1) | (S >> 31)) ^ W;
  }
  return S;
}

// Legge per intero \DATA.BIN dal volume con etichetta "RAMTEST" (dentro il RAM disk) e ne da' il checksum.
STATIC
INTN
RdFsTest (
  UINT32 *Out
  )
{
  EFI_HANDLE *H = NULL;
  UINTN      N = 0;
  UINTN      K;
  STATIC UINT8 Buf[65536] __attribute__ ((aligned (64)));
  INTN       Rc = -20;

  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &mGuidSfs, NULL, &N, &H))) {
    return -2;
  }
  for (K = 0; K < N; K++) {
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Sfs;
    EFI_FILE_PROTOCOL               *Root;
    EFI_FILE_PROTOCOL               *F;
    UINT8                           Info[256];
    UINTN                           Sz = sizeof (Info);
    EFI_FILE_SYSTEM_INFO            *Fsi = (EFI_FILE_SYSTEM_INFO *)Info;

    if (EFI_ERROR (gBS->HandleProtocol (H[K], &mGuidSfs, (VOID **)&Sfs)) || EFI_ERROR (Sfs->OpenVolume (Sfs, &Root))) {
      continue;
    }
    if (EFI_ERROR (Root->GetInfo (Root, &mGuidFsi, &Sz, Info)) || Fsi->VolumeLabel[0] != L'R' || Fsi->VolumeLabel[1] != L'A'
        || Fsi->VolumeLabel[2] != L'M' || Fsi->VolumeLabel[3] != L'T')
    {
      Root->Close (Root);
      continue;
    }
    Out[0] = (UINT32)Root->Open (Root, &F, L"\\DATA.BIN", EFI_FILE_MODE_READ, 0);
    if (!EFI_ERROR ((EFI_STATUS)Out[0])) {
      UINT32 Ck = 0;
      UINT64 Tot = 0;
      UINT64 T0  = Cnt ();

      for (;;) {
        UINTN R = sizeof (Buf);

        if (EFI_ERROR (F->Read (F, &R, Buf)) || R == 0) {
          break;
        }
        Ck  = Ck32 (Ck, Buf, R);                 // pezzi da 64 KiB: multipli di 4
        Tot += R;
      }
      Out[1] = (UINT32)Tot;
      Out[2] = Ck;
      Out[3] = (UINT32)(((Cnt () - T0) * 1000) / RD_CNTFRQ);   // ms (inclusa la somma di controllo)
      F->Close (F);
      Rc = 0;
    }
    Root->Close (Root);
    break;
  }
  gBS->FreePool (H);
  return Rc;
}

// Op 0 load NOME | 1 stat | 2 free | 3 ck A=MiB iniziale B=MiB (checksum diretto della RAM) | 4 fs (volume RAMTEST)
// stat: Out = [stato 0 libero 1 carico 2 pronto 3 errore, MiB letti, MiB totali, ms (pronto) o codice errore (errore)]
// Out[3] di load: indirizzo base >> 20 se riuscito
INTN
RdDo (
  UINT32       Op,
  CONST CHAR16 *Name,
  UINT32       A,
  UINT32       B,
  UINT32       *Out
  )
{
  INTN Rc;

  if (Op == 0) {
    Rc = RdLoad (Name);
    Out[0] = mErr;
    Out[1] = (UINT32)(mFileSize >> 20);
    Out[2] = (UINT32)(mFileSize & 0xFFFFF);
    Out[3] = (UINT32)((UINT64)(UINTN)mBase >> 20);
    if (Rc == -5 || Rc == -4) {
      CopyMem (Out, mDbg, sizeof (mDbg));
    }
    return Rc;
  }
  if (Op == 1) {
    Out[0] = mState;
    Out[1] = (UINT32)(mDone >> 20);
    Out[2] = (UINT32)(mFileSize >> 20);
    Out[3] = (mState == RD_ERROR) ? mErr : (mState == RD_READY) ? (UINT32)(((mT1 - mT0) * 1000) / RD_CNTFRQ) : 0;
    return 0;
  }
  if (Op == 2) {
    RdFree ();
    return 0;
  }
  if (Op == 3) {
    UINT64 Off = (UINT64)A << 20;
    UINT64 Len = (UINT64)B << 20;
    UINT64 T0;

    if (mState != RD_READY || Off >= mFileSize) {
      return -30;
    }
    if (Off + Len > mFileSize) {
      Len = mFileSize - Off;
    }
    T0 = Cnt ();
    Out[0] = Ck32 (0, mBase + Off, (UINTN)Len);
    Out[1] = (UINT32)(Len >> 20);
    Out[2] = (UINT32)(((Cnt () - T0) * 1000) / RD_CNTFRQ);
    Out[3] = (UINT32)(((UINT64)(UINTN)mBase + Off) >> 20);
    return 0;
  }
  if (Op == 4) {
    return RdFsTest (Out);
  }
  return -9;
}
