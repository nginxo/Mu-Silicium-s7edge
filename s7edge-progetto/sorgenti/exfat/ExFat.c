/**
  Driver exFAT SOLA LETTURA per il firmware UEFI (Driver Binding su EFI_DISK_IO_PROTOCOL -> EFI_SIMPLE_FILE_SYSTEM_PROTOCOL).
  Serve a leggere dalla microSD file oltre i 4 GB (install.wim di Windows), che FAT32 non puo' contenere.
  La logica del formato sta in ExFatCore.h (provata su PC contro immagini mkfs.exfat); qui c'e' solo il collegamento a UEFI.
  Scrittura, creazione, cancellazione, rinomina: rifiutate con EFI_WRITE_PROTECTED.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Protocol/BlockIo.h>
#include <Protocol/DiskIo.h>
#include <Protocol/DriverBinding.h>
#include <Protocol/SimpleFileSystem.h>
#include <Guid/FileInfo.h>
#include <Guid/FileSystemInfo.h>
#include <Guid/FileSystemVolumeLabelInfo.h>

#include "ExFatCore.h"

#define EXF_PATH_MAX   500
#define EXF_IO_CHUNK   (1024u * 1024u)

typedef struct {
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  Sfs;          // PRIMO campo: il puntatore al protocollo e' anche il puntatore all'istanza
  EFI_DISK_IO_PROTOCOL             *Dio;
  EFI_BLOCK_IO_PROTOCOL            *Bio;
  UINT32                           MediaId;
  UINTN                            OpenFiles;
  EXF_VOL                          Vol;
} EXF_INST;

typedef struct {
  EFI_FILE_PROTOCOL  Fp;                          // PRIMO campo
  EXF_INST           *Inst;
  EXF_NODE           Node;
  UINT64             Pos;                         // file: posizione in byte; directory: offset della prossima voce
  CHAR16             Path[EXF_PATH_MAX + 1];      // percorso normalizzato "\a\b" (radice = "")
} EXF_FILE;

STATIC EFI_GUID mGuidDio  = EFI_DISK_IO_PROTOCOL_GUID;
STATIC EFI_GUID mGuidBio  = EFI_BLOCK_IO_PROTOCOL_GUID;
STATIC EFI_GUID mGuidSfs  = EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID;
STATIC EFI_GUID mGuidDb   = EFI_DRIVER_BINDING_PROTOCOL_GUID;
STATIC EFI_GUID mGuidFi   = EFI_FILE_INFO_ID;
STATIC EFI_GUID mGuidFsi  = EFI_FILE_SYSTEM_INFO_ID;
STATIC EFI_GUID mGuidVl   = EFI_FILE_SYSTEM_VOLUME_LABEL_ID;

// ---- callback del nucleo ------------------------------------------------------------------------------------------
STATIC
INTN
ExfIoRead (
  VOID   *Ctx,
  UINT64 Off,
  UINTN  Len,
  VOID   *Buf
  )
{
  EXF_INST *I = (EXF_INST *)Ctx;
  UINT8    *B = (UINT8 *)Buf;

  while (Len != 0) {
    UINTN N = (Len > EXF_IO_CHUNK) ? EXF_IO_CHUNK : Len;

    if (EFI_ERROR (I->Dio->ReadDisk (I->Dio, I->MediaId, Off, N, B))) {
      return -1;
    }
    Off += N;
    B   += N;
    Len -= N;
  }
  return 0;
}

STATIC
VOID *
ExfAlloc (
  UINTN Size
  )
{
  VOID *P = NULL;

  if (EFI_ERROR (gBS->AllocatePool (EfiBootServicesData, Size, &P))) {
    return NULL;
  }
  return P;
}

STATIC
VOID
ExfFree (
  VOID *P
  )
{
  gBS->FreePool (P);
}

STATIC
VOID
DosToEfi (
  UINT32   D,
  UINT8    Ms10,
  EFI_TIME *T
  )
{
  ZeroMem (T, sizeof (*T));
  T->Year       = (UINT16)(1980 + ((D >> 25) & 0x7F));
  T->Month      = (UINT8)((D >> 21) & 0xF);
  T->Day        = (UINT8)((D >> 16) & 0x1F);
  T->Hour       = (UINT8)((D >> 11) & 0x1F);
  T->Minute     = (UINT8)((D >> 5) & 0x3F);
  T->Second     = (UINT8)(((D & 0x1F) * 2) + (Ms10 >= 100 ? 1 : 0));
  T->Nanosecond = (UINT32)(Ms10 % 100) * 10000000;
  T->TimeZone   = EFI_UNSPECIFIED_TIMEZONE;
  if (T->Month < 1 || T->Month > 12) {
    T->Month = 1;
  }
  if (T->Day < 1) {
    T->Day = 1;
  }
  if (T->Second > 59) {
    T->Second = 59;
  }
}

STATIC
UINTN
Len16 (
  CONST CHAR16 *S
  )
{
  UINTN N = 0;

  while (S[N] != 0) {
    N++;
  }
  return N;
}

STATIC
VOID
FillFileInfo (
  EXF_INST      *I,
  CONST EXF_NODE *N,
  EFI_FILE_INFO *Fi
  )
{
  UINTN NameLen = Len16 (N->Name);

  Fi->Size         = SIZE_OF_EFI_FILE_INFO + (NameLen + 1) * sizeof (CHAR16);
  Fi->FileSize     = N->Len;
  Fi->PhysicalSize = (N->Len + I->Vol.ClBytes - 1) / I->Vol.ClBytes * I->Vol.ClBytes;
  DosToEfi (N->Ctime, N->CMs, &Fi->CreateTime);
  DosToEfi (N->Atime, 0, &Fi->LastAccessTime);
  DosToEfi (N->Mtime, N->MMs, &Fi->ModificationTime);
  Fi->Attribute    = (UINT64)(N->Attr & 0x37);
  CopyMem (Fi->FileName, N->Name, (NameLen + 1) * sizeof (CHAR16));
}

// ---- EFI_FILE_PROTOCOL ------------------------------------------------------------------------------------------------
STATIC EFI_STATUS EFIAPI FileOpen (EFI_FILE_PROTOCOL *This, EFI_FILE_PROTOCOL **New, CHAR16 *Name, UINT64 Mode, UINT64 Attr);
STATIC EFI_STATUS EFIAPI FileClose (EFI_FILE_PROTOCOL *This);
STATIC EFI_STATUS EFIAPI FileDelete (EFI_FILE_PROTOCOL *This);
STATIC EFI_STATUS EFIAPI FileRead (EFI_FILE_PROTOCOL *This, UINTN *Size, VOID *Buf);
STATIC EFI_STATUS EFIAPI FileWrite (EFI_FILE_PROTOCOL *This, UINTN *Size, VOID *Buf);
STATIC EFI_STATUS EFIAPI FileGetPos (EFI_FILE_PROTOCOL *This, UINT64 *Pos);
STATIC EFI_STATUS EFIAPI FileSetPos (EFI_FILE_PROTOCOL *This, UINT64 Pos);
STATIC EFI_STATUS EFIAPI FileGetInfo (EFI_FILE_PROTOCOL *This, EFI_GUID *Type, UINTN *Size, VOID *Buf);
STATIC EFI_STATUS EFIAPI FileSetInfo (EFI_FILE_PROTOCOL *This, EFI_GUID *Type, UINTN Size, VOID *Buf);
STATIC EFI_STATUS EFIAPI FileFlush (EFI_FILE_PROTOCOL *This);

STATIC
EXF_FILE *
NewFile (
  EXF_INST       *I,
  CONST EXF_NODE *Node,
  CONST CHAR16   *Path
  )
{
  EXF_FILE *F = (EXF_FILE *)ExfAlloc (sizeof (EXF_FILE));
  UINTN    N;

  if (F == NULL) {
    return NULL;
  }
  ZeroMem (F, sizeof (*F));
  F->Fp.Revision    = EFI_FILE_PROTOCOL_REVISION;
  F->Fp.Open        = FileOpen;
  F->Fp.Close       = FileClose;
  F->Fp.Delete      = FileDelete;
  F->Fp.Read        = FileRead;
  F->Fp.Write       = FileWrite;
  F->Fp.GetPosition = FileGetPos;
  F->Fp.SetPosition = FileSetPos;
  F->Fp.GetInfo     = FileGetInfo;
  F->Fp.SetInfo     = FileSetInfo;
  F->Fp.Flush       = FileFlush;
  F->Inst = I;
  CopyMem (&F->Node, Node, sizeof (EXF_NODE));
  F->Node.CurCl  = 0;
  F->Node.CurIdx = 0;
  N = Len16 (Path);
  CopyMem (F->Path, Path, (N + 1) * sizeof (CHAR16));
  I->OpenFiles++;
  return F;
}

STATIC
EFI_STATUS
EFIAPI
FileOpen (
  EFI_FILE_PROTOCOL  *This,
  EFI_FILE_PROTOCOL  **New,
  CHAR16             *Name,
  UINT64             Mode,
  UINT64             Attr
  )
{
  EXF_FILE *F = (EXF_FILE *)This;
  EXF_INST *I = F->Inst;
  CHAR16   Path[EXF_PATH_MAX + 1];
  UINTN    PLen = 0;
  UINTN    K = 0;
  EXF_NODE Cur;
  EXF_NODE Tmp;
  UINTN    Pos;
  EXF_FILE *NF;

  if (Name == NULL || New == NULL) {
    return EFI_INVALID_PARAMETER;
  }
  if ((Mode & (EFI_FILE_MODE_WRITE | EFI_FILE_MODE_CREATE)) != 0) {
    return EFI_WRITE_PROTECTED;
  }
  // percorso assoluto normalizzato: parte dal percorso del file aperto, a meno che Name cominci con '\'
  if (Name[0] != L'\\' && Name[0] != L'/') {
    PLen = Len16 (F->Path);
    CopyMem (Path, F->Path, (PLen + 1) * sizeof (CHAR16));
  }
  Path[PLen] = 0;
  while (Name[K] != 0) {
    UINTN S;
    UINTN E;

    while (Name[K] == L'\\' || Name[K] == L'/') {
      K++;
    }
    if (Name[K] == 0) {
      break;
    }
    S = K;
    while (Name[K] != 0 && Name[K] != L'\\' && Name[K] != L'/') {
      K++;
    }
    E = K;
    if (E - S == 1 && Name[S] == L'.') {
      continue;
    }
    if (E - S == 2 && Name[S] == L'.' && Name[S + 1] == L'.') {
      while (PLen > 0 && Path[PLen - 1] != L'\\') {
        PLen--;
      }
      if (PLen > 0) {
        PLen--;                 // toglie anche il '\'
      }
      Path[PLen] = 0;
      continue;
    }
    if (PLen + 1 + (E - S) > EXF_PATH_MAX) {
      return EFI_INVALID_PARAMETER;
    }
    Path[PLen++] = L'\\';
    CopyMem (&Path[PLen], &Name[S], (E - S) * sizeof (CHAR16));
    PLen += E - S;
    Path[PLen] = 0;
  }

  // cammina dalla radice
  CopyMem (&Cur, &I->Vol.Root, sizeof (EXF_NODE));
  Pos = 0;
  while (Path[Pos] != 0) {
    UINTN S = Pos + 1;
    UINTN E = S;
    INTN  R;

    while (Path[E] != 0 && Path[E] != L'\\') {
      E++;
    }
    if (!Cur.IsDir) {
      return EFI_NOT_FOUND;
    }
    R = ExfLookup (&I->Vol, &Cur, &Path[S], E - S, &Tmp);
    if (R > 0) {
      return EFI_NOT_FOUND;
    }
    if (R < 0) {
      return EFI_DEVICE_ERROR;
    }
    CopyMem (&Cur, &Tmp, sizeof (EXF_NODE));
    Pos = E;
  }
  NF = NewFile (I, &Cur, Path);
  if (NF == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }
  *New = &NF->Fp;
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
FileClose (
  EFI_FILE_PROTOCOL *This
  )
{
  EXF_FILE *F = (EXF_FILE *)This;

  if (F->Inst->OpenFiles > 0) {
    F->Inst->OpenFiles--;
  }
  ExfFree (F);
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
FileDelete (
  EFI_FILE_PROTOCOL *This
  )
{
  FileClose (This);
  return EFI_WARN_DELETE_FAILURE;
}

STATIC
EFI_STATUS
EFIAPI
FileRead (
  EFI_FILE_PROTOCOL *This,
  UINTN             *Size,
  VOID              *Buf
  )
{
  EXF_FILE *F = (EXF_FILE *)This;
  EXF_INST *I = F->Inst;

  if (F->Node.IsDir) {
    EXF_NODE      Tmp;
    UINT64        P = F->Pos;
    INTN          R;
    UINTN         Need;
    EFI_FILE_INFO *Fi = (EFI_FILE_INFO *)Buf;

    R = ExfDirNext (&I->Vol, &F->Node, &P, &Tmp);
    if (R == 1) {
      *Size = 0;
      return EFI_SUCCESS;
    }
    if (R < 0) {
      return EFI_DEVICE_ERROR;
    }
    Need = SIZE_OF_EFI_FILE_INFO + (Len16 (Tmp.Name) + 1) * sizeof (CHAR16);
    if (*Size < Need || Buf == NULL) {
      *Size = Need;
      return EFI_BUFFER_TOO_SMALL;
    }
    FillFileInfo (I, &Tmp, Fi);
    *Size  = Need;
    F->Pos = P;
    return EFI_SUCCESS;
  }
  {
    UINTN Got = 0;
    INTN  R;

    if (F->Pos >= F->Node.Len) {
      *Size = 0;
      return EFI_SUCCESS;
    }
    R = ExfReadAt (&I->Vol, &F->Node, F->Pos, *Size, Buf, &Got);
    if (R != 0) {
      return EFI_DEVICE_ERROR;
    }
    F->Pos += Got;
    *Size   = Got;
    return EFI_SUCCESS;
  }
}

STATIC
EFI_STATUS
EFIAPI
FileWrite (
  EFI_FILE_PROTOCOL *This,
  UINTN             *Size,
  VOID              *Buf
  )
{
  return EFI_WRITE_PROTECTED;
}

STATIC
EFI_STATUS
EFIAPI
FileGetPos (
  EFI_FILE_PROTOCOL *This,
  UINT64            *Pos
  )
{
  EXF_FILE *F = (EXF_FILE *)This;

  if (F->Node.IsDir) {
    return EFI_UNSUPPORTED;
  }
  *Pos = F->Pos;
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
FileSetPos (
  EFI_FILE_PROTOCOL *This,
  UINT64            Pos
  )
{
  EXF_FILE *F = (EXF_FILE *)This;

  if (F->Node.IsDir) {
    if (Pos != 0) {
      return EFI_UNSUPPORTED;
    }
    F->Pos = 0;
    return EFI_SUCCESS;
  }
  F->Pos = (Pos == 0xFFFFFFFFFFFFFFFFULL) ? F->Node.Len : Pos;
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
FileGetInfo (
  EFI_FILE_PROTOCOL *This,
  EFI_GUID          *Type,
  UINTN             *Size,
  VOID              *Buf
  )
{
  EXF_FILE *F = (EXF_FILE *)This;
  EXF_INST *I = F->Inst;
  EXF_VOL  *V = &I->Vol;
  UINTN    Need;

  if (CompareGuid (Type, &mGuidFi)) {
    Need = SIZE_OF_EFI_FILE_INFO + (Len16 (F->Node.Name) + 1) * sizeof (CHAR16);
    if (*Size < Need || Buf == NULL) {
      *Size = Need;
      return EFI_BUFFER_TOO_SMALL;
    }
    FillFileInfo (I, &F->Node, (EFI_FILE_INFO *)Buf);
    *Size = Need;
    return EFI_SUCCESS;
  }
  if (CompareGuid (Type, &mGuidFsi)) {
    EFI_FILE_SYSTEM_INFO *Fs = (EFI_FILE_SYSTEM_INFO *)Buf;

    Need = SIZE_OF_EFI_FILE_SYSTEM_INFO + (V->LabelLen + 1) * sizeof (CHAR16);
    if (*Size < Need || Buf == NULL) {
      *Size = Need;
      return EFI_BUFFER_TOO_SMALL;
    }
    Fs->Size       = Need;
    Fs->ReadOnly   = TRUE;
    Fs->VolumeSize = V->VolBytes;
    Fs->FreeSpace  = 0;                       // la bitmap non viene letta: spazio libero sconosciuto
    Fs->BlockSize  = V->ClBytes;
    CopyMem (Fs->VolumeLabel, V->Label, (V->LabelLen + 1) * sizeof (CHAR16));
    *Size = Need;
    return EFI_SUCCESS;
  }
  if (CompareGuid (Type, &mGuidVl)) {
    EFI_FILE_SYSTEM_VOLUME_LABEL *Vl = (EFI_FILE_SYSTEM_VOLUME_LABEL *)Buf;

    Need = SIZE_OF_EFI_FILE_SYSTEM_VOLUME_LABEL + (V->LabelLen + 1) * sizeof (CHAR16);
    if (*Size < Need || Buf == NULL) {
      *Size = Need;
      return EFI_BUFFER_TOO_SMALL;
    }
    CopyMem (Vl->VolumeLabel, V->Label, (V->LabelLen + 1) * sizeof (CHAR16));
    *Size = Need;
    return EFI_SUCCESS;
  }
  return EFI_UNSUPPORTED;
}

STATIC
EFI_STATUS
EFIAPI
FileSetInfo (
  EFI_FILE_PROTOCOL *This,
  EFI_GUID          *Type,
  UINTN             Size,
  VOID              *Buf
  )
{
  return EFI_WRITE_PROTECTED;
}

STATIC
EFI_STATUS
EFIAPI
FileFlush (
  EFI_FILE_PROTOCOL *This
  )
{
  return EFI_SUCCESS;
}

// ---- EFI_SIMPLE_FILE_SYSTEM_PROTOCOL ------------------------------------------------------------------------------
STATIC
EFI_STATUS
EFIAPI
SfsOpenVolume (
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *This,
  EFI_FILE_PROTOCOL               **Root
  )
{
  EXF_INST *I = (EXF_INST *)This;
  EXF_FILE *F;

  F = NewFile (I, &I->Vol.Root, L"");
  if (F == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }
  *Root = &F->Fp;
  return EFI_SUCCESS;
}

// ---- Driver Binding ---------------------------------------------------------------------------------------------------------
STATIC
EFI_STATUS
EFIAPI
DbSupported (
  EFI_DRIVER_BINDING_PROTOCOL *This,
  EFI_HANDLE                  Controller,
  EFI_DEVICE_PATH_PROTOCOL    *Remaining
  )
{
  EFI_DISK_IO_PROTOCOL  *Dio = NULL;
  EFI_BLOCK_IO_PROTOCOL *Bio = NULL;
  EFI_STATUS            St;
  EFI_STATUS            Res;
  UINT8                 Sec[512] __attribute__ ((aligned (64)));

  St = gBS->OpenProtocol (Controller, &mGuidDio, (VOID **)&Dio, This->DriverBindingHandle, Controller, EFI_OPEN_PROTOCOL_BY_DRIVER);
  if (EFI_ERROR (St)) {
    return St;                                  // EFI_ALREADY_STARTED passa cosi' com'e'
  }
  Res = EFI_UNSUPPORTED;
  if (!EFI_ERROR (gBS->OpenProtocol (Controller, &mGuidBio, (VOID **)&Bio, This->DriverBindingHandle, Controller, EFI_OPEN_PROTOCOL_GET_PROTOCOL))
      && Bio->Media != NULL && Bio->Media->MediaPresent && Bio->Media->BlockSize == 512)
  {
    if (!EFI_ERROR (Dio->ReadDisk (Dio, Bio->Media->MediaId, 0, 512, Sec)) && ExfProbe (Sec) == 0) {
      Res = EFI_SUCCESS;
    }
  }
  gBS->CloseProtocol (Controller, &mGuidDio, This->DriverBindingHandle, Controller);
  return Res;
}

STATIC
EFI_STATUS
EFIAPI
DbStart (
  EFI_DRIVER_BINDING_PROTOCOL *This,
  EFI_HANDLE                  Controller,
  EFI_DEVICE_PATH_PROTOCOL    *Remaining
  )
{
  EFI_DISK_IO_PROTOCOL  *Dio = NULL;
  EFI_BLOCK_IO_PROTOCOL *Bio = NULL;
  EXF_INST              *I = NULL;
  EFI_STATUS            St;
  INTN                  R;

  St = gBS->OpenProtocol (Controller, &mGuidDio, (VOID **)&Dio, This->DriverBindingHandle, Controller, EFI_OPEN_PROTOCOL_BY_DRIVER);
  if (EFI_ERROR (St)) {
    return St;
  }
  St = gBS->OpenProtocol (Controller, &mGuidBio, (VOID **)&Bio, This->DriverBindingHandle, Controller, EFI_OPEN_PROTOCOL_GET_PROTOCOL);
  if (EFI_ERROR (St)) {
    goto Fail;
  }
  I = (EXF_INST *)ExfAlloc (sizeof (EXF_INST));
  if (I == NULL) {
    St = EFI_OUT_OF_RESOURCES;
    goto Fail;
  }
  ZeroMem (I, sizeof (*I));
  I->Dio     = Dio;
  I->Bio     = Bio;
  I->MediaId = Bio->Media->MediaId;
  I->Vol.Read  = ExfIoRead;
  I->Vol.Alloc = ExfAlloc;
  I->Vol.Free  = ExfFree;
  I->Vol.Ctx   = I;
  R = ExfMount (&I->Vol);
  if (R != 0) {
    St = EFI_UNSUPPORTED;
    goto Fail;
  }
  I->Sfs.Revision   = EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_REVISION;
  I->Sfs.OpenVolume = SfsOpenVolume;
  St = gBS->InstallMultipleProtocolInterfaces (&Controller, &mGuidSfs, &I->Sfs, NULL);
  if (EFI_ERROR (St)) {
    ExfUnmount (&I->Vol);
    goto Fail;
  }
  return EFI_SUCCESS;

Fail:
  if (I != NULL) {
    ExfFree (I);
  }
  gBS->CloseProtocol (Controller, &mGuidDio, This->DriverBindingHandle, Controller);
  return St;
}

STATIC
EFI_STATUS
EFIAPI
DbStop (
  EFI_DRIVER_BINDING_PROTOCOL *This,
  EFI_HANDLE                  Controller,
  UINTN                       NumChildren,
  EFI_HANDLE                  *Children
  )
{
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Sfs = NULL;
  EXF_INST                        *I;
  EFI_STATUS                      St;

  St = gBS->OpenProtocol (Controller, &mGuidSfs, (VOID **)&Sfs, This->DriverBindingHandle, Controller, EFI_OPEN_PROTOCOL_GET_PROTOCOL);
  if (EFI_ERROR (St)) {
    return St;
  }
  I = (EXF_INST *)Sfs;
  if (I->OpenFiles != 0) {
    return EFI_DEVICE_ERROR;                     // file ancora aperti: non si smonta
  }
  St = gBS->UninstallMultipleProtocolInterfaces (Controller, &mGuidSfs, &I->Sfs, NULL);
  if (EFI_ERROR (St)) {
    return St;
  }
  ExfUnmount (&I->Vol);
  ExfFree (I);
  gBS->CloseProtocol (Controller, &mGuidDio, This->DriverBindingHandle, Controller);
  return EFI_SUCCESS;
}

STATIC EFI_DRIVER_BINDING_PROTOCOL mBinding = {
  DbSupported,
  DbStart,
  DbStop,
  0x10,
  NULL,
  NULL
};

// Registra il driver. Va chiamata una volta dall'entry point; le partizioni exFAT presenti (o che compariranno)
// vengono agganciate da ConnectController (es. `sd connect`).
EFI_STATUS
ExFatDriverInit (
  EFI_HANDLE ImageHandle
  )
{
  EFI_HANDLE H = NULL;

  mBinding.ImageHandle         = ImageHandle;
  mBinding.DriverBindingHandle = NULL;
  if (EFI_ERROR (gBS->InstallMultipleProtocolInterfaces (&H, &mGuidDb, &mBinding, NULL))) {
    return EFI_DEVICE_ERROR;
  }
  mBinding.DriverBindingHandle = H;
  return EFI_SUCCESS;
}

// ---- prova dal firmware (`adb shell sd xt A B`) ---------------------------------------------------------------------------
// Cerca il volume exFAT con etichetta "EXFTEST" tra le SimpleFileSystem e legge file noti.
// Op 0: Out = [stato apertura \HELLO.TXT (maiuscolo: prova senza distinzione), dimensione, checksum, voci nella radice]
// Op 1: Out = [stato, dimensione di \BIG.BIN in MiB, checksum di 1 MiB letto a B MiB, byte letti]   (file > 4 GiB: offset a 64 bit)
// Op 2: Out = [stato, dimensione (32 bit bassi), checksum dell'intero file, byte letti]  file: B=0 \DIR1\SOTTO\PROFONDO.BIN, B=1 nome greco/giapponese, B=2 \GRANDE.BIN
STATIC
UINT32
Ck32 (
  UINT32      S,
  CONST UINT8 *D,
  UINTN       N
  )
{
  UINTN I;

  for (I = 0; I < N; I += 4) {
    UINT32 W = 0;
    UINTN  J;

    for (J = 0; J < 4 && I + J < N; J++) {
      W |= (UINT32)D[I + J] << (8 * J);
    }
    S = ((S << 1) | (S >> 31)) ^ W;
  }
  return S;
}

STATIC
EFI_FILE_PROTOCOL *
FindTestRoot (
  VOID
  )
{
  EFI_HANDLE *H = NULL;
  UINTN      Cnt = 0;
  UINTN      K;
  EFI_FILE_PROTOCOL *Found = NULL;

  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &mGuidSfs, NULL, &Cnt, &H))) {
    return NULL;
  }
  for (K = 0; K < Cnt && Found == NULL; K++) {
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Sfs;
    EFI_FILE_PROTOCOL               *R0;
    UINT8                           Info[256];
    UINTN                           Sz = sizeof (Info);
    EFI_FILE_SYSTEM_INFO            *Fsi = (EFI_FILE_SYSTEM_INFO *)Info;

    if (EFI_ERROR (gBS->HandleProtocol (H[K], &mGuidSfs, (VOID **)&Sfs)) || EFI_ERROR (Sfs->OpenVolume (Sfs, &R0))) {
      continue;
    }
    if (!EFI_ERROR (R0->GetInfo (R0, &mGuidFsi, &Sz, Info))
        && Fsi->VolumeLabel[0] == L'E' && Fsi->VolumeLabel[1] == L'X' && Fsi->VolumeLabel[2] == L'F' && Fsi->VolumeLabel[3] == L'T')
    {
      Found = R0;
    } else {
      R0->Close (R0);
    }
  }
  gBS->FreePool (H);
  return Found;
}

INTN
ExFatSelfTest (
  UINT32 Op,
  UINT32 A,
  UINT32 *Out
  )
{
  EFI_FILE_PROTOCOL *Root = FindTestRoot ();
  EFI_FILE_PROTOCOL *F = NULL;
  EFI_STATUS        St;
  STATIC UINT8      Buf[65536] __attribute__ ((aligned (64)));
  UINT8             Info[600];
  UINTN             Sz;

  if (Root == NULL) {
    return -80;
  }
  if (Op == 0) {
    UINTN N = 0;
    UINT32 Entries = 0;

    St = Root->Open (Root, &F, L"\\HELLO.TXT", EFI_FILE_MODE_READ, 0);
    Out[0] = (UINT32)St;
    if (!EFI_ERROR (St)) {
      Sz = sizeof (Info);
      if (!EFI_ERROR (F->GetInfo (F, &mGuidFi, &Sz, Info))) {
        Out[1] = (UINT32)((EFI_FILE_INFO *)Info)->FileSize;
      }
      N = sizeof (Buf);
      if (!EFI_ERROR (F->Read (F, &N, Buf))) {
        Out[2] = Ck32 (0, Buf, N);
      }
      F->Close (F);
    }
    for (;;) {
      Sz = sizeof (Info);
      if (EFI_ERROR (Root->Read (Root, &Sz, Info)) || Sz == 0) {
        break;
      }
      Entries++;
    }
    Out[3] = Entries;
  } else if (Op == 1) {
    UINT64 Off = (UINT64)A << 20;
    UINT32 Ck  = 0;
    UINTN  Tot = 0;

    St = Root->Open (Root, &F, L"\\BIG.BIN", EFI_FILE_MODE_READ, 0);
    Out[0] = (UINT32)St;
    if (!EFI_ERROR (St)) {
      Sz = sizeof (Info);
      if (!EFI_ERROR (F->GetInfo (F, &mGuidFi, &Sz, Info))) {
        Out[1] = (UINT32)(((EFI_FILE_INFO *)Info)->FileSize >> 20);
      }
      F->SetPosition (F, Off);
      while (Tot < (1u << 20)) {
        UINTN N = sizeof (Buf);

        if (EFI_ERROR (F->Read (F, &N, Buf)) || N == 0) {
          break;
        }
        Ck  = Ck32 (Ck, Buf, N);
        Tot += N;
      }
      Out[2] = Ck;
      Out[3] = (UINT32)Tot;
      F->Close (F);
    }
  } else if (Op == 2) {
    STATIC CHAR16 Greco[] = { L'\\', L'D', L'i', L'r', L'1', L'\\', 0x0391, 0x0392, 0x0393, L'-', L'g', L'r', L'e', L'c', L'o', L'-', 0x65E5, 0x672C, 0x8A9E, L'.', L't', L'x', L't', 0 };
    CHAR16 *Name = (A == 0) ? L"\\dir1\\sotto\\ancora\\PROFONDO.BIN" : (A == 1) ? Greco : L"\\GRANDE.BIN";
    UINT32 Ck = 0;
    UINTN  Tot = 0;

    St = Root->Open (Root, &F, Name, EFI_FILE_MODE_READ, 0);
    Out[0] = (UINT32)St;
    if (!EFI_ERROR (St)) {
      Sz = sizeof (Info);
      if (!EFI_ERROR (F->GetInfo (F, &mGuidFi, &Sz, Info))) {
        Out[1] = (UINT32)((EFI_FILE_INFO *)Info)->FileSize;
      }
      for (;;) {
        UINTN N = sizeof (Buf) - 4;       // pezzi multipli di 4: il checksum a parole resta allineato

        if (EFI_ERROR (F->Read (F, &N, Buf)) || N == 0) {
          break;
        }
        Ck  = Ck32 (Ck, Buf, N);
        Tot += N;
      }
      Out[2] = Ck;
      Out[3] = (UINT32)Tot;
      F->Close (F);
    }
  } else {
    Root->Close (Root);
    return -9;
  }
  Root->Close (Root);
  return 0;
}
