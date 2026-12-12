/*
  ufsexy.sys - miniport storport per il controller UFS Exynos 8890 (HCI a 0x155A0000), per Windows 10 ARM64.
  Il controller e il link sono gia' accesi da S-Boot/UEFI (HCE=1): qui si riprogramma solo la lista di trasferimento
  (1 slot, polling, un comando alla volta), si sveglia il dispositivo (START STOP UNIT alla W-LUN 0xD0) e si inoltrano
  i comandi SCSI come UPIU. Quirk Exynos (UFSHCI_QUIRK_BROKEN_DWORD_UTRD, verificato in UEFI): nell'UTRD offset e
  lunghezze sono in BYTE. Layout UCD: comando +0, risposta +0x200, PRDT +0x400 (voci da 16 byte, max 4096 byte l'una).
  Espone solo la LUN 0 (utente) come Bus 0 Target 0 Lun 0.
*/
#include <ntddk.h>
#include <storport.h>
#include <ntddscsi.h>

#define UREG_CAP     0x00
#define UREG_IS      0x20
#define UREG_IE      0x24
#define UREG_HCS     0x30
#define UREG_HCE     0x34
#define UREG_UTRLBA  0x50
#define UREG_UTRLBAU 0x54
#define UREG_UTRLDBR 0x58
#define UREG_UTRLCLR 0x5C
#define UREG_UTRLRSR 0x60

#define MAX_XFER     (256 * 1024)
#define MAX_PRD      128

typedef struct _UFSX {
    PUCHAR  Base;
    PUCHAR  Utrl;      /* 1 KB (slot 0 usato) */
    ULONGLONG UtrlPa;
    PUCHAR  Ucd;       /* 4 KB */
    ULONGLONG UcdPa;
    BOOLEAN Ready;
    ULONG   LastLba;
    ULONG   Dbg[4];
} UFSX, *PUFSX;

/* traccia che sopravvive al reset: PMU INFORM4 (0x105C0810). Nibble alto 7 = traccia del driver (il guardiano del watchdog dell'UEFI non la tocca) */
static volatile ULONG *gPmu;
#define TRACE(step, data) do { if (gPmu) WRITE_REGISTER_ULONG((PULONG)gPmu, 0x70000000u | ((ULONG)(step) << 16) | ((ULONG)(data) & 0xFFFF)); } while (0)

/* traccia di debug nel registro, scritta con Zw* sulla chiave del servizio: HKLM\SYSTEM\CurrentControlSet\Services\ufsexy (reg query ... /s) */
static WCHAR gRegBuf[300];
static UNICODE_STRING gReg;
static VOID DbgZ(PCWSTR Name, ULONG V)
{
    OBJECT_ATTRIBUTES Oa;
    HANDLE H;
    UNICODE_STRING Un;
    if (gReg.Buffer == NULL) return;
    InitializeObjectAttributes(&Oa, &gReg, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (!NT_SUCCESS(ZwOpenKey(&H, KEY_SET_VALUE, &Oa))) return;
    RtlInitUnicodeString(&Un, Name);
    ZwSetValueKey(H, &Un, 0, REG_DWORD, &V, sizeof(V));
    ZwClose(H);
}
#define Dbg(E, N, V) DbgZ(L"Z_" N, (ULONG)(V))

/* anello di log in memoria, svuotato nel registro (Z_L00..) da un work item a PASSIVE */
#ifndef ALLOW_WRITES
#define ALLOW_WRITES 0     /* 1 solo per una prova di scrittura voluta: di default il disco interno e' protetto da scrittura */
#endif
/* Variante "solo CACHE": con -DWRITE_CACHE_ONLY=1 sono ammesse WRITE(10)/WRITE(16) esclusivamente dentro la partizione CACHE
   (n.15, LBA 1148928..1200127, settori da 4 KB). Tutto il resto (GPT, EFS, modem, bootloader...) resta protetto. */
#ifndef WRITE_CACHE_ONLY
#define WRITE_CACHE_ONLY 0
#endif
#define CACHE_LBA_LO 1148928ULL
#define CACHE_LBA_HI 1200127ULL
#define LOGN 128
/* anello dedicato a READ/WRITE: tag(4) | LBA(24) | blocchi(4): tag 4 = read ok, 5 = read fail, 6 = write ok, 7 = write fail */
#define RDN 39
static volatile LONG gRdN;
static ULONG gRd[RDN];
#define LOGR(v) do { LONG _j = InterlockedIncrement(&gRdN) - 1; if (_j < RDN) gRd[_j] = (ULONG)(v); } while (0)
static volatile LONG gLogN;
static ULONG gLog[LOGN];
static WORK_QUEUE_ITEM gWi;
#define LOGV(v) do { LONG _i = InterlockedIncrement(&gLogN) - 1; if (_i < LOGN) gLog[_i] = (ULONG)(v); } while (0)

static VOID LogWorker(PVOID Ctx)
{
    LARGE_INTEGER D;
    ULONG Pass, I, N;
    WCHAR Nm[8];
    static const WCHAR Hx[] = L"0123456789ABCDEF";
    UNREFERENCED_PARAMETER(Ctx);
    D.QuadPart = -10LL * 1000 * 1000 * 3;          /* 3 s */
    for (Pass = 0; Pass < 40; Pass++) {
        KeDelayExecutionThread(KernelMode, FALSE, &D);
        N = (ULONG)gLogN;
        DbgZ(L"Z_LN", N);
        {
            ULONG M = (ULONG)gRdN, J;
            DbgZ(L"Z_RN", M);
            if (M > RDN) M = RDN;
            for (J = 0; J < M; J++) {
                Nm[0] = L'Z'; Nm[1] = L'_'; Nm[2] = L'R'; Nm[3] = Hx[(J >> 4) & 0xF]; Nm[4] = Hx[J & 0xF]; Nm[5] = 0;
                DbgZ(Nm, gRd[J]);
            }
        }
        if (N > LOGN) N = LOGN;
        for (I = 0; I < N; I++) {
            Nm[0] = L'Z'; Nm[1] = L'_'; Nm[2] = L'L'; Nm[3] = Hx[(I >> 4) & 0xF]; Nm[4] = Hx[I & 0xF]; Nm[5] = 0;
            DbgZ(Nm, gLog[I]);
        }
    }
}

static ULONG Rd(PUFSX E, ULONG O)            { return StorPortReadRegisterUlong(E, (PULONG)(E->Base + O)); }
static VOID  Wr(PUFSX E, ULONG O, ULONG V)   { StorPortWriteRegisterUlong(E, (PULONG)(E->Base + O), V); }

/* La memoria "uncached" e' Device memory su ARM64: niente accessi non allineati (memcpy/memset li usano). Solo byte. */
static VOID UcCopyTo(volatile UCHAR *D, const UCHAR *S, ULONG N) { ULONG I; for (I = 0; I < N; I++) D[I] = S[I]; }
static VOID UcCopyFrom(UCHAR *D, volatile const UCHAR *S, ULONG N) { ULONG I; for (I = 0; I < N; I++) D[I] = S[I]; }
static VOID UcZero(volatile UCHAR *D, ULONG N) { ULONG I; for (I = 0; I < N; I++) D[I] = 0; }

/* Clean+invalidate di tutta la cache dati per set/way (L1 e L2): non serve nessun indirizzo virtuale, ma vale solo con la CPU unica
   (set/way e' locale al core). Sequenza standard dell'ARM ARM; usa solo x0-x15 (x18 e' riservato da Windows). */
VOID DcFlushAll(VOID);
__asm__ (
  ".text\n"
  ".balign 16\n"
  ".global DcFlushAll\n"
  "DcFlushAll:\n"
  "  dsb sy\n"
  "  mrs x0, clidr_el1\n"
  "  ubfx x3, x0, #24, #3\n"           // LoC
  "  cbz x3, 9f\n"
  "  mov x10, #0\n"
  "1:\n"
  "  add x2, x10, x10, lsr #1\n"
  "  lsr x1, x0, x2\n"
  "  and x1, x1, #7\n"
  "  cmp x1, #2\n"
  "  b.lt 8f\n"
  "  msr csselr_el1, x10\n"
  "  isb\n"
  "  mrs x1, ccsidr_el1\n"
  "  and x2, x1, #7\n"
  "  add x2, x2, #4\n"
  "  mov x4, #0x3ff\n"
  "  and x4, x4, x1, lsr #3\n"
  "  clz w5, w4\n"
  "  mov x7, #0x7fff\n"
  "  and x7, x7, x1, lsr #13\n"
  "2:\n"
  "  mov x9, x4\n"
  "3:\n"
  "  lsl x6, x9, x5\n"
  "  orr x11, x10, x6\n"
  "  lsl x6, x7, x2\n"
  "  orr x11, x11, x6\n"
  "  dc cisw, x11\n"
  "  subs x9, x9, #1\n"
  "  b.ge 3b\n"
  "  subs x7, x7, #1\n"
  "  b.ge 2b\n"
  "8:\n"
  "  add x10, x10, #2\n"
  "  cmp x3, x10, lsr #1\n"
  "  b.gt 1b\n"
  "9:\n"
  "  dsb sy\n"
  "  isb\n"
  "  ret\n"
);

/* Dispositivo non coerente (_CCA=0): clean+invalidate per indirizzo virtuale attorno ai trasferimenti DMA. */
static VOID DcRange(PVOID P, ULONG L)
{
    ULONGLONG Ctr, Line, A, End;
    if (P == NULL || L == 0) return;
    __asm__ volatile ("mrs %0, ctr_el0" : "=r" (Ctr));
    Line = 4ULL << ((Ctr >> 16) & 0xF);
    A = (ULONGLONG)(ULONG_PTR)P & ~(Line - 1);
    End = (ULONGLONG)(ULONG_PTR)P + L;
    for (; A < End; A += Line) {
        __asm__ volatile ("dc civac, %0" : : "r" (A) : "memory");
    }
    __asm__ volatile ("dsb sy" : : : "memory");
}

/* Se l'MDL non era gia' mappato lo mappiamo noi e lo restituiamo in *Mapped: va smappato a fine richiesta (MmUnmapLockedPages),
   altrimenti restano riferimenti pendenti sulle pagine del chiamante e all'uscita del processo c'e' la schermata blu 0x1A_3453
   (tabelle di pagina di un processo terminato ancora referenziate). */
static PVOID GetVa(PUFSX E, PSCSI_REQUEST_BLOCK Srb, PMDL *Mapped)
{
    PVOID Mdl = NULL, V;
    *Mapped = NULL;
    TRACE(0x61, 0);
    if (StorPortGetOriginalMdl(E, Srb, &Mdl) == 0 && Mdl != NULL) {
        BOOLEAN Pre = (((PMDL)Mdl)->MdlFlags & (MDL_MAPPED_TO_SYSTEM_VA | MDL_SOURCE_IS_NONPAGED_POOL)) != 0;
        TRACE(0x62, 0);
        V = MmGetSystemAddressForMdlSafe((PMDL)Mdl, NormalPagePriority | MdlMappingNoExecute);
        if (V != NULL && !Pre) *Mapped = (PMDL)Mdl;
        TRACE(0x63, V != NULL);
        return V;
    }
    TRACE(0x64, Mdl != NULL);
    return NULL;
}

static ULONG CacheOp(PUFSX E, PSCSI_REQUEST_BLOCK Srb, PSTOR_SCATTER_GATHER_LIST Sg, BOOLEAN ReadOp)
{
    PVOID Mdl = NULL;
    ULONG Path = 0, El;

    if (StorPortGetOriginalMdl(E, Srb, &Mdl) == 0 && Mdl != NULL) {
        KeFlushIoBuffers((PMDL)Mdl, ReadOp, TRUE);
        return 1;
    }
    if (Sg != NULL) {
        for (El = 0; El < Sg->NumberOfElements; El++) {
            PHYSICAL_ADDRESS Pa;
            PVOID V;
            Pa.QuadPart = Sg->List[El].PhysicalAddress.QuadPart;
            V = MmMapIoSpace(Pa, Sg->List[El].Length, MmCached);
            if (V != NULL) {
                DcRange(V, Sg->List[El].Length);
                MmUnmapIoSpace(V, Sg->List[El].Length);
                Path = 2;
            }
        }
    }
    return Path;
}

static ULONG Crc32(const UCHAR *P, ULONG N)
{
    ULONG C = 0xFFFFFFFFu, I, K;
    for (I = 0; I < N; I++) {
        C ^= P[I];
        for (K = 0; K < 8; K++) C = (C >> 1) ^ (0xEDB88320u & (0u - (C & 1u)));
    }
    return ~C;
}

/* Prova: la GPT Samsung ha HeaderSize = 512 (CRC su 512 byte, valido per specifica). Presento a Windows un header "standard" da 92 byte. */
static ULONG PatchGptHeader(PUCHAR B, ULONG Len)
{
    ULONG Hs, C;
    if (Len < 512 || B[0] != 'E' || B[1] != 'F' || B[2] != 'I' || B[3] != ' ' || B[4] != 'P' || B[5] != 'A' || B[6] != 'R' || B[7] != 'T') return 0;
    Hs = *(PULONG)(B + 12);
    if (Hs == 92) return 0;
    *(PULONG)(B + 12) = 92;
    *(PULONG)(B + 16) = 0;
    C = Crc32(B, 92);
    *(PULONG)(B + 16) = C;
    return 1;
}

static VOID Be32(PUCHAR P, ULONG V) { P[0] = (UCHAR)(V >> 24); P[1] = (UCHAR)(V >> 16); P[2] = (UCHAR)(V >> 8); P[3] = (UCHAR)V; }

/* Dir: 0 nessun dato, 1 host->dispositivo (scrittura), 2 dispositivo->host (lettura).
   Ritorna: >=0 stato SCSI (0 = GOOD, 2 = CHECK CONDITION), <0 errore di trasporto. Sense (se presente) in Sense[18]. */
static LONG UfsExec(PUFSX E, UCHAR Lun, const UCHAR *Cdb, ULONG CdbLen, ULONG Dir, ULONG Len,
                    PSTOR_SCATTER_GATHER_LIST Sg, ULONGLONG DataPa, PUCHAR Sense, PULONG SenseLen)
{
    PULONG D = (PULONG)E->Utrl;
    PUCHAR C = E->Ucd;
    ULONG  I, Entries = 0;

    TRACE(0x30, ((ULONG)(ULONG_PTR)E->Utrl) >> 12);
    UcZero(E->Utrl, 1024);
    TRACE(0x31, 0);
    UcZero(E->Ucd, 4096);
    TRACE(0x32, 0);
    C[0] = 0x01;
    C[1] = (Dir == 2) ? 0x40 : (Dir == 1) ? 0x20 : 0x00;
    C[2] = Lun;
    C[3] = 0;
    TRACE(0x33, 0);
    Be32(C + 12, Len);
    TRACE(0x34, 0);
    UcCopyTo(C + 16, Cdb, CdbLen > 16 ? 16 : CdbLen);
    TRACE(0x35, 0);

    if (Len != 0 && Sg != NULL) {
        PULONG P = (PULONG)(C + 0x400);
        ULONG  El;
        for (El = 0; El < Sg->NumberOfElements; El++) {
            ULONGLONG A = (ULONGLONG)Sg->List[El].PhysicalAddress.QuadPart;
            ULONG     L = Sg->List[El].Length;
            while (L != 0) {
                ULONG N = (L > 4096) ? 4096 : L;
                if (Entries >= MAX_PRD) return -5;
                P[Entries * 4 + 0] = (ULONG)A;
                P[Entries * 4 + 1] = (ULONG)(A >> 32);
                P[Entries * 4 + 2] = 0;
                P[Entries * 4 + 3] = N - 1;
                Entries++;
                A += N;
                L -= N;
            }
        }
    }

    if (Len != 0 && Sg == NULL && DataPa != 0) {
        PULONG P = (PULONG)(C + 0x400);
        P[0] = (ULONG)DataPa; P[1] = (ULONG)(DataPa >> 32); P[2] = 0; P[3] = Len - 1;
        Entries = 1;
    }
    D[0] = 0x01000000U | ((Dir == 2) ? 0x04000000U : (Dir == 1) ? 0x02000000U : 0U);
    D[1] = 0;
    D[2] = 0x0F;
    D[3] = 0;
    D[4] = (ULONG)E->UcdPa;
    D[5] = (ULONG)(E->UcdPa >> 32);
    D[6] = (0x200U << 16) | 0x200U;
    D[7] = (Entries != 0) ? ((0x400U << 16) | (Entries * 16)) : 0;

    TRACE(0x36, 0);
    KeMemoryBarrier();
    TRACE(0x20, Cdb[0]);
    Wr(E, UREG_IS, Rd(E, UREG_IS));
    Wr(E, UREG_UTRLDBR, 1);
    for (I = 0; I < 3000000; I++) {          /* ~3 s */
        if ((Rd(E, UREG_UTRLDBR) & 1) == 0) break;
        StorPortStallExecution(1);
    }
    KeMemoryBarrier();
    TRACE(0x21, I);
    if (I >= 3000000) {
        Wr(E, UREG_UTRLCLR, ~1U);
        E->Dbg[0] = 0xDEAD0001;
        return -3;
    }
    E->Dbg[0] = D[2];
    E->Dbg[1] = Rd(E, UREG_IS);
    if ((D[2] & 0xFF) != 0) {
        PULONG P0 = (PULONG)(C + 0x400);
        LOGV(0xE0000000u | ((D[2] & 0xFF) << 16) | (E->Dbg[1] & 0xFFFF));
        LOGV(0xE1000000u | (Dir << 20) | (Entries << 12) | (CdbLen & 0xFF));
        LOGV(0xE2000000u | (Len & 0xFFFFFF));
        LOGV(P0[0]);
        LOGV(0xE3000000u | (P0[1] & 0xFFFFFF));
        return -4;
    }
    {
        PUCHAR R = C + 0x200;
        LONG   St = R[7];
        if (St == 2 && Sense != NULL && SenseLen != NULL) {
            ULONG SL = ((ULONG)R[32] << 8) | R[33];
            if (SL > 18) SL = 18;
            UcCopyFrom(Sense, R + 34, SL);
            *SenseLen = SL;
        }
        return St;
    }
}

static VOID UfsProgramList(PUFSX E)
{
    ULONG I;
    Wr(E, UREG_UTRLRSR, 0);
    for (I = 0; I < 1000; I++) StorPortStallExecution(10);
    Wr(E, UREG_IE, 0);
    Wr(E, UREG_UTRLBA, (ULONG)E->UtrlPa);
    Wr(E, UREG_UTRLBAU, (ULONG)(E->UtrlPa >> 32));
    Wr(E, UREG_UTRLRSR, 1);
    Wr(E, UREG_IS, Rd(E, UREG_IS));
}

/* Eseguito in HwFindAdapter (PASSIVE_LEVEL): sveglia il device, prova TUR, READ CAPACITY(10) e la lettura del settore 1 (GPT) e registra tutto. */
static VOID UfsBringUp(PUFSX E, PUCHAR Data, ULONGLONG DataPa)
{
    static const UCHAR Ssu[6] = { 0x1B, 0, 0, 0, 0x10, 0 };
    static const UCHAR Tur[6] = { 0, 0, 0, 0, 0, 0 };
    UCHAR Cdb[16];
    LONG R;
    ULONG I;

    TRACE(0x10, 0);
    UfsProgramList(E);
    TRACE(0x11, 0);
    R = UfsExec(E, 0xD0, Ssu, 6, 0, 0, NULL, 0, NULL, NULL);
    TRACE(0x12, R);
    Dbg(0, "B0_ssu", R);
    for (I = 0; I < 5; I++) {
        R = UfsExec(E, 0, Tur, 6, 0, 0, NULL, 0, NULL, NULL);
        if (R == 0) break;
        StorPortStallExecution(10000);
    }
    TRACE(0x13, R);
    Dbg(0, "B1_tur", R);
    Dbg(0, "B1b_ocs", E->Dbg[0]);
    RtlZeroMemory(Cdb, 16);
    UcZero(Data, 4096);
    Cdb[0] = 0x25;
    R = UfsExec(E, 0, Cdb, 10, 2, 8, NULL, DataPa, NULL, NULL);
    TRACE(0x14, R);
    Dbg(0, "B2_rcap", R);
    E->LastLba = ((ULONG)Data[0] << 24) | ((ULONG)Data[1] << 16) | ((ULONG)Data[2] << 8) | Data[3];
    Dbg(0, "B3_lastlba", ((ULONG)Data[0] << 24) | ((ULONG)Data[1] << 16) | ((ULONG)Data[2] << 8) | Data[3]);
    Dbg(0, "B4_blksz", ((ULONG)Data[4] << 24) | ((ULONG)Data[5] << 16) | ((ULONG)Data[6] << 8) | Data[7]);
    RtlZeroMemory(Cdb, 16);
    UcZero(Data, 4096);
    Cdb[0] = 0x28; Cdb[5] = 1; Cdb[8] = 1;          /* READ(10) LBA 1, 1 blocco da 4 KB */
    R = UfsExec(E, 0, Cdb, 10, 2, 4096, NULL, DataPa, NULL, NULL);
    TRACE(0x15, R);
    Dbg(0, "B5_read", R);
    Dbg(0, "B6_sig0", *(PULONG)Data);          /* "EFI " = 0x20494645 */
    Dbg(0, "B7_sig1", *(PULONG)(Data + 4));    /* "PART" = 0x54524150 */
    TRACE(0x16, 0);
    E->Ready = TRUE;
}

BOOLEAN UfsInterrupt(PVOID Ext)
{
    PUFSX E = (PUFSX)Ext;
    ULONG Is = Rd(E, UREG_IS);
    ULONG Ie = Rd(E, UREG_IE);
    TRACE(0x50, Is & 0xFFFF);
    LOGV(0xC4000000u | (Is & 0xFFFFFF));
    if (Is != 0) {
        Wr(E, UREG_IE, 0);
        Wr(E, UREG_IS, Is);        /* cancella gli stati pendenti */
        return TRUE;
    }
    UNREFERENCED_PARAMETER(Ie);
    return FALSE;
}

BOOLEAN UfsHwInitialize(PVOID Ext)
{
    UNREFERENCED_PARAMETER(Ext);
    LOGV(0xC1000000u);
    return TRUE;
}

ULONG UfsFindAdapter(PVOID Ext, PVOID Ctx, PVOID Bus, PCHAR Arg, PPORT_CONFIGURATION_INFORMATION Cfg, PBOOLEAN Again)
{
    PUFSX E = (PUFSX)Ext;
    PVOID Unc;
    STOR_PHYSICAL_ADDRESS Pa;
    ULONG Len, Cap;

    UNREFERENCED_PARAMETER(Ctx); UNREFERENCED_PARAMETER(Bus); UNREFERENCED_PARAMETER(Arg);
    *Again = FALSE;
    {
        PHYSICAL_ADDRESS Pm; Pm.QuadPart = 0x105C0000ULL;
        gPmu = (volatile ULONG *)MmMapIoSpace(Pm, 0x1000, MmNonCached);
        if (gPmu) gPmu = (volatile ULONG *)((PUCHAR)gPmu + 0x810);
    }
    TRACE(0x01, 0);
    Dbg(Ext, "F0_nranges", Cfg->NumberOfAccessRanges);
    if (Cfg->NumberOfAccessRanges >= 1) {
        Dbg(Ext, "F1_inmem", (*Cfg->AccessRanges)[0].RangeInMemory);
        Dbg(Ext, "F2_startlo", (ULONG)(*Cfg->AccessRanges)[0].RangeStart.LowPart);
        Dbg(Ext, "F3_len", (*Cfg->AccessRanges)[0].RangeLength);
    }
    Dbg(Ext, "F4_itype", (ULONG)Cfg->AdapterInterfaceType);
    if (Cfg->NumberOfAccessRanges < 1 || !(*Cfg->AccessRanges)[0].RangeInMemory) return SP_RETURN_NOT_FOUND;
    E->Base = (PUCHAR)StorPortGetDeviceBase(Ext, Cfg->AdapterInterfaceType, Cfg->SystemIoBusNumber,
                                            (*Cfg->AccessRanges)[0].RangeStart, (*Cfg->AccessRanges)[0].RangeLength, FALSE);
    Dbg(Ext, "F5_base", E->Base != NULL);
    if (E->Base == NULL) return SP_RETURN_NOT_FOUND;
    Cap = Rd(E, UREG_CAP);
    Dbg(Ext, "F6_cap", Cap);
    Dbg(Ext, "F7_hce", Rd(E, UREG_HCE));
    Dbg(Ext, "F8_hcs", Rd(E, UREG_HCS));

    Cfg->MaximumTransferLength   = MAX_XFER;
    Cfg->NumberOfPhysicalBreaks  = MAX_PRD - 1;
    Cfg->AlignmentMask           = 3;
    Cfg->ScatterGather           = TRUE;
    Cfg->Master                  = TRUE;
    Cfg->CachesData              = FALSE;
    Cfg->NumberOfBuses           = 1;
    Cfg->MaximumNumberOfTargets  = 1;
    Cfg->MaximumNumberOfLogicalUnits = 1;
    Cfg->MapBuffers              = STOR_MAP_ALL_BUFFERS;      /* serve il VA di ogni buffer per la manutenzione di cache */
    Cfg->NeedPhysicalAddresses   = TRUE;
    Cfg->TaggedQueuing           = TRUE;
    Cfg->MultipleRequestPerLu    = TRUE;
    Cfg->ResetTargetSupported    = TRUE;
    /* niente DMA v3: con quel flag storport non mappa i buffer e la cache (dispositivo non coerente) la gestisco io per VA */
    Cfg->AutoRequestSense        = TRUE;
    Cfg->Dma64BitAddresses       = (Cap & 0x01000000) ? SCSI_DMA64_MINIPORT_FULL64BIT_SUPPORTED : 0;
    Cfg->DmaWidth                = (Cap & 0x01000000) ? Width32Bits : Width32Bits;
    Cfg->SrbExtensionSize        = 0;
    Cfg->MaxNumberOfIO           = 31;      /* come storufs (32 con una slot riservata) */
    Cfg->MaxIOsPerLun            = 32;
    Cfg->InitialLunQueueDepth    = 32;

    Unc = StorPortGetUncachedExtension(Ext, Cfg, 12288);
    Dbg(Ext, "F9_unc", Unc != NULL);
    if (Unc == NULL) return SP_RETURN_ERROR;
    UcZero((PUCHAR)Unc, 12288);
    Len = 12288;
    Pa = StorPortGetPhysicalAddress(Ext, NULL, Unc, &Len);
    E->Utrl = (PUCHAR)Unc;
    E->UtrlPa = (ULONGLONG)Pa.QuadPart;
    E->Ucd = (PUCHAR)Unc + 4096;
    E->UcdPa = E->UtrlPa + 4096;
    Dbg(Ext, "FA_utrlpa_lo", (ULONG)E->UtrlPa);
    Dbg(Ext, "FB_utrlpa_hi", (ULONG)(E->UtrlPa >> 32));
    if (Rd(E, UREG_HCE) & 1) {
        UfsBringUp(E, (PUCHAR)Unc + 8192, E->UtrlPa + 8192);
    }
    LOGV(0xF0000000u);
    ExInitializeWorkItem(&gWi, LogWorker, NULL);
    ExQueueWorkItem(&gWi, DelayedWorkQueue);
    return SP_RETURN_FOUND;
}

BOOLEAN UfsResetBus(PVOID Ext, ULONG PathId) { UNREFERENCED_PARAMETER(Ext); UNREFERENCED_PARAMETER(PathId); LOGV(0xC3000000u); return TRUE; }

SCSI_ADAPTER_CONTROL_STATUS UfsAdapterControl(PVOID Ext, SCSI_ADAPTER_CONTROL_TYPE Type, PVOID Param)
{
    UNREFERENCED_PARAMETER(Ext);
    LOGV(0xC2000000u | (ULONG)Type);
    switch (Type) {
    case ScsiQuerySupportedControlTypes: {
        PSCSI_SUPPORTED_CONTROL_TYPE_LIST L = (PSCSI_SUPPORTED_CONTROL_TYPE_LIST)Param;
        if (ScsiStopAdapter < L->MaxControlType)    L->SupportedTypeList[ScsiStopAdapter] = TRUE;
        if (ScsiRestartAdapter < L->MaxControlType) L->SupportedTypeList[ScsiRestartAdapter] = TRUE;
        if (ScsiQuerySupportedControlTypes < L->MaxControlType) L->SupportedTypeList[ScsiQuerySupportedControlTypes] = TRUE;
        return ScsiAdapterControlSuccess;
    }
    case ScsiStopAdapter:    return ScsiAdapterControlSuccess;
    case ScsiRestartAdapter: return ScsiAdapterControlSuccess;
    default:                 return ScsiAdapterControlUnsuccessful;
    }
}

static VOID Done(PUFSX E, PSCSI_REQUEST_BLOCK Srb, UCHAR Status)
{
    TRACE(0x41, ((ULONG)Srb->Function << 8) | Status);
    if (Status != SRB_STATUS_SUCCESS) LOGV(0xA0000000u | ((ULONG)Srb->Function << 16) | Status);
    Srb->SrbStatus = Status;
    StorPortNotification(RequestComplete, E, Srb);
    StorPortNotification(NextRequest, E);
}

BOOLEAN UfsStartIo(PVOID Ext, PSCSI_REQUEST_BLOCK Srb)
{
    PUFSX E = (PUFSX)Ext;

    TRACE(0x40, ((ULONG)Srb->Function << 8) | ((Srb->Function == SRB_FUNCTION_EXECUTE_SCSI) ? Srb->Cdb[0] : 0));
    LOGV(0x10000000u | ((ULONG)Srb->Function << 16) | ((Srb->Function == SRB_FUNCTION_EXECUTE_SCSI) ? ((ULONG)Srb->Cdb[0] << 8) : 0) | ((ULONG)Srb->PathId << 6) | ((ULONG)Srb->TargetId << 3) | Srb->Lun);
    switch (Srb->Function) {
    case SRB_FUNCTION_EXECUTE_SCSI: {
        UCHAR Cdb[16];
        UCHAR Sense[18];
        ULONG SenseLen = 0, Dir = 0;
        LONG  Rc;
        PSTOR_SCATTER_GATHER_LIST Sg = NULL;
        PVOID Va = NULL;
        PMDL  MappedMdl = NULL;

        if (Srb->PathId != 0 || Srb->TargetId != 0 || Srb->Lun != 0 || !E->Ready) { Done(E, Srb, SRB_STATUS_NO_DEVICE); return TRUE; }
        RtlZeroMemory(Cdb, 16);
        RtlCopyMemory(Cdb, Srb->Cdb, Srb->CdbLength > 16 ? 16 : Srb->CdbLength);

#if !ALLOW_WRITES
#if WRITE_CACHE_ONLY
        {
            BOOLEAN Ok = FALSE;
            if (Cdb[0] == 0x2A || Cdb[0] == 0x8A) {
                ULONGLONG Lba, Cnt;
                if (Cdb[0] == 0x2A) {
                    Lba = ((ULONGLONG)Cdb[2] << 24) | ((ULONGLONG)Cdb[3] << 16) | ((ULONGLONG)Cdb[4] << 8) | Cdb[5];
                    Cnt = ((ULONGLONG)Cdb[7] << 8) | Cdb[8];
                } else {
                    Lba = ((ULONGLONG)Cdb[2] << 56) | ((ULONGLONG)Cdb[3] << 48) | ((ULONGLONG)Cdb[4] << 40) | ((ULONGLONG)Cdb[5] << 32) |
                          ((ULONGLONG)Cdb[6] << 24) | ((ULONGLONG)Cdb[7] << 16) | ((ULONGLONG)Cdb[8] << 8) | Cdb[9];
                    Cnt = ((ULONGLONG)Cdb[10] << 24) | ((ULONGLONG)Cdb[11] << 16) | ((ULONGLONG)Cdb[12] << 8) | Cdb[13];
                }
                if (Cnt != 0 && Lba >= CACHE_LBA_LO && Lba + Cnt - 1 <= CACHE_LBA_HI) Ok = TRUE;
#ifdef WRITE_RANGE2_LO
                if (Cnt != 0 && Lba >= WRITE_RANGE2_LO && Lba + Cnt - 1 <= WRITE_RANGE2_HI) Ok = TRUE;   /* secondo intervallo consentito (solo con -DWRITE_RANGE2_*, es. USERDATA per l'installazione) */
#endif
            }
            if (Ok) goto write_allowed;
        }
#endif
        if (Cdb[0] == 0x2A || Cdb[0] == 0x8A || Cdb[0] == 0x0A || Cdb[0] == 0x42 || Cdb[0] == 0x41 || Cdb[0] == 0x93 || Cdb[0] == 0x3B || Cdb[0] == 0x04 || Cdb[0] == 0x15 || Cdb[0] == 0x55 || Cdb[0] == 0xA2) {
            if (Cdb[0] == 0x2A) {
                ULONG Lba = ((ULONG)Cdb[2] << 24) | ((ULONG)Cdb[3] << 16) | ((ULONG)Cdb[4] << 8) | Cdb[5];
                LOGR((7u << 28) | ((Lba & 0xFFFFFFu) << 4) | 1u);
            } else {
                LOGR(0xF0000000u | Cdb[0]);
            }
            Srb->ScsiStatus = 2;                    /* CHECK CONDITION: DATA PROTECT (7), WRITE PROTECTED (27h) */
            if (Srb->SenseInfoBuffer != NULL && Srb->SenseInfoBufferLength >= 14) {
                PUCHAR Sn = (PUCHAR)Srb->SenseInfoBuffer;
                ULONG Kq;
                for (Kq = 0; Kq < 14; Kq++) Sn[Kq] = 0;
                Sn[0] = 0x70; Sn[2] = 0x07; Sn[7] = 6; Sn[12] = 0x27; Sn[13] = 0x00;
                Srb->SenseInfoBufferLength = 14;
                Srb->SrbStatus = SRB_STATUS_ERROR | SRB_STATUS_AUTOSENSE_VALID;
                StorPortNotification(RequestComplete, E, Srb);
                StorPortNotification(NextRequest, E);
            } else {
                Done(E, Srb, SRB_STATUS_ERROR);
            }
            return TRUE;
        }
#endif
#if !ALLOW_WRITES && WRITE_CACHE_ONLY
write_allowed:
#endif
        if (Cdb[0] == 0x1A || Cdb[0] == 0x5A) {     /* MODE SENSE(6/10): UFS non li supporta in modo affidabile (OCS FATAL): risposta sintetica, scrivibile, nessun block descriptor */
            PUCHAR B = (PUCHAR)Srb->DataBuffer;
            ULONG  N = (Cdb[0] == 0x1A) ? 4 : 8;
            if (B != NULL && Srb->DataTransferLength >= N) {
                ULONG K;
                for (K = 0; K < N; K++) B[K] = 0;
                if (Cdb[0] == 0x1A) { B[0] = 3; } else { B[1] = 6; }
                Srb->DataTransferLength = N;
                Srb->ScsiStatus = 0;
                Done(E, Srb, SRB_STATUS_SUCCESS);
                return TRUE;
            }
        }
        if (Cdb[0] == 0xA0) {                       /* REPORT LUNS: una sola LUN (0) */
            PUCHAR B = (PUCHAR)Srb->DataBuffer;
            if (B != NULL && Srb->DataTransferLength >= 16) {
                RtlZeroMemory(B, 16);
                B[3] = 8;
                Srb->DataTransferLength = 16;
                Srb->ScsiStatus = 0;
                Done(E, Srb, SRB_STATUS_SUCCESS);
                return TRUE;
            }
        }
        if (Srb->SrbFlags & SRB_FLAGS_DATA_IN)  Dir = 2;
        if (Srb->SrbFlags & SRB_FLAGS_DATA_OUT) Dir = 1;
        if (Srb->DataTransferLength == 0) Dir = 0;
        if (Dir != 0) {
            Sg = StorPortGetScatterGatherList(E, Srb);
            if (Sg == NULL) { Done(E, Srb, SRB_STATUS_ERROR); return TRUE; }
        }
        Va = Srb->DataBuffer;
        if (Dir != 0 && Va == NULL) { Va = GetVa(E, Srb, &MappedMdl); }
        if (Dir != 0) { TRACE(0x70, Cdb[0]); DcFlushAll(); TRACE(0x71, Cdb[0]); }      /* prima: dati sporchi in RAM, nessuna linea sul buffer */
        Rc = UfsExec(E, 0, Cdb, Srb->CdbLength, Dir, Dir ? Srb->DataTransferLength : 0, Sg, 0, Sense, &SenseLen);
        if (Cdb[0] == 0x28 || Cdb[0] == 0x2A) {
            ULONG Lba = ((ULONG)Cdb[2] << 24) | ((ULONG)Cdb[3] << 16) | ((ULONG)Cdb[4] << 8) | Cdb[5];
            ULONG Cnt = ((ULONG)Cdb[7] << 8) | Cdb[8];
            ULONG Tag = (Cdb[0] == 0x28 ? 4u : 6u) + (Rc != 0 ? 1u : 0u);
            LOGR((Tag << 28) | ((Lba & 0xFFFFFFu) << 4) | (Cnt > 15 ? 15u : Cnt));
            LOGV(0x60000000u | (Va != NULL ? 1u : 0u));
            if (Cdb[0] == 0x28 && Rc == 0 && Va != NULL && (Lba == 1 || Lba == E->LastLba)) {
                if (PatchGptHeader((PUCHAR)Va, Srb->DataTransferLength)) LOGV(0x70000000u | (Lba & 0x0FFFFFFFu));
            }
            if (Cdb[0] == 0x28 && Rc == 0) {
                if (Va == NULL || Srb->DataTransferLength < 4) {
                    LOGR(0x80000000u | (Srb->DataTransferLength & 0xFFFFFF));
                } else {
                    PUCHAR B = (PUCHAR)Va;
                    LOGR(*(PULONG)B);
                    if (Srb->DataTransferLength >= 20) LOGR(*(PULONG)(B + 16));
                    if (Srb->DataTransferLength >= 4100) LOGR(*(PULONG)(B + 4096));
                }
            }
        }
        if (Dir == 2) { TRACE(0x72, Cdb[0]); DcFlushAll(); TRACE(0x73, Cdb[0]); }      /* dopo: la CPU deve rileggere dalla RAM */
        if (MappedMdl != NULL) { MmUnmapLockedPages(MappedMdl->MappedSystemVa, MappedMdl); MappedMdl = NULL; }
        LOGV(0xB0000000u | ((ULONG)Cdb[0] << 16) | ((ULONG)Rc & 0xFFFF));
        if (Rc == 2 && SenseLen >= 14) LOGV(0xB8000000u | ((ULONG)(Sense[2] & 0xF) << 16) | ((ULONG)Sense[12] << 8) | Sense[13]);
        if (Rc < 0) {
            Srb->ScsiStatus = 0;
            Done(E, Srb, (Rc == -3) ? SRB_STATUS_TIMEOUT : SRB_STATUS_ERROR);
        } else if (Rc == 0) {
            Srb->ScsiStatus = 0;
            Done(E, Srb, SRB_STATUS_SUCCESS);
        } else {
            Srb->ScsiStatus = (UCHAR)Rc;
            if (SenseLen != 0 && Srb->SenseInfoBuffer != NULL && Srb->SenseInfoBufferLength != 0) {
                ULONG N = SenseLen < Srb->SenseInfoBufferLength ? SenseLen : Srb->SenseInfoBufferLength;
                RtlCopyMemory(Srb->SenseInfoBuffer, Sense, N);
                Srb->SrbStatus = SRB_STATUS_ERROR | SRB_STATUS_AUTOSENSE_VALID;
                StorPortNotification(RequestComplete, E, Srb);
                StorPortNotification(NextRequest, E);
            } else {
                Done(E, Srb, SRB_STATUS_ERROR);
            }
        }
        return TRUE;
    }
    case SRB_FUNCTION_IO_CONTROL: {
        PSRB_IO_CONTROL Ic = (PSRB_IO_CONTROL)Srb->DataBuffer;
        if (Ic != NULL && Srb->DataTransferLength >= sizeof(SRB_IO_CONTROL)) {
            LOGV(0x30000000u | (Ic->ControlCode & 0x0FFFFFFF));
            LOGV(0x38000000u | (Ic->Signature[0] << 16) | (Ic->Signature[1] << 8) | Ic->Signature[2]);
        } else {
            LOGV(0x3F000000u | (Srb->DataTransferLength & 0xFFFFFF));
        }
        Done(E, Srb, SRB_STATUS_INVALID_REQUEST);
        return TRUE;
    }
    case SRB_FUNCTION_RESET_BUS:
    case SRB_FUNCTION_RESET_DEVICE:
    case SRB_FUNCTION_RESET_LOGICAL_UNIT:
    case SRB_FUNCTION_FLUSH:
    case SRB_FUNCTION_SHUTDOWN:
    case SRB_FUNCTION_PNP: {
        PSCSI_PNP_REQUEST_BLOCK Pn = (PSCSI_PNP_REQUEST_BLOCK)Srb;
        LOGV(0x20000000u | ((ULONG)Pn->PnPAction << 8) | (Pn->SrbPnPFlags & 0xFF));
        Done(E, Srb, SRB_STATUS_SUCCESS);
        return TRUE;
    }
    case SRB_FUNCTION_POWER:
    case SRB_FUNCTION_ABORT_COMMAND:
    case SRB_FUNCTION_TERMINATE_IO:
        Done(E, Srb, SRB_STATUS_SUCCESS);
        return TRUE;
    default:
        Done(E, Srb, SRB_STATUS_INVALID_REQUEST);
        return TRUE;
    }
}

/* Codice della schermata blu in INFORM4 (la webcam non riesce a leggere il testo del BSOD).
   KiBugCheckData = ntoskrnl.exe di WinPE 19041 ARM64 (boot.wim), RVA 0xC2E620: [0]=codice, [1..4]=parametri; KeBugCheckEx = RVA 0x3B47C0
   (trovato disassemblando KeBugCheck2: "stp x9,x27,[x19]" con x19 = 0x140C2E620). Valido solo per questa build del kernel: se l'intestazione
   PE non torna (o l'RVA non e' nel modulo) il callback non fa nulla.
   Formato: 0x7B | codice(12 bit) | param1(12 bit): 0x7BEEEPPP. Il guardiano del watchdog non tocca i valori con nibble alto 7. */
#define KI_BUGCHECKDATA_RVA 0xC2E620ULL
#define KE_BUGCHECKEX_RVA   0x3B47C0ULL
static volatile ULONGLONG *gBcData;
static KBUGCHECK_CALLBACK_RECORD gBcRec;
static UCHAR gBcBuf[16];
static VOID UfsBugCheck(PVOID Buf, ULONG Len)
{
    ULONGLONG C, P1;
    UNREFERENCED_PARAMETER(Buf); UNREFERENCED_PARAMETER(Len);
    if (gBcData == NULL || gPmu == NULL) return;
    C = gBcData[0]; P1 = gBcData[1];
    WRITE_REGISTER_ULONG((PULONG)gPmu, 0x7B000000u | (((ULONG)C & 0xFFF) << 12) | ((ULONG)P1 & 0xFFF));
}
static VOID BcInit(VOID)
{
    PUCHAR Base = (PUCHAR)((ULONG_PTR)&KeBugCheckEx - (ULONG_PTR)KE_BUGCHECKEX_RVA);
    if (((ULONG_PTR)Base & 0xFFF) != 0) { Dbg(0, "E2_bc", 1); return; }
    if (*(PUSHORT)Base != 0x5A4D) { Dbg(0, "E2_bc", 2); return; }
    {
        ULONG Pe = *(PULONG)(Base + 0x3C);
        ULONG Size = (Pe < 0x400) ? *(PULONG)(Base + Pe + 0x18 + 0x38) : 0;     /* OptionalHeader.SizeOfImage (PE32+: +0x38) */
        if (Size < KI_BUGCHECKDATA_RVA + 0x40) { Dbg(0, "E2_bc", 3); return; }
    }
    gBcData = (volatile ULONGLONG *)(Base + KI_BUGCHECKDATA_RVA);
    KeInitializeCallbackRecord(&gBcRec);
    if (!KeRegisterBugCheckCallback(&gBcRec, UfsBugCheck, gBcBuf, sizeof(gBcBuf), (PUCHAR)"ufsexy")) { gBcData = NULL; Dbg(0, "E2_bc", 4); return; }
    Dbg(0, "E2_bc", 0);
}

/* sonda SMP (sola lettura): quanti processori vede Windows e quali core sono accesi nel PMU (0x105C2004 + ((cluster<<2)|cpu)*0x80, 0x0006000f = acceso) */
static VOID SmpProbe(VOID)
{
    PHYSICAL_ADDRESS Pm;
    volatile ULONG *P;
    ULONG I, Mask = 0;
    Pm.QuadPart = 0x105C2000ULL;
    Dbg(0, "S0_active", KeQueryActiveProcessorCountEx(0xFFFF));
    Dbg(0, "S0b_max", KeQueryMaximumProcessorCountEx(0xFFFF));
    P = (volatile ULONG *)MmMapIoSpace(Pm, 0x1000, MmNonCached);
    if (P == NULL) { Dbg(0, "S1_pmu", 0); return; }
    for (I = 0; I < 8; I++) {
        ULONG V = READ_REGISTER_ULONG((PULONG)((PUCHAR)P + 4 + ((((I & 4) ? 1 : 0) << 2) | (I & 3)) * 0x80));
        if ((V & 0xF) == 0xF) Mask |= 1u << I;
        switch (I) {
        case 0: Dbg(0, "S2_pmu_c0", V); break;
        case 1: Dbg(0, "S2_pmu_c1", V); break;
        case 2: Dbg(0, "S2_pmu_c2", V); break;
        case 3: Dbg(0, "S2_pmu_c3", V); break;
        case 4: Dbg(0, "S2_pmu_c4", V); break;
        default: break;
        }
    }
    Dbg(0, "S1_pmu_on_mask", Mask);
    MmUnmapIoSpace((PVOID)P, 0x1000);
}

ULONG DriverEntry(PVOID DriverObject, PVOID RegistryPath)
{
    HW_INITIALIZATION_DATA H;

    {
        USHORT L = ((PUNICODE_STRING)RegistryPath)->Length;
        if (L > sizeof(gRegBuf) - 2) L = sizeof(gRegBuf) - 2;
        RtlCopyMemory(gRegBuf, ((PUNICODE_STRING)RegistryPath)->Buffer, L);
        gRegBuf[L / 2] = 0;
        gReg.Buffer = gRegBuf; gReg.Length = L; gReg.MaximumLength = sizeof(gRegBuf);
    }
    ObReferenceObject(DriverObject);   /* il work item di log non deve sopravvivere al driver */
    Dbg(0, "E0_driverentry", 1);
    BcInit();
    SmpProbe();
    RtlZeroMemory(&H, sizeof(H));
    H.HwInitializationDataSize = sizeof(H);
    H.AdapterInterfaceType = ACPIBus;   /* 17, come fa storufs.sys */
    H.HwInitialize = UfsHwInitialize;
    H.HwStartIo = UfsStartIo;
    H.HwInterrupt = UfsInterrupt;
    H.HwFindAdapter = UfsFindAdapter;
    H.HwResetBus = UfsResetBus;
    H.HwAdapterControl = UfsAdapterControl;
    H.DeviceExtensionSize = sizeof(UFSX);
    H.NumberOfAccessRanges = 6;
    H.MapBuffers = STOR_MAP_ALL_BUFFERS;
    H.NeedPhysicalAddresses = TRUE;
    H.TaggedQueuing = FALSE;
    H.AutoRequestSense = TRUE;
    H.MultipleRequestPerLu = FALSE;
    {
        ULONG St = StorPortInitialize(DriverObject, RegistryPath, &H, NULL);
        Dbg(0, "E1_initstatus", St);
        return St;
    }
}
