/*
 * tools/flip_test.c - raw D3DKMTPresent(Flip) probe (Windows 7, x86).
 *
 * Opens the adapter from the display DC, creates a device + context (node 0,
 * engine affinity 1), creates two primary 1280x800 allocations (fmt 21,
 * private data 'UMLA'), sets the display mode on the first one and presents
 * the second one with Flags.Flip = 1.  Every D3DKMT NTSTATUS is printed.
 * Structures are declared locally with the exact WDK 7.1 x86 layout so the
 * tool builds without the WDK headers.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>

typedef UINT D3DKMT_HANDLE;
typedef ULONGLONG D3DGPU_VIRTUAL_ADDRESS;

typedef struct _MY_OPENADAPTERFROMHDC {
    HDC hDc;
    D3DKMT_HANDLE hAdapter;
    LUID AdapterLuid;
    UINT VidPnSourceId;
} MY_OPENADAPTERFROMHDC; /* 0x14 */

typedef struct _MY_CREATEDEVICE {
    D3DKMT_HANDLE hAdapter;
    UINT Flags;
    D3DKMT_HANDLE hDevice;
    void *pCommandBuffer;
    UINT CommandBufferSize;
    void *pAllocationList;
    UINT AllocationListSize;
    void *pPatchLocationList;
    UINT PatchLocationListSize;
} MY_CREATEDEVICE; /* 0x24 */

typedef struct _MY_CREATECONTEXT {
    D3DKMT_HANDLE hDevice;
    UINT NodeOrdinal;
    UINT EngineAffinity;
    UINT Flags;
    void *pPrivateDriverData;
    UINT PrivateDriverDataSize;
    UINT ClientHint;
    D3DKMT_HANDLE hContext;
    void *pCommandBuffer;
    UINT CommandBufferSize;
    void *pAllocationList;
    UINT AllocationListSize;
    void *pPatchLocationList;
    UINT PatchLocationListSize;
    D3DGPU_VIRTUAL_ADDRESS CommandBuffer;
} MY_CREATECONTEXT; /* 0x40 */

typedef struct _MY_ALLOCATIONINFO2 {
    D3DKMT_HANDLE hAllocation;
    void *pSystemMem;
    void *pPrivateDriverData;
    UINT PrivateDriverDataSize;
    UINT VidPnSourceId;
    UINT Flags;                 /* bit 0 = Primary */
    D3DGPU_VIRTUAL_ADDRESS GpuVirtualAddress;
    ULONG_PTR Reserved[6];
} MY_ALLOCATIONINFO2; /* 0x38 */

typedef struct _MY_CREATEALLOCATION {
    D3DKMT_HANDLE hDevice;
    D3DKMT_HANDLE hResource;
    D3DKMT_HANDLE hGlobalShare;
    void *pPrivateRuntimeData;
    UINT PrivateRuntimeDataSize;
    void *pPrivateDriverData;
    UINT PrivateDriverDataSize;
    UINT NumAllocations;
    MY_ALLOCATIONINFO2 *pAllocationInfo2;
    UINT Flags;
    HANDLE hPrivateRuntimeResourceHandle;
} MY_CREATEALLOCATION; /* 0x2C */

typedef struct _MY_SETDISPLAYMODE {
    D3DKMT_HANDLE hDevice;
    D3DKMT_HANDLE hPrimaryAllocation;
    UINT ScanLineOrdering;
    UINT DisplayOrientation;
    UINT PrivateDriverFormatAttribute;
    UINT Flags;
} MY_SETDISPLAYMODE; /* 0x18 */

typedef struct _MY_PRESENT {
    D3DKMT_HANDLE hContext;
    HWND hWindow;
    UINT VidPnSourceId;
    D3DKMT_HANDLE hSource;
    D3DKMT_HANDLE hDestination;
    UINT Color;
    RECT DstRect;
    RECT SrcRect;
    UINT SubRectCnt;
    const RECT *pSrcSubRects;
    UINT PresentCount;
    UINT FlipInterval;
    UINT Flags;
    UINT BroadcastContextCount;
    D3DKMT_HANDLE BroadcastContext[64];
    HANDLE PresentLimitSemaphore;
    BYTE PresentHistoryToken[1024]; /* opaque, zeroed */
} MY_PRESENT;

typedef struct _MY_DESTROYALLOCATION {
    D3DKMT_HANDLE hDevice;
    D3DKMT_HANDLE hResource;
    const D3DKMT_HANDLE *phAllocationList;
    UINT AllocationCount;
} MY_DESTROYALLOCATION;

typedef struct _MY_SETVIDPNSOURCEOWNER {
    D3DKMT_HANDLE hDevice;
    const UINT *pType;
    const UINT *pVidPnSourceId;
    UINT VidPnSourceCount;
} MY_SETVIDPNSOURCEOWNER;

typedef struct _MY_DESTROYCONTEXT { D3DKMT_HANDLE hContext; } MY_DESTROYCONTEXT;
typedef struct _MY_DESTROYDEVICE { D3DKMT_HANDLE hDevice; } MY_DESTROYDEVICE;
typedef struct _MY_CLOSEADAPTER { D3DKMT_HANDLE hAdapter; } MY_CLOSEADAPTER;

typedef struct _ALLOC_PRIV {
    UINT Magic, Width, Height, Pitch, Format, Usage;
} ALLOC_PRIV;

#define FLIP_TEST_W 1280
#define FLIP_TEST_H 800

int main(void)
{
    HMODULE gdi = GetModuleHandleA("gdi32.dll");
    typedef LONG (WINAPI *P_OPEN)(MY_OPENADAPTERFROMHDC *);
    typedef LONG (WINAPI *P_CREATEDEV)(MY_CREATEDEVICE *);
    typedef LONG (WINAPI *P_CREATECTX)(MY_CREATECONTEXT *);
    typedef LONG (WINAPI *P_CREATEALLOC)(MY_CREATEALLOCATION *);
    typedef LONG (WINAPI *P_SETDM)(const MY_SETDISPLAYMODE *);
    typedef LONG (WINAPI *P_PRESENT)(const MY_PRESENT *);
    typedef LONG (WINAPI *P_DESTALLOC)(const MY_DESTROYALLOCATION *);
    typedef LONG (WINAPI *P_DESTCTX)(const MY_DESTROYCONTEXT *);
    typedef LONG (WINAPI *P_DESTDEV)(const MY_DESTROYDEVICE *);
    typedef LONG (WINAPI *P_CLOSE)(const MY_CLOSEADAPTER *);
    typedef LONG (WINAPI *P_SETSOWNER)(const MY_SETVIDPNSOURCEOWNER *);
    P_OPEN fnOpen; P_CREATEDEV fnCreateDev; P_CREATECTX fnCreateCtx;
    P_CREATEALLOC fnCreateAlloc; P_SETDM fnSetDm; P_PRESENT fnPresent;
    P_DESTALLOC fnDestAlloc; P_DESTCTX fnDestCtx; P_DESTDEV fnDestDev;
    P_CLOSE fnClose;
    P_SETSOWNER fnSetOwner;
    MY_SETVIDPNSOURCEOWNER owner;
    UINT ownerType, ownerSrc;
    MY_OPENADAPTERFROMHDC oa;
    MY_CREATEDEVICE cd;
    MY_CREATECONTEXT cc;
    MY_CREATEALLOCATION ca;
    MY_ALLOCATIONINFO2 ai;
    ALLOC_PRIV priv;
    MY_SETDISPLAYMODE sdm;
    MY_PRESENT pres;
    MY_DESTROYALLOCATION da;
    MY_DESTROYCONTEXT dc;
    MY_DESTROYDEVICE dd;
    MY_CLOSEADAPTER cl;
    LONG nt;
    UINT hAlloc[2];
    HDC hdc;
    int i;

#define FIND(name, var, type) \
    var = (type)GetProcAddress(gdi, name); \
    printf("  %-34s = %p\n", name, (void *)var)

    printf("gdi32 = %p\n", (void *)gdi);
    if (gdi == NULL) return 1;
    FIND("D3DKMTOpenAdapterFromHdc", fnOpen, P_OPEN);
    FIND("D3DKMTCreateDevice", fnCreateDev, P_CREATEDEV);
    FIND("D3DKMTCreateContext", fnCreateCtx, P_CREATECTX);
    FIND("D3DKMTCreateAllocation", fnCreateAlloc, P_CREATEALLOC);
    FIND("D3DKMTSetDisplayMode", fnSetDm, P_SETDM);
    FIND("D3DKMTPresent", fnPresent, P_PRESENT);
    FIND("D3DKMTDestroyAllocation", fnDestAlloc, P_DESTALLOC);
    FIND("D3DKMTDestroyContext", fnDestCtx, P_DESTCTX);
    FIND("D3DKMTDestroyDevice", fnDestDev, P_DESTDEV);
    FIND("D3DKMTCloseAdapter", fnClose, P_CLOSE);
    FIND("D3DKMTSetVidPnSourceOwner", fnSetOwner, P_SETSOWNER);
    if (!fnOpen || !fnCreateDev || !fnCreateCtx || !fnCreateAlloc ||
        !fnSetDm || !fnPresent) {
        return 2;
    }

    memset(&oa, 0, sizeof(oa));
    hdc = GetDC(NULL);
    oa.hDc = hdc;
    nt = fnOpen(&oa);
    printf("OpenAdapterFromHdc nt=0x%08lx hAdapter=%x src=%u\n",
           (unsigned long)nt, (unsigned)oa.hAdapter, (unsigned)oa.VidPnSourceId);
    if (nt != 0) return 3;

    memset(&cd, 0, sizeof(cd));
    cd.hAdapter = oa.hAdapter;
    nt = fnCreateDev(&cd);
    printf("CreateDevice nt=0x%08lx hDevice=%x\n", (unsigned long)nt,
           (unsigned)cd.hDevice);
    if (nt != 0) return 4;

    {
        static const UINT affs[] = { 0, 1, 2, 4, 8 };
        UINT k;
        nt = -1;
        for (k = 0; k < sizeof(affs) / sizeof(affs[0]); k++) {
            memset(&cc, 0, sizeof(cc));
            cc.hDevice = cd.hDevice;
            cc.NodeOrdinal = 0;
            cc.EngineAffinity = affs[k];
            nt = fnCreateCtx(&cc);
            printf("CreateContext(aff=%u) nt=0x%08lx hContext=%x cmd=%p size=%x\n",
                   (unsigned)affs[k], (unsigned long)nt,
                   (unsigned)cc.hContext, cc.pCommandBuffer,
                   (unsigned)cc.CommandBufferSize);
            if (nt == 0) break;
        }
        if (nt != 0) return 5;
    }

    for (i = 0; i < 2; i++) {
        memset(&priv, 0, sizeof(priv));
        priv.Magic = 0x414C4D55u; /* 'UMLA' */
        priv.Width = FLIP_TEST_W;
        priv.Height = FLIP_TEST_H;
        priv.Pitch = FLIP_TEST_W * 4;
        priv.Format = 21; /* A8R8G8B8 */
        priv.Usage = 1;
        memset(&ai, 0, sizeof(ai));
        ai.pPrivateDriverData = &priv;
        ai.PrivateDriverDataSize = sizeof(priv);
        ai.VidPnSourceId = oa.VidPnSourceId;
        ai.Flags = 1; /* Primary */
        memset(&ca, 0, sizeof(ca));
        ca.hDevice = cd.hDevice;
        ca.NumAllocations = 1;
        ca.pAllocationInfo2 = &ai;
        ca.Flags = 1; /* CreateResource -> hResource != 0 */
        nt = fnCreateAlloc(&ca);
        printf("CreateAllocation[%d] nt=0x%08lx hAlloc=%x hRes=%x\n", i,
               (unsigned long)nt, (unsigned)ai.hAllocation,
               (unsigned)ca.hResource);
        if (nt != 0) return 6;
        hAlloc[i] = ai.hAllocation;
    }

    /* exclusive ownership of the vidpn source */
    ownerType = 2; /* D3DKMT_VIDPNSOURCEOWNER_EXCLUSIVE */
    ownerSrc = oa.VidPnSourceId;
    memset(&owner, 0, sizeof(owner));
    owner.hDevice = cd.hDevice;
    owner.pType = &ownerType;
    owner.pVidPnSourceId = &ownerSrc;
    owner.VidPnSourceCount = 1;
    nt = fnSetOwner ? fnSetOwner(&owner) : -1;
    printf("SetVidPnSourceOwner(EXCLUSIVE) nt=0x%08lx\n", (unsigned long)nt);
    if (nt != 0 && fnSetOwner) {
        ownerType = 1; /* SHARED */
        memset(&owner, 0, sizeof(owner));
        owner.hDevice = cd.hDevice;
        owner.pType = &ownerType;
        owner.pVidPnSourceId = &ownerSrc;
        owner.VidPnSourceCount = 1;
        nt = fnSetOwner(&owner);
        printf("SetVidPnSourceOwner(SHARED) nt=0x%08lx\n", (unsigned long)nt);
    }

    memset(&sdm, 0, sizeof(sdm));
    sdm.hDevice = cd.hDevice;
    sdm.hPrimaryAllocation = hAlloc[0];
    sdm.ScanLineOrdering = 1;  /* D3DDDI_SCANLINEORDERING_PROGRESSIVE */
    sdm.DisplayOrientation = 1; /* D3DDDI_ROTATION_IDENTITY */
    nt = fnSetDm(&sdm);
    printf("SetDisplayMode nt=0x%08lx hPrimary=%x scan=%u rot=%u\n",
           (unsigned long)nt, (unsigned)hAlloc[0],
           (unsigned)sdm.ScanLineOrdering, (unsigned)sdm.DisplayOrientation);

    for (i = 0; i < 2; i++) {
        memset(&pres, 0, sizeof(pres));
        pres.hContext = cc.hContext;
        pres.hWindow = NULL;
        pres.VidPnSourceId = oa.VidPnSourceId;
        pres.hSource = hAlloc[1];
        pres.hDestination = 0;
        pres.FlipInterval = 1; /* D3DDDI_FLIPINTERVAL_ONE */
        pres.Flags = (i == 0) ? 0x4u : 0x104u; /* Flip, Flip|RestrictVidPnSource */
        nt = fnPresent(&pres);
        printf("Present(Flip flags=0x%x) nt=0x%08lx hSource=%x\n",
               (unsigned)pres.Flags, (unsigned long)nt, (unsigned)pres.hSource);
    }

    if (fnSetOwner) {
        memset(&owner, 0, sizeof(owner));
        owner.hDevice = cd.hDevice;
        owner.VidPnSourceCount = 0;
        nt = fnSetOwner(&owner);
        printf("SetVidPnSourceOwner(release) nt=0x%08lx\n", (unsigned long)nt);
    }
    if (fnDestAlloc) {
        for (i = 0; i < 2; i++) {
            D3DKMT_HANDLE a = hAlloc[i];
            memset(&da, 0, sizeof(da));
            da.hDevice = cd.hDevice;
            da.phAllocationList = &a;
            da.AllocationCount = 1;
            fnDestAlloc(&da);
        }
    }
    if (fnDestCtx) { memset(&dc, 0, sizeof(dc)); dc.hContext = cc.hContext; fnDestCtx(&dc); }
    if (fnDestDev) { memset(&dd, 0, sizeof(dd)); dd.hDevice = cd.hDevice; fnDestDev(&dd); }
    if (fnClose) { memset(&cl, 0, sizeof(cl)); cl.hAdapter = oa.hAdapter; fnClose(&cl); }
    if (hdc) ReleaseDC(NULL, hdc);
    return 0;
}
