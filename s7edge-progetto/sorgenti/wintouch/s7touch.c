/*
  s7touch.sys - touchscreen dell'S7 edge (Samsung sec_ts, I2C 0x48 sul bus hsi2c@14E10000) come digitizer HID (via VHF) per Windows 10 ARM64.
  Per non dipendere da clock/pinmux del controller HSI2C si usa I2C a bit-bang sui due pin del bus (gpf1[0]=SDA, gpf1[1]=SCL, banco GPIO a 0x14CE0000,
  CON +0x00, DAT +0x04; dal device tree di TWRP). Nessun interrupt: un thread di sistema interroga il registro eventi (0x60) ogni ~8 ms.
  ATTENZIONE: scritto SENZA poterlo provare (richiede un dito sul telefono). I rail tsp_io (s2mps16 LDO32, reg 0x5C) e tsp_avdd (LDO33, reg 0x5D)
  devono essere gia' accesi; in TWRP lo sono. Protocollo sec_ts (da memoria del driver Samsung S6SY761X): 0x10 sense on, 0x62 svuota la pila eventi,
  0x60 legge un evento da 8 byte: b0 = eid(2) | tid(4)<<2 | tchsta(2)<<6 (eid 0 = coordinata; tchsta 1 press, 2 move, 3 release), b1 = x[11:4],
  b2 = y[11:4], b3 = y[3:0] | x[3:0]<<4 (nibble da verificare). Coordinate 0..4095 su entrambi gli assi (sec,max_coords del DT).
  Tutto quello che arriva e' contato/registrato nel registro (Z_T*) cosi' si puo' correggere dopo una prova con il dito.
*/
#include <ntddk.h>
#include <wdf.h>
#include <vhf.h>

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
#define Dbg(N, V) DbgZ(L"Z_" N, (ULONG)(V))

#define TS_ADDR 0x48
#define PIN_SDA 0
#define PIN_SCL 1

typedef struct _CTX {
    PUCHAR      Gpio;
    VHFHANDLE   Vhf;
    PKTHREAD    Thr;
    volatile LONG Stop;
    ULONG       Events, Nack, Press, Move, Release, Other, Polls;
    ULONG       LastEv0, LastEv1, LastX, LastY;
} CTX, *PCTX;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(CTX, GetCtx)

/* Descrittore HID: touch screen a un contatto (+ Contact Count) e feature "Contact Count Maximum" */
static UCHAR gDesc[] = {
    0x05, 0x0D, 0x09, 0x04, 0xA1, 0x01,                    /* Digitizer, Touch Screen, Application */
    0x85, 0x01,                                            /* Report ID 1 */
    0x09, 0x22, 0xA1, 0x02,                                /* Finger, Logical */
    0x09, 0x42, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x01, 0x81, 0x02,   /* Tip Switch */
    0x75, 0x07, 0x95, 0x01, 0x81, 0x03,                    /* padding */
    0x09, 0x51, 0x75, 0x08, 0x95, 0x01, 0x15, 0x00, 0x25, 0x05, 0x81, 0x02,   /* Contact Identifier */
    0x05, 0x01, 0x09, 0x30, 0x75, 0x10, 0x95, 0x01, 0x15, 0x00, 0x26, 0xFF, 0x0F, 0x35, 0x00, 0x46, 0xFF, 0x0F, 0x81, 0x02,  /* X */
    0x09, 0x31, 0x75, 0x10, 0x95, 0x01, 0x15, 0x00, 0x26, 0xFF, 0x0F, 0x35, 0x00, 0x46, 0xFF, 0x0F, 0x81, 0x02,              /* Y */
    0xC0,
    0x05, 0x0D, 0x09, 0x54, 0x75, 0x08, 0x95, 0x01, 0x15, 0x00, 0x25, 0x05, 0x81, 0x02,   /* Contact Count */
    0x85, 0x02, 0x09, 0x55, 0x75, 0x08, 0x95, 0x01, 0x15, 0x00, 0x25, 0x05, 0xB1, 0x02,   /* feature: Contact Count Maximum */
    0xC0
};

/* ---- I2C a bit-bang (open drain: 0 = pin in ingresso/rilasciato, 1 = uscita a 0) ---- */
static PUCHAR gG;
#define GCON ((PULONG)(gG + 0x00))
#define GDAT ((PULONG)(gG + 0x04))
static VOID Dly(VOID) { KeStallExecutionProcessor(5); }
static VOID PinLow(ULONG P)  { WRITE_REGISTER_ULONG(GDAT, READ_REGISTER_ULONG(GDAT) & ~(1u << P)); WRITE_REGISTER_ULONG(GCON, (READ_REGISTER_ULONG(GCON) & ~(0xFu << (P * 4))) | (1u << (P * 4))); }
static VOID PinRel(ULONG P)  { WRITE_REGISTER_ULONG(GCON, READ_REGISTER_ULONG(GCON) & ~(0xFu << (P * 4))); }
static ULONG PinRd(ULONG P)  { return (READ_REGISTER_ULONG(GDAT) >> P) & 1; }
static VOID SclHigh(VOID) { ULONG I; PinRel(PIN_SCL); for (I = 0; I < 400 && !PinRd(PIN_SCL); I++) KeStallExecutionProcessor(2); }
static VOID Start(VOID) { PinRel(PIN_SDA); SclHigh(); Dly(); PinLow(PIN_SDA); Dly(); PinLow(PIN_SCL); Dly(); }
static VOID Stop(VOID)  { PinLow(PIN_SDA); Dly(); SclHigh(); Dly(); PinRel(PIN_SDA); Dly(); }
static ULONG WrByte(UCHAR V)   /* ritorna 0 se ACK */
{
    ULONG I, Nack;
    for (I = 0; I < 8; I++) {
        if (V & 0x80) PinRel(PIN_SDA); else PinLow(PIN_SDA);
        V <<= 1; Dly(); SclHigh(); Dly(); PinLow(PIN_SCL); Dly();
    }
    PinRel(PIN_SDA); Dly(); SclHigh(); Dly(); Nack = PinRd(PIN_SDA); PinLow(PIN_SCL); Dly();
    return Nack;
}
static UCHAR RdByte(ULONG Ack)
{
    ULONG I; UCHAR V = 0;
    PinRel(PIN_SDA);
    for (I = 0; I < 8; I++) { Dly(); SclHigh(); Dly(); V = (UCHAR)((V << 1) | PinRd(PIN_SDA)); PinLow(PIN_SCL); }
    if (Ack) PinLow(PIN_SDA); else PinRel(PIN_SDA);
    Dly(); SclHigh(); Dly(); PinLow(PIN_SCL); Dly(); PinRel(PIN_SDA);
    return V;
}
/* scrive Reg, poi (repeated start) legge N byte. 0 = ok */
static ULONG RegRead(UCHAR Reg, PUCHAR Buf, ULONG N)
{
    ULONG I, Bad = 0;
    Start();
    Bad |= WrByte((TS_ADDR << 1) | 0);
    Bad |= WrByte(Reg);
    if (Bad) { Stop(); return 1; }
    PinRel(PIN_SDA); Dly(); SclHigh(); Dly();           /* repeated start */
    PinLow(PIN_SDA); Dly(); PinLow(PIN_SCL); Dly();
    if (WrByte((TS_ADDR << 1) | 1)) { Stop(); return 2; }
    for (I = 0; I < N; I++) Buf[I] = RdByte(I + 1 < N);
    Stop();
    return 0;
}
static ULONG CmdWrite(UCHAR Reg)
{
    ULONG Bad;
    Start(); Bad = WrByte((TS_ADDR << 1) | 0); Bad |= WrByte(Reg); Stop();
    return Bad;
}

static VOID Report(PCTX C, UCHAR Tip, UCHAR Id, ULONG X, ULONG Y)
{
    UCHAR R[8];
    HID_XFER_PACKET P;
    R[0] = 1; R[1] = Tip & 1; R[2] = Id; R[3] = (UCHAR)X; R[4] = (UCHAR)(X >> 8); R[5] = (UCHAR)Y; R[6] = (UCHAR)(Y >> 8); R[7] = Tip ? 1 : 0;
    P.reportBuffer = R; P.reportBufferLen = 8; P.reportId = 1;
    if (C->Vhf) VhfReadReportSubmit(C->Vhf, &P);
}

static VOID ThreadFn(PVOID Ctx)
{
    PCTX C = (PCTX)Ctx;
    LARGE_INTEGER D;
    ULONG Tick = 0, Chg = 0;
    UCHAR Id[4] = { 0 }, Ev[8];

    gG = C->Gpio;
    PinRel(PIN_SDA); PinRel(PIN_SCL);
    DbgZ(L"Z_T0_thread", 1);
    DbgZ(L"Z_T1_id_rc", RegRead(0x52, Id, 3));
    DbgZ(L"Z_T2_id", ((ULONG)Id[0] << 16) | ((ULONG)Id[1] << 8) | Id[2]);
    DbgZ(L"Z_T3_senseon_nack", CmdWrite(0x10));
    DbgZ(L"Z_T3b_clear_nack", CmdWrite(0x62));
    D.QuadPart = -10LL * 8 * 1000;          /* 8 ms */
    while (!C->Stop) {
        ULONG Rc = RegRead(0x60, Ev, 8), Eid, Sta;
        C->Polls++;
        if (Rc) { C->Nack++; Chg = 1; }
        else if (Ev[0] != 0 || Ev[1] != 0) {
            C->Events++; Chg = 1;
            C->LastEv0 = *(PULONG)Ev; C->LastEv1 = *(PULONG)(Ev + 4);
            Eid = Ev[0] & 3; Sta = Ev[0] >> 6;
            if (Eid == 0 && Sta >= 1 && Sta <= 3) {
                ULONG X = ((ULONG)Ev[1] << 4) | (Ev[3] >> 4), Y = ((ULONG)Ev[2] << 4) | (Ev[3] & 0xF);
                UCHAR Tid = (UCHAR)(((Ev[0] >> 2) & 0xF) % 5);
                C->LastX = X; C->LastY = Y;
                if (Sta == 1) C->Press++; else if (Sta == 2) C->Move++; else C->Release++;
                Report(C, Sta != 3, Tid, X, Y);
            } else C->Other++;
        }
        if (Chg && (++Tick % 20) == 0) {          /* al piu' ogni ~160 ms */
            DbgZ(L"Z_T4_events", C->Events); DbgZ(L"Z_T5_press", C->Press); DbgZ(L"Z_T6_move", C->Move); DbgZ(L"Z_T7_release", C->Release);
            DbgZ(L"Z_T8_other", C->Other); DbgZ(L"Z_T9_nack", C->Nack); DbgZ(L"Z_TA_ev0", C->LastEv0); DbgZ(L"Z_TB_ev1", C->LastEv1);
            DbgZ(L"Z_TC_x", C->LastX); DbgZ(L"Z_TD_y", C->LastY); DbgZ(L"Z_TE_polls", C->Polls);
            Chg = 0;
        }
        KeDelayExecutionThread(KernelMode, FALSE, &D);
    }
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static VOID EvtGetFeature(PVOID Ctx, VHFOPERATIONHANDLE Op, PVOID OpCtx, PHID_XFER_PACKET P)
{
    UNREFERENCED_PARAMETER(Ctx); UNREFERENCED_PARAMETER(OpCtx);
    if (P->reportId == 2 && P->reportBufferLen >= 2) {
        P->reportBuffer[0] = 2; P->reportBuffer[1] = 1;      /* un contatto al massimo */
        VhfAsyncOperationComplete(Op, STATUS_SUCCESS);
    } else {
        VhfAsyncOperationComplete(Op, STATUS_INVALID_PARAMETER);
    }
}

static NTSTATUS EvtPrepare(WDFDEVICE Dev, WDFCMRESLIST Raw, WDFCMRESLIST Tr)
{
    PCTX C = GetCtx(Dev);
    ULONG I, N = WdfCmResourceListGetCount(Tr);
    VHF_CONFIG Cfg;
    NTSTATUS St;
    UNREFERENCED_PARAMETER(Raw);

    for (I = 0; I < N; I++) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR D = WdfCmResourceListGetDescriptor(Tr, I);
        if (D->Type == CmResourceTypeMemory && C->Gpio == NULL)
            C->Gpio = (PUCHAR)MmMapIoSpaceEx(D->u.Memory.Start, D->u.Memory.Length, PAGE_READWRITE | PAGE_NOCACHE);
    }
    Dbg("P0_gpio", C->Gpio != NULL);
    if (C->Gpio == NULL) return STATUS_DEVICE_CONFIGURATION_ERROR;
    VHF_CONFIG_INIT(&Cfg, WdfDeviceWdmGetDeviceObject(Dev), sizeof(gDesc), gDesc);
    Cfg.EvtVhfAsyncOperationGetFeature = EvtGetFeature;
    St = VhfCreate(&Cfg, &C->Vhf);
    Dbg("P1_vhfcreate", St);
    if (!NT_SUCCESS(St)) return St;
    St = VhfStart(C->Vhf);
    Dbg("P2_vhfstart", St);
    return St;
}

static NTSTATUS EvtD0Entry(WDFDEVICE Dev, WDF_POWER_DEVICE_STATE Prev)
{
    PCTX C = GetCtx(Dev);
    HANDLE H;
    NTSTATUS St;
    UNREFERENCED_PARAMETER(Prev);
    if (C->Thr == NULL) {
        C->Stop = 0;
        St = PsCreateSystemThread(&H, THREAD_ALL_ACCESS, NULL, NULL, NULL, ThreadFn, C);
        Dbg("P3_thread", St);
        if (NT_SUCCESS(St)) { ObReferenceObjectByHandle(H, THREAD_ALL_ACCESS, NULL, KernelMode, (PVOID *)&C->Thr, NULL); ZwClose(H); }
    }
    return STATUS_SUCCESS;
}

static NTSTATUS EvtD0Exit(WDFDEVICE Dev, WDF_POWER_DEVICE_STATE Next)
{
    PCTX C = GetCtx(Dev);
    UNREFERENCED_PARAMETER(Next);
    if (C->Thr != NULL) {
        C->Stop = 1;
        KeWaitForSingleObject(C->Thr, Executive, KernelMode, FALSE, NULL);
        ObDereferenceObject(C->Thr);
        C->Thr = NULL;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS EvtAdd(WDFDRIVER Drv, PWDFDEVICE_INIT Init)
{
    WDF_PNPPOWER_EVENT_CALLBACKS Pp;
    WDF_OBJECT_ATTRIBUTES Attr;
    WDFDEVICE Dev;
    NTSTATUS St;
    UNREFERENCED_PARAMETER(Drv);

    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&Pp);
    Pp.EvtDevicePrepareHardware = EvtPrepare;
    Pp.EvtDeviceD0Entry = EvtD0Entry;
    Pp.EvtDeviceD0Exit = EvtD0Exit;
    WdfDeviceInitSetPnpPowerEventCallbacks(Init, &Pp);
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&Attr, CTX);
    Dbg("A0_add", 1);
    St = WdfDeviceCreate(&Init, &Attr, &Dev);
    Dbg("A1_devcreate", St);
    return St;
}

NTSTATUS DriverEntry(PDRIVER_OBJECT Drv, PUNICODE_STRING Reg)
{
    WDF_DRIVER_CONFIG Cfg;
    NTSTATUS St;
    {
        USHORT L = Reg->Length;
        if (L > sizeof(gRegBuf) - 2) L = sizeof(gRegBuf) - 2;
        RtlCopyMemory(gRegBuf, Reg->Buffer, L);
        gRegBuf[L / 2] = 0;
        gReg.Buffer = gRegBuf; gReg.Length = L; gReg.MaximumLength = sizeof(gRegBuf);
    }
    Dbg("E0_driverentry", 1);
    WDF_DRIVER_CONFIG_INIT(&Cfg, EvtAdd);
    St = WdfDriverCreate(Drv, Reg, WDF_NO_OBJECT_ATTRIBUTES, &Cfg, WDF_NO_HANDLE);
    Dbg("E1_wdfdrivercreate", St);
    return St;
}
