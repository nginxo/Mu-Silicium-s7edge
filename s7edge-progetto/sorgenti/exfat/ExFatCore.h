// ExFatCore.h - nucleo exFAT SOLA LETTURA, C puro (nessuna dipendenza da UEFI oltre ai tipi base).
// Usato dal firmware (ExFat.c) e dal test su PC (strumenti\exfat\host_test.c): stesso codice, due ambienti.
// Chi lo include deve prima definire UINT8/16/32/64, UINTN, INTN, CHAR16, VOID, BOOLEAN, CopyMem(), SetMem().
//
// Formato (Microsoft exFAT): settore 0 = VBR "EXFAT   "; FAT a FatOff; heap dei cluster a HeapOff (cluster 2 = primo);
// directory = sequenze di voci da 32 byte: 0x85 file, 0xC0 stream (flag bit1 = NoFatChain: cluster contigui, la FAT non si legge),
// 0xC1 nome (15 caratteri UTF-16), nella radice anche 0x83 etichetta e 0x82 tabella maiuscole.
#ifndef EXFAT_CORE_H
#define EXFAT_CORE_H

#define EXF_MAX_NAME   255
#define EXF_MAX_RUN    (4u * 1024u * 1024u)   // una sola lettura copre al massimo 4 MiB contigui

typedef INTN   (*EXF_READ_FN)  (VOID *Ctx, UINT64 Off, UINTN Len, VOID *Buf);   // 0 = ok; Off/Len in byte dall'inizio del volume
typedef VOID * (*EXF_ALLOC_FN) (UINTN Size);
typedef VOID   (*EXF_FREE_FN)  (VOID *P);

typedef struct {
  UINT32  First;            // primo cluster (0 = vuoto)
  UINT64  Len;              // DataLength
  UINT64  Valid;            // ValidDataLength (oltre: zeri)
  UINT8   NoChain;          // cluster contigui
  UINT8   IsDir;
  UINT16  Attr;             // bit exFAT = bit EFI (1 sola lettura, 2 nascosto, 4 sistema, 0x10 directory, 0x20 archivio)
  UINT32  Ctime, Mtime, Atime;   // timestamp DOS grezzi
  UINT8   CMs, MMs;         // incrementi da 10 ms
  UINT32  CurIdx, CurCl;    // cursore di lettura sulla catena FAT (CurCl = 0: non valido)
  CHAR16  Name[EXF_MAX_NAME + 1];
} EXF_NODE;

typedef struct {
  EXF_READ_FN   Read;
  EXF_ALLOC_FN  Alloc;
  EXF_FREE_FN   Free;
  VOID          *Ctx;
  UINT32        SecShift, ClShift, SecBytes, ClBytes;
  UINT64        FatOff, HeapOff, VolBytes;
  UINT32        FatSecs, ClCount, RootCl, Serial;
  CHAR16        Label[12];
  UINTN         LabelLen;
  UINT16        *Up;                 // tabella maiuscole (65536 voci)
  UINT8         *FatBuf;             // cache FAT: 4096 byte
  UINT64        FatBufOff;
  UINT8         *DBuf;               // cache directory: un cluster
  UINT32        DFirst;
  UINT64        DOff;
  UINT8         DValid;
  EXF_NODE      Root;
} EXF_VOL;

#define EXF_LE16(p)  ((UINT16)((p)[0] | ((p)[1] << 8)))
#define EXF_LE32(p)  ((UINT32)((p)[0] | ((p)[1] << 8) | ((p)[2] << 16) | ((UINT32)(p)[3] << 24)))
#define EXF_LE64(p)  ((UINT64)EXF_LE32 (p) | ((UINT64)EXF_LE32 ((p) + 4) << 32))

// ---- FAT -------------------------------------------------------------------------------------------------------
static INTN
ExfFatGet (EXF_VOL *V, UINT32 Cl, UINT32 *Val)
{
  UINT64 Off, Chunk;

  if (Cl < 2 || Cl >= V->ClCount + 2) {
    return -3;
  }
  Off   = V->FatOff + (UINT64)Cl * 4;
  Chunk = Off & ~(UINT64)4095;
  if (V->FatBufOff != Chunk) {
    if (V->Read (V->Ctx, Chunk, 4096, V->FatBuf) != 0) {
      V->FatBufOff = ~(UINT64)0;
      return -1;
    }
    V->FatBufOff = Chunk;
  }
  *Val = EXF_LE32 (V->FatBuf + (Off - Chunk));
  return 0;
}

// ---- lettura dati di un file/directory ----------------------------------------------------------------------------
// Legge fino a Len byte da Pos. *Got = byte letti (meno di Len solo a fine file). Ritorna 0 = ok.
static INTN
ExfReadAt (EXF_VOL *V, EXF_NODE *N, UINT64 Pos, UINTN Len, VOID *Buf, UINTN *Got)
{
  UINT8  *B = (UINT8 *)Buf;
  UINTN  Done = 0;

  *Got = 0;
  if (Pos >= N->Len || N->First < 2) {
    return 0;
  }
  if ((UINT64)Len > N->Len - Pos) {
    Len = (UINTN)(N->Len - Pos);
  }
  while (Done < Len) {
    UINT64 P     = Pos + Done;
    UINT32 Idx   = (UINT32)(P / V->ClBytes);
    UINT32 InCl  = (UINT32)(P % V->ClBytes);
    UINT32 Cl, LastCl;
    UINTN  Want  = Len - Done;
    UINTN  Avail = (UINTN)V->ClBytes - InCl;
    UINTN  Take;

    if (N->NoChain) {
      Cl = N->First + Idx;
    } else {
      if (N->CurCl == 0 || Idx < N->CurIdx) {
        N->CurIdx = 0;
        N->CurCl  = N->First;
      }
      while (N->CurIdx < Idx) {
        UINT32 Nx;

        if (ExfFatGet (V, N->CurCl, &Nx) != 0) {
          return -1;
        }
        if (Nx < 2 || Nx >= V->ClCount + 2) {
          return -2;
        }
        N->CurCl = Nx;
        N->CurIdx++;
      }
      Cl = N->CurCl;
    }
    if (Cl < 2 || Cl >= V->ClCount + 2) {
      return -2;
    }
    // allunga la lettura finche' i cluster sono contigui
    LastCl = Cl;
    while (Avail < Want && Avail < EXF_MAX_RUN) {
      UINT32 Nx;

      if (N->NoChain) {
        Nx = LastCl + 1;
      } else if (ExfFatGet (V, LastCl, &Nx) != 0) {
        return -1;
      }
      if (Nx != LastCl + 1 || Nx >= V->ClCount + 2) {
        break;
      }
      LastCl = Nx;
      Avail += V->ClBytes;
    }
    Take = (Want < Avail) ? Want : Avail;
    if (V->Read (V->Ctx, V->HeapOff + (UINT64)(Cl - 2) * V->ClBytes + InCl, Take, B + Done) != 0) {
      return -4;
    }
    if (!N->NoChain) {
      N->CurIdx += (LastCl - Cl);
      N->CurCl   = LastCl;
    }
    Done += Take;
  }
  // oltre ValidDataLength il contenuto e' zero per definizione
  if (N->Valid < N->Len && Pos + Done > N->Valid) {
    UINT64 From = (N->Valid > Pos) ? (N->Valid - Pos) : 0;

    SetMem (B + From, (UINTN)(Done - From), 0);
  }
  *Got = Done;
  return 0;
}

// ---- directory ---------------------------------------------------------------------------------------------------------
// Puntatore alla voce da 32 byte a Pos. 0 = ok, 1 = fine directory, <0 errore. Il puntatore vale fino alla prossima chiamata.
static INTN
ExfGetEnt (EXF_VOL *V, EXF_NODE *D, UINT64 Pos, UINT8 **E)
{
  UINT64 Al;

  if (Pos + 32 > D->Len) {
    return 1;
  }
  Al = Pos - (Pos % V->ClBytes);
  if (!V->DValid || V->DFirst != D->First || V->DOff != Al) {
    UINTN Got;
    INTN  R;

    V->DValid = 0;
    R = ExfReadAt (V, D, Al, V->ClBytes, V->DBuf, &Got);
    if (R != 0) {
      return R;
    }
    if (Got < V->ClBytes) {
      SetMem (V->DBuf + Got, V->ClBytes - Got, 0);
    }
    V->DFirst = D->First;
    V->DOff   = Al;
    V->DValid = 1;
  }
  *E = V->DBuf + (Pos - Al);
  return 0;
}

// Prossimo file/directory a partire da *Pos (byte nella directory). 0 = trovato (*Pos avanzato), 1 = fine, <0 errore.
static INTN
ExfDirNext (EXF_VOL *V, EXF_NODE *D, UINT64 *Pos, EXF_NODE *Out)
{
  for (;;) {
    UINT8  *E;
    INTN   R;
    UINT8  Sec, Flags, NameLen;
    UINT64 P2;
    UINT32 I;
    UINTN  K;

    R = ExfGetEnt (V, D, *Pos, &E);
    if (R != 0) {
      return R;
    }
    if (E[0] == 0) {
      return 1;
    }
    if (E[0] != 0x85) {
      *Pos += 32;
      continue;
    }
    SetMem (Out, sizeof (*Out), 0);
    Sec       = E[1];
    Out->Attr = EXF_LE16 (E + 4);
    Out->Ctime = EXF_LE32 (E + 8);
    Out->Mtime = EXF_LE32 (E + 12);
    Out->Atime = EXF_LE32 (E + 16);
    Out->CMs   = E[20];
    Out->MMs   = E[21];
    P2 = *Pos + 32;
    R = ExfGetEnt (V, D, P2, &E);
    if (R != 0) {
      return R;
    }
    if (E[0] != 0xC0 || Sec < 2) {
      *Pos = P2;               // insieme malformato: salta la sola voce 0x85
      continue;
    }
    Flags   = E[1];
    NameLen = E[3];
    Out->Valid   = EXF_LE64 (E + 8);
    Out->First   = EXF_LE32 (E + 20);
    Out->Len     = EXF_LE64 (E + 24);
    Out->NoChain = (Flags & 2) != 0;
    Out->IsDir   = (Out->Attr & 0x10) != 0;
    K = 0;
    for (I = 1; I < Sec; I++) {
      UINT32 J;

      P2 += 32;
      R = ExfGetEnt (V, D, P2, &E);
      if (R != 0) {
        return R;
      }
      if (E[0] != 0xC1) {
        break;
      }
      for (J = 0; J < 15 && K < NameLen; J++) {
        Out->Name[K++] = EXF_LE16 (E + 2 + J * 2);
      }
    }
    Out->Name[K] = 0;
    *Pos += 32 * ((UINT64)Sec + 1);
    return 0;
  }
}

static CHAR16
ExfUp (EXF_VOL *V, CHAR16 C)
{
  return V->Up[(UINT16)C];
}

// Cerca Name (Len caratteri, senza distinzione maiuscole/minuscole) nella directory D. 0 = trovato, 1 = non c'e', <0 errore.
static INTN
ExfLookup (EXF_VOL *V, EXF_NODE *D, CONST CHAR16 *Name, UINTN Len, EXF_NODE *Out)
{
  UINT64 Pos = 0;

  for (;;) {
    INTN  R = ExfDirNext (V, D, &Pos, Out);
    UINTN I;

    if (R != 0) {
      return R;
    }
    for (I = 0; I < Len && Out->Name[I] != 0; I++) {
      if (ExfUp (V, Out->Name[I]) != ExfUp (V, Name[I])) {
        break;
      }
    }
    if (I == Len && Out->Name[I] == 0) {
      return 0;
    }
  }
}

// ---- montaggio -----------------------------------------------------------------------------------------------------------
static VOID
ExfUnmount (EXF_VOL *V)
{
  if (V->Up != NULL)     { V->Free (V->Up);     V->Up     = NULL; }
  if (V->FatBuf != NULL) { V->Free (V->FatBuf); V->FatBuf = NULL; }
  if (V->DBuf != NULL)   { V->Free (V->DBuf);   V->DBuf   = NULL; }
}

// Controlla solo il settore 0 (per Supported()). 0 = sembra exFAT.
static INTN
ExfProbe (CONST UINT8 *Vbr)
{
  UINTN I;

  if (Vbr[3] != 'E' || Vbr[4] != 'X' || Vbr[5] != 'F' || Vbr[6] != 'A' || Vbr[7] != 'T' || Vbr[8] != ' ') {
    return -1;
  }
  for (I = 11; I < 64; I++) {
    if (Vbr[I] != 0) {
      return -1;
    }
  }
  if (Vbr[510] != 0x55 || Vbr[511] != 0xAA) {
    return -1;
  }
  return 0;
}

// V deve avere Read/Alloc/Free/Ctx gia' impostati. 0 = montato.
static INTN
ExfMount (EXF_VOL *V)
{
  UINT8  Vbr[512];
  UINT32 Cl, Nx, N;
  UINT64 Pos;
  EXF_NODE *Rt;

  V->Up = NULL; V->FatBuf = NULL; V->DBuf = NULL; V->FatBufOff = ~(UINT64)0; V->DValid = 0; V->LabelLen = 0;
  if (V->Read (V->Ctx, 0, 512, Vbr) != 0) {
    return -1;
  }
  if (ExfProbe (Vbr) != 0 || Vbr[105] != 1) {          // revisione maggiore 1
    return -2;
  }
  V->SecShift = Vbr[108];
  V->ClShift  = Vbr[109];
  if (V->SecShift < 9 || V->SecShift > 12 || V->ClShift > 25 - V->SecShift) {
    return -3;
  }
  V->SecBytes = 1u << V->SecShift;
  V->ClBytes  = 1u << (V->SecShift + V->ClShift);
  V->VolBytes = EXF_LE64 (Vbr + 72) << V->SecShift;
  V->FatOff   = (UINT64)EXF_LE32 (Vbr + 80) << V->SecShift;
  V->FatSecs  = EXF_LE32 (Vbr + 84);
  V->HeapOff  = (UINT64)EXF_LE32 (Vbr + 88) << V->SecShift;
  V->ClCount  = EXF_LE32 (Vbr + 92);
  V->RootCl   = EXF_LE32 (Vbr + 96);
  V->Serial   = EXF_LE32 (Vbr + 100);
  if (V->ClCount == 0 || V->RootCl < 2 || V->RootCl >= V->ClCount + 2) {
    return -4;
  }
  V->FatBuf = (UINT8 *)V->Alloc (4096);
  V->DBuf   = (UINT8 *)V->Alloc (V->ClBytes);
  V->Up     = (UINT16 *)V->Alloc (65536 * 2);
  if (V->FatBuf == NULL || V->DBuf == NULL || V->Up == NULL) {
    ExfUnmount (V);
    return -5;
  }
  for (N = 0; N < 65536; N++) {
    V->Up[N] = (UINT16)N;
  }
  for (N = 'a'; N <= 'z'; N++) {
    V->Up[N] = (UINT16)(N - 32);
  }

  // radice: catena FAT, lunghezza = numero di cluster
  Rt = &V->Root;
  SetMem (Rt, sizeof (*Rt), 0);
  Rt->First = V->RootCl;
  Rt->IsDir = 1;
  Rt->Attr  = 0x10;
  N  = 0;
  Cl = V->RootCl;
  for (;;) {
    N++;
    if (ExfFatGet (V, Cl, &Nx) != 0) {
      ExfUnmount (V);
      return -6;
    }
    if (Nx < 2 || Nx >= V->ClCount + 2 || N > V->ClCount) {
      break;
    }
    Cl = Nx;
  }
  Rt->Len   = (UINT64)N * V->ClBytes;
  Rt->Valid = Rt->Len;

  // etichetta (0x83) e tabella maiuscole (0x82)
  for (Pos = 0; Pos < Rt->Len; Pos += 32) {
    UINT8 *E;

    if (ExfGetEnt (V, Rt, Pos, &E) != 0 || E[0] == 0) {
      break;
    }
    if (E[0] == 0x83) {
      UINT32 L = E[1];
      UINT32 J;

      if (L > 11) {
        L = 11;
      }
      for (J = 0; J < L; J++) {
        V->Label[J] = EXF_LE16 (E + 2 + J * 2);
      }
      V->Label[L] = 0;
      V->LabelLen = L;
    } else if (E[0] == 0x82) {
      UINT32   First = EXF_LE32 (E + 20);
      UINT64   Len   = EXF_LE64 (E + 24);
      UINT8    *Tab;
      UINTN    Got;
      EXF_NODE T;

      if (First >= 2 && Len >= 2 && Len <= 131072) {
        Tab = (UINT8 *)V->Alloc ((UINTN)Len);
        if (Tab != NULL) {
          SetMem (&T, sizeof (T), 0);
          T.First = First; T.Len = Len; T.Valid = Len; T.NoChain = 1;
          if (ExfReadAt (V, &T, 0, (UINTN)Len, Tab, &Got) == 0 && Got == (UINTN)Len) {
            UINT32 I = 0, Idx = 0, Cnt = (UINT32)(Len / 2);

            while (I < Cnt && Idx < 65536) {
              UINT16 W = EXF_LE16 (Tab + I * 2);

              I++;
              if (W == 0xFFFF && I < Cnt) {
                Idx += EXF_LE16 (Tab + I * 2);
                I++;
              } else {
                V->Up[Idx++] = W;
              }
            }
          }
          V->Free (Tab);
        }
      }
    }
  }
  V->DValid = 0;
  return 0;
}

#endif /* EXFAT_CORE_H */
