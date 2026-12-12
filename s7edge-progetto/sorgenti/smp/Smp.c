// Smp.c - prove PSCI / GICv2 / livello di eccezione, per il percorso Windows ARM64 (TODO 2.4).
// Comandi (numeri in esadecimale):  pw el | pw gic | pw ver | pw feat ID | pw aff MPIDR | pw on MPIDR
#include <Uefi.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/CacheMaintenanceLib.h>
#include <Library/IoLib.h>
#include <Library/BaseMemoryLib.h>
#include <Guid/Acpi.h>
#include <Library/DevicePathLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Protocol/SimpleFileSystem.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/Cpu.h>
#include <Protocol/DebugSupport.h>
#include <Library/UefiLib.h>

#include "KStub.h"

#define GICD_BASE  0x11001000UL
#define GICC_BASE  0x11002000UL

typedef struct {
  volatile UINT64 Flag;     // +0  messo a 1 dal core secondario
  volatile UINT64 Mpidr;    // +8
  volatile UINT64 El;       // +16
  volatile UINT64 Sctlr;    // +24
  volatile UINT64 Alive;    // +32 messo a 2 appena parte il core
  volatile UINT64 Xin;      // +40 valore di x0 all'ingresso del core
  UINT64          Pad[2];   // riempie la riga di cache da 64 byte
} SMP_CTX;

// Entrata del core secondario: MMU e cache spente, x0 = indirizzo del contesto.
// Scrive i suoi dati, poi si spegne con PSCI CPU_OFF.
VOID SmpEntry (VOID);
volatile UINT64 SmpCtxVar __attribute__((used)) = 0;   // indirizzo del contesto, letto dal core secondario (il firmware non passa x0)
__asm__ (
  ".text\n"
  ".balign 64\n"
  ".global SmpEntry\n"
  "SmpEntry:\n"
  "  msr daifset, #0xf\n"
  "  mov x6, x0\n"
  "  adrp x5, SmpCtxVar\n"
  "  ldr  x5, [x5, :lo12:SmpCtxVar]\n"
  "  str x6, [x5, #40]\n"
  "  mov x3, #2\n"
  "  str x3, [x5, #32]\n"      // 2 = "sono partito" (primo segnale, prima di toccare altro)
  "  dc  civac, x5\n"
  "  dsb sy\n"
  "  mrs x1, mpidr_el1\n"
  "  mrs x2, CurrentEL\n"
  "  str x1, [x5, #8]\n"
  "  str x2, [x5, #16]\n"
  "  mov x3, #1\n"
  "  str x3, [x5]\n"
  "  dc  civac, x5\n"
  "  dsb sy\n"
  "1: wfe\n"
  "  b 1b\n"
  ".global SmpEntryEnd\n"
  "SmpEntryEnd:\n"
);
extern CHAR8 SmpEntryEnd[];

STATIC UINT64 Psci (UINT64 Id, UINT64 A1, UINT64 A2, UINT64 A3)
{
  register UINT64 X0 __asm__ ("x0") = Id;
  register UINT64 X1 __asm__ ("x1") = A1;
  register UINT64 X2 __asm__ ("x2") = A2;
  register UINT64 X3 __asm__ ("x3") = A3;

  __asm__ volatile ("smc #0" : "+r" (X0) : "r" (X1), "r" (X2), "r" (X3) : "memory", "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17");
  return X0;
}

volatile UINT32 gPwBooting = 0;

// ---- Guardiano del watchdog su un altro core --------------------------------------------------------------------
// Dopo ExitBootServices nessun tick UEFI accarezza piu' il watchdog hardware (0x10020008). Il core 1 (A53, 0x101)
// riceve con CPU_ON un breve codice, copiato in una pagina Reserved, che accarezza il WDT finche' cntpct non supera
// la scadenza (scritta a +0x800 della pagina); poi si ferma e il WDT riavvia da solo il telefono.
VOID WdtKeepStart (VOID);
__asm__ (
  ".text\n"
  ".balign 4096\n"
  ".global WdtKeepStart\n"
  "WdtKeepStart:\n"
  "  msr daifset, #0xf\n"
  "  adr x0, WdtKeepStart\n"
  "  ldr x1, [x0, #0x800]\n"          // scadenza (cntpct)
  "  ldr x7, [x0, #0x808]\n"          // base del parcheggio (0 = nessuno)
  "  movz x2, #0x0008\n"
  "  movk x2, #0x1002, lsl #16\n"     // 0x10020008 = WTCNT
  "  movz x8, #0x0810\n"
  "  movk x8, #0x105C, lsl #16\n"     // 0x105C0810 = PMU INFORM4 (traccia che sopravvive al reset)
  "  mov w9, #0\n"
  "  mov w3, #0xFFFF\n"
  "1:\n"
  "  str w3, [x2]\n"
  // dopo ExitBootServices (INFORM4 nibble alto 0xB o 0xD): traccia 0xD | R (patch kernel: 0 no, 1 si', 3/4 scartata) | maschera degli slot CPU_ON usati dallo stub | codice d'arresto (16 bit bassi) o contatore
  "  ldr w16, [x8]\n"
  "  lsr w17, w16, #28\n"
  "  cmp w17, #0xB\n"
  "  b.eq 7f\n"
  "  cmp w17, #0xD\n"
  "  b.ne 5f\n"
  "7:\n"
  "  mov w10, #0\n"
  "  ldr x13, [x0, #0x810]\n"        // base fisica del kernel (0 = non trovato)
  "  cbz x13, 8f\n"
  "  movz x14, #0x5900\n"
  "  movk x14, #0x100, lsl #16\n"    // 0x1005900 = mailbox dello stub (slot da 16 byte)
  "  add x12, x13, x14\n"
  "  add x12, x12, #16\n"
  "  mov x11, #1\n"
  "4:\n"
  "  ldr x14, [x12]\n"
  "  cbz x14, 6f\n"
  "  mov w15, #1\n"
  "  lsl w15, w15, w11\n"
  "  orr w10, w10, w15\n"
  "6:\n"
  "  add x12, x12, #16\n"
  "  add x11, x11, #1\n"
  "  cmp x11, #8\n"
  "  b.lo 4b\n"
  "8:\n"
  "  mov w10, #0\n"
  "  ldr w15, [x0, #0x818]\n"        // R: esito della patch
  "  and w15, w15, #0xF\n"
  "  lsl w15, w15, #24\n"
  "  orr w10, w10, w15\n"
  "  cbz x13, 10f\n"
  "  ldr w16, [x0, #0x820]\n"        // selettore: quale pezzo da 24 bit riportare
  "  and w17, w16, #0xF\n"
  "  mov w14, #3\n"
  "  mul w17, w17, w14\n"            // scostamento in byte = (sel & 15) * 3
  "  tbnz w16, #5, 13f\n"
  "  tbnz w16, #4, 11f\n"
  "  movz x14, #0xE620\n"
  "  movk x14, #0xC2, lsl #16\n"     // sel < 16: KiBugCheckData (RVA 0xC2E620)
  "  b 12f\n"
  "13:\n"
  "  movz x14, #0x5950\n"
  "  movk x14, #0x100, lsl #16\n"    // sel >= 32: slot 5 della mailbox (entry, ctx) a RVA 0x1005950
  "  b 12f\n"
  "11:\n"
  "  movz x14, #0x59F8\n"
  "  movk x14, #0x100, lsl #16\n"    // sel >= 16: VA della pagina dello stub (RVA 0x10059F8)
  "12:\n"
  "  add x14, x13, x14\n"
  "  add x14, x14, x17\n"
  "  ldrb w15, [x14]\n"
  "  ldrb w16, [x14, #1]\n"
  "  ldrb w17, [x14, #2]\n"
  "  orr w15, w15, w16, lsl #8\n"
  "  orr w15, w15, w17, lsl #16\n"
  "  orr w10, w10, w15\n"
  "10:\n"
  "  movz w15, #0xD000, lsl #16\n"
  "  orr w10, w10, w15\n"
  "  str w10, [x8]\n"
  "  add w9, w9, #1\n"
  "5:\n"
  "  mov x5, #20000\n"
  "2:\n"
  "  subs x5, x5, #1\n"
  "  b.ne 2b\n"
  "  mrs x4, cntpct_el0\n"
  "  cmp x4, x1\n"
  "  b.lo 1b\n"
  "3:\n"
  "  wfe\n"
  "  b 3b\n"
  ".balign 4\n"
  ".global WdtKeepEnd\n"
  "WdtKeepEnd:\n"
);
extern CHAR8 WdtKeepEnd[];

STATIC UINT8 *mKeepPg;
STATIC UINT32 mNoCpuOn;   // 1 = non accendere i core (modo PSCI puro: li accende Windows con CPU_ON)
STATIC UINT32 mSkipMask;   // core (CPUInterfaceNumber) non parcheggiati e disabilitati nella MADT (es. il core del guardiano)

STATIC
INTN
PwKeeper (
  UINT32  Secs,
  UINT64  Mpidr,
  UINT64  ParkBase
  )
{
  UINT64  Now, R;

  if (mKeepPg == NULL) {
    EFI_PHYSICAL_ADDRESS  Pg = 0xFFFFFFFFULL;

    if (EFI_ERROR (gBS->AllocatePages (AllocateMaxAddress, EfiReservedMemoryType, 1, &Pg))) {
      return -1;
    }
    mKeepPg = (UINT8 *)(UINTN)Pg;
  }
  ZeroMem (mKeepPg, 4096);
  CopyMem (mKeepPg, (VOID *)WdtKeepStart, (UINTN)((UINT64)(UINTN)WdtKeepEnd - (UINT64)(UINTN)WdtKeepStart));
  __asm__ volatile ("mrs %0, cntpct_el0" : "=r" (Now));
  *(volatile UINT64 *)(mKeepPg + 0x800) = Now + (UINT64)Secs * 26000000ULL;
  *(volatile UINT64 *)(mKeepPg + 0x808) = ParkBase;
  WriteBackInvalidateDataCacheRange (mKeepPg, 4096);
  R = Psci (0xC4000003, Mpidr, (UINT64)(UINTN)mKeepPg, 0);
  return (INT32)R;
}

// ---- Strumentazione di "pw boot": lascia in PMU INFORM4 (0x105C0810, sopravvive al reset) cosa e' successo ----
//  Nibble alto: 0 = nulla di strano, bit 27 = ultima operazione RAM disk era una scrittura, bit 26..0 = ultimo LBA;
//  E = eccezione sincrona, F = SError (bit 27..22 = EC dell'ESR, bit 21..0 = ELR - base immagine, 0x3FFFFF = fuori);
//  C = ResetSystem chiamata (byte basso = tipo);  A = StartImage e' tornata (28 bit bassi = stato);
//  B = ExitBootServices chiamata da Windows (28 bit bassi = ultimo LBA letto).
//  INFORM5 (0x105C0814) NON si lascia scrivere e leggere INFORM6 (0x105C0818) RIAVVIA il telefono: non usarli.
#define PW_I4  0x105C0810UL
STATIC UINT64            mImgBase, mImgSize;
STATIC EFI_RESET_SYSTEM  mOrigReset;

STATIC
VOID
EFIAPI
PwExcHandler (
  IN CONST EFI_EXCEPTION_TYPE  Type,
  IN CONST EFI_SYSTEM_CONTEXT  Ctx
  )
{
  UINT64  Elr = Ctx.SystemContextAArch64->ELR;
  UINT32  Ec  = (UINT32)((Ctx.SystemContextAArch64->ESR >> 26) & 0x3F);
  UINT32  Off = (Elr >= mImgBase && Elr < mImgBase + mImgSize) ? (UINT32)(Elr - mImgBase) & 0x3FFFFFU : 0x3FFFFFU;

  // INFORM5 non si lascia scrivere: tutto in INFORM4 = tipo(4) | EC dell'ESR(6) | offset nell'immagine(22)
  MmioWrite32 (PW_I4, ((Type == EXCEPT_AARCH64_SERROR) ? 0xF0000000U : 0xE0000000U) | (Ec << 22) | Off);
  for (;;) {      // niente piu' carezze al watchdog: dopo ~15-20 s il telefono si riavvia da solo
  }
}

STATIC
VOID
EFIAPI
PwResetHook (
  IN EFI_RESET_TYPE  Type,
  IN EFI_STATUS      Status,
  IN UINTN           DataSize,
  IN VOID           *Data OPTIONAL
  )
{
  MmioWrite32 (PW_I4, 0xC0000000U | ((UINT32)Type & 0xFF));
  mOrigReset (Type, Status, DataSize, Data);
}

STATIC EFI_EXIT_BOOT_SERVICES   mOrigEbs;
STATIC EFI_CPU_ARCH_PROTOCOL   *mCpuP;
STATIC UINT32                   mKPatch;       // pw boot bit 0x200: patch del kernel in memoria a ExitBootServices (smc di CPU_ON -> stub con context id)
STATIC UINT32                   mEbsNoWdt;     // pw boot bit 0x10: a ExitBootServices spegne il watchdog (Windows resta acceso)


// Cerca in RAM l'immagine di ntoskrnl gia' mappata da winload (riconosciuta dalla routine SMCCC con "smc #0", da MZ all'inizio e da
// un padding vuoto dove va lo stub) e vi applica la patch: il file su disco resta quello firmato originale.
// Ritorna 0 = non trovata, 1 = patchata, 2..4 = trovata ma scartata (controlli).
STATIC UINT8 mMapBuf[24 * 1024];
STATIC UINT32 mSel;    // selettore del guardiano (Mode bit 12-15, +16 con bit 0x400)
STATIC UINT64 mKBase;   // base fisica di ntoskrnl trovata (per il guardiano)

STATIC
UINT32
KernelPatchInMemory (
  VOID
  )
{
  UINTN                  MapSize = sizeof (mMapBuf);
  UINTN                  Key, DescSize;
  UINT32                 Ver;
  EFI_MEMORY_DESCRIPTOR  *D;
  UINTN                  Cnt, I;
  UINT32                 Result = 0;
  STATIC CONST UINT32    Pat[4] = { 0xD10043FF, 0xF90003E7, 0xD4000003, 0xF94003E7 };   // sub sp,sp,#16; str x7,[sp]; smc #0; ldr x7,[sp]

  if (EFI_ERROR (gBS->GetMemoryMap (&MapSize, (EFI_MEMORY_DESCRIPTOR *)mMapBuf, &Key, &DescSize, &Ver))) {
    return 0;
  }
  Cnt = MapSize / DescSize;
  for (I = 0; I < Cnt; I++) {
    UINT64  Ph, End, A;
    D = (EFI_MEMORY_DESCRIPTOR *)(mMapBuf + I * DescSize);
    if (D->Type == EfiConventionalMemory || D->Type == EfiMemoryMappedIO || D->Type == EfiMemoryMappedIOPortSpace || D->Type == EfiReservedMemoryType) {
      continue;
    }
    Ph  = D->PhysicalStart;
    End = Ph + D->NumberOfPages * 4096ULL;
    for (A = Ph; A + 16 <= End; A += 4) {
      volatile UINT32 *P = (volatile UINT32 *)(UINTN)A;
      UINT64          Base;
      UINT32          K;
      if (P[0] != Pat[0] || P[1] != Pat[1] || P[2] != Pat[2] || P[3] != Pat[3]) {
        continue;
      }
      if (A < KSTUB_SMC_RVA - 8) {
        continue;
      }
      Base = A + 8 - KSTUB_SMC_RVA;                       // la parola smc e' a RVA KSTUB_SMC_RVA, il pattern parte 8 byte prima
      if ((Base & 0xFFF) != 0 || *(volatile UINT16 *)(UINTN)Base != 0x5A4D) {
        continue;                                          // non e' l'immagine mappata (es. copia grezza del file)
      }
      mKBase = Base;
      if (*(volatile UINT32 *)(UINTN)(Base + KSTUB_SMC_RVA + 0x40) != 0xD4000002) {
        Result = 3;                                        // manca la gemella hvc a +0x40: layout diverso
        continue;
      }
      for (K = 0; K < KSTUB_WORDS + 4; K++) {
        if (*(volatile UINT32 *)(UINTN)(Base + KSTUB_CAVE_RVA + K * 4) != 0) {
          break;
        }
      }
      if (K < KSTUB_WORDS + 4) {
        Result = 4;                                        // il padding non e' vuoto
        continue;
      }
      for (K = 0; K < KSTUB_WORDS; K++) {
        *(volatile UINT32 *)(UINTN)(Base + KSTUB_CAVE_RVA + K * 4) = mKStub[K];
      }
      *(volatile UINT32 *)(UINTN)(Base + KSTUB_SMC_RVA) = KSTUB_BRANCH;
      WriteBackInvalidateDataCacheRange ((VOID *)(UINTN)(Base + KSTUB_CAVE_RVA), KSTUB_WORDS * 4);
      WriteBackInvalidateDataCacheRange ((VOID *)(UINTN)(Base + KSTUB_SMC_RVA), 4);
      InvalidateInstructionCache ();
      return 1;
    }
  }
  return Result;
}


// Cerca l'immagine di ntoskrnl in RAM (anche gia' patchata: la terza parola puo' essere smc o il salto) e ne ritorna la base fisica (0 = non trovata).
STATIC
UINT64
FindKernelBase (
  VOID
  )
{
  UINTN                  MapSize = sizeof (mMapBuf);
  UINTN                  Key, DescSize, Cnt, I;
  UINT32                 Ver;
  EFI_MEMORY_DESCRIPTOR  *D;

  if (EFI_ERROR (gBS->GetMemoryMap (&MapSize, (EFI_MEMORY_DESCRIPTOR *)mMapBuf, &Key, &DescSize, &Ver))) {
    return 0;
  }
  Cnt = MapSize / DescSize;
  for (I = 0; I < Cnt; I++) {
    UINT64  A, End;
    D = (EFI_MEMORY_DESCRIPTOR *)(mMapBuf + I * DescSize);
    if (D->Type == EfiMemoryMappedIO || D->Type == EfiMemoryMappedIOPortSpace) {
      continue;
    }
    End = D->PhysicalStart + D->NumberOfPages * 4096ULL;
    // un'immagine kernel comincia a un confine di pagina con MZ: si cerca solo li' (veloce), poi si controllano le parole note
    for (A = D->PhysicalStart; A + 0x1000 <= End; A += 0x1000) {
      volatile UINT32 *P = (volatile UINT32 *)(UINTN)A;
      if ((P[0] & 0xFFFF) != 0x5A4D) {
        continue;
      }
      if (A + KSTUB_SMC_RVA + 0x44 > End) {
        continue;
      }
      if (*(volatile UINT32 *)(UINTN)(A + KSTUB_SMC_RVA - 8) == 0xD10043FF &&
          *(volatile UINT32 *)(UINTN)(A + KSTUB_SMC_RVA - 4) == 0xF90003E7 &&
          *(volatile UINT32 *)(UINTN)(A + KSTUB_SMC_RVA + 4) == 0xF94003E7 &&
          *(volatile UINT32 *)(UINTN)(A + KSTUB_SMC_RVA + 0x40) == 0xD4000002) {
        return A;
      }
    }
  }
  return 0;
}

// Windows (winload) chiama ExitBootServices: da qui il tick UEFI e i nostri gestori non esistono piu'.
// Segna lo stato (INFORM4 = 0xB | ultimo LBA letto), toglie i ganci (la loro memoria viene liberata) e da' al
// watchdog hardware la finestra massima (~40 s): se il kernel si pianta il telefono si riavvia da solo.
STATIC
EFI_STATUS
EFIAPI
PwEbsHook (
  IN EFI_HANDLE  ImageHandle,
  IN UINTN       MapKey
  )
{
  UINT32  Last = MmioRead32 (PW_I4) & 0x0FFFFFFFU;

  MmioWrite32 (0x10020008, 0xFFFF);
  if (mKPatch) {
    UINT32  R = KernelPatchInMemory ();      // 0 non trovata, 1 patchata, 3/4 scartata
    Last = (Last & 0x00FFFFFFU) | (R << 24);
    if (mKeepPg != NULL) {
      *(volatile UINT64 *)(mKeepPg + 0x810) = mKBase;
      *(volatile UINT64 *)(mKeepPg + 0x818) = R;
      *(volatile UINT32 *)(mKeepPg + 0x820) = mSel;
      WriteBackInvalidateDataCacheRange (mKeepPg + 0x800, 64);
    }
  }
  MmioWrite32 (PW_I4, 0xB0000000U | (Last & 0x0FFFFFFFU));
  if (mEbsNoWdt) {
    MmioWrite32 (0x10020000, 0);     // WTCON = 0: watchdog fermo. Se Windows si pianta serve il reset a mano (Vol Giu + Power)
  }
  gST->RuntimeServices->ResetSystem = mOrigReset;
  if (mCpuP != NULL) {
    mCpuP->RegisterInterruptHandler (mCpuP, EXCEPT_AARCH64_SYNCHRONOUS_EXCEPTIONS, NULL);
    mCpuP->RegisterInterruptHandler (mCpuP, EXCEPT_AARCH64_SERROR, NULL);
  }
  gBS->ExitBootServices = mOrigEbs;
  return mOrigEbs (ImageHandle, MapKey);
}
STATIC SMP_CTX *mCtx;


// ---- Multiprocessor Parking Protocol (ACPI) -------------------------------------------------
// Il codice di parcheggio viene COPIATO in memoria Reserved (resta valido anche dopo ExitBootServices),
// e' indipendente dalla posizione (solo adr/movz/movk) e parte a inizio pagina. Pagina 0 = codice,
// pagina 1+i = mailbox del core con CPUInterfaceNumber i (0..7): {UINT32 cpu_id; UINT32 res; UINT64 entry}.
// Core i: A53 0x100+i (i=0..3), Mongoose 0x0+(i-4) (i=4..7). cpu_id == ~0 -> parcheggiato.
VOID SmpParkStart (VOID);
__asm__ (
  ".text\n"
  ".balign 4096\n"
  ".global SmpParkStart\n"
  "SmpParkStart:\n"
  "  msr daifset, #0xf\n"
  "  mrs x1, mpidr_el1\n"
  "  and x2, x1, #0xff\n"
  "  ubfx x3, x1, #8, #8\n"
  "  cbnz x3, 1f\n"
  "  add x2, x2, #4\n"
  "1:\n"
  "  adr x4, SmpParkStart\n"
  "  add x5, x4, #0x1000\n"
  "  add x5, x5, x2, lsl #12\n"       // x5 = mailbox
  "  movz x6, #0x2000\n"
  "  movk x6, #0x1100, lsl #16\n"     // GICC 0x11002000
  "  movz x8, #0x1000\n"
  "  movk x8, #0x1100, lsl #16\n"     // GICD 0x11001000
  "  mov w7, #0xff\n"
  "  str w7, [x6, #4]\n"              // GICC_PMR
  "  mov w7, #1\n"
  "  str w7, [x6]\n"                  // GICC_CTLR
  "  str w7, [x8, #0x100]\n"          // GICD_ISENABLER0: SGI 0 (banked per core)
  "  dsb sy\n"
  "2:\n"
  "  ldr w9, [x5]\n"
  "  cmp w9, w2\n"
  "  b.eq 4f\n"
  "  ldr w10, [x6, #0xC]\n"           // GICC_IAR: consuma l'SGI di risveglio
  "  and w11, w10, #0x3ff\n"
  "  cmp w11, #1020\n"
  "  b.hs 3f\n"
  "  str w10, [x6, #0x10]\n"          // GICC_EOIR
  "3:\n"
  "  yield\n"
  "  b 2b\n"
  "4:\n"
  "  ldr x11, [x5, #8]\n"
  "  str wzr, [x6]\n"                 // GICC_CTLR = 0: il SO lo riconfigura
  "  mov w9, #-1\n"
  "  str w9, [x5]\n"                  // ack: cpu_id = ~0
  "  dsb sy\n"
  "  isb\n"
  "  br x11\n"
  ".balign 4\n"
  ".global SmpParkEnd\n"
  "SmpParkEnd:\n"
);
extern CHAR8 SmpParkEnd[];

STATIC UINT8 *mPark;   // base della regione Reserved (9 pagine)

STATIC UINT8 SumBytes (CONST UINT8 *P, UINT32 L)
{
  UINT8 S = 0;
  UINT32 I;
  for (I = 0; I < L; I++) {
    S = (UINT8)(S + P[I]);
  }
  return S;
}

// Trova una tabella ACPI nella XSDT per firma (0 se manca); FACP e' la voce 0 della XSDT.
STATIC UINT8 *FindTable (UINT32 Sig)
{
  UINT8  *Rsdp = NULL;
  UINT8  *X;
  UINT32  I, Len, T;
  UINT64  Xa, Ent;

  for (I = 0; I < gST->NumberOfTableEntries; I++) {
    if (CompareGuid (&gST->ConfigurationTable[I].VendorGuid, &gEfiAcpi20TableGuid)) {
      Rsdp = (UINT8 *)gST->ConfigurationTable[I].VendorTable;
    }
  }
  if (Rsdp == NULL) {
    return NULL;
  }
  CopyMem (&Xa, Rsdp + 24, 8);
  X = (UINT8 *)(UINTN)Xa;
  CopyMem (&Len, X + 4, 4);
  for (I = 0; I < (Len - 36) / 8; I++) {
    CopyMem (&Ent, X + 36 + 8 * I, 8);
    if (Ent != 0) {
      CopyMem (&T, (VOID *)(UINTN)Ent, 4);
      if (T == Sig) {
        return (UINT8 *)(UINTN)Ent;
      }
    }
  }
  return NULL;
}

// Mpidr dei core per CPUInterfaceNumber 0..7
STATIC CONST UINT32 mMpidr[8] = { 0x100, 0x101, 0x102, 0x103, 0x0, 0x1, 0x2, 0x3 };

// A = 0: parcheggia i core 1..7, patcha MADT (core abilitati + parking) e lascia il flag PSCI nel FADT
// A = 1: come 0 ma toglie PSCI_COMPLIANT dal FADT (il SO usera' il parcheggio)
STATIC INTN ParkDo (UINT32 A, UINT32 *Out)
{
  UINT32 I;
  UINT32 Ok = 0;
  UINT8 *Madt;
  UINT8 *Fadt;
  UINT32 Len, Off;

  if (mPark == NULL) {
    EFI_PHYSICAL_ADDRESS Pg = 0xFFFFFFFFULL;
    if (EFI_ERROR (gBS->AllocatePages (AllocateMaxAddress, EfiReservedMemoryType, 9, &Pg))) {
      return -1;
    }
    mPark = (UINT8 *)(UINTN)Pg;
  }
  if (mCtx == NULL) {
    EFI_PHYSICAL_ADDRESS Pc = 0xFFFFFFFFULL;
    if (EFI_ERROR (gBS->AllocatePages (AllocateMaxAddress, EfiBootServicesData, 1, &Pc))) {
      return -1;
    }
    mCtx = (SMP_CTX *)(UINTN)Pc;
  }
  ZeroMem (mPark, 9 * 4096);
  CopyMem (mPark, (VOID *)SmpParkStart, (UINTN)((UINT64)(UINTN)SmpParkEnd - (UINT64)(UINTN)SmpParkStart));
  for (I = 0; I < 8; I++) {
    SetMem32 (mPark + 4096 * (1 + I), 4, 0xFFFFFFFF);       // cpu_id = ~0
  }
  WriteBackInvalidateDataCacheRange (mPark, 9 * 4096);

  // accende i core 1..7 con CPU_ON verso il codice copiato
  for (I = 1; I < 8; I++) {
    UINT64 R;
    if ((mSkipMask & (1U << I)) || mNoCpuOn) {
      continue;
    }
    R = Psci (0xC4000003, mMpidr[I], (UINT64)(UINTN)mPark, 0);
    if ((INT32)R == 0) {
      Ok |= 1U << I;
    }
  }
  gBS->Stall (50000);

  // patch MADT
  Madt = FindTable (0x43495041);   // "APIC"
  Fadt = FindTable (0x50434146);   // "FACP"
  if (Madt == NULL || Fadt == NULL) {
    Out[0] = Ok;
    return -2;
  }
  CopyMem (&Len, Madt + 4, 4);
  Off = 44;
  while (Off + 2 <= Len) {
    UINT8 Ty = Madt[Off];
    UINT8 Ln = Madt[Off + 1];
    if (Ln == 0) {
      break;
    }
    if (Ty == 0x0B && Ln >= 76) {              // GICC
      UINT32 Ci, Pv, Fl;
      UINT64 Pa;
      CopyMem (&Ci, Madt + Off + 4, 4);
      if (Ci < 8 && (mSkipMask & (1U << Ci))) {
        Fl = 0; Pv = 0; Pa = 0;                 // core lasciato fuori: Windows non lo vede
        CopyMem (Madt + Off + 12, &Fl, 4);
        CopyMem (Madt + Off + 16, &Pv, 4);
        CopyMem (Madt + Off + 24, &Pa, 8);
      } else if (Ci < 8) {
        Fl = 1;                                 // enabled
        Pv = mNoCpuOn ? 0 : 1;                  // parking protocol versione 1 (0 in modo PSCI puro)
        Pa = mNoCpuOn ? 0 : (UINT64)(UINTN)(mPark + 4096 * (1 + Ci));
        CopyMem (Madt + Off + 12, &Fl, 4);
        CopyMem (Madt + Off + 16, &Pv, 4);
        CopyMem (Madt + Off + 24, &Pa, 8);
      }
    }
    Off += Ln;
  }
  Madt[9] = 0;
  Madt[9] = (UINT8)(0 - SumBytes (Madt, Len));
  if (A == 1) {
    UINT32 Fl;
    CopyMem (&Fl, Fadt + 129, 2);
    Fl &= ~1U;                                  // toglie PSCI_COMPLIANT
    CopyMem (Fadt + 129, &Fl, 2);
    CopyMem (&Len, Fadt + 4, 4);
    Fadt[9] = 0;
    Fadt[9] = (UINT8)(0 - SumBytes (Fadt, Len));
  }
  Out[0] = Ok;
  Out[1] = (UINT32)(UINTN)mPark;
  Out[2] = SumBytes (Madt, *(UINT32 *)(Madt + 4));
  return 0;
}

// Fa da "sistema operativo": sveglia il core K con la mailbox, il core salta a SmpEntry (che segna il flag).
STATIC INTN WakeDo (UINT32 K, UINT32 *Out)
{
  UINT64 Entry = (UINT64)(UINTN)SmpEntry;
  UINT32 T, Id;
  UINT8 *Mb;

  if (mPark == NULL || K == 0 || K > 7 || mCtx == NULL) {
    return -1;
  }
  Mb = mPark + 4096 * (1 + K);
  ZeroMem (mCtx, 4096);
  SmpCtxVar = (UINT64)(UINTN)mCtx;
  WriteBackInvalidateDataCacheRange ((VOID *)&SmpCtxVar, 64);
  WriteBackInvalidateDataCacheRange (mCtx, 4096);
  WriteBackInvalidateDataCacheRange ((VOID *)(UINTN)(Entry & ~0xFFFULL), 8192);
  CopyMem (Mb + 8, &Entry, 8);
  CopyMem (Mb, &K, 4);
  WriteBackInvalidateDataCacheRange (Mb, 64);
  for (T = 0; T < 2000; T++) {
    InvalidateDataCacheRange (mCtx, 64);
    InvalidateDataCacheRange (Mb, 64);
    if (mCtx->Flag == 1) {
      break;
    }
    gBS->Stall (1000);
  }
  CopyMem (&Id, Mb, 4);
  Out[0] = (UINT32)mCtx->Flag;
  Out[1] = (UINT32)mCtx->Mpidr;
  Out[2] = Id;
  Out[3] = T;
  return (mCtx->Flag == 1) ? 0 : -3;
}

INTN
PwDo (
  UINT32  Op,
  UINT32  A,
  UINT32 *Out
  )
{
  UINT64 V;

  switch (Op) {
    case 0: {  // el: CurrentEL, MPIDR, GICD_CTLR, GICC_CTLR
      UINT64 El, Mp;
      __asm__ volatile ("mrs %0, CurrentEL" : "=r" (El));
      __asm__ volatile ("mrs %0, mpidr_el1" : "=r" (Mp));
      Out[0] = (UINT32)El;
      Out[1] = (UINT32)Mp;
      Out[2] = MmioRead32 (GICD_BASE + 0x000);
      Out[3] = MmioRead32 (GICC_BASE + 0x000);
      return 0;
    }
    case 1:    // gic: GICD_TYPER, GICD_IIDR, GICD_PIDR2, GICC_IIDR
      Out[0] = MmioRead32 (GICD_BASE + 0x004);
      Out[1] = MmioRead32 (GICD_BASE + 0x008);
      Out[2] = MmioRead32 (GICD_BASE + 0xFE8);
      Out[3] = MmioRead32 (GICC_BASE + 0x0FC);
      return 0;
    case 2:    // ver: PSCI_VERSION
      V = Psci (0x84000000, 0, 0, 0);
      Out[0] = (UINT32)V;
      return 0;
    case 3:    // feat ID: PSCI_FEATURES
      V = Psci (0x8400000A, A, 0, 0);
      Out[0] = (UINT32)V;
      return 0;
    case 4:    // aff MPIDR: AFFINITY_INFO
      V = Psci (0xC4000004, A, 0, 0);
      Out[0] = (UINT32)V;
      return 0;
    case 6: {  // acpi N: N=ff -> RSDP; altrimenti N-esima voce XSDT (firma, lunghezza, somma byte (deve essere 0), revisione)
      UINT8  *Rsdp = NULL;
      UINT8  *X;
      UINT32  I, Len, N, Sig;
      UINT8   Sum;
      UINT64  Ent;
      UINT64  Xa;

      for (I = 0; I < gST->NumberOfTableEntries; I++) {
        if (CompareGuid (&gST->ConfigurationTable[I].VendorGuid, &gEfiAcpi20TableGuid)) {
          Rsdp = (UINT8 *)gST->ConfigurationTable[I].VendorTable;
        }
      }
      if (Rsdp == NULL) {
        return -1;
      }
      // Tutte le letture sono a byte: le tabelle ACPI non sono allineate (la XSDT ha le voci a offset 36) e qui l'allineamento e' controllato.
      CopyMem (&Xa, Rsdp + 24, 8);
      X = (UINT8 *)(UINTN)Xa;
      CopyMem (&Len, X + 4, 4);
      N = (Len - 36) / 8;
      if (A == 0xFF) {
        Sum = 0;
        for (I = 0; I < 36; I++) {
          Sum = (UINT8)(Sum + Rsdp[I]);
        }
        Out[0] = (UINT32)(UINTN)Rsdp;
        Out[1] = N;
        Out[2] = Len;
        Out[3] = Sum;
        return 0;
      }
      {
        UINT32 K = (A >= 0x10) ? (A - 0x10) : A;     // acpi 10+k: stampa solo gli indirizzi, senza leggere la tabella

        if (K >= N) {
          return -2;
        }
        CopyMem (&Ent, X + 36 + 8 * K, 8);
        if (A >= 0x10) {
          Out[0] = (UINT32)Ent;
          Out[1] = (UINT32)(Ent >> 32);
          Out[2] = (UINT32)Xa;
          Out[3] = (UINT32)(Xa >> 32);
          return 0;
        }
      }
      Out[3] = (UINT32)Ent;
      X = (UINT8 *)(UINTN)Ent;
      CopyMem (&Len, X + 4, 4);
      CopyMem (&Sig, X, 4);
      Sum = 0;
      for (I = 0; I < Len; I++) {
        Sum = (UINT8)(Sum + X[I]);
      }
      Out[0] = Sig;
      Out[1] = Len;
      Out[2] = Sum;
      Out[3] = (Out[3] & ~0xFFU) | X[8];
      if (Sig == 0x50434146) {          // FACP: Out[3] = ArmBootArch (offset 129) << 8 | revisione
        UINT16 Aba;
        CopyMem (&Aba, X + 129, 2);
        Out[3] = ((UINT32)Aba << 8) | X[8];
      }
      return 0;
    }
    case 12: { // fs: diagnostica dei volumi SimpleFileSystem: Out = [quanti, OpenVolume ok, hanno \S7.TXT, hanno \EFI]
      EFI_HANDLE  *Hf = NULL;
      UINTN        Nf = 0, If;
      UINT32       Ok = 0, T = 0, E = 0;

      if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiSimpleFileSystemProtocolGuid, NULL, &Nf, &Hf))) {
        return -1;
      }
      for (If = 0; If < Nf; If++) {
        EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Fs;
        EFI_FILE_PROTOCOL               *Rt, *Fl;

        if (EFI_ERROR (gBS->HandleProtocol (Hf[If], &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Fs)) || EFI_ERROR (Fs->OpenVolume (Fs, &Rt))) {
          continue;
        }
        Ok++;
        if (!EFI_ERROR (Rt->Open (Rt, &Fl, L"\\S7.TXT", EFI_FILE_MODE_READ, 0))) {
          T++;
          Fl->Close (Fl);
        }
        if (!EFI_ERROR (Rt->Open (Rt, &Fl, L"\\EFI", EFI_FILE_MODE_READ, 0))) {
          E++;
          Fl->Close (Fl);
        }
        Rt->Close (Rt);
      }
      FreePool (Hf);
      Out[0] = (UINT32)Nf; Out[1] = Ok; Out[2] = T; Out[3] = E;
      return 0;
    }
    case 11: { // mmap A: descrittore della mappa di memoria UEFI che contiene la pagina A (indirizzo >> 12): tipo, inizio>>12, pagine, attributi
      UINTN                  MapSize = sizeof (mMapBuf);
      UINTN                  Key, DescSize, Cnt, I;
      UINT32                 Ver;
      EFI_MEMORY_DESCRIPTOR  *D;
      UINT64                 Pa = (UINT64)A << 12;

      if (EFI_ERROR (gBS->GetMemoryMap (&MapSize, (EFI_MEMORY_DESCRIPTOR *)mMapBuf, &Key, &DescSize, &Ver))) {
        return -1;
      }
      Cnt = MapSize / DescSize;
      for (I = 0; I < Cnt; I++) {
        D = (EFI_MEMORY_DESCRIPTOR *)(mMapBuf + I * DescSize);
        if (Pa >= D->PhysicalStart && Pa < D->PhysicalStart + D->NumberOfPages * 4096ULL) {
          Out[0] = D->Type; Out[1] = (UINT32)(D->PhysicalStart >> 12); Out[2] = (UINT32)D->NumberOfPages; Out[3] = (UINT32)D->Attribute;
          return 0;
        }
      }
      return -2;
    }
    case 10: { // kbc A: dopo un crash legge dalla RAM il kernel di Windows (codice d'arresto, stato della patch, mailbox PSCI dello stub)
      UINT64  Bs = FindKernelBase ();
      volatile UINT32 *K = (volatile UINT32 *)(UINTN)(Bs + 0xC2E620ULL);        // KiBugCheckData: [0]=codice, poi 4 parametri a 64 bit
      volatile UINT32 *M = (volatile UINT32 *)(UINTN)(Bs + 0x1005900ULL);       // mailbox dello stub: 8 slot da 16 byte (entry, ctx)

      if (Bs == 0) {
        Out[0] = 0; Out[1] = 0; Out[2] = 0; Out[3] = 0;
        return -2;
      }
      switch (A) {
        case 0:  Out[0] = (UINT32)(Bs >> 12); Out[1] = *(volatile UINT32 *)(UINTN)(Bs + KSTUB_SMC_RVA); Out[2] = *(volatile UINT32 *)(UINTN)(Bs + KSTUB_CAVE_RVA); Out[3] = K[0]; break;
        case 1:  Out[0] = K[2]; Out[1] = K[4]; Out[2] = K[6]; Out[3] = K[8]; break;           // parametri 1..4 (32 bit bassi)
        case 2:  Out[0] = *(volatile UINT32 *)(UINTN)(Bs + 0x1005800ULL); Out[1] = M[16]; Out[2] = M[18]; Out[3] = M[20]; break;   // trampolino, slot 4 entry/ctx, slot 5 entry
        default: Out[0] = M[22]; Out[1] = M[24]; Out[2] = M[26]; Out[3] = M[21]; break;   // slot 5 ctx, slot 6 entry/ctx, slot 5 entry alto
      }
      return 0;
    }
    case 8:    // park A
      return ParkDo (A, Out);
    case 9:    // wake K
      return WakeDo (A, Out);
    case 7: {  // pmu A: stato alimentazione dei 4 core del cluster A (0 = Mongoose, 1 = A53), dal PMU (kernel: exynos-pmu.c)
      UINT32 I;

      for (I = 0; I < 4; I++) {
        Out[I] = MmioRead32 (0x105C2004UL + (((UINT64)(A & 1) << 2) | I) * 0x80);
      }
      return 0;
    }
    case 5: {  // on MPIDR: accende un core, aspetta che scriva il contesto
      EFI_PHYSICAL_ADDRESS Pg;
      UINT64               Entry;
      UINT32               T;

      if (mCtx == NULL) {
        Pg = 0xFFFFFFFFULL;
        if (EFI_ERROR (gBS->AllocatePages (AllocateMaxAddress, EfiBootServicesData, 1, &Pg))) {
          return -1;
        }
        mCtx = (SMP_CTX *)(UINTN)Pg;
      }
      ZeroMem (mCtx, 4096);
      SmpCtxVar = (UINT64)(UINTN)mCtx;
      WriteBackInvalidateDataCacheRange ((VOID *)&SmpCtxVar, 64);
      WriteBackInvalidateDataCacheRange (mCtx, 4096);
      Entry = (UINT64)(UINTN)SmpEntry;
      WriteBackInvalidateDataCacheRange ((VOID *)(UINTN)(Entry & ~0xFFFULL), (UINTN)(((UINT64)(UINTN)SmpEntryEnd - (Entry & ~0xFFFULL) + 0xFFF) & ~0xFFFULL));
      V = Psci (0xC4000003, A, Entry, (UINT64)(UINTN)mCtx);
      Out[0] = (UINT32)(Entry >> 12);
      if ((INT32)V != 0) {
        Out[1] = (UINT32)V;
        return -2;
      }
      for (T = 0; T < 3000; T++) {
        InvalidateDataCacheRange (mCtx, 64);
        if (mCtx->Flag == 1) {
          break;
        }
        gBS->Stall (1000);
      }
      Out[1] = (UINT32)mCtx->Flag | ((UINT32)mCtx->Alive << 8);
      Out[2] = (UINT32)mCtx->Mpidr;
      Out[3] = (UINT32)mCtx->El;
      if (mCtx->Flag != 1) {
        Out[3] = (UINT32)mCtx->Xin;
      }
      return (mCtx->Flag == 1) ? 0 : -3;
    }
  }
  return -9;
}

// pw boot [m] PERCORSO: m = somma di bit: 1 = FADT senza PSCI, 2 = solo carica (e scarica), 4 = non parcheggiare i core, 8 = guardiano del watchdog su core 1 per 300 s, 0x10 = watchdog spento a ExitBootServices.
// Parcheggia i core (modo FADT senza PSCI se Mode==1), poi carica e avvia l'immagine EFI
// (es. \EFI\BOOT\BOOTAA64.EFI di Windows) dal primo volume SimpleFileSystem che la contiene.
INTN
PwBoot (
  CONST CHAR16  *Name,
  UINT32         Mode,
  UINT32        *Out
  )
{
  EFI_HANDLE  *H = NULL;
  UINTN        N = 0, I;
  EFI_HANDLE   Found = NULL;
  EFI_STATUS   St;
  UINT32       Dummy[4];

  St = gBS->LocateHandleBuffer (ByProtocol, &gEfiSimpleFileSystemProtocolGuid, NULL, &N, &H);
  if (EFI_ERROR (St)) {
    return -1;
  }
  for (I = 0; I < N; I++) {
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Fs;
    EFI_FILE_PROTOCOL               *Root, *F;

    if (EFI_ERROR (gBS->HandleProtocol (H[I], &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Fs))) {
      continue;
    }
    if (EFI_ERROR (Fs->OpenVolume (Fs, &Root))) {
      continue;
    }
    if (!EFI_ERROR (Root->Open (Root, &F, (CHAR16 *)Name, EFI_FILE_MODE_READ, 0))) {
      F->Close (F);
      Root->Close (Root);
      Found = H[I];
      break;
    }
    Root->Close (Root);
  }
  FreePool (H);
  if (Found == NULL) {
    return -2;
  }
  {
    EFI_DEVICE_PATH_PROTOCOL *Dp = FileDevicePath (Found, Name);
    EFI_HANDLE                Img = NULL;
    UINTN                     ExitSize = 0;

    if (Dp == NULL) {
      return -3;
    }
    if (!(Mode & 6)) {                 // bit1 = solo carica, bit2 = non parcheggiare, bit3 (8) = un altro core accarezza il watchdog per 300 s, bit4 (0x10) = watchdog spento a ExitBootServices
      mSkipMask = 0;
      if (Mode & 0x20) {
        mSkipMask |= 1U << 3;                // core 3 (A53 0x103) = guardiano del watchdog
      }
      if (Mode & 0x40) {
        mSkipMask |= 0xF0U;                  // solo A53: Mongoose (4..7) fuori
      }
      if (Mode & 0x80) {
        mSkipMask |= 0xFCU;                  // solo il core 1 parcheggiato (2..7 fuori)
      }
      mNoCpuOn = (Mode & 0x100) ? 1 : 0;       // bit 0x100: MADT con core abilitati, nessun parcheggio, PSCI nel FADT (usare con bit0 = 0)
      ParkDo (Mode & 1, Dummy);
    }
    St = gBS->LoadImage (FALSE, gImageHandle, Dp, NULL, 0, &Img);
    if (EFI_ERROR (St)) {
      Out[0] = (UINT32)St;
      return -4;
    }
    if (Mode & 2) {      // solo carica: stampa base e dimensione dell'immagine PE e la scarica
      EFI_LOADED_IMAGE_PROTOCOL *Li;

      if (!EFI_ERROR (gBS->HandleProtocol (Img, &gEfiLoadedImageProtocolGuid, (VOID **)&Li))) {
        Out[0] = (UINT32)(UINTN)Li->ImageBase;
        Out[1] = (UINT32)Li->ImageSize;
        Out[2] = (UINT32)Li->ImageCodeType;
      }
      gBS->UnloadImage (Img);
      return 0;
    }
    // Siamo dentro il tick del timer (TPL_CALLBACK): un loader come bootmgr ha bisogno di TPL_APPLICATION
    // (attese, eventi, timer). Il tick, nel frattempo, non deve rientrare (gPwBooting).
    {
      EFI_LOADED_IMAGE_PROTOCOL *Li2;
      EFI_CPU_ARCH_PROTOCOL     *Cpu = NULL;

      if (!EFI_ERROR (gBS->HandleProtocol (Img, &gEfiLoadedImageProtocolGuid, (VOID **)&Li2))) {
        mImgBase = (UINT64)(UINTN)Li2->ImageBase;
        mImgSize = Li2->ImageSize;
      }
      MmioWrite32 (PW_I4, 0);
      if (!EFI_ERROR (gBS->LocateProtocol (&gEfiCpuArchProtocolGuid, NULL, (VOID **)&Cpu)) && Cpu != NULL) {
        Cpu->RegisterInterruptHandler (Cpu, EXCEPT_AARCH64_SYNCHRONOUS_EXCEPTIONS, NULL);
        Cpu->RegisterInterruptHandler (Cpu, EXCEPT_AARCH64_SERROR, NULL);
        Cpu->RegisterInterruptHandler (Cpu, EXCEPT_AARCH64_SYNCHRONOUS_EXCEPTIONS, PwExcHandler);
        Cpu->RegisterInterruptHandler (Cpu, EXCEPT_AARCH64_SERROR, PwExcHandler);
      }
      mCpuP = Cpu;
      mEbsNoWdt = (Mode & 0x10) ? 1 : 0;
      mKPatch   = (Mode & 0x200) ? 1 : 0;
      mSel      = ((Mode >> 12) & 0xF) | ((Mode & 0x400) ? 0x10 : 0) | ((Mode & 0x800) ? 0x20 : 0);
      if (Mode & 0x20) {
        Out[1] = (UINT32)PwKeeper (300, 0x103, (Mode & 4) ? 0 : (UINT64)(UINTN)mPark);   // core 3 accarezza il watchdog per 300 s (0 = avviato)
      } else if (Mode & 8) {
        Out[1] = (UINT32)PwKeeper (300, 0x101, (Mode & 4) ? 0 : (UINT64)(UINTN)mPark);   // core 1 accarezza il watchdog per 300 s (0 = avviato)
      }
      mOrigReset = gST->RuntimeServices->ResetSystem;
      gST->RuntimeServices->ResetSystem = PwResetHook;
      mOrigEbs = gBS->ExitBootServices;
      gBS->ExitBootServices = PwEbsHook;

      gPwBooting = 1;
      gBS->SetWatchdogTimer (0, 0, 0, NULL);
      gBS->RaiseTPL (TPL_HIGH_LEVEL);
      gBS->RestoreTPL (TPL_APPLICATION);
      St = gBS->StartImage (Img, &ExitSize, NULL);
      gPwBooting = 0;
      gST->RuntimeServices->ResetSystem = mOrigReset;
      gBS->ExitBootServices = mOrigEbs;
      if (Cpu != NULL) {
        Cpu->RegisterInterruptHandler (Cpu, EXCEPT_AARCH64_SYNCHRONOUS_EXCEPTIONS, NULL);
        Cpu->RegisterInterruptHandler (Cpu, EXCEPT_AARCH64_SERROR, NULL);
      }
      MmioWrite32 (PW_I4, 0xA0000000U | ((UINT32)St & 0x0FFFFFFFU));
    }
    Out[0] = (UINT32)St;
    return -5;      // StartImage e' tornata: l'immagine e' uscita da sola
  }
}
