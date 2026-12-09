/**
  hero2lte bring-up: schermo di debug a testo, timer, watchdog, riavvio in TWRP.

  Disegna direttamente nel framebuffer di S-Boot (non dipende dalla console).
  Ogni valore interno (gUsbDbg[], registri) e' mostrato con un'etichetta e una
  spiegazione in italiano. Tre pagine: 1 sistema, 2 USB/ADB, 3 display/tasti/luci.
  Si cambia pagina con Volume Giu/Su oppure da PC con: adb shell "page N".

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Library/CacheMaintenanceLib.h>
#include <Library/IoLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Protocol/GraphicsOutput.h>
#include <Protocol/SimpleTextInEx.h>

#include "DbgFont.h"

#define TIMER_X       20
#define TIMER_Y       20
#define TIMER_SIZE    120

// Testo: glifi 8x16 ingranditi mScale volte (3 = fitto, per l'occhio; 6 = grande, per la webcam).
#define MARGIN_X      12
#define COLS_MAX      59     // colonne a scala 3 (il massimo)
#define ROWS_MAX      53     // righe a scala 3 (il massimo)
#define DOC_ROWS      400    // righe del documento (testo a capo) in memoria
#define HDR_ROWS      3      // righe fisse in alto (accanto al quadrato)
#define MAX_ROWS_PER_TICK  14

// Exynos 8890 PMU: Samsung reboot reason (sec_reboot.c) then software reset.
#define PMU_BASE            0x105C0000
#define PMU_SWRESET         0x0400
#define PMU_INFORM2         0x0808
#define PMU_INFORM3         0x080C
#define REASON_RECOVERY     0x12345674
#define RECOVERY_AFTER_TICKS 1500  // 300 s at 200 ms

STATIC EFI_GRAPHICS_OUTPUT_PROTOCOL     *mGop;
STATIC EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL *mConInEx;
STATIC BOOLEAN                           mKeyNotifyDone;
STATIC EFI_EVENT                         mTimer;
STATIC UINT32                            mTick;
STATIC UINT32                            mKeyCount;
STATIC CONST CHAR8                       *mLastKey = "nessuno ancora";
STATIC UINT64                            mCntPrev;
STATIC UINT32                            mCntPerSec;

UINT32 gDbgPage;           // schermata mostrata (0-based); cambiata dai tasti o da "adb shell page N"
UINT32 gDbgScale = 4;      // ingrandimento del testo (3 fitto, 4 normale, 6 per la webcam); Power o "adb shell scale N"

STATIC UINT32 mScale = 4;
STATIC UINT32 mCellW = 32;
STATIC UINT32 mCellH = 64;
STATIC UINT32 mCols  = COLS_MAX;
STATIC UINT32 mRows  = ROWS_MAX;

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

extern UINT32 gUsbDbg[32];
extern UINT32 gAdbMsgCount;
extern UINT32 gAdbLastCmd;
UINT32 TouchKeyLed (BOOLEAN On);
UINT32 TouchKeyRail (VOID);
VOID UsbGadgetInit (VOID);
STATIC BOOLEAN mProbed;
STATIC BOOLEAN mFpsDoneFlag;

// ---------------------------------------------------------------------------
// Motore di testo: le righe si compongono in mCur[], e a ogni tick vengono
// ridisegnate solo quelle cambiate (al massimo MAX_ROWS_PER_TICK per volta).
// ---------------------------------------------------------------------------

STATIC CHAR8   mCur[ROWS_MAX][COLS_MAX + 1];     // righe che vanno sullo schermo ora
STATIC CHAR8   mShown[ROWS_MAX][COLS_MAX + 1];   // righe gia' disegnate
STATIC CHAR8   mDoc[DOC_ROWS][COLS_MAX + 1];     // documento intero, gia' a capo
STATIC UINT32  mDocN;
STATIC CHAR8   mLog[160];                        // riga logica in composizione
STATIC BOOLEAN mToDoc = TRUE;                    // TRUE: End() manda la riga al documento; FALSE: all'intestazione
STATIC BOOLEAN mScreenInit;
STATIC BOOLEAN mScaleInit;
STATIC UINT32  mDrawnPage = 0xFFFFFFFF;
STATIC UINT32  mRow;
STATIC UINT32  mHdrIndent;
STATIC CHAR8   *mP;
STATIC CHAR8   *mPEnd;

STATIC
VOID
DrawRow (
  IN UINT32       Row,
  IN CONST CHAR8  *Text
  )
{
  UINT32 *Fb;
  UINT32  W;
  UINT32  H;
  UINTN   Stride;
  UINT32  Py;
  UINT32  X;
  UINT32  Y0;

  W      = mGop->Mode->Info->HorizontalResolution;
  H      = mGop->Mode->Info->VerticalResolution;
  Stride = mGop->Mode->Info->PixelsPerScanLine;
  Fb     = (UINT32 *)(UINTN)mGop->Mode->FrameBufferBase;
  Y0     = Row * mCellH;

  for (Py = 0; Py < mCellH; Py++) {
    UINT32 *Line;
    UINT32 Col;
    UINT32 GRow;

    if (Y0 + Py >= H) {
      break;
    }
    Line = Fb + (Y0 + Py) * Stride;
    GRow = Py / mScale;
    for (X = 0; X < W; X++) {
      Line[X] = 0;
    }
    for (Col = 0; Text[Col] != 0 && Col < mCols; Col++) {
      UINT32 Ch   = (UINT8)Text[Col];
      UINT32 Bits;
      UINT32 Bit;

      if (Ch < 32 || Ch > 126) {
        Ch = '?';
      }
      Bits = mFont[Ch - 32][GRow];
      if (Bits == 0) {
        continue;
      }
      for (Bit = 0; Bit < 8; Bit++) {
        if ((Bits & (0x80U >> Bit)) != 0) {
          UINT32 Sx;
          UINT32 Px = MARGIN_X + Col * mCellW + Bit * mScale;

          if (Px + mScale > W) {
            continue;
          }
          for (Sx = 0; Sx < mScale; Sx++) {
            Line[Px + Sx] = 0x00FFFFFF;
          }
        }
      }
    }
    WriteBackDataCacheRange (Line, W * sizeof (UINT32));
  }
}

STATIC
VOID
Flush (
  VOID
  )
{
  UINT32 Row;
  UINT32 Rows = mRows;
  UINT32 Done = 0;

  if (!mScreenInit) {
    mScreenInit = TRUE;
    FillRect (0, 0, mGop->Mode->Info->HorizontalResolution, mGop->Mode->Info->VerticalResolution, 0);
    for (Row = 0; Row < ROWS_MAX; Row++) {
      mShown[Row][0] = 1;   // valore impossibile: forza il primo disegno
      mShown[Row][1] = 0;
    }
  }
  // Il BDS puo' cancellare lo schermo dopo che abbiamo disegnato: ogni 10 tick (2 s)
  // si rimettono tutte le righe da ridisegnare, al ritmo di MAX_ROWS_PER_TICK per tick.
  if ((mTick % 10) == 0 || mDrawnPage != gDbgPage) {
    mDrawnPage = gDbgPage;
    for (Row = 0; Row < ROWS_MAX; Row++) {
      mShown[Row][0] = 1;
      mShown[Row][1] = 0;
    }
  }
  for (Row = 0; Row < Rows && Done < MAX_ROWS_PER_TICK; Row++) {
    UINT32 I = 0;

    while (mCur[Row][I] == mShown[Row][I] && mCur[Row][I] != 0) {
      I++;
    }
    if (mCur[Row][I] == mShown[Row][I]) {
      continue;   // uguali
    }
    DrawRow (Row, mCur[Row]);
    for (I = 0; I <= COLS_MAX; I++) {
      mShown[Row][I] = mCur[Row][I];
    }
    Done++;
  }
}

STATIC
VOID
Begin (
  VOID
  )
{
  mP    = mLog;
  mPEnd = mLog + sizeof (mLog) - 1;
  *mP   = 0;
}

// Aggiunge una riga fisica al documento: Indent spazi + N caratteri di T.
STATIC
VOID
EmitRow (
  IN UINT32      Indent,
  IN CONST CHAR8 *T,
  IN UINT32      N
  )
{
  UINT32 K = 0;
  CHAR8  *D;

  if (mDocN >= DOC_ROWS) {
    return;
  }
  D = mDoc[mDocN++];
  while (K < Indent && K < COLS_MAX) {
    D[K++] = ' ';
  }
  while (N != 0 && K < COLS_MAX) {
    D[K++] = *T++;
    N--;
  }
  D[K] = 0;
}

// Chiude la riga logica. Nel documento va a capo da sola alla larghezza dello
// schermo (spezza sugli spazi, le righe di continuazione sono rientrate).
STATIC
VOID
End (
  VOID
  )
{
  UINT32 Len;

  *mP = 0;
  Len = (UINT32)(mP - mLog);

  if (!mToDoc) {
    CHAR8  *D = mCur[mRow < ROWS_MAX ? mRow : ROWS_MAX - 1];
    UINT32 K  = 0;
    UINT32 I;

    while (K < mHdrIndent && K < mCols) {
      D[K++] = ' ';
    }
    for (I = 0; I < Len && K < mCols; I++) {
      D[K++] = mLog[I];
    }
    D[K] = 0;
    mRow++;
    return;
  }

  if (Len == 0) {
    EmitRow (0, "", 0);
  } else {
    UINT32  Lead = 0;
    UINT32  Pos  = 0;
    BOOLEAN First = TRUE;

    while (Lead < Len && mLog[Lead] == ' ') {
      Lead++;
    }
    if (Lead > 6) {
      Lead = 6;
    }
    while (Pos < Len) {
      UINT32 Ind    = First ? 0 : Lead + 2;
      UINT32 Avail  = (mCols > Ind + 4) ? mCols - Ind : 4;
      UINT32 Remain = Len - Pos;
      UINT32 N      = Remain;

      if (Remain > Avail) {
        UINT32 K;

        N = Avail;
        for (K = Avail; K > 0; K--) {
          if (mLog[Pos + K] == ' ') {
            break;
          }
        }
        if (K > 0) {
          N = K;
        }
      }
      EmitRow (Ind, mLog + Pos, N);
      Pos += N;
      while (Pos < Len && mLog[Pos] == ' ') {
        Pos++;
      }
      First = FALSE;
    }
  }
}

STATIC
VOID
S (
  IN CONST CHAR8 *T
  )
{
  if (mP == NULL) {
    return;
  }
  while (*T != 0 && mP < mPEnd) {
    *mP++ = *T++;
  }
}

// Esadecimale con Digits cifre.
STATIC
VOID
Hx (
  IN UINT64 V,
  IN UINT32 Digits
  )
{
  UINT32 I;

  if (mP == NULL) {
    return;
  }
  for (I = 0; I < Digits && mP < mPEnd; I++) {
    UINT32 N = (UINT32)((V >> (4 * (Digits - 1 - I))) & 0xF);

    *mP++ = (CHAR8)(N < 10 ? '0' + N : 'A' + N - 10);
  }
}

STATIC
VOID
Dec (
  IN UINT32 V
  )
{
  CHAR8  Tmp[12];
  UINT32 N = 0;

  if (mP == NULL) {
    return;
  }
  do {
    Tmp[N++] = (CHAR8)('0' + (V % 10));
    V /= 10;
  } while (V != 0);
  while (N != 0 && mP < mPEnd) {
    *mP++ = Tmp[--N];
  }
}

// Riga di solo testo.
STATIC
VOID
Ln (
  IN CONST CHAR8 *T
  )
{
  Begin ();
  S (T);
  End ();
}

STATIC
VOID
Blank (
  VOID
  )
{
  Begin ();
  End ();
}

STATIC
UINT64
ReadCntFrq (
  VOID
  )
{
  UINT64 V;

  __asm__ volatile ("mrs %0, cntfrq_el0" : "=r" (V));
  return V;
}

STATIC
UINT64
ReadCntPct (
  VOID
  )
{
  UINT64 V;

  __asm__ volatile ("isb\n\tmrs %0, cntpct_el0" : "=r" (V) :: "memory");
  return V;
}

// ---------------------------------------------------------------------------
// Costruzione delle pagine
// ---------------------------------------------------------------------------

STATIC
VOID
PageHeader (
  IN UINT32      Page,
  IN CONST CHAR8 *Title
  )
{
  if (Page != 0) {
    Blank ();
  }
  Begin (); S ("SEZIONE "); Dec (Page + 1); S ("/3: "); S (Title); End ();
  Blank ();
}

STATIC
VOID
Page1 (
  VOID
  )
{
  UINT64 Frq = ReadCntFrq ();
  UINT32 Left;

  PageHeader (0, "SISTEMA");

  Begin (); S ("TEMPO DALL'AVVIO: "); Dec (mTick / 5); S (" s (tick "); Dec (mTick); S (")"); End ();
  Ln ("  Un tick dura 0,2 s: lo schermo si aggiorna a ogni tick.");
  Left = (mTick >= RECOVERY_AFTER_TICKS) ? 0 : (RECOVERY_AFTER_TICKS - mTick) / 5;
  Begin (); S ("RIAVVIO AUTOMATICO IN TWRP FRA: "); Dec (Left); S (" s"); End ();
  Ln ("  Dopo 300 s l'UEFI torna da solo in recovery. E' una");
  Ln ("  rete di sicurezza voluta, non un errore.");
  Blank ();

  Begin (); S ("FREQUENZA CONTATORE ARM (cntfrq_el0): "); Dec ((UINT32)Frq); S (" Hz"); End ();
  if (Frq == 0) {
    Ln ("  VUOTO: il chip non dichiara la sua frequenza (errata).");
    Ln ("  Windows ARM64 la richiede: probabile 26 MHz, da provare.");
  } else {
    Ln ("  Dichiarata dal chip: e' il valore da dare a Windows.");
    Blank ();
  }
  Begin (); S ("CONTEGGIO ATTUALE (cntpct_el0, 32 bit bassi): 0x"); Hx (ReadCntPct (), 8); End ();
  Begin (); S ("  Conteggi nell'ultimo secondo di tick: "); Dec (mCntPerSec); End ();
  Ln ("  Se il timer UEFI e' esatto, questa e' la frequenza vera.");
  Ln ("  Controllo: il quadrato deve cambiare ogni 1,0 s a cronometro.");
  Blank ();

  Begin ();
  S ("SCHERMO: "); Dec (mGop->Mode->Info->HorizontalResolution); S (" x "); Dec (mGop->Mode->Info->VerticalResolution);
  S (" pixel, "); Dec (mGop->Mode->Info->PixelsPerScanLine); S (" per riga");
  End ();
  Begin (); S ("  Memoria video a 0x"); Hx ((UINT64)(UINTN)mGop->Mode->FrameBufferBase, 8); S (": si disegna li' direttamente."); End ();
  Blank ();

  Ln ("MEMORIE (microSD, UFS): NON si avviano da sole.");
  Ln ("  Si accendono da PC con adb shell: sd mount, ufs init");
  Ln ("  (comandi in STATO.md). Qui non c'e' nulla da leggere.");
}

STATIC
CONST CHAR8 *
UsbInitText (
  IN UINT32 V
  )
{
  switch (V) {
    case 0:          return "non ancora avviato (parte al tick 20 = 4 s)";
    case 0xA0000001: return "memoria allocata, avvio PHY in corso";
    case 0xA0000002: return "controller resettato, configuro endpoint";
    case 0xA0000003: return "endpoint pronti, manca solo l'avvio (RUN)";
    case 0xA0000004: return "OK: controller AVVIATO, pronto per il PC";
    case 0xE0000001: return "ERRORE: memoria per il controller non trovata";
    case 0xE0000002: return "ERRORE: il reset del controller non finisce";
    case 0xE0000004: return "ERRORE: il controller non parte (RUN)";
    default:         return "valore sconosciuto";
  }
}

STATIC
CONST CHAR8 *
UsbSpeedText (
  IN UINT32 Dsts
  )
{
  switch (Dsts & 7) {
    case 0:  return "HS 480 Mbit/s";
    case 1:  return "FS 12 Mbit/s";
    case 2:  return "LS 1,5 Mbit/s";
    case 3:  return "FS 12 Mbit/s (clock 48 MHz)";
    case 4:  return "SS 5 Gbit/s";
    default: return "sconosciuta";
  }
}

STATIC
CONST CHAR8 *
UsbLinkText (
  IN UINT32 Dsts
  )
{
  switch ((Dsts >> 18) & 0xF) {
    case 0:  return "ON (bus attivo col PC)";
    case 2:  return "SLEEP L1 (pausa breve)";
    case 3:  return "SUSPEND L2 (bus sospeso)";
    case 4:  return "DISCONNESSO (nessun PC)";
    case 5:  return "EARLY SUSPEND (niente traffico)";
    case 14: return "RESET (il PC resetta il bus)";
    case 15: return "RESUME (risveglio del bus)";
    default: return "altro stato";
  }
}

STATIC
VOID
Page2 (
  VOID
  )
{
  UINT32 V;
  UINT32 Dsts = gUsbDbg[1];
  UINT32 Pk   = gUsbDbg[4];
  UINT32 Err  = gUsbDbg[9];
  UINT32 Muic = gUsbDbg[14];
  UINT32 I;
  UINT32 Cmd  = gAdbLastCmd;

  PageHeader (1, "USB E ADB");

  Begin (); S ("USB, AVVIO CONTROLLER: 0x"); Hx (gUsbDbg[0], 8); End ();
  Begin (); S ("  "); S (UsbInitText (gUsbDbg[0])); End ();

  Begin (); S ("BUS USB (registro DSTS = 0x"); Hx (Dsts, 8); S (")"); End ();
  Begin (); S ("  velocita': "); S (UsbSpeedText (Dsts)); End ();
  Begin (); S ("  collegamento: "); S (UsbLinkText (Dsts)); End ();
  Begin (); S ("  controller: "); S ((Dsts & (1U << 22)) != 0 ? "FERMO (halted)" : "in funzione"); End ();
  Ln ("  (velocita' e collegamento valgono dopo il reset del PC)");
  Blank ();

  Begin (); S ("EVENTI USB RICEVUTI: "); Dec (gUsbDbg[3]); End ();
  Ln ("  Ogni reset, setup o trasferimento ne conta uno. Se resta");
  Ln ("  a 0 il PC non sta parlando col telefono.");
  Begin (); S ("ULTIMI 8 CODICI: "); Hx (gUsbDbg[7], 8); S (" "); Hx (gUsbDbg[8], 8); S (" (nuovo a destra)"); End ();
  Ln ("  Dx = evento bus: D1 reset, D2 connesso, D3 link.");
  Ln ("  Altri: 1a cifra = endpoint; 2a: 1 = fine trasferimento,");
  Ln ("  3 = endpoint in attesa di dati.");
  Blank ();

  Begin (); S ("PC HA CONFIGURATO IL TELEFONO: "); S ((Pk & 1) != 0 ? "SI" : "NO"); End ();
  V = (Pk >> 16) & 0xFF;
  Begin ();
  S ("  fase del canale di controllo (ep0): ");
  S (V == 0 ? "attesa SETUP" : (V == 1 ? "DATI" : "STATO"));
  End ();
  V = gUsbDbg[16];
  Begin ();
  S ("ENDPOINT ATTIVI (DALEPENA = 0x"); Hx (V, 2); S ("):"); End ();
  Begin ();
  S ("  controllo ep0: "); S ((V & 3) == 3 ? "SI" : "NO");
  S ("   dati ADB ep1: "); S ((V & 0xC) == 0xC ? "SI" : "NO");
  End ();
  Begin (); S ("CONTROLLER (DCTL = 0x"); Hx (gUsbDbg[20], 8); S ("): RUN = "); S ((gUsbDbg[20] >> 31) != 0 ? "1 acceso" : "0 spento"); End ();
  Begin ();
  S ("COMANDI AL CONTROLLER FALLITI: ");
  if (Err == 0) {
    S ("nessuno");
  } else {
    S ((Err >> 16) == 1 ? "RIFIUTATO" : "TIMEOUT");
    S (" ep "); Dec ((Err >> 8) & 0xFF); S (" cmd 0x"); Hx (Err & 0xFF, 2);
  }
  End ();
  Blank ();

  Begin (); S ("MUIC (commutatore dati USB): 0x"); Hx (Muic, 8); End ();
  Begin ();
  S ("  ");
  if (Muic == 0) {
    S ("non ancora letto (parte al tick 20)");
  } else if ((Muic >> 24) == 0xE1) {
    S ("ERRORE: lettura I2C hardware fallita");
  } else if ((Muic >> 24) == 0xE2) {
    S ("ERRORE: fallisce anche l'I2C software");
  } else if ((Muic & 0xFF) == 1) {
    S ("avvio della lettura");
  } else if ((Muic & 0xFF) == 2) {
    S ("bus I2C pronto, lettura in corso");
  } else if ((Muic & 0xFF) == 3) {
    S ("letto: CONTROL1 gia' 0x49, nulla da cambiare");
  } else if ((Muic & 0xFF) == 4) {
    S ("scritto CONTROL1=0x49, riletto 0x"); Hx ((Muic >> 8) & 0xFF, 2);
  } else if ((Muic & 0xFF) == 0 && (Muic >> 24) == 0xB1) {
    S ("I2C hardware ko, uso l'I2C software");
  } else {
    S ("valore sconosciuto");
  }
  End ();
  Ln ("  0x49 in CONTROL1 = D+/D- instradati al telefono.");
  Blank ();

  Begin ();
  S ("MESSAGGI ADB RICEVUTI: "); Dec (gAdbMsgCount); S (", ultimo: ");
  if (gAdbMsgCount == 0) {
    S ("nessuno");
  } else {
    for (I = 0; I < 4; I++) {
      CHAR8 Ch[2];

      Ch[0] = (CHAR8)((Cmd >> (8 * I)) & 0xFF);
      Ch[1] = 0;
      if (Ch[0] < 32 || Ch[0] > 126) {
        Ch[0] = '?';
      }
      S (Ch);
    }
  }
  End ();
  Ln ("  CNXN = connessione, OPEN = apre un servizio (shell),");
  Ln ("  WRTE = dati, OKAY = conferma, CLSE = chiude.");
}

STATIC
VOID
Page3 (
  VOID
  )
{
  PageHeader (2, "DISPLAY, TASTI, LUCI");

  Ln ("VELOCITA' DEL PANNELLO (fps = immagini al secondo):");
  if (!mFpsDoneFlag) {
    Ln ("  non ancora misurata (si misura al tick 60 = 12 s)");
    Blank ();
    Blank ();
  } else {
    Begin (); S ("  con il registro come lo lascia S-Boot: "); Dec (gUsbDbg[24]); S (" fps"); End ();
    Begin (); S ("  dopo aver tolto il bit 12 di HW_SW_TRIG: "); Dec (gUsbDbg[28]); S (" fps"); End ();
    Begin (); S ("  HW_SW_TRIG (0x13960070): prima 0x"); Hx (gUsbDbg[26], 8); S (", poi 0x"); Hx (gUsbDbg[27], 8); End ();
  }
  Ln ("  Il limite e' un bit lasciato da S-Boot. Per i 60 fps");
  Ln ("  servono i clock del display (CMU_DISP / DSIM).");
  Blank ();

  Ln ("TASTI FISICI (premili con le dita):");
  Begin (); S ("  ultimo tasto ricevuto: "); S (mLastKey); End ();
  Begin (); S ("  tasti ricevuti in totale: "); Dec (mKeyCount); End ();
  Ln ("  Volume Su/Giu = pagina prima/dopo, Power = testo piu' grande/piccolo, Home = ESC.");
  Ln ("  Se non succede nulla il tasto non arriva all'UEFI.");
  Blank ();

  Ln ("LUCI TASTI CAPACITIVI (Recenti e Indietro):");
  Ln ("  Si accendono al tick 100 (20 s), si spengono al 150 (30 s).");
  Begin ();
  S ("  stato ora: ");
  S (mTick < 100 ? "non ancora accese" : (mTick < 150 ? "ACCESE" : "SPENTE"));
  End ();
  if (mTick < 100) {
    Ln ("  risposta I2C all'accensione: non ancora");
  } else {
    Begin (); S ("  risposta I2C all'accensione: "); Dec (gUsbDbg[22]); S (" (7 = tutti e 3 i passaggi ok)"); End ();
  }
  if (mTick < 150) {
    Ln ("  risposta I2C allo spegnimento: non ancora");
  } else {
    Begin (); S ("  risposta I2C allo spegnimento: "); Dec (gUsbDbg[23]); S (" (7 = ok)"); End ();
  }
  if (mTick < 100) {
    Ln ("  alimentazione tasti (PMIC reg 0x2D): non ancora letta");
  } else {
    Begin (); S ("  alimentazione tasti (PMIC reg 0x2D): 0x"); Hx (gUsbDbg[30], 2); End ();
  }
  Ln ("  bit 7 = 1: alimentati. 0xE0: lettura I2C fallita.");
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
  switch (KeyData->Key.ScanCode) {
    case SCAN_UP:
      mLastKey = "Volume Su (pagina prima)";
      if (gDbgPage > 0) {
        gDbgPage--;
      }
      break;
    case SCAN_DOWN:
      mLastKey = "Volume Giu (pagina dopo)";
      gDbgPage++;   // il limite alto lo mette TimerTick
      break;
    case SCAN_ESC:
      mLastKey = "Home";
      break;
    case SCAN_NULL:
      if (KeyData->Key.UnicodeChar == CHAR_CARRIAGE_RETURN) {
        mLastKey = "Power (cambia dimensione testo)";
        gDbgScale = (gDbgScale == 3) ? 4 : ((gDbgScale == 4) ? 6 : 3);
      } else {
        mLastKey = "altro (carattere)";
      }
      break;
    default:
      mLastKey = "altro (codice)";
      break;
  }
  mKeyCount++;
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

// Adatta cella, colonne e righe alla scala scelta (3..8) e alla risoluzione.
STATIC
VOID
ApplyScale (
  VOID
  )
{
  UINT32 W = mGop->Mode->Info->HorizontalResolution;
  UINT32 H = mGop->Mode->Info->VerticalResolution;

  if (gDbgScale < 3) {
    gDbgScale = 3;
  }
  if (gDbgScale > 8) {
    gDbgScale = 8;
  }
  if (!mScaleInit || gDbgScale != mScale) {
    mScaleInit = TRUE;
    mScale     = gDbgScale;
    mCellW     = 8 * mScale;
    mCellH     = 16 * mScale;
    mScreenInit = FALSE;   // ripulisce tutto lo schermo e ridisegna ogni riga
  }
  mCols = (W - 2 * MARGIN_X) / mCellW;
  if (mCols > COLS_MAX) {
    mCols = COLS_MAX;
  }
  mRows = H / mCellH;
  if (mRows > ROWS_MAX) {
    mRows = ROWS_MAX;
  }
  mHdrIndent = (TIMER_X + TIMER_SIZE + 20) / mCellW + 1;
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
  UINT32 R;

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

  if ((mTick % 5) == 0) {
    UINT64 Now = ReadCntPct ();

    if (mCntPrev != 0) {
      mCntPerSec = (UINT32)(Now - mCntPrev);
    }
    mCntPrev = Now;
  }
  if (mTick == 100) {
    gUsbDbg[29] = TouchKeyRail ();
    gUsbDbg[30] = TouchKeyRail ();
    gUsbDbg[22] = TouchKeyLed (TRUE);
  }
  if (mTick == 150) {
    gUsbDbg[23] = TouchKeyLed (FALSE);
  }
  if (!mFpsDoneFlag && mTick >= 60) {
    mFpsDoneFlag = TRUE;
    DisplayFpsTest ();
  }
  if (!mProbed && mTick >= 20) {
    mProbed = TRUE;
    UsbGadgetInit ();
  }

  if (mTick >= RECOVERY_AFTER_TICKS) {
    RebootToRecovery ();
  }

  // Compone tutto il testo, lo mette a capo, e mostra la schermata scelta.
  ApplyScale ();
  mDocN  = 0;
  mToDoc = TRUE;
  Page1 ();
  Page2 ();
  Page3 ();
  {
    UINT32 View    = mRows - HDR_ROWS;
    UINT32 Screens = (mDocN + View - 1) / View;
    UINT32 K;

    if (Screens == 0) {
      Screens = 1;
    }
    if (gDbgPage >= Screens) {
      gDbgPage = Screens - 1;
    }
    for (R = 0; R < ROWS_MAX; R++) {
      mCur[R][0] = 0;
    }
    mToDoc = FALSE;
    mRow   = 0;
    Begin (); S ("SCHERMATA "); Dec (gDbgPage + 1); S ("/"); Dec (Screens); S (" scala "); Dec (mScale); End ();
    Ln ("Quadrato = timer vivo");
    Ln ("Vol: pagina  Power: scala");
    mToDoc = TRUE;
    for (R = 0; R < View; R++) {
      UINT32 Idx = gDbgPage * View + R;
      CONST CHAR8 *Src = (Idx < mDocN) ? mDoc[Idx] : "";

      for (K = 0; Src[K] != 0 && K < COLS_MAX; K++) {
        mCur[HDR_ROWS + R][K] = Src[K];
      }
      mCur[HDR_ROWS + R][K] = 0;
    }
  }
  Flush ();

  // Quadrato di prova timer: cambia colore ogni secondo (5 tick da 200 ms).
  Color = ((mTick / 5) & 1) != 0 ? 0x0000FFFF : 0x00FF00FF;
  FillRect (TIMER_X, TIMER_Y, TIMER_SIZE, TIMER_SIZE, Color);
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
