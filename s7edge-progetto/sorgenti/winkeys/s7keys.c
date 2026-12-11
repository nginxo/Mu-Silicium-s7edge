/*
  s7keys.sys - driver KMDF per Windows 10 ARM64 che trasforma i tasti fisici dell'S7 edge in una tastiera HID (via VHF).
  GPIO ALIVE (0x10580000), attivi bassi, come nel KeypadDeviceLib di Mu-Silicium:
    Vol Su  = GPA0[3] (DAT 0x10580004 bit 3)  -> tasto '1'
    Vol Giu = GPA0[4]                         -> tasto '2'
    Home    = GPA0[5]                         -> tasto '3'
    Power   = GPA2[4] (DAT 0x10580044 bit 4)  -> tasto '4'
  Cosi' si possono usare menu batch con `choice /c 1234`. Sondaggio ogni 25 ms (nessun interrupt: solo risorsa di memoria ACPI).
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

typedef struct _CTX {
    PUCHAR      Gpio;
    VHFHANDLE   Vhf;
    WDFTIMER    Timer;
    WDFWORKITEM Wi;                 /* scrive i contatori nel registro a PASSIVE_LEVEL (Z_K0..Z_K3 = n. pressioni di Vol+/Vol-/Home/Power) */
    UCHAR       Last[8];
    UCHAR       Prev[4];
    volatile LONG Cnt[4];
    volatile LONG Seq, Done, Busy;
    ULONG       A0, A2;
} CTX, *PCTX;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(CTX, GetCtx)

static UCHAR gDesc[] = {
    0x05, 0x01, 0x09, 0x06, 0xA1, 0x01,            /* Usage Page Generic Desktop, Keyboard, Collection */
    0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02,   /* modifiers */
    0x95, 0x01, 0x75, 0x08, 0x81, 0x01,            /* reserved */
    0x95, 0x06, 0x75, 0x08, 0x15, 0x00, 0x25, 0x65, 0x05, 0x07, 0x19, 0x00, 0x29, 0x65, 0x81, 0x00,   /* 6 key codes */
    0xC0
};

static VOID EvtWork(WDFWORKITEM Wi)
{
    PCTX C = GetCtx(WdfWorkItemGetParentObject(Wi));
    LONG S = C->Seq;
    DbgZ(L"Z_K0_volup", C->Cnt[0]);
    DbgZ(L"Z_K1_voldown", C->Cnt[1]);
    DbgZ(L"Z_K2_home", C->Cnt[2]);
    DbgZ(L"Z_K3_power", C->Cnt[3]);
    DbgZ(L"Z_KA_gpa0", C->A0);
    DbgZ(L"Z_KB_gpa2", C->A2);
    DbgZ(L"Z_KS_seq", S);
    C->Done = S;
    C->Busy = 0;
}

static VOID EvtTimer(WDFTIMER Timer)
{
    PCTX C = GetCtx(WdfTimerGetParentObject(Timer));
    UCHAR R[8] = { 0 };
    ULONG A0, A2, N = 2;

    if (C->Gpio == NULL || C->Vhf == NULL) return;
    A0 = READ_REGISTER_ULONG((PULONG)(C->Gpio + 0x04));
    A2 = READ_REGISTER_ULONG((PULONG)(C->Gpio + 0x44));
    if (!(A0 & (1u << 3))) R[N++] = 0x1E;     /* '1' */
    if (!(A0 & (1u << 4))) R[N++] = 0x1F;     /* '2' */
    if (!(A0 & (1u << 5))) R[N++] = 0x20;     /* '3' */
    if (!(A2 & (1u << 4))) R[N++] = 0x21;     /* '4' */
    {
        UCHAR Now[4]; ULONG K;
        Now[0] = !(A0 & (1u << 3)); Now[1] = !(A0 & (1u << 4)); Now[2] = !(A0 & (1u << 5)); Now[3] = !(A2 & (1u << 4));
        for (K = 0; K < 4; K++) {
            if (Now[K] && !C->Prev[K]) { InterlockedIncrement(&C->Cnt[K]); InterlockedIncrement(&C->Seq); }
            C->Prev[K] = Now[K];
        }
        C->A0 = A0; C->A2 = A2;
        if (C->Seq != C->Done && InterlockedCompareExchange(&C->Busy, 1, 0) == 0) WdfWorkItemEnqueue(C->Wi);
    }
    if (RtlCompareMemory(R, C->Last, 8) != 8) {
        HID_XFER_PACKET P;
        RtlCopyMemory(C->Last, R, 8);
        P.reportBuffer = R;
        P.reportBufferLen = 8;
        P.reportId = 0;
        VhfReadReportSubmit(C->Vhf, &P);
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
        if (D->Type == CmResourceTypeMemory && C->Gpio == NULL) {
            C->Gpio = (PUCHAR)MmMapIoSpaceEx(D->u.Memory.Start, D->u.Memory.Length, PAGE_READWRITE | PAGE_NOCACHE);
        }
    }
    Dbg("P0_gpio", C->Gpio != NULL);
    if (C->Gpio == NULL) return STATUS_DEVICE_CONFIGURATION_ERROR;
    VHF_CONFIG_INIT(&Cfg, WdfDeviceWdmGetDeviceObject(Dev), sizeof(gDesc), gDesc);
    St = VhfCreate(&Cfg, &C->Vhf);
    Dbg("P1_vhfcreate", St);
    if (!NT_SUCCESS(St)) return St;
    St = VhfStart(C->Vhf);
    Dbg("P2_vhfstart", St);
    return St;
}

static NTSTATUS EvtD0Entry(WDFDEVICE Dev, WDF_POWER_DEVICE_STATE Prev)
{
    UNREFERENCED_PARAMETER(Prev);
    WdfTimerStart(GetCtx(Dev)->Timer, WDF_REL_TIMEOUT_IN_MS(25));
    return STATUS_SUCCESS;
}

static NTSTATUS EvtD0Exit(WDFDEVICE Dev, WDF_POWER_DEVICE_STATE Next)
{
    UNREFERENCED_PARAMETER(Next);
    WdfTimerStop(GetCtx(Dev)->Timer, TRUE);
    return STATUS_SUCCESS;
}

static NTSTATUS EvtAdd(WDFDRIVER Drv, PWDFDEVICE_INIT Init)
{
    WDF_PNPPOWER_EVENT_CALLBACKS Pp;
    WDF_OBJECT_ATTRIBUTES Attr;
    WDF_TIMER_CONFIG Tc;
    WDFDEVICE Dev;
    NTSTATUS St;
    PCTX C;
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
    if (!NT_SUCCESS(St)) return St;
    C = GetCtx(Dev);
    WDF_TIMER_CONFIG_INIT_PERIODIC(&Tc, EvtTimer, 25);
    Tc.AutomaticSerialization = FALSE;
    WDF_OBJECT_ATTRIBUTES_INIT(&Attr);
    Attr.ParentObject = Dev;
    St = WdfTimerCreate(&Tc, &Attr, &C->Timer);
    if (!NT_SUCCESS(St)) return St;
    {
        WDF_WORKITEM_CONFIG Wc;
        WDF_WORKITEM_CONFIG_INIT(&Wc, EvtWork);
        Wc.AutomaticSerialization = FALSE;
        WDF_OBJECT_ATTRIBUTES_INIT(&Attr);
        Attr.ParentObject = Dev;
        St = WdfWorkItemCreate(&Wc, &Attr, &C->Wi);
        Dbg("A2_workitem", St);
    }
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
