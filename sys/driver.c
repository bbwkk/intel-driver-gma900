/*
 * sys/driver.c - DriverEntry and the device lifecycle callbacks.
 *
 * The WDDM start-up path is deliberately gated (see sys/driver.h):
 *
 *   GMA900_WDDM_ABI_CONFIRMED == 0 (default)
 *       DriverEntry logs the detected hardware facts it can obtain safely and
 *       returns STATUS_NOT_IMPLEMENTED without calling DxgkInitialize().  The
 *       binary is still a valid, signed-able .sys and is used to verify that
 *       the driver image loads and unloads cleanly, but it never registers an
 *       unverified DDI table with dxgkrnl.
 *
 *   GMA900_WDDM_ABI_CONFIRMED == 1 (built against the real WDK headers)
 *       The full initialisation table is handed to DxgkInitialize().
 */
#include "driver.h"

#include "../core/format.h"
#include "../core/regs.h"

static const char gma900_driver_tag[] = "gma900 WDDM 1.1 skeleton (Win7 x86)";

/* Service key path, remembered so later stages (DDIs called by dxgkrnl) can
 * record how far initialisation got. */
static WCHAR gma900_service_key[256];
static UNICODE_STRING gma900_service_key_string;
static BOOLEAN gma900_service_key_valid;

/*
 * Record in the service key that DriverEntry actually ran and which build
 * stage it is.  DbgPrint can only be seen in a kernel debugger, and the
 * Sysinternals DebugView release current in 2026 requires Windows 8+ API set
 * DLLs that Windows 7 does not have, so the driver leaves a user visible
 * breadcrumb instead: gma900-diag.exe prints it.
 *
 * This is a best effort write: failure (e.g. a read-only hive) must never stop
 * the driver from reaching its safety gate.
 */
static void gma900_record_entry_marker(PUNICODE_STRING registry_path)
{
    OBJECT_ATTRIBUTES attributes;
    UNICODE_STRING value_name;
    HANDLE key = NULL;
    ULONG ran = 1;
    ULONG interface_version = DXGKDDI_INTERFACE_VERSION_WIN7;
    /* REG_SZ data must be UTF-16; storing an ANSI literal produced the
     * "???????e" value that gma900-diag.exe showed on the reference laptop. */
    static const WCHAR stage_gate[] = L"stage1-abi-gate";
    static const WCHAR stage_wdk[] = L"abi-gate-open";

    if (registry_path == NULL || registry_path->Buffer == NULL) {
        return;
    }

    InitializeObjectAttributes(&attributes, registry_path,
                               OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL,
                               NULL);
    if (!NT_SUCCESS(ZwOpenKey(&key, KEY_SET_VALUE, &attributes))) {
        return;
    }

    RtlInitUnicodeString(&value_name, L"Gma900DriverEntryRan");
    ZwSetValueKey(key, &value_name, 0, REG_DWORD, &ran, sizeof(ran));

    RtlInitUnicodeString(&value_name, L"Gma900InterfaceVersion");
    ZwSetValueKey(key, &value_name, 0, REG_DWORD, &interface_version,
                  sizeof(interface_version));

    RtlInitUnicodeString(&value_name, L"Gma900BuildStage");
    if (GMA900_WDDM_ABI_CONFIRMED) {
        ZwSetValueKey(key, &value_name, 0, REG_SZ, (PVOID)stage_wdk,
                      (ULONG)sizeof(stage_wdk));
    } else {
        ZwSetValueKey(key, &value_name, 0, REG_SZ, (PVOID)stage_gate,
                      (ULONG)sizeof(stage_gate));
    }

    ZwClose(key);

    if (registry_path->Length < sizeof(gma900_service_key) &&
        registry_path->Length / sizeof(WCHAR) <
            sizeof(gma900_service_key) / sizeof(WCHAR)) {
        ULONG chars = registry_path->Length / sizeof(WCHAR);
        ULONG i;
        for (i = 0; i < chars; i++) {
            gma900_service_key[i] = registry_path->Buffer[i];
        }
        gma900_service_key[chars] = L'\0';
        RtlInitUnicodeString(&gma900_service_key_string, gma900_service_key);
        gma900_service_key_valid = TRUE;
    }
}

/* preview.88 / v0.1.0: the periodic registry dump (Gma900Trace/Milestones/
 * Sticky/Regs) runs only when the service key has Gma900DebugTrace != 0
 * (default 0 in release). */
ULONG gma900_debug_trace;
ULONG gma900_enable_ring = 1;
/* preview.116: HW 2D BLT and asynchronous WDDM fences (kill-switches) */
ULONG gma900_enable_hw_blt = 1;
ULONG gma900_async_fence = 1;
/* preview.118: UMD -> KMD DMA command buffer pipeline (kill-switch) */
ULONG gma900_enable_umd_dma = 1;
ULONG gma900_enable_hw_3d = 1;
/* preview.119: MI_BATCH_BUFFER_START from the GGTT batch pool (0 = inline) */
ULONG gma900_use_batch_buffer = 1;

static void gma900_read_debug_flag(void)
{
    OBJECT_ATTRIBUTES attributes;
    UNICODE_STRING value_name;
    HANDLE key = NULL;
    UCHAR buf[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 16];
    PKEY_VALUE_PARTIAL_INFORMATION info =
        (PKEY_VALUE_PARTIAL_INFORMATION)buf;
    ULONG len = 0;

    if (!gma900_service_key_valid) {
        return;
    }
    InitializeObjectAttributes(&attributes, &gma900_service_key_string,
                               OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL,
                               NULL);
    if (!NT_SUCCESS(ZwOpenKey(&key, KEY_QUERY_VALUE, &attributes))) {
        return;
    }
    RtlInitUnicodeString(&value_name, L"Gma900DebugTrace");
    if (NT_SUCCESS(ZwQueryValueKey(key, &value_name, KeyValuePartialInformation,
                                   buf, sizeof(buf), &len)) &&
        info->Type == REG_DWORD && info->DataLength >= sizeof(ULONG)) {
        gma900_debug_trace = *(ULONG *)info->Data;
    }
    /* preview.113: ring kill-switch.  Default 1 (enabled); Gma900EnableRing=0
     * means the PRB0 / HWS / interrupt registers are never touched. */
    gma900_enable_ring = 1;
    len = 0;
    RtlInitUnicodeString(&value_name, L"Gma900EnableRing");
    if (NT_SUCCESS(ZwQueryValueKey(key, &value_name, KeyValuePartialInformation,
                                   buf, sizeof(buf), &len)) &&
        info->Type == REG_DWORD && info->DataLength >= sizeof(ULONG)) {
        gma900_enable_ring = *(ULONG *)info->Data ? 1u : 0u;
    }
    /* preview.116: HW BLT kill-switch (default 1; 0 = CPU path only) */
    gma900_enable_hw_blt = 1;
    len = 0;
    RtlInitUnicodeString(&value_name, L"Gma900EnableHwBlt");
    if (NT_SUCCESS(ZwQueryValueKey(key, &value_name, KeyValuePartialInformation,
                                   buf, sizeof(buf), &len)) &&
        info->Type == REG_DWORD && info->DataLength >= sizeof(ULONG)) {
        gma900_enable_hw_blt = *(ULONG *)info->Data ? 1u : 0u;
    }
    /* preview.118: UMD DMA command buffers (default 1; 0 = ignore G9CM) */
    gma900_enable_umd_dma = 1;
    len = 0;
    RtlInitUnicodeString(&value_name, L"Gma900EnableUmdDma");
    if (NT_SUCCESS(ZwQueryValueKey(key, &value_name, KeyValuePartialInformation,
                                   buf, sizeof(buf), &len)) &&
        info->Type == REG_DWORD && info->DataLength >= sizeof(ULONG)) {
        gma900_enable_umd_dma = *(ULONG *)info->Data ? 1u : 0u;
    }
    /* preview.124: UMD hardware 3D draw path (default 1; 0 = reject HAS_3D) */
    gma900_enable_hw_3d = 1;
    len = 0;
    RtlInitUnicodeString(&value_name, L"Gma900EnableHw3D");
    if (NT_SUCCESS(ZwQueryValueKey(key, &value_name, KeyValuePartialInformation,
                                   buf, sizeof(buf), &len)) &&
        info->Type == REG_DWORD && info->DataLength >= sizeof(ULONG)) {
        gma900_enable_hw_3d = *(ULONG *)info->Data ? 1u : 0u;
    }
    /* preview.119: MI_BATCH_BUFFER_START (default 1; 0 = inline PRB0 path) */
    gma900_use_batch_buffer = 1;
    len = 0;
    RtlInitUnicodeString(&value_name, L"Gma900UseBatchBuffer");
    if (NT_SUCCESS(ZwQueryValueKey(key, &value_name, KeyValuePartialInformation,
                                   buf, sizeof(buf), &len)) &&
        info->Type == REG_DWORD && info->DataLength >= sizeof(ULONG)) {
        gma900_use_batch_buffer = *(ULONG *)info->Data ? 1u : 0u;
    }
    /* preview.116: asynchronous WDDM fences (default 1; 0 = synchronous) */
    gma900_async_fence = 1;
    len = 0;
    RtlInitUnicodeString(&value_name, L"Gma900AsyncFence");
    if (NT_SUCCESS(ZwQueryValueKey(key, &value_name, KeyValuePartialInformation,
                                   buf, sizeof(buf), &len)) &&
        info->Type == REG_DWORD && info->DataLength >= sizeof(ULONG)) {
        gma900_async_fence = *(ULONG *)info->Data ? 1u : 0u;
    }
    ZwClose(key);
}

static ULONG gma900_regs_format(char *out, ULONG cap);

/* ------------------------------------------------------------------ */
/* Trace ring: nonpaged .bss, lock-free, safe at any IRQL.            */
/* ------------------------------------------------------------------ */
/*
 * preview.62: the registry markers were removed from hot DDIs.  They were
 * (a) slow (ZwSetValueKey/ZwFlushKey on a PATA HDD blew the TDR timer) and
 * (b) lost at a bugcheck anyway because the hive was not flushed.
 * Events go to a small ring in paged-pool-free driver .bss; post-mortem they
 * are copied by DxgkDdiCollectDbgInfo into pCollectDbgInfo->pBuffer (which
 * dxgkrnl stores in the minidump), and on cold paths the ring is also
 * dumped into the service key (Gma900Trace) for gma900-diag / reg query.
 */
#define GMA900_TRACE_MAX 256
typedef struct _GMA900_TRACE_ENTRY {
    ULONG Seq;
    ULONG Kind; /* 0 = stage, 1 = value, 2 = text name */
    const char *Name;
    ULONG Value;
    ULONG Irql;
} GMA900_TRACE_ENTRY;

static GMA900_TRACE_ENTRY gma900_trace[GMA900_TRACE_MAX];
static volatile ULONG gma900_trace_next;

void gma900_trace_push(ULONG kind, const char *name, ULONG value)
{
    ULONG seq = gma900_trace_next;
    GMA900_TRACE_ENTRY *e;

    gma900_trace_next = seq + 1;
    e = &gma900_trace[seq % GMA900_TRACE_MAX];
    e->Seq = seq;
    e->Kind = kind;
    e->Name = name;
    e->Value = value;
    e->Irql = KeGetCurrentIrql();
}

void gma900_mark_stage(const char *stage, ULONG status)
{
    if (stage != NULL) {
        gma900_trace_push(0, stage, status);
    }
}

void gma900_mark_value(const char *name, ULONG value)
{
    if (name != NULL) {
        gma900_trace_push(1, name, value);
    }
}

void gma900_mark_text(const char *name, const char *text)
{
    UNREFERENCED_PARAMETER(text);
    if (name != NULL) {
        gma900_trace_push(2, name, 0);
    }
}

/*
 * Format the whole ring into the caller buffer, ASCII, NUL-terminated:
 *   #seq S name=0xstatus irql=N   (stage)
 *   #seq V name=0xvalue irql=N    (value)
 * Each line is one event; the ring holds the last GMA900_TRACE_MAX events.
 */
ULONG gma900_trace_format(char *out, ULONG cap)
{
    ULONG seq = gma900_trace_next;
    ULONG first;
    ULONG i;
    ULONG len = 0;

    if (out == NULL || cap == 0) {
        return 0;
    }
    out[0] = 0;
    first = (seq > GMA900_TRACE_MAX) ? (seq - GMA900_TRACE_MAX) : 0;
    for (i = first; i < seq; i++) {
        GMA900_TRACE_ENTRY e = gma900_trace[i % GMA900_TRACE_MAX];
        int n;
        if (len + 2 >= cap) {
            break;
        }
        n = gma900_snprintf(out + len, (size_t)(cap - len),
                            "#%lu %c %s=0x%x irql=%lu\n",
                            (unsigned long)e.Seq,
                            (char)(e.Kind == 0 ? 'S' : (e.Kind == 1 ? 'V' : 'T')),
                            e.Name != NULL ? e.Name : "?",
                            (unsigned long)e.Value,
                            (unsigned long)e.Irql);
        if (n <= 0) {
            break;
        }
        if ((ULONG)n >= cap - len) {
            len = cap - 1;
            break;
        }
        len += (ULONG)n;
    }
    return len;
}

/* Cold path only (SetPowerState / StopDevice): dump the ring as REG_SZ. */
void gma900_trace_dump_registry(void)
{
    static char text[8192];
    if (gma900_debug_trace == 0) {
        return;
    }
    static WCHAR wide[8192];
    OBJECT_ATTRIBUTES attributes;
    UNICODE_STRING value_name;
    HANDLE key = NULL;
    ULONG length;
    ULONG i;

    if (!gma900_service_key_valid) {
        return;
    }
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) {
        return;
    }
    length = gma900_trace_format(text, (ULONG)sizeof(text));
    for (i = 0; i < length && i + 1 < (ULONG)(sizeof(wide) / sizeof(wide[0]));
         i++) {
        wide[i] = (WCHAR)(unsigned char)text[i];
    }
    wide[i] = L'\0';

    InitializeObjectAttributes(&attributes, &gma900_service_key_string,
                               OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL,
                               NULL);
    if (!NT_SUCCESS(ZwOpenKey(&key, KEY_SET_VALUE, &attributes))) {
        return;
    }
    RtlInitUnicodeString(&value_name, L"Gma900Trace");
    ZwSetValueKey(key, &value_name, 0, REG_SZ, wide,
                  (ULONG)((i + 1) * sizeof(WCHAR)));
    {
        ULONG seq = gma900_trace_next;
        RtlInitUnicodeString(&value_name, L"Gma900TraceSeq");
        ZwSetValueKey(key, &value_name, 0, REG_DWORD, &seq, sizeof(seq));
    }
    {
        static char mtext[512];
        static WCHAR mwide[512];
        ULONG mlen = gma900_milestone_format(mtext, (ULONG)sizeof(mtext));
        ULONG k;
        for (k = 0; k < mlen && k + 1 < (ULONG)(sizeof(mwide) / sizeof(mwide[0]));
             k++) {
            mwide[k] = (WCHAR)(unsigned char)mtext[k];
        }
        mwide[k] = L'\0';
        RtlInitUnicodeString(&value_name, L"Gma900Milestones");
        ZwSetValueKey(key, &value_name, 0, REG_SZ, mwide,
                      (ULONG)((k + 1) * sizeof(WCHAR)));
    }
    {
        static char stext[2048];
        static WCHAR swide[2048];
        ULONG slen = gma900_sticky_format(stext, (ULONG)sizeof(stext));
        ULONG k;
        for (k = 0; k < slen && k + 1 < (ULONG)(sizeof(swide) / sizeof(swide[0]));
             k++) {
            swide[k] = (WCHAR)(unsigned char)stext[k];
        }
        swide[k] = L'\0';
        RtlInitUnicodeString(&value_name, L"Gma900Sticky");
        ZwSetValueKey(key, &value_name, 0, REG_SZ, swide,
                      (ULONG)((k + 1) * sizeof(WCHAR)));
    }
    {
        static char rtext[1024];
        static WCHAR rwide[1024];
        ULONG rlen = gma900_regs_format(rtext, (ULONG)sizeof(rtext));
        ULONG k;
        for (k = 0; k < rlen && k + 1 < (ULONG)(sizeof(rwide) / sizeof(rwide[0]));
             k++) {
            rwide[k] = (WCHAR)(unsigned char)rtext[k];
        }
        rwide[k] = L'\0';
        RtlInitUnicodeString(&value_name, L"Gma900Regs");
        ZwSetValueKey(key, &value_name, 0, REG_SZ, rwide,
                      (ULONG)((k + 1) * sizeof(WCHAR)));
    }
    ZwClose(key);
}

/*
 * preview.64: the ring is also dumped to the registry from a system thread
 * every second, so a *hang* (not just a bugcheck) still leaves the trace in
 * the service key (read it from safe mode with "reg query ... /v Gma900Trace").
 */
static PVOID gma900_trace_thread_obj; /* PKTHREAD obtained from the handle */
static volatile LONG gma900_trace_thread_stop_req;

static void gma900_trace_dump_if_changed(void);

static VOID NTAPI gma900_trace_thread_main(PVOID context)
{
    LARGE_INTEGER interval;

    UNREFERENCED_PARAMETER(context);
    /* preview.76: dump every 5 s and only when something changed - the old
     * 1 s unconditional rewrite of 5 registry values was noticeable load on
     * the PATA HDD. */
    interval.QuadPart = -50000000LL; /* 5 seconds (relative) */
    while (gma900_trace_thread_stop_req == 0) {
        KeDelayExecutionThread(KernelMode, FALSE, &interval);
        if (gma900_trace_thread_stop_req == 0) {
            gma900_trace_dump_if_changed();
        }
    }
    PsTerminateSystemThread(STATUS_SUCCESS);
}

void gma900_trace_thread_start(void)
{
    HANDLE handle = NULL;

    if (gma900_trace_thread_obj != NULL) {
        return;
    }
    gma900_trace_thread_stop_req = 0;
    if (gma900_debug_trace == 0) {
        return;
    }
    if (!NT_SUCCESS(PsCreateSystemThread(&handle, THREAD_ALL_ACCESS, NULL,
                                          NULL, NULL,
                                          gma900_trace_thread_main, NULL))) {
        return;
    }
    /* preview.65: KeWaitForSingleObject takes an object pointer, NOT the
     * thread HANDLE (passing the handle was a guaranteed BSOD on StopDevice).
     * Reference the KTHREAD object, then close the handle. */
    if (!NT_SUCCESS(ObReferenceObjectByHandle(handle, THREAD_ALL_ACCESS, NULL,
                                              KernelMode,
                                              &gma900_trace_thread_obj,
                                              NULL))) {
        gma900_trace_thread_obj = NULL;
    }
    ZwClose(handle);
}

void gma900_trace_thread_stop(void)
{
    if (gma900_trace_thread_obj == NULL) {
        return;
    }
    gma900_trace_thread_stop_req = 1;
    KeWaitForSingleObject(gma900_trace_thread_obj, Executive, KernelMode,
                          FALSE, NULL);
    ObDereferenceObject(gma900_trace_thread_obj);
    gma900_trace_thread_obj = NULL;
}

GMA900_DEVICE *gma900_device;

#define GMA900_STICKY_MAX 128
static const char *gma900_sticky_names[GMA900_STICKY_MAX];
static ULONG gma900_sticky_vals[GMA900_STICKY_MAX];
static ULONG gma900_sticky_count;

void gma900_sticky(const char *name, ULONG value)
{
    ULONG i;

    if (name == NULL) {
        return;
    }
    for (i = 0; i < gma900_sticky_count; i++) {
        if (gma900_sticky_names[i] == name) {
            return; /* first occurrence wins */
        }
    }
    if (gma900_sticky_count < GMA900_STICKY_MAX) {
        gma900_sticky_names[gma900_sticky_count] = name;
        gma900_sticky_vals[gma900_sticky_count] = value;
        gma900_sticky_count++;
    }
}

#define GMA900_STICKY_TEXT_MAX 6
static const char *gma900_sticky_tnames[GMA900_STICKY_TEXT_MAX];
static char gma900_sticky_tbufs[GMA900_STICKY_TEXT_MAX][200];
static ULONG gma900_sticky_tcount;

void gma900_sticky_max(const char *name, ULONG value)
{
    ULONG i;

    if (name == NULL) {
        return;
    }
    for (i = 0; i < gma900_sticky_count; i++) {
        if (gma900_sticky_names[i] == name) {
            if (value > gma900_sticky_vals[i]) {
                gma900_sticky_vals[i] = value;
            }
            return;
        }
    }
    if (gma900_sticky_count < GMA900_STICKY_MAX) {
        gma900_sticky_names[gma900_sticky_count] = name;
        gma900_sticky_vals[gma900_sticky_count] = value;
        gma900_sticky_count++;
    }
}

void gma900_sticky_text(const char *name, const char *text)
{
    ULONG i;

    if (name == NULL || text == NULL) {
        return;
    }
    for (i = 0; i < gma900_sticky_tcount; i++) {
        if (gma900_sticky_tnames[i] == name) {
            ULONG k;
            for (k = 0; k < sizeof(gma900_sticky_tbufs[0]) - 1 && text[k] != 0; k++) {
                gma900_sticky_tbufs[i][k] = text[k];
            }
            gma900_sticky_tbufs[i][k] = 0;
            return; /* latest text wins */
        }
    }
    if (gma900_sticky_tcount < GMA900_STICKY_TEXT_MAX) {
        ULONG k;
        for (k = 0; k < sizeof(gma900_sticky_tbufs[0]) - 1 && text[k] != 0; k++) {
            gma900_sticky_tbufs[gma900_sticky_tcount][k] = text[k];
        }
        gma900_sticky_tbufs[gma900_sticky_tcount][k] = 0;
        gma900_sticky_tnames[gma900_sticky_tcount] = name;
        gma900_sticky_tcount++;
    }
}

ULONG gma900_sticky_format(char *out, ULONG cap)
{
    ULONG len = 0;
    ULONG i;

    if (out == NULL || cap == 0) {
        return 0;
    }
    out[0] = 0;
    for (i = 0; i < gma900_sticky_count; i++) {
        int n;
        if (len + 2 >= cap) {
            break;
        }
        n = gma900_snprintf(out + len, (size_t)(cap - len), "%s=0x%x ",
                            gma900_sticky_names[i],
                            (unsigned long)gma900_sticky_vals[i]);
        if (n <= 0) {
            break;
        }
        if ((ULONG)n >= cap - len) {
            len = cap - 1;
            break;
        }
        len += (ULONG)n;
    }
    for (i = 0; i < gma900_sticky_tcount; i++) {
        int n;
        if (len + 2 >= cap) {
            break;
        }
        n = gma900_snprintf(out + len, (size_t)(cap - len), "%s=[%s] ",
                            gma900_sticky_tnames[i],
                            gma900_sticky_tbufs[i]);
        if (n <= 0) {
            break;
        }
        if ((ULONG)n >= cap - len) {
            len = cap - 1;
            break;
        }
        len += (ULONG)n;
    }
    if (len + 1 < cap) {
        out[len++] = '\n';
        out[len] = 0;
    }
    return len;
}

/* Register snapshot for post-mortem: read the display plane / pipe state. */
static ULONG gma900_regs_format(char *out, ULONG cap)
{
    GMA900_DEVICE *d = gma900_device;
    #define GMA900_RD(reg) (*(volatile ULONG *)((PUCHAR)d->MmioBase + (reg)))

    if (out == NULL || cap == 0) {
        return 0;
    }
    if (d == NULL || d->MmioBase == NULL) {
        return (ULONG)gma900_snprintf(out, (size_t)cap, "no-mmio\n");
    }
    return (ULONG)gma900_snprintf(
        out, (size_t)cap,
        "DSPACNTR=%08x DSPAADDR=%08x DSPASTRIDE=%x DSPASIZE=%08x "
        "DSPBCNTR=%08x DSPBADDR=%08x DSPBSTRIDE=%x DSPBSIZE=%08x "
        "VGACNTRL=%08x PIPEACONF=%08x PIPEBCONF=%08x "
        "DPLL_A=%08x DPLL_B=%08x "
        "HTOTAL_B=%08x HBLANK_B=%08x VTOTAL_B=%08x PIPESRC_B=%08x "
        "PFIT_CTL=%08x PFIT_RATIO=%08x LVDS=%08x vsync=%lu "
        "IMR=%08x IER=%08x IIR=%08x PIPESTAT=%08x "
        "ctrl-irq-on=%lu ctrl-irq-off=%lu\n",
        (unsigned long)GMA900_RD(GMA900_DSPACNTR),
        (unsigned long)GMA900_RD(GMA900_DSPAADDR),
        (unsigned long)GMA900_RD(GMA900_DSPASTRIDE),
        (unsigned long)GMA900_RD(GMA900_DSPASIZE),
        (unsigned long)GMA900_RD(GMA900_DSPBCNTR),
        (unsigned long)GMA900_RD(GMA900_DSPBADDR),
        (unsigned long)GMA900_RD(GMA900_DSPBSTRIDE),
        (unsigned long)GMA900_RD(GMA900_DSPBSIZE),
        (unsigned long)GMA900_RD(GMA900_VGACNTRL),
        (unsigned long)GMA900_RD(GMA900_PIPECONF_A),
        (unsigned long)GMA900_RD(GMA900_PIPECONF_B),
        (unsigned long)GMA900_RD(GMA900_DPLL_A),
        (unsigned long)GMA900_RD(GMA900_DPLL_B),
        (unsigned long)GMA900_RD(GMA900_HTOTAL_B),
        (unsigned long)GMA900_RD(GMA900_HBLANK_B),
        (unsigned long)GMA900_RD(GMA900_VTOTAL_B),
        (unsigned long)GMA900_RD(GMA900_PIPESRC_B),
        (unsigned long)GMA900_RD(GMA900_PFIT_CONTROL),
        (unsigned long)GMA900_RD(0x61234u),
        (unsigned long)GMA900_RD(GMA900_LVDS),
        (unsigned long)(d != NULL ? d->VsyncCount : 0u),
        (unsigned long)GMA900_RD(0x020A8u),
        (unsigned long)GMA900_RD(0x020A0u),
        (unsigned long)GMA900_RD(0x020A4u),
        (unsigned long)GMA900_RD(d->PipeIndex == 1u ? 0x71024u : 0x70024u),
        (unsigned long)(d != NULL ? d->CtrlIrqOn : 0u),
        (unsigned long)(d != NULL ? d->CtrlIrqOff : 0u));
}

static const char *const gma900_ms_names[GMA900_MS_COUNT] = {
    "query-adapter", "is-supported", "enum-vidpn", "commit-vidpn",
    "create-device", "std-alloc", "create-alloc", "open-alloc",
    "build-paging", "map-aperture", "unmap-aperture", "present", "patch",
    "submit", "dpc", "preempt", "set-address", "set-visibility",
    "set-power", "destroy-alloc", "reset-timeout", "current-fence",
    "control-interrupt", "get-scanline"
};
static volatile ULONG gma900_ms_counts[GMA900_MS_COUNT];

void gma900_milestone(ULONG id)
{
    if (id < GMA900_MS_COUNT) {
        gma900_ms_counts[id]++;
    }
}

/* "query-adapter=3 submit=57 ..." into the caller buffer */
ULONG gma900_milestone_format(char *out, ULONG cap)
{
    ULONG len = 0;
    ULONG i;

    if (out == NULL || cap == 0) {
        return 0;
    }
    out[0] = 0;
    for (i = 0; i < GMA900_MS_COUNT; i++) {
        ULONG c = gma900_ms_counts[i];
        int n;
        if (c == 0 || len + 2 >= cap) {
            continue;
        }
        n = gma900_snprintf(out + len, (size_t)(cap - len), "%s=%lu ",
                            gma900_ms_names[i], (unsigned long)c);
        if (n <= 0) {
            break;
        }
        if ((ULONG)n >= cap - len) {
            len = cap - 1;
            break;
        }
        len += (ULONG)n;
    }
    if (len + 1 < cap) {
        out[len++] = '\n';
        out[len] = 0;
    }
    return len;
}

static void gma900_trace_dump_if_changed(void)
{
    static ULONG last_seq = 0xFFFFFFFFu;
    static ULONG last_ms = 0xFFFFFFFFu;
    static ULONG last_sticky = 0xFFFFFFFFu;
    ULONG seq = gma900_trace_next;
    ULONG ms = 0;
    ULONG i;
    ULONG sticky = gma900_sticky_count + gma900_sticky_tcount;

    for (i = 0; i < GMA900_MS_COUNT; i++) {
        ms += gma900_ms_counts[i];
    }
    if (seq != last_seq || ms != last_ms || sticky != last_sticky) {
        last_seq = seq;
        last_ms = ms;
        last_sticky = sticky;
        gma900_trace_dump_registry();
    }
}


NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT DriverObject,
                           PUNICODE_STRING RegistryPath)
{
    DRIVER_INITIALIZATION_DATA initializationData;
    NTSTATUS status;

#if GMA900_WDDM_ABI_CONFIRMED
    /* Displib and the kernel CRT are built with /GS; initialise the cookie
     * before any of their code runs (as MSVC's GsDriverEntry would). */
    gma900_security_init_cookie();
#endif

    DbgPrint("gma900: DriverEntry (%s), ABI gate=%d\n", gma900_driver_tag,
             (int)GMA900_WDDM_ABI_CONFIRMED);

    gma900_record_entry_marker(RegistryPath);
    gma900_read_debug_flag();

    if (DriverObject == NULL) {
        return STATUS_INVALID_PARAMETER;
    }

    RtlZeroMemory(&initializationData, sizeof(initializationData));
    initializationData.Version = DXGKDDI_INTERFACE_VERSION_WIN7;
    initializationData.DxgkDdiAddDevice = DxgkDdiAddDevice;
    initializationData.DxgkDdiStartDevice = DxgkDdiStartDevice;
    initializationData.DxgkDdiStopDevice = DxgkDdiStopDevice;
    initializationData.DxgkDdiRemoveDevice = DxgkDdiRemoveDevice;
    initializationData.DxgkDdiDispatchIoRequest = DxgkDdiDispatchIoRequest;
    initializationData.DxgkDdiInterruptRoutine = DxgkDdiInterruptRoutine;
    initializationData.DxgkDdiDpcRoutine = DxgkDdiDpcRoutine;
    initializationData.DxgkDdiSetPowerState = DxgkDdiSetPowerState;
    initializationData.DxgkDdiResetDevice = DxgkDdiResetDevice;
    initializationData.DxgkDdiUnload = DxgkDdiUnload;
    initializationData.DxgkDdiQueryChildRelations = DxgkDdiQueryChildRelations;
    initializationData.DxgkDdiQueryChildStatus = DxgkDdiQueryChildStatus;
    initializationData.DxgkDdiQueryDeviceDescriptor =
        DxgkDdiQueryDeviceDescriptor;
    initializationData.DxgkDdiEnumVidPnCofuncModality =
        DxgkDdiEnumVidPnCofuncModality;
    initializationData.DxgkDdiCommitVidPn = DxgkDdiCommitVidPn;
    initializationData.DxgkDdiQueryAdapterInfo = DxgkDdiQueryAdapterInfo;
    initializationData.DxgkDdiIsSupportedVidPn = DxgkDdiIsSupportedVidPn;
    initializationData.DxgkDdiRecommendFunctionalVidPn =
        DxgkDdiRecommendFunctionalVidPn;
    initializationData.DxgkDdiSetVidPnSourceAddress =
        DxgkDdiSetVidPnSourceAddress;
    initializationData.DxgkDdiSetVidPnSourceVisibility =
        DxgkDdiSetVidPnSourceVisibility;
    initializationData.DxgkDdiUpdateActiveVidPnPresentPath =
        DxgkDdiUpdateActiveVidPnPresentPath;
    initializationData.DxgkDdiRecommendMonitorModes =
        DxgkDdiRecommendMonitorModes;
    initializationData.DxgkDdiRecommendVidPnTopology =
        DxgkDdiRecommendVidPnTopology;
    initializationData.DxgkDdiGetScanLine = DxgkDdiGetScanLine;

    /* The rest of the DDI table: dxgkrnl requires these to be non-NULL before
     * it finishes the adapter start (see ddi_stubs.c). */
    initializationData.DxgkDdiCreateDevice = DxgkDdiCreateDevice;
    initializationData.DxgkDdiCreateAllocation = DxgkDdiCreateAllocation;
    initializationData.DxgkDdiDestroyAllocation = DxgkDdiDestroyAllocation;
    initializationData.DxgkDdiDescribeAllocation = DxgkDdiDescribeAllocation;
    initializationData.DxgkDdiGetStandardAllocationDriverData =
        DxgkDdiGetStandardAllocationDriverData;
    initializationData.DxgkDdiAcquireSwizzlingRange =
        DxgkDdiAcquireSwizzlingRange;
    initializationData.DxgkDdiReleaseSwizzlingRange =
        DxgkDdiReleaseSwizzlingRange;
    initializationData.DxgkDdiPatch = DxgkDdiPatch;
    initializationData.DxgkDdiSubmitCommand = DxgkDdiSubmitCommand;
    initializationData.DxgkDdiPreemptCommand = DxgkDdiPreemptCommand;
    initializationData.DxgkDdiBuildPagingBuffer = DxgkDdiBuildPagingBuffer;
    initializationData.DxgkDdiSetPalette = DxgkDdiSetPalette;
    initializationData.DxgkDdiSetPointerPosition = DxgkDdiSetPointerPosition;
    initializationData.DxgkDdiSetPointerShape = DxgkDdiSetPointerShape;
    initializationData.DxgkDdiResetFromTimeout = DxgkDdiResetFromTimeout;
    initializationData.DxgkDdiRestartFromTimeout = DxgkDdiRestartFromTimeout;
    initializationData.DxgkDdiEscape = DxgkDdiEscape;
    initializationData.DxgkDdiCollectDbgInfo = DxgkDdiCollectDbgInfo;
    initializationData.DxgkDdiQueryCurrentFence = DxgkDdiQueryCurrentFence;
    initializationData.DxgkDdiStopCapture = DxgkDdiStopCapture;
    initializationData.DxgkDdiControlInterrupt = DxgkDdiControlInterrupt;
    initializationData.DxgkDdiDestroyDevice = DxgkDdiDestroyDevice;
    initializationData.DxgkDdiOpenAllocation = DxgkDdiOpenAllocation;
    initializationData.DxgkDdiCloseAllocation = DxgkDdiCloseAllocation;
    initializationData.DxgkDdiRender = DxgkDdiRender;
    initializationData.DxgkDdiPresent = DxgkDdiPresent;
    initializationData.DxgkDdiCreateContext = DxgkDdiCreateContext;
    initializationData.DxgkDdiDestroyContext = DxgkDdiDestroyContext;
    initializationData.DxgkDdiSetDisplayPrivateDriverFormat =
        DxgkDdiSetDisplayPrivateDriverFormat;
    initializationData.DxgkDdiDescribePageTable = DxgkDdiDescribePageTable;
    initializationData.DxgkDdiUpdatePageTable = DxgkDdiUpdatePageTable;
    initializationData.DxgkDdiUpdatePageDirectory = DxgkDdiUpdatePageDirectory;
    initializationData.DxgkDdiMovePageDirectory = DxgkDdiMovePageDirectory;
    initializationData.DxgkDdiSubmitRender = DxgkDdiSubmitRender;
    initializationData.DxgkDdiCreateAllocation2 = DxgkDdiCreateAllocation2;
    initializationData.DxgkDdiRenderKm = DxgkDdiRenderKm;
    initializationData.DxgkDdiQueryVidPnHWCapability =
        DxgkDdiQueryVidPnHWCapability;

#if GMA900_WDDM_ABI_CONFIRMED
    DbgPrint("gma900: calling DxgkInitialize (WDDM 1.1, interface %04x)\n",
             (unsigned)initializationData.Version);
    status = gma900_dxgk_initialize(DriverObject, RegistryPath,
                                    &initializationData);
    if (!NT_SUCCESS(status)) {
        /* The handshake already left a precise marker (load-dxgkrnl-fail,
         * open-dxgkrnl-fail, ioctl-fail, pfn-fail, ...); keep it. */
        DbgPrint("gma900: ERROR: DxgkInitialize failed %08lx\n",
                 (unsigned long)status);
        return status;
    }
    gma900_mark_stage("dxgk-init-ok", 0);
    DbgPrint("gma900: DxgkInitialize succeeded\n");
    return STATUS_SUCCESS;
#else
    /*
     * Safety gate: refuse to hand an ABI-unverified table to dxgkrnl.  The
     * WDDM DDI structures in sys/wddm_compat.h could not be validated against
     * the WDK in this build environment, and a wrong member offset would crash
     * the machine during video initialisation.  Returning an error here only
     * prevents this driver from loading; it cannot BSOD.
     */
    DbgPrint("gma900: WDDM ABI not confirmed at build time - refusing "
             "DxgkInitialize.\n");
    DbgPrint("gma900: rebuild with GMA900_WDDM_ABI_CONFIRMED=1 and WDK "
             "headers after following docs/WDDM_ABI.md.\n");
    status = STATUS_NOT_IMPLEMENTED;
    return status;
#endif
}

NTSTATUS NTAPI DxgkDdiAddDevice(PDEVICE_OBJECT pPhysicalDeviceObject,
                                PVOID *ppDeviceContext)
{
    GMA900_DEVICE *device;

    if (pPhysicalDeviceObject == NULL || ppDeviceContext == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    *ppDeviceContext = NULL;

    device = (GMA900_DEVICE *)ExAllocatePoolWithTag(
        NonPagedPoolNx, sizeof(GMA900_DEVICE), GMA900_POOL_TAG);
    if (device == NULL) {
        DbgPrint("gma900: ERROR: ExAllocatePoolWithTag failed\n");
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    RtlZeroMemory(device, sizeof(*device));
    device->PhysicalDeviceObject = pPhysicalDeviceObject;

    DbgPrint("gma900: AddDevice pdo=%p context=%p\n", pPhysicalDeviceObject,
             device);
    *ppDeviceContext = device;
    gma900_mark_stage("add-device", (ULONG)(ULONG_PTR)device);
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI DxgkDdiStartDevice(PVOID hAdapter,
                                  DXGK_START_INFO *pDxgkStartInfo,
                                  DXGKRNL_INTERFACE *pDxgkInterface,
                                  PULONG pNumberOfVideoPresentSources,
                                  PULONG pNumberOfChildren)
{
    GMA900_DEVICE *device = (GMA900_DEVICE *)hAdapter;
    NTSTATUS status;

    gma900_device = device;

    UNREFERENCED_PARAMETER(pDxgkStartInfo);

    /* First thing a failing start can leave behind: the raw arguments. */
    gma900_mark_stage("start-called", (ULONG)(ULONG_PTR)hAdapter);

    if (device == NULL || pDxgkInterface == NULL ||
        pNumberOfVideoPresentSources == NULL || pNumberOfChildren == NULL) {
        return STATUS_INVALID_PARAMETER;
    }

    RtlCopyMemory(&device->Interface, pDxgkInterface,
                  sizeof(device->Interface));
    device->DxgkDeviceHandle = pDxgkInterface->DeviceHandle;
    gma900_mark_stage("start-enter", 0);

    DbgPrint("gma900: StartDevice interface version %04x size %lu\n",
             (unsigned)pDxgkInterface->Version,
             (unsigned long)pDxgkInterface->Size);

    status = gma900_hw_start(device);
    if (!NT_SUCCESS(status)) {
        gma900_mark_stage("start-fail", (ULONG)status);
        DbgPrint("gma900: ERROR: hardware start failed %08lx\n",
                 (unsigned long)status);
        gma900_hw_stop(device);
        return status;
    }
    gma900_mark_stage("start-ok", 0);

    /* preview.116: CLFLUSH capability + cache line size (for GDI/shadow
     * source surfaces that the GPU BLT reads through the GTT) */
    {
        unsigned int eax = 0, ebx = 0, ecx = 0, edx = 0;
        __get_cpuid(1, &eax, &ebx, &ecx, &edx);
        device->has_clflush = (edx & (1u << 19)) ? 1u : 0u;
        device->clflush_line_size = ((ebx >> 8) & 0xFFu) * 8u;
        if (device->clflush_line_size == 0u) {
            device->clflush_line_size = 32u;
        }
        gma900_mark_value("Gma900Clflush", device->has_clflush);
        gma900_mark_value("Gma900ClflushLine", device->clflush_line_size);
    }

    /* preview.113 (Stage 4, step 1): bring up the PRB0 ring + HWS and prove
     * the command path with a MI_USER_INTERRUPT self-test.  Purely
     * additive: the display path stays on the v0.2.0 software 2D renderer.
     * On any failure the ring is switched off and StartDevice still succeeds
     * (STATUS_SUCCESS) so the working desktop can never be lost. */
    device->ring.enabled = gma900_enable_ring ? 1u : 0u;
    if (device->ring.enabled != 0u) {
        NTSTATUS rstatus = gma900_ring_init_device(device);
        if (NT_SUCCESS(rstatus)) {
            gma900_ring_start(&device->ring);
            if (device->ring.started) {
                uint32_t sstatus = gma900_ring_selftest(&device->ring);
                gma900_mark_value("Gma900RingReady",
                                  device->ring.ready ? 1u : 0u);
                gma900_mark_value("Gma900RingStatus", sstatus);
                gma900_mark_value("Gma900RingSeqno", device->ring.seqno);
                gma900_mark_value("Gma900RingIrq", device->ring.user_irq_count);
                gma900_mark_value("Gma900RingLatency",
                                  device->ring.last_latency_us);
                if (device->MmioBase != NULL) {
                    volatile ULONG *mmio = (volatile ULONG *)device->MmioBase;
                    gma900_mark_value("Gma900RingIpehr", mmio[GMA900_IPEHR >> 2]);
                    gma900_mark_value("Gma900RingInstDONE",
                                      mmio[GMA900_INSTDONE >> 2]);
                    gma900_mark_value("Gma900RingEsr", mmio[GMA900_ESR >> 2]);
                    gma900_mark_value("Gma900RingEir", mmio[GMA900_EIR >> 2]);
                }
                DbgPrint("gma900: ring self-test status=%u ready=%u "
                         "seqno=%u irq=%u latency=%uus\n",
                         (unsigned)sstatus, (unsigned)device->ring.ready,
                         (unsigned)device->ring.seqno,
                         (unsigned)device->ring.user_irq_count,
                         (unsigned)device->ring.last_latency_us);
            } else {
                gma900_mark_value("Gma900RingReady", 0);
                gma900_mark_value("Gma900RingStatus",
                                  GMA900_RING_ESCAPE_STATUS_NOT_READY);
                DbgPrint("gma900: ring start failed (PRB0_CTL readback)\n");
            }
        } else {
            DbgPrint("gma900: ring init failed 0x%08lx\n",
                     (unsigned long)rstatus);
        }
    } else {
        gma900_mark_value("Gma900RingReady", 0);
        gma900_mark_value("Gma900RingStatus",
                          GMA900_RING_ESCAPE_STATUS_NOT_READY);
        DbgPrint("gma900: ring disabled by Gma900EnableRing\n");
    }

    /*
     * GMA 900 has two display pipes (A and B): pipe A drives the internal
     * LVDS panel, pipe B the VGA output.  WDDM video present sources are the
     * scanout pipes, so two sources match the two video output children
     * (targets) reported by QueryChildRelations.  Reporting one was wrong:
     * the adapter init path in dxgkrnl creates one display device object per
     * source.
     */
    *pNumberOfVideoPresentSources = 2;
    *pNumberOfChildren = GMA900_CHILD_COUNT;
    gma900_mark_value("Gma900NumSources", *pNumberOfVideoPresentSources);
    gma900_mark_value("Gma900NumChildren", *pNumberOfChildren);

    DbgPrint("gma900: StartDevice done (1 source, %u children)\n",
             (unsigned)GMA900_CHILD_COUNT);
    /* cold path: make the trace visible to gma900-diag after boot */
    gma900_trace_dump_registry();
    gma900_trace_thread_start();
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI DxgkDdiStopDevice(PVOID hAdapter)
{
    GMA900_DEVICE *device = (GMA900_DEVICE *)hAdapter;

    gma900_mark_stage("stop-device", (ULONG)(ULONG_PTR)device);

    if (device == NULL) {
        return STATUS_INVALID_PARAMETER;
    }

    DbgPrint("gma900: StopDevice\n");
    gma900_trace_dump_registry();
    if (gma900_device == device) {
        gma900_device = NULL;
    }
    gma900_trace_thread_stop();
    gma900_ring_free_device(device);
    gma900_hw_stop(device);
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI DxgkDdiRemoveDevice(PVOID pDeviceContext)
{
    GMA900_DEVICE *device = (GMA900_DEVICE *)pDeviceContext;

    if (device == NULL) {
        return STATUS_INVALID_PARAMETER;
    }

    DbgPrint("gma900: RemoveDevice pdo=%p\n", device->PhysicalDeviceObject);
    gma900_mark_stage("remove-device", (ULONG)(ULONG_PTR)device);
    gma900_hw_stop(device);
    ExFreePoolWithTag(device, GMA900_POOL_TAG);
    return STATUS_SUCCESS;
}

VOID NTAPI DxgkDdiUnload(VOID)
{
    DbgPrint("gma900: Unload\n");
}
