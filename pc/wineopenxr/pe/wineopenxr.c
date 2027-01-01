/*
 * wineopenxr.dll for prospero-win: the OpenXR runtime a Windows game's
 * openxr_loader.dll loads (HKLM\Software\Khronos\OpenXR\1 ActiveRuntime ->
 * wineopenxr64.json). It is a Wine builtin, so Wine loads its Unix side,
 * wineopenxr.prx, which holds PS5XR (OpenXR on PS VR2).
 *
 * Handles are PS5XR's own: the game gets them unchanged. Most functions go
 * to PS5XR through a generic trampoline (one Unix call, up to eight integer
 * arguments). This side handles what differs from a Vulkan app:
 * - D3D11 (DXVK) and D3D12 (vkd3d-proton) sessions: the game's device gives
 *   its Vulkan handles through the interop interfaces; the Unix side turns
 *   winevulkan's client handles into RADV's, and PS5XR gets a Vulkan binding.
 * - Swapchains: DXGI formats <-> Vulkan formats; PS5XR's VkImages wrapped as
 *   D3D11 textures / D3D12 resources; layout handover at acquire/release.
 * - The game's queue is DXVK's/vkd3d's: it is locked around every PS5XR call
 *   that submits to it.
 * - OpenGL sessions (gl.h): a D3D11 session of ours, the game's textures copied
 *   into it as each frame ends.
 * - XR_KHR_win32_convert_performance_counter_time.
 * The design follows Proton's wineopenxr (openxr_loader.c, LGPL-2.1+).
 */
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winternl.h>
#include <d3d11_1.h>
#include <d3d11_3.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VK_USE_PLATFORM_WIN32_KHR
#include <vulkan/vulkan.h>
#define XR_USE_PLATFORM_WIN32
#define XR_USE_GRAPHICS_API_D3D11
#define XR_USE_GRAPHICS_API_D3D12
#define XR_USE_GRAPHICS_API_VULKAN
#define XR_USE_GRAPHICS_API_OPENGL
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include <openxr/openxr_loader_negotiation.h>

#include <initguid.h>
#include "dxvk-interop.h"
#include "vkd3d-proton-interop.h"
#include "bridge_abi.h"

/* -- the Unix side ------------------------------------------------------------- */
typedef UINT64 unixlib_handle_t;
static unixlib_handle_t unixlib;
static NTSTATUS (WINAPI *unix_dispatcher)(unixlib_handle_t, unsigned int, void *);
static HMODULE self_module;
static CRITICAL_SECTION lock;
static INIT_ONCE unix_once = INIT_ONCE_STATIC_INIT;
static BOOL unix_ok;

static BOOL CALLBACK unix_init_once(INIT_ONCE *once, void *param, void **context)
{
    typedef NTSTATUS (WINAPI *PFN_NtQueryVirtualMemory)(HANDLE, const void *, ULONG, void *, SIZE_T, SIZE_T *);
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    void **dispatcher = (void **)GetProcAddress(ntdll, "__wine_unix_call_dispatcher");
    PFN_NtQueryVirtualMemory query = (PFN_NtQueryVirtualMemory)GetProcAddress(ntdll, "NtQueryVirtualMemory");
    struct wxr_init init = {WXR_ABI, 0};
    (void)once; (void)param; (void)context;
#ifdef XR32_TEST
    /* test/xr32_test.c: a mock PS5XR that reads the x86-64 structures */
    {
        NTSTATUS WINAPI xr32_test_dispatcher(unixlib_handle_t, unsigned int, void *);
        unix_dispatcher = xr32_test_dispatcher;
        unix_ok = TRUE;
        (void)dispatcher; (void)query; (void)init;
        return TRUE;
    }
#endif
    if (!dispatcher || !query)
        return TRUE;
    /* 1000 = MemoryWineUnixFuncs: the builtin's Unix library, loaded on demand. */
    if (query(GetCurrentProcess(), self_module, 1000, &unixlib, sizeof unixlib, NULL))
        return TRUE;
    unix_dispatcher = *dispatcher;
    if (unix_dispatcher(unixlib, WXR_INIT, &init) == 0 && init.ok)
        unix_ok = TRUE;
    return TRUE;
}

static BOOL unix_ready(void)
{
    InitOnceExecuteOnce(&unix_once, unix_init_once, NULL, NULL);
    return unix_ok;
}

static void ucall(enum wxr_call_id id, void *params)
{
    unix_dispatcher(unixlib, id, params);
}

static void wlog(const char *format, ...) __attribute__((format(printf, 1, 2)));
static void wlog(const char *format, ...)
{
    char text[512];
    struct wxr_log p = {text};
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof text, format, args);
    va_end(args);
    if (unix_ready())
        ucall(WXR_LOG, &p);
}

static UINT64 native_proc(const char *name)
{
    struct wxr_get_proc p = {name, 0};
    if (!unix_ready())
        return 0;
    ucall(WXR_GET_PROC, &p);
    return p.fn;
}

/* -- large textures a size smaller when memory runs low (texfit.h) --------------------- */
static UINT64 texture_limit_fn;   /* PS5XR's xrTextureLimitPS5XR, 0 in an older one */
static void memory_left_poll(void);
static UINT texfit_limit(void)
{
    static volatile LONG64 at;
    static volatile LONG limit;
    const LONG64 now = (LONG64)GetTickCount64();
    if (now - at >= 50)
    {
        struct wxr_call p = {texture_limit_fn, {0}, 0};
        at = now;
        ucall(WXR_CALL, &p);
        limit = (LONG)(UINT32)p.ret;
        /* the census while a game loads, too: Medal of Honor: Above and Beyond 813 ended one frame, then loaded until the
         * memory was gone, 6.4 GB of it the game process's own, and no frame came to ask what that was */
        memory_left_poll();
    }
    return (UINT)limit;
}
#define texfit_log wlog
#include "texfit.h"
#undef texfit_log

/* -- what holds the game process's own memory when the console's runs low (memnote.h; HL:A 744) ------------------- */
#define memnote_log wlog
#include "memnote.h"
#undef memnote_log
static UINT64 memory_left_fn; /* PS5XR's xrMemoryLeftPS5XR, 0 in an older one */
static void memory_left_poll(void)
{
    struct wxr_call p = {memory_left_fn, {0}, 0};
    if (!memory_left_fn) return;
    ucall(WXR_CALL, &p);
    memnote_poll(p.ret);
}

/* -- a game's first faults, before its own handlers see them (faultnote.h; G-Rebels 712) ---------------------------- */
#include "faultnote.h"
static fn_state faults;
static PVOID fault_handler;
static UINT64 address_fn; /* PS5XR's xrAddressPS5XR, 0 in an older one */

static size_t fault_console(ULONG_PTR addr, int kind, char *out, size_t cap)
{
    struct wxr_call p = {address_fn, {(UINT64)addr, (UINT64)(UINT32)kind, (UINT64)(ULONG_PTR)out, (UINT64)cap}, 0};
    if (!address_fn || cap < 2)
        return 0;
    out[0] = 0;
    ucall(WXR_CALL, &p);
    out[cap - 1] = 0;
    return (size_t)p.ret;
}

static LONG CALLBACK fault_note(EXCEPTION_POINTERS *ep)
{
    static char line[3][FN_CAP]; /* one note at a time (faults.busy) */
    const EXCEPTION_RECORD *r = ep->ExceptionRecord;
    LONG number, i;
    if ((r->ExceptionCode != EXCEPTION_ACCESS_VIOLATION && r->ExceptionCode != EXCEPTION_IN_PAGE_ERROR) ||
        r->NumberParameters < 2)
        return EXCEPTION_CONTINUE_SEARCH;
    number = InterlockedIncrement(&faults.faults);
    /* the log is PS5XR's: before it is up (unix_ok is set once, at the first call into it) there is nowhere to write */
    if (!unix_ok || InterlockedCompareExchange(&faults.busy, 1, 0))
        return EXCEPTION_CONTINUE_SEARCH;
    if (fn_due(&faults, (ULONG_PTR)r->ExceptionAddress, (ULONG_PTR)r->ExceptionInformation[1])) {
        if (!address_fn)
            address_fn = native_proc("xrAddressPS5XR");
        fn_text(line, number, r, ep->ContextRecord, fault_console);
        for (i = 0; i < 3; i++) {
            struct wxr_log p = {line[i]};
            ucall(WXR_LOG, &p);
        }
    }
    InterlockedExchange(&faults.busy, 0);
    return EXCEPTION_CONTINUE_SEARCH;
}

#ifdef _WIN64
static XrResult forward(UINT64 fn, UINT64 a, UINT64 b, UINT64 c, UINT64 d, UINT64 e, UINT64 f, UINT64 g, UINT64 h)
{
    struct wxr_call p = {fn, {a, b, c, d, e, f, g, h}, 0};
    ucall(WXR_CALL, &p);
    return (XrResult)(INT32)p.ret;
}
#else
/* -- 32-bit games (WoW64) ----------------------------------------------------------- */
/* PS5XR reads x86-64 structures. Every call to it goes through gen_xr32.py's conversion (xr32.gen.c): the
 * game's 32-bit structures are copied into their 64-bit layout (pointers zero-extended: WoW64 keeps the process
 * below 4 GB), PS5XR is called on those, and what it wrote comes back. One arena per thread holds the copies of
 * one call. */
typedef struct xr32_arena xr32_arena;
struct xr32_arena {
    size_t used;
    unsigned spills;
    BOOL busy;
    void *spill[32];
    char buf[48 * 1024] __attribute__((aligned(16)));
};
static DWORD xr32_tls = TLS_OUT_OF_INDEXES;

static xr32_arena *xr32_arena_get(void)
{
    xr32_arena *a = TlsGetValue(xr32_tls), *nested;
    if (!a && (a = calloc(1, sizeof *a)))
        TlsSetValue(xr32_tls, a);
    if (a && !a->busy) {
        a->busy = 1;
        return a;
    }
    /* a call inside a call (none known): its own arena, freed at put */
    if ((nested = calloc(1, sizeof *nested)))
        nested->busy = 2;
    return nested;
}

static void *xr32_alloc(xr32_arena *a, size_t size)
{
    void *p;
    size = (size + 15) & ~(size_t)15;
    if (a->used + size <= sizeof a->buf) {
        p = a->buf + a->used;
        a->used += size;
        memset(p, 0, size);
        return p;
    }
    p = calloc(1, size);
    if (p && a->spills < ARRAYSIZE(a->spill))
        a->spill[a->spills++] = p;
    return p;
}

static void xr32_arena_put(xr32_arena *a)
{
    BOOL own = a->busy == 2;
    while (a->spills)
        free(a->spill[--a->spills]);
    a->used = 0;
    a->busy = FALSE;
    if (own)
        free(a);
}

static UINT64 xr32_vk_native(UINT64 client)
{
    struct wxr_unwrap u = {1, 0, {client}, {0}};
    if (!client)
        return 0;
    ucall(WXR_UNWRAP, &u);
    return u.native[0];
}

static void xr32_dropped(XrStructureType type)
{
    static XrStructureType told[16];
    static LONG count;
    for (LONG i = 0; i < count && i < 16; i++)
        if (told[i] == type)
            return;
    if (count < 16)
        told[count++] = type;
    wlog("32-bit: a structure of type %d can't be converted for PS5XR, left out", (int)type);
}

static XrResult xr32_native(UINT64 fn, const UINT64 *b)
{
    struct wxr_call p = {fn, {b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7]}, 0};
    if (!fn)
        return XR_ERROR_FUNCTION_UNSUPPORTED;
    ucall(WXR_CALL, &p);
    return (XrResult)(INT32)p.ret;
}

enum { XR32_MAX = 256 };
static UINT64 xr32_fns[XR32_MAX];
static UINT64 xr32_native_proc(unsigned index, const char *name)
{
    if (!xr32_fns[index])
        xr32_fns[index] = native_proc(name);
    return xr32_fns[index];
}

struct XrEventDataBuffer64;
static void xr32_event_out(const struct XrEventDataBuffer64 *e64, XrEventDataBuffer *e32);

#include "xr32.gen.c"
_Static_assert((int)XR32_COMMANDS <= (int)XR32_MAX, "xr32 commands");

/* An event PS5XR wrote in its layout, in the game's; one we can't convert goes as its bare type. */
static void xr32_event_out(const struct XrEventDataBuffer64 *e64, XrEventDataBuffer *e32)
{
    XrStructureType type = e64->type;
    memset(e32, 0, sizeof *e32);
    e32->type = type;
    if (size32_of(type))
        out_any(e64, e32);
    else
        xr32_dropped(type);
}

/* The calls wineopenxr.c makes itself (NATIVE(...)): by the native function, its conversion. */
static XrResult forward(UINT64 fn, UINT64 a, UINT64 b, UINT64 c, UINT64 d, UINT64 e, UINT64 f, UINT64 g, UINT64 h)
{
    const UINT64 v[8] = {a, b, c, d, e, f, g, h};
    for (unsigned i = 0; i < XR32_COMMANDS; i++) {
        if (!xr32_fns[i])
            xr32_fns[i] = native_proc(xr32_commands[i].name);
        if (xr32_fns[i] == fn)
            return xr32_commands[i].conv(fn, v);
    }
    wlog("32-bit: a call to PS5XR with no conversion (%#llx)", (unsigned long long)fn);
    return XR_ERROR_RUNTIME_FAILURE;
}

static PFN_xrVoidFunction xr32_thunk(const char *name)
{
    for (unsigned i = 0; i < XR32_COMMANDS; i++)
        if (!strcmp(xr32_commands[i].name, name))
            return xr32_commands[i].thunk;
    return NULL;
}
#endif

/* A native function by name, looked up once per name. */
#define NATIVE(name) native_##name()
#define DECLARE_NATIVE(name)                                    \
    static UINT64 native_##name(void)                           \
    {                                                           \
        static UINT64 fn;                                       \
        if (!fn) fn = native_proc(#name);                       \
        return fn;                                              \
    }
DECLARE_NATIVE(xrEnumerateInstanceExtensionProperties)
DECLARE_NATIVE(xrCreateInstance)
DECLARE_NATIVE(xrDestroyInstance)
DECLARE_NATIVE(xrGetVulkanGraphicsRequirements2KHR)
DECLARE_NATIVE(xrCreateSession)
DECLARE_NATIVE(xrDestroySession)
DECLARE_NATIVE(xrEnumerateSwapchainFormats)
DECLARE_NATIVE(xrCreateSwapchain)
DECLARE_NATIVE(xrDestroySwapchain)
DECLARE_NATIVE(xrEnumerateSwapchainImages)
DECLARE_NATIVE(xrAcquireSwapchainImage)
DECLARE_NATIVE(xrWaitSwapchainImage)
DECLARE_NATIVE(xrReleaseSwapchainImage)
DECLARE_NATIVE(xrBeginFrame)
DECLARE_NATIVE(xrEndFrame)
DECLARE_NATIVE(xrRequestDisplayRefreshRateFB)

#define P(x) ((UINT64)(ULONG_PTR)(x))   /* a pointer */
/* An OpenXR or Vulkan non-dispatchable handle: 64 bits in a 32-bit program too (XR_DEFINE_HANDLE is a uint64_t
 * there), so it must not pass through ULONG_PTR, which cut PS5XR's handles to 32 bits (xrCreateSession
 * XR_ERROR_HANDLE_INVALID in every 32-bit game, 554 558 562). */
#define H(x) ((UINT64)(x))

#ifdef _WIN64
/* -- generic trampolines --------------------------------------------------------- */
/* A caller passing fewer than eight arguments leaves the rest as whatever is
 * in its frame (Win64 home space and above): read, never used by the callee. */
enum { SLOT_MAX = 384 };
static struct { char name[96]; UINT64 fn; } slots[SLOT_MAX];
static LONG slot_count;

/* tramp_<a><b><c> (a 1..6, b and c 0..7) serves slot (a-1)*64 + b*8 + c. */
#define SLOT_OF(n) ((((n) / 100) - 1) * 64 + (((n) / 10) % 10) * 8 + ((n) % 10))
#define TRAMP(n)                                                                                         \
    static XrResult XRAPI_CALL tramp_##n(UINT64 a, UINT64 b, UINT64 c, UINT64 d, UINT64 e, UINT64 f,     \
                                         UINT64 g, UINT64 h)                                            \
    {                                                                                                    \
        return forward(slots[SLOT_OF(n)].fn, a, b, c, d, e, f, g, h);                                    \
    }
#define T8(n) TRAMP(n##0) TRAMP(n##1) TRAMP(n##2) TRAMP(n##3) TRAMP(n##4) TRAMP(n##5) TRAMP(n##6) TRAMP(n##7)
#define T64(n) T8(n##0) T8(n##1) T8(n##2) T8(n##3) T8(n##4) T8(n##5) T8(n##6) T8(n##7)
T64(1) T64(2) T64(3) T64(4) T64(5) T64(6)
#define R8(n) tramp_##n##0, tramp_##n##1, tramp_##n##2, tramp_##n##3, tramp_##n##4, tramp_##n##5, tramp_##n##6, tramp_##n##7,
#define R64(n) R8(n##0) R8(n##1) R8(n##2) R8(n##3) R8(n##4) R8(n##5) R8(n##6) R8(n##7)
typedef XrResult(XRAPI_PTR *tramp_t)(UINT64, UINT64, UINT64, UINT64, UINT64, UINT64, UINT64, UINT64);
static const tramp_t tramps[SLOT_MAX] = {R64(1) R64(2) R64(3) R64(4) R64(5) R64(6)};

/* One slot per function name: the same name always gets the same trampoline. */
static PFN_xrVoidFunction bind_slot(const char *name, UINT64 fn)
{
    PFN_xrVoidFunction out = NULL;
    EnterCriticalSection(&lock);
    for (LONG i = 0; i < slot_count; i++)
        if (!strcmp(slots[i].name, name)) {
            out = (PFN_xrVoidFunction)tramps[i];
            break;
        }
    if (!out && slot_count < SLOT_MAX && strlen(name) < sizeof slots[0].name) {
        strcpy(slots[slot_count].name, name);
        slots[slot_count].fn = fn;
        out = (PFN_xrVoidFunction)tramps[slot_count];
        slot_count++;
    }
    LeaveCriticalSection(&lock);
    return out;
}
#endif

/* -- state ------------------------------------------------------------------- */
enum { TYPE_OTHER, TYPE_D3D11, TYPE_D3D12, TYPE_VULKAN };
typedef struct {
    PFN_vkCreateCommandPool CreateCommandPool;
    PFN_vkDestroyCommandPool DestroyCommandPool;
    PFN_vkAllocateCommandBuffers AllocateCommandBuffers;
    PFN_vkFreeCommandBuffers FreeCommandBuffers;
    PFN_vkBeginCommandBuffer BeginCommandBuffer;
    PFN_vkEndCommandBuffer EndCommandBuffer;
    PFN_vkCmdPipelineBarrier CmdPipelineBarrier;
    PFN_vkQueueSubmit QueueSubmit;
} vk_funcs;

typedef struct session {
    XrSession handle;
    int type;
    IDXGIVkInteropDevice2 *dxvk;          /* DXVK's IDXGIVkInteropDevice1 */
    ID3D12DXVKInteropDevice *d12;
    ID3D12CommandQueue *d12_queue;
    VkDevice vk_device;                   /* winevulkan client handles (the game's own for Vulkan) */
    VkQueue vk_queue;
    VkCommandPool pool;
    vk_funcs vk;
    HDC gl_dc;                            /* an OpenGL game's: its context, and the D3D11 device it runs on here */
    HGLRC gl_rc;
    ID3D11Device *gl_device;
    ID3D11DeviceContext *gl_ctx;
    struct gl_frame *gl_frame;            /* room for a frame's layers, turned over (gl.h) */
    struct session *next;
} session;

enum { IMAGES_MAX = 8 };
typedef struct swapchain {
    XrSwapchain handle;
    session *s;
    XrSwapchainCreateInfo info;
    BOOL depth;
    uint32_t count;
    VkImage vk[IMAGES_MAX];
    XrSwapchainImageD3D11KHR d3d11[IMAGES_MAX];
    XrSwapchainImageD3D12KHR d3d12[IMAGES_MAX];
    VkImageLayout d3d_layout[IMAGES_MAX];
    VkCommandBuffer cmd_acquire[IMAGES_MAX], cmd_release[IMAGES_MAX];
    BOOL acquired[IMAGES_MAX];
    uint32_t order[IMAGES_MAX], first, held;
    struct gl_chain *gl;                  /* an OpenGL game's textures (gl.h) */
    struct swapchain *next;
} swapchain;

static session *sessions;
static swapchain *swapchains;
/* The Vulkan images of the swapchains destroyed last (under lock): a new swapchain whose images have one of their handles
 * says so in the log (Time Machine VR 752: a black headset after the game's swapchains were made again at a new size) */
enum { GONE_MAX = 24 };
static VkImage gone_images[GONE_MAX];
static unsigned gone_next;
static BOOL ext_d3d11, ext_d3d12, ext_win32_time, ext_vulkan, ext_opengl;
/* Vulkan apps: the instance the game made through us, and the loader entry it gave */
static VkInstance app_vk_instance;
static PFN_vkGetInstanceProcAddr app_vk_gipa;

static session *session_of(XrSession h)
{
    session *s;
    EnterCriticalSection(&lock);
    for (s = sessions; s && s->handle != h; s = s->next);
    LeaveCriticalSection(&lock);
    return s;
}

static swapchain *swapchain_of(XrSwapchain h)
{
    swapchain *c;
    EnterCriticalSection(&lock);
    for (c = swapchains; c && c->handle != h; c = c->next);
    LeaveCriticalSection(&lock);
    return c;
}

#include "gl.h"

/* -- the game's queue -------------------------------------------------------- */
/* PS5XR's calls wait until DXVK (vkd3d-proton) has handed what the game drew to the GPU. The log says once a minute how
 * long a frame waits for that: it is part of what PS5XR sees as the game's own time (VR Kanojo 763: 25 ms a frame "app",
 * and nothing said how much of it was this). */
static struct { volatile LONG64 ticks, worst; LONG64 from; } queue_took;
static LONG64 queue_told_every = 60;
static void queue_lock(session *s, BOOL drain)
{
    LARGE_INTEGER a, b;
    if (!s || !(s->dxvk || s->d12)) return;
    QueryPerformanceCounter(&a);
    if (s->dxvk) {
        if (drain) s->dxvk->lpVtbl->FlushRenderingCommands(s->dxvk);
        s->dxvk->lpVtbl->LockSubmissionQueue(s->dxvk);
    } else
        s->d12->lpVtbl->LockCommandQueue(s->d12, s->d12_queue);
    QueryPerformanceCounter(&b);
    InterlockedExchangeAdd64(&queue_took.ticks, b.QuadPart - a.QuadPart);
    if (b.QuadPart - a.QuadPart > queue_took.worst) /* two threads at once: one of the two stays */
        queue_took.worst = b.QuadPart - a.QuadPart;
}

static void queue_told(const session *s) /* a frame ends */
{
    static LONG frames;
    LARGE_INTEGER now, f;
    if (!s || !(s->dxvk || s->d12)) return;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&f);
    if (!queue_took.from) queue_took.from = now.QuadPart;
    frames++;
    if (now.QuadPart - queue_took.from < queue_told_every * f.QuadPart) return;
    const LONG64 all = InterlockedExchange64(&queue_took.ticks, 0);
    wlog("frame cost: PS5XR waits %.1f ms in each of %ld frames until %s has handed the game's work to the GPU (the longest %.1f)",
         (double)all * 1000.0 / (double)f.QuadPart / frames, frames, s->dxvk ? "DXVK" : "vkd3d-proton",
         (double)queue_took.worst * 1000.0 / (double)f.QuadPart);
    frames = 0, queue_took.worst = 0, queue_took.from = now.QuadPart;
}

static void queue_unlock(session *s)
{
    if (!s) return;
    if (s->dxvk)
        s->dxvk->lpVtbl->ReleaseSubmissionQueue(s->dxvk);
    else if (s->d12)
        s->d12->lpVtbl->UnlockCommandQueue(s->d12, s->d12_queue);
}

/* -- extensions and instance --------------------------------------------------- */
static BOOL hidden_extension(const char *name)
{
    /* Debug utils would call Windows code from the Unix side; timespec is
     * replaced by the Win32 one. Vulkan apps are served on the PE side below. */
    return !strcmp(name, XR_EXT_DEBUG_UTILS_EXTENSION_NAME) ||
           !strcmp(name, "XR_KHR_convert_timespec_time");
}

static const char *const added_extensions[] = {
    XR_KHR_D3D11_ENABLE_EXTENSION_NAME,
    XR_KHR_D3D12_ENABLE_EXTENSION_NAME,
    XR_KHR_OPENGL_ENABLE_EXTENSION_NAME,
    XR_KHR_WIN32_CONVERT_PERFORMANCE_COUNTER_TIME_EXTENSION_NAME,
};

static XrResult XRAPI_CALL w_EnumerateInstanceExtensionProperties(const char *layer, uint32_t cap, uint32_t *count,
                                                                   XrExtensionProperties *props)
{
    uint32_t n = 0, out = 0;
    XrExtensionProperties *native;
    XrResult r;
    if (!count)
        return XR_ERROR_VALIDATION_FAILURE;
    if (layer)
        return XR_ERROR_API_LAYER_NOT_PRESENT;
    if (!unix_ready())
        return XR_ERROR_RUNTIME_UNAVAILABLE;
    r = forward(NATIVE(xrEnumerateInstanceExtensionProperties), 0, 0, P(&n), 0, 0, 0, 0, 0);
    if (XR_FAILED(r))
        return r;
    native = calloc(n ? n : 1, sizeof *native);
    for (uint32_t i = 0; i < n; i++)
        native[i].type = XR_TYPE_EXTENSION_PROPERTIES;
    r = forward(NATIVE(xrEnumerateInstanceExtensionProperties), 0, n, P(&n), P(native), 0, 0, 0, 0);
    if (XR_FAILED(r)) {
        free(native);
        return r;
    }
    for (uint32_t i = 0; i < n + ARRAYSIZE(added_extensions); i++) {
        XrExtensionProperties e = {XR_TYPE_EXTENSION_PROPERTIES};
        if (i < n) {
            if (hidden_extension(native[i].extensionName))
                continue;
            e = native[i];
        } else {
            strcpy(e.extensionName, added_extensions[i - n]);
            e.extensionVersion = 1;
        }
        if (cap) {
            if (out >= cap) {
                free(native);
                *count = n + ARRAYSIZE(added_extensions);
                return XR_ERROR_SIZE_INSUFFICIENT;
            }
            e.type = props[out].type;
            e.next = props[out].next;
            props[out] = e;
        }
        out++;
    }
    free(native);
    *count = out;
    return XR_SUCCESS;
}

static XrResult XRAPI_CALL w_EnumerateApiLayerProperties(uint32_t cap, uint32_t *count, XrApiLayerProperties *props)
{
    (void)cap; (void)props;
    if (!count)
        return XR_ERROR_VALIDATION_FAILURE;
    *count = 0;
    return XR_SUCCESS;
}

/* Win32 performance counter <-> XrTime: one PS5XR clock reading between two
 * counter readings, refreshed when older than a second. */
static LONG64 qpc_freq, qpc_ref;
static XrTime xr_ref;
static ULONGLONG ref_tick;

static void time_calibrate(void)
{
    LARGE_INTEGER a, b;
    struct wxr_now now = {0};
    if (GetTickCount64() - ref_tick < 1000 && qpc_freq)
        return;
    QueryPerformanceFrequency(&a);
    qpc_freq = a.QuadPart;
    QueryPerformanceCounter(&a);
    ucall(WXR_NOW, &now);
    QueryPerformanceCounter(&b);
    qpc_ref = a.QuadPart + (b.QuadPart - a.QuadPart) / 2;
    xr_ref = now.time;
    ref_tick = GetTickCount64();
}

static XrResult XRAPI_CALL w_ConvertWin32PerformanceCounterToTimeKHR(XrInstance instance, const LARGE_INTEGER *counter,
                                                                     XrTime *time)
{
    (void)instance;
    if (!counter || !time)
        return XR_ERROR_VALIDATION_FAILURE;
    EnterCriticalSection(&lock);
    time_calibrate();
    *time = xr_ref + (XrTime)((double)(counter->QuadPart - qpc_ref) * 1e9 / (double)qpc_freq);
    LeaveCriticalSection(&lock);
    return *time > 0 ? XR_SUCCESS : XR_ERROR_TIME_INVALID;
}

static XrResult XRAPI_CALL w_ConvertTimeToWin32PerformanceCounterKHR(XrInstance instance, XrTime time,
                                                                     LARGE_INTEGER *counter)
{
    (void)instance;
    if (!counter)
        return XR_ERROR_VALIDATION_FAILURE;
    if (time <= 0)
        return XR_ERROR_TIME_INVALID;
    EnterCriticalSection(&lock);
    time_calibrate();
    counter->QuadPart = qpc_ref + (LONG64)((double)(time - xr_ref) * (double)qpc_freq / 1e9);
    LeaveCriticalSection(&lock);
    return XR_SUCCESS;
}

static XrInstance made_instance; /* the one instance PS5XR has */

static XrResult XRAPI_CALL w_DestroyInstance(XrInstance instance)
{
    const XrResult r = forward(NATIVE(xrDestroyInstance), H(instance), 0, 0, 0, 0, 0, 0, 0);
    if (XR_SUCCEEDED(r) && instance == made_instance)
        made_instance = XR_NULL_HANDLE;
    return r;
}

/* What an instance turned on, kept while it lives: a second one that's refused (UEVR's in a game with VR of its own, EXD
 * 660) must not change what the first one's sessions are made of. */
struct app_choice {
    BOOL d3d11, d3d12, win32_time, vulkan, opengl;
    VkInstance vk;
    PFN_vkGetInstanceProcAddr gipa;
};
static struct app_choice app_choice_now(void)
{
    const struct app_choice c = {ext_d3d11, ext_d3d12, ext_win32_time, ext_vulkan, ext_opengl, app_vk_instance, app_vk_gipa};
    return c;
}
static void app_choice_back(const struct app_choice *c)
{
    ext_d3d11 = c->d3d11, ext_d3d12 = c->d3d12, ext_win32_time = c->win32_time, ext_vulkan = c->vulkan, ext_opengl = c->opengl;
    app_vk_instance = c->vk;
    app_vk_gipa = c->gipa;
}

static XrResult XRAPI_CALL w_CreateInstance(const XrInstanceCreateInfo *info, XrInstance *instance)
{
    const struct app_choice before = app_choice_now();
    XrInstanceCreateInfo ours;
    const char **names;
    uint32_t n = 0;
    BOOL d3d = FALSE;
    XrResult r;
    if (!info || !instance)
        return XR_ERROR_VALIDATION_FAILURE;
    if (!unix_ready())
        return XR_ERROR_RUNTIME_UNAVAILABLE;
    names = calloc(info->enabledExtensionCount + 1, sizeof *names);
    ext_d3d11 = ext_d3d12 = ext_win32_time = ext_vulkan = ext_opengl = FALSE;
    app_vk_instance = VK_NULL_HANDLE;
    app_vk_gipa = NULL;
    for (uint32_t i = 0; i < info->enabledExtensionCount; i++) {
        const char *e = info->enabledExtensionNames[i];
        if (!strcmp(e, XR_KHR_D3D11_ENABLE_EXTENSION_NAME)) { ext_d3d11 = d3d = TRUE; continue; }
        if (!strcmp(e, XR_KHR_D3D12_ENABLE_EXTENSION_NAME)) { ext_d3d12 = d3d = TRUE; continue; }
        if (!strcmp(e, XR_KHR_OPENGL_ENABLE_EXTENSION_NAME)) { ext_opengl = d3d = TRUE; continue; }
        if (!strcmp(e, XR_KHR_WIN32_CONVERT_PERFORMANCE_COUNTER_TIME_EXTENSION_NAME)) { ext_win32_time = TRUE; continue; }
        if (!strcmp(e, XR_KHR_VULKAN_ENABLE_EXTENSION_NAME) || !strcmp(e, XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME)) {
            if (!ext_vulkan) names[n++] = XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME;
            ext_vulkan = TRUE;
            continue;
        }
        if (hidden_extension(e)) {
            free(names);
            app_choice_back(&before);
            return XR_ERROR_EXTENSION_NOT_PRESENT;
        }
        names[n++] = e;
    }
    if (d3d && !ext_vulkan)
        names[n++] = XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME;
    ours = *info;
    ours.next = NULL; /* a chained debug messenger would call Windows code from PS5XR */
    ours.enabledExtensionNames = names;
    ours.enabledExtensionCount = n;
    ours.enabledApiLayerCount = 0;
    ours.enabledApiLayerNames = NULL;
    r = forward(NATIVE(xrCreateInstance), P(&ours), P(instance), 0, 0, 0, 0, 0, 0);
    /* UEVR in an Unreal game whose OpenXR plugin only made an instance (it asks which GPU the headset is on) and draws no
     * VR: the plugin's goes, as UEVR's own "Nullify VR Plugins" has it on a PC. Its handle is refused from then on. */
    if (r == XR_ERROR_LIMIT_REACHED && made_instance && !sessions && !strncmp(info->applicationInfo.applicationName, "UEVR_", 5)) {
        const XrResult gone = w_DestroyInstance(made_instance);
        wlog("xrCreateInstance '%s': the game's own instance has no session, it makes room -> %d", info->applicationInfo.applicationName, gone);
        if (XR_SUCCEEDED(gone))
            r = forward(NATIVE(xrCreateInstance), P(&ours), P(instance), 0, 0, 0, 0, 0, 0);
    }
    free(names);
    wlog("xrCreateInstance '%s' d3d11 %d d3d12 %d vulkan %d opengl %d win32time %d -> %d", info->applicationInfo.applicationName,
         ext_d3d11, ext_d3d12, ext_vulkan, ext_opengl, ext_win32_time, r);
    if (XR_SUCCEEDED(r)) {
        made_instance = *instance;
        EnterCriticalSection(&lock);
        ref_tick = 0;
        time_calibrate();
        LeaveCriticalSection(&lock);
    } else {
        app_choice_back(&before);
    }
    return r;
}

/* -- D3D requirements ---------------------------------------------------------- */
static XrResult adapter_luid(LUID *luid)
{
    IDXGIFactory1 *factory;
    IDXGIAdapter1 *adapter;
    DXGI_ADAPTER_DESC1 desc;
    if (FAILED(CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&factory)))
        return XR_ERROR_RUNTIME_FAILURE;
    if (FAILED(IDXGIFactory1_EnumAdapters1(factory, 0, &adapter))) {
        IDXGIFactory1_Release(factory);
        return XR_ERROR_RUNTIME_FAILURE;
    }
    IDXGIAdapter1_GetDesc1(adapter, &desc);
    *luid = desc.AdapterLuid;
    IDXGIAdapter1_Release(adapter);
    IDXGIFactory1_Release(factory);
    return XR_SUCCESS;
}

static void native_requirements(XrInstance instance, XrSystemId system)
{
    XrGraphicsRequirementsVulkan2KHR req = {XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN2_KHR};
    forward(NATIVE(xrGetVulkanGraphicsRequirements2KHR), H(instance), system, P(&req), 0, 0, 0, 0, 0);
}

static XrResult XRAPI_CALL w_GetD3D11GraphicsRequirementsKHR(XrInstance instance, XrSystemId system,
                                                             XrGraphicsRequirementsD3D11KHR *req)
{
    if (!req)
        return XR_ERROR_VALIDATION_FAILURE;
    native_requirements(instance, system);
    req->minFeatureLevel = D3D_FEATURE_LEVEL_11_0;
    return adapter_luid(&req->adapterLuid);
}

static XrResult XRAPI_CALL w_GetD3D12GraphicsRequirementsKHR(XrInstance instance, XrSystemId system,
                                                             XrGraphicsRequirementsD3D12KHR *req)
{
    if (!req)
        return XR_ERROR_VALIDATION_FAILURE;
    native_requirements(instance, system);
    req->minFeatureLevel = D3D_FEATURE_LEVEL_11_0;
    return adapter_luid(&req->adapterLuid);
}

/* what gl.h reads the pictures back with is OpenGL 3.0 */
static XrResult XRAPI_CALL w_GetOpenGLGraphicsRequirementsKHR(XrInstance instance, XrSystemId system,
                                                              XrGraphicsRequirementsOpenGLKHR *req)
{
    if (!req)
        return XR_ERROR_VALIDATION_FAILURE;
    native_requirements(instance, system);
    req->minApiVersionSupported = XR_MAKE_VERSION(3, 0, 0);
    req->maxApiVersionSupported = XR_MAKE_VERSION(4, 6, 0);
    return XR_SUCCESS;
}

/* -- Vulkan apps (XR_KHR_vulkan_enable, enable2) --------------------------------------
 * The game's instance and device are winevulkan's, made here on the PE side with the
 * game's own loader entry: PS5XR asks for no extensions of its own (it serves the D3D
 * games on the device DXVK made), so nothing is added to the game's create infos.
 * xrCreateSession unwraps the handles for PS5XR, as it does for DXVK's. */
static PFN_vkGetInstanceProcAddr vk_gipa(PFN_vkGetInstanceProcAddr given)
{
    HMODULE vulkan;
    if (given) return given;
    if (app_vk_gipa) return app_vk_gipa;
    vulkan = LoadLibraryA("vulkan-1.dll");
    return vulkan ? (PFN_vkGetInstanceProcAddr)GetProcAddress(vulkan, "vkGetInstanceProcAddr") : NULL;
}

static XrResult XRAPI_CALL w_GetVulkanGraphicsRequirements2KHR(XrInstance instance, XrSystemId system,
                                                               XrGraphicsRequirementsVulkan2KHR *req)
{
    XrGraphicsRequirementsVulkan2KHR native = {XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN2_KHR};
    XrResult r;
    if (!req)
        return XR_ERROR_VALIDATION_FAILURE;
    r = forward(NATIVE(xrGetVulkanGraphicsRequirements2KHR), H(instance), system, P(&native), 0, 0, 0, 0, 0);
    if (XR_SUCCEEDED(r)) {
        req->minApiVersionSupported = native.minApiVersionSupported;
        req->maxApiVersionSupported = native.maxApiVersionSupported;
    }
    return r;
}

/* enable's struct has enable2's layout under another type value */
static XrResult XRAPI_CALL w_GetVulkanGraphicsRequirementsKHR(XrInstance instance, XrSystemId system,
                                                              XrGraphicsRequirementsVulkanKHR *req)
{
    return w_GetVulkanGraphicsRequirements2KHR(instance, system, (XrGraphicsRequirementsVulkan2KHR *)req);
}

static XrResult empty_extension_list(uint32_t cap, uint32_t *count, char *buffer)
{
    if (!count)
        return XR_ERROR_VALIDATION_FAILURE;
    *count = 1;
    if (cap && buffer)
        buffer[0] = 0;
    return XR_SUCCESS;
}

static XrResult XRAPI_CALL w_GetVulkanInstanceExtensionsKHR(XrInstance instance, XrSystemId system, uint32_t cap,
                                                            uint32_t *count, char *buffer)
{
    (void)instance; (void)system;
    return empty_extension_list(cap, count, buffer);
}

static XrResult XRAPI_CALL w_GetVulkanDeviceExtensionsKHR(XrInstance instance, XrSystemId system, uint32_t cap,
                                                          uint32_t *count, char *buffer)
{
    (void)instance; (void)system;
    return empty_extension_list(cap, count, buffer);
}

static XrResult XRAPI_CALL w_CreateVulkanInstanceKHR(XrInstance instance, const XrVulkanInstanceCreateInfoKHR *info,
                                                     VkInstance *out, VkResult *vkr)
{
    PFN_vkGetInstanceProcAddr gipa;
    PFN_vkCreateInstance create;
    (void)instance;
    if (!info || !out || !vkr || !info->vulkanCreateInfo)
        return XR_ERROR_VALIDATION_FAILURE;
    if (!(gipa = vk_gipa(info->pfnGetInstanceProcAddr)) ||
        !(create = (PFN_vkCreateInstance)gipa(VK_NULL_HANDLE, "vkCreateInstance")))
        return XR_ERROR_RUNTIME_FAILURE;
    *vkr = create(info->vulkanCreateInfo, info->vulkanAllocator, out);
    if (*vkr == VK_SUCCESS) {
        app_vk_instance = *out;
        app_vk_gipa = gipa;
    }
    wlog("xrCreateVulkanInstanceKHR: %u extensions -> %d", info->vulkanCreateInfo->enabledExtensionCount, (int)*vkr);
    return XR_SUCCESS;
}

static XrResult XRAPI_CALL w_GetVulkanGraphicsDevice2KHR(XrInstance instance, const XrVulkanGraphicsDeviceGetInfoKHR *info,
                                                         VkPhysicalDevice *dev)
{
    PFN_vkGetInstanceProcAddr gipa = vk_gipa(NULL);
    PFN_vkEnumeratePhysicalDevices enumerate;
    uint32_t n = 1;
    (void)instance;
    if (!info || !dev)
        return XR_ERROR_VALIDATION_FAILURE;
    *dev = VK_NULL_HANDLE;
    app_vk_instance = info->vulkanInstance;
    /* the PS5 has one GPU, and PS5XR takes the first device too */
    enumerate = gipa ? (PFN_vkEnumeratePhysicalDevices)gipa(info->vulkanInstance, "vkEnumeratePhysicalDevices") : NULL;
    if (!enumerate || enumerate(info->vulkanInstance, &n, dev) < 0 || !n)
        return XR_ERROR_RUNTIME_FAILURE;
    return XR_SUCCESS;
}

static XrResult XRAPI_CALL w_GetVulkanGraphicsDeviceKHR(XrInstance instance, XrSystemId system, VkInstance vk_instance,
                                                        VkPhysicalDevice *dev)
{
    XrVulkanGraphicsDeviceGetInfoKHR info = {XR_TYPE_VULKAN_GRAPHICS_DEVICE_GET_INFO_KHR};
    info.systemId = system;
    info.vulkanInstance = vk_instance;
    return w_GetVulkanGraphicsDevice2KHR(instance, &info, dev);
}

/* A device the GPU refused: which of the extensions asked for it doesn't offer, and for a missing feature the
 * structures asked with. Gorilla Tag (/gvr 704) got VK_ERROR_EXTENSION_NOT_PRESENT for Unity's device (38 extensions,
 * through Venture), Unity said "Your device does not match the hardware requirements" and quit; no line said which. */
static void log_refused_device(PFN_vkGetInstanceProcAddr gipa, VkPhysicalDevice dev, const VkDeviceCreateInfo *ci, VkResult r)
{
    PFN_vkEnumerateDeviceExtensionProperties list =
        (PFN_vkEnumerateDeviceExtensionProperties)gipa(app_vk_instance, "vkEnumerateDeviceExtensionProperties");
    VkExtensionProperties *have = NULL;
    uint32_t n = 0, i, j, missing = 0;
    char line[440];
    int at = 0;

    if (!list || list(dev, NULL, &n, NULL) < 0 || !n ||
        !(have = HeapAlloc(GetProcessHeap(), 0, n * sizeof *have)) || list(dev, NULL, &n, have) < 0) {
        wlog("xrCreateVulkanDeviceKHR: the GPU's extension list couldn't be read (%u)", n);
        n = 0;
    }
    for (i = 0; n && i < ci->enabledExtensionCount; i++) {
        const char *want = ci->ppEnabledExtensionNames[i];
        for (j = 0; j < n && strcmp(have[j].extensionName, want); j++) {}
        if (j < n || !want)
            continue;
        if (at && (size_t)at + strlen(want) + 2 >= sizeof line - 48) {
            wlog("xrCreateVulkanDeviceKHR: the GPU doesn't offer %s", line);
            at = 0;
        }
        at += snprintf(line + at, sizeof line - at, "%s%s", at ? ", " : "", want);
        missing++;
    }
    if (missing)
        wlog("xrCreateVulkanDeviceKHR: the GPU doesn't offer %s (%u of the %u asked for; it offers %u)", line, missing,
             ci->enabledExtensionCount, n);
    else if (n)
        wlog("xrCreateVulkanDeviceKHR: the GPU offers all %u extensions asked for (of its %u)", ci->enabledExtensionCount, n);
    if (r == VK_ERROR_FEATURE_NOT_PRESENT) {
        const VkBaseInStructure *s;
        at = snprintf(line, sizeof line, "%s", ci->pEnabledFeatures ? " VkPhysicalDeviceFeatures" : "");
        for (s = ci->pNext; s && at < (int)sizeof line - 16; s = s->pNext)
            at += snprintf(line + at, sizeof line - at, " %u", (unsigned)s->sType);
        wlog("xrCreateVulkanDeviceKHR: a feature is missing; asked with%s", at ? line : " nothing");
    }
    HeapFree(GetProcessHeap(), 0, have);
}

static XrResult XRAPI_CALL w_CreateVulkanDeviceKHR(XrInstance instance, const XrVulkanDeviceCreateInfoKHR *info,
                                                   VkDevice *out, VkResult *vkr)
{
    PFN_vkGetInstanceProcAddr gipa;
    PFN_vkCreateDevice create;
    (void)instance;
    if (!info || !out || !vkr || !info->vulkanCreateInfo)
        return XR_ERROR_VALIDATION_FAILURE;
    /* vkCreateDevice is an instance-level command: look it up on the instance */
    if (!(gipa = vk_gipa(info->pfnGetInstanceProcAddr)) ||
        !(create = (PFN_vkCreateDevice)gipa(app_vk_instance, "vkCreateDevice")))
        return XR_ERROR_RUNTIME_FAILURE;
    *vkr = create(info->vulkanPhysicalDevice, info->vulkanCreateInfo, info->vulkanAllocator, out);
    wlog("xrCreateVulkanDeviceKHR: %u extensions -> %d", info->vulkanCreateInfo->enabledExtensionCount, (int)*vkr);
    if (*vkr < 0)
        log_refused_device(gipa, info->vulkanPhysicalDevice, info->vulkanCreateInfo, *vkr);
    return XR_SUCCESS;
}

/* -- sessions ------------------------------------------------------------------ */
static BOOL load_vk(session *s)
{
    HMODULE vulkan = LoadLibraryA("vulkan-1.dll");
    PFN_vkGetDeviceProcAddr gdpa = vulkan ? (PFN_vkGetDeviceProcAddr)GetProcAddress(vulkan, "vkGetDeviceProcAddr") : NULL;
    if (!gdpa)
        return FALSE;
#define L(x) s->vk.x = (PFN_vk##x)gdpa(s->vk_device, "vk" #x)
    L(CreateCommandPool); L(DestroyCommandPool); L(AllocateCommandBuffers); L(FreeCommandBuffers);
    L(BeginCommandBuffer); L(EndCommandBuffer); L(CmdPipelineBarrier); L(QueueSubmit);
#undef L
    return s->vk.QueueSubmit && s->vk.CmdPipelineBarrier;
}

static void session_free(session *s)
{
    if (s->pool && s->vk.DestroyCommandPool)
        s->vk.DestroyCommandPool(s->vk_device, s->pool, NULL);
    if (s->dxvk) s->dxvk->lpVtbl->Release(s->dxvk);
    if (s->d12) s->d12->lpVtbl->Release(s->d12);
    if (s->d12_queue) ID3D12CommandQueue_Release(s->d12_queue);
    if (s->gl_ctx) ID3D11DeviceContext_Release(s->gl_ctx);
    if (s->gl_device) ID3D11Device_Release(s->gl_device);
    free(s->gl_frame);
    free(s);
}

/* The D3D11 device an OpenGL game's session runs on (gl.h): DXVK's, as the prefix has it. */
static BOOL gl_session(session *s, const XrGraphicsBindingOpenGLWin32KHR *b)
{
    typedef HRESULT (WINAPI *create_t)(IDXGIAdapter *, D3D_DRIVER_TYPE, HMODULE, UINT, const D3D_FEATURE_LEVEL *, UINT, UINT,
                                       ID3D11Device **, D3D_FEATURE_LEVEL *, ID3D11DeviceContext **);
    HMODULE d3d11 = LoadLibraryA("d3d11.dll");
    create_t create = d3d11 ? (create_t)GetProcAddress(d3d11, "D3D11CreateDevice") : NULL;
    gl_scope g;
    HRESULT hr;
    if (!b->hDC || !b->hGLRC || !gl_load_core() || !gl_enter(b->hDC, b->hGLRC, &g)) {
        wlog("xrCreateSession OpenGL: the game's context can't be used (dc %p, context %p)", b->hDC, b->hGLRC);
        return FALSE;
    }
    if (!gl_load_three()) {
        gl_leave(&g);
        return FALSE;
    }
    gl_leave(&g);
    hr = create ? create(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &s->gl_device, NULL, &s->gl_ctx) : E_FAIL;
    if (FAILED(hr)) {
        wlog("xrCreateSession OpenGL: no D3D11 device to run on (%#lx)", (unsigned long)hr);
        return FALSE;
    }
    s->gl_dc = b->hDC, s->gl_rc = b->hGLRC;
    return (s->gl_frame = calloc(1, sizeof *s->gl_frame)) != NULL;
}

static XrResult XRAPI_CALL w_CreateSession(XrInstance instance, const XrSessionCreateInfo *info, XrSession *out)
{
    XrSessionCreateInfo ours;
    XrGraphicsBindingVulkanKHR binding = {XR_TYPE_GRAPHICS_BINDING_VULKAN_KHR};
    VkInstance vk_instance = VK_NULL_HANDLE;
    VkPhysicalDevice vk_physical = VK_NULL_HANDLE;
    struct wxr_unwrap unwrap = {0};
    struct wxr_vk_loader loader = {0};
    session *s;
    XrResult r;
    if (!info || !out)
        return XR_ERROR_VALIDATION_FAILURE;
    if (!memory_left_fn)
        memory_left_fn = native_proc("xrMemoryLeftPS5XR");
    s = calloc(1, sizeof *s);
    for (const XrBaseInStructure *n = info->next; n; n = n->next) {
        if (n->type == XR_TYPE_GRAPHICS_BINDING_D3D11_KHR || n->type == XR_TYPE_GRAPHICS_BINDING_OPENGL_WIN32_KHR) {
            const XrGraphicsBindingD3D11KHR *b = (const void *)n;
            XrGraphicsBindingD3D11KHR own = {XR_TYPE_GRAPHICS_BINDING_D3D11_KHR};
            if (n->type == XR_TYPE_GRAPHICS_BINDING_OPENGL_WIN32_KHR) {
                if (!gl_session(s, (const void *)n)) {
                    session_free(s);
                    return XR_ERROR_GRAPHICS_DEVICE_INVALID;
                }
                own.device = s->gl_device;
                b = &own;
            }
            if (FAILED(ID3D11Device_QueryInterface(b->device, &IID_IDXGIVkInteropDevice2, (void **)&s->dxvk))) {
                wlog("xrCreateSession: the D3D11 device is not DXVK's");
                session_free(s);
                return XR_ERROR_GRAPHICS_DEVICE_INVALID;
            }
            s->type = TYPE_D3D11;
            if (!s->gl_device && !texture_limit_fn && (texture_limit_fn = native_proc("xrTextureLimitPS5XR")))
                texfit_install(b->device);
            s->dxvk->lpVtbl->GetVulkanHandles(s->dxvk, &vk_instance, &vk_physical, &s->vk_device);
            s->dxvk->lpVtbl->GetSubmissionQueue2(s->dxvk, &s->vk_queue, &binding.queueIndex,
                                                 &binding.queueFamilyIndex);
        } else if (n->type == XR_TYPE_GRAPHICS_BINDING_D3D12_KHR) {
            const XrGraphicsBindingD3D12KHR *b = (const void *)n;
            ID3D12DeviceExt1 *ext;
            UINT32 flags = 0;
            if (FAILED(ID3D12Device_QueryInterface(b->device, &IID_ID3D12DXVKInteropDevice, (void **)&s->d12)) ||
                FAILED(ID3D12Device_QueryInterface(b->device, &IID_ID3D12DeviceExt1, (void **)&ext))) {
                wlog("xrCreateSession: the D3D12 device is not vkd3d-proton's");
                if (s->d12) s->d12->lpVtbl->Release(s->d12);
                free(s);
                return XR_ERROR_GRAPHICS_DEVICE_INVALID;
            }
            s->type = TYPE_D3D12;
            s->d12_queue = b->queue;
            ID3D12CommandQueue_AddRef(b->queue);
            s->d12->lpVtbl->GetVulkanHandles(s->d12, &vk_instance, &vk_physical, &s->vk_device);
            ext->lpVtbl->GetVulkanQueueInfoEx(ext, b->queue, &s->vk_queue, &binding.queueIndex, &flags,
                                              &binding.queueFamilyIndex);
            ext->lpVtbl->Release(ext);
        } else if (n->type == XR_TYPE_GRAPHICS_BINDING_VULKAN_KHR) {
            const XrGraphicsBindingVulkanKHR *b = (const void *)n;
            s->type = TYPE_VULKAN;
            vk_instance = b->instance;
            vk_physical = b->physicalDevice;
            s->vk_device = b->device;
            binding.queueFamilyIndex = b->queueFamilyIndex;
            binding.queueIndex = b->queueIndex;
        }
    }
    if (s->type == TYPE_OTHER) {
        free(s);
        wlog("xrCreateSession: no D3D11, D3D12, Vulkan or OpenGL binding (headless sessions are not supported)");
        return XR_ERROR_GRAPHICS_DEVICE_INVALID;
    }
    if (!load_vk(s)) {
        session_free(s);
        return XR_ERROR_RUNTIME_FAILURE;
    }
    if (s->type == TYPE_D3D12) {
        VkCommandPoolCreateInfo pool = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pool.queueFamilyIndex = binding.queueFamilyIndex;
        if (s->vk.CreateCommandPool(s->vk_device, &pool, NULL, &s->pool) != VK_SUCCESS) {
            session_free(s);
            return XR_ERROR_RUNTIME_FAILURE;
        }
    }
    unwrap.count = 3;
    unwrap.handle[0] = P(vk_instance);
    unwrap.handle[1] = P(vk_physical);
    unwrap.handle[2] = P(s->vk_device);
    ucall(WXR_UNWRAP, &unwrap);
    binding.instance = (VkInstance)(ULONG_PTR)unwrap.native[0];
    binding.physicalDevice = (VkPhysicalDevice)(ULONG_PTR)unwrap.native[1];
    binding.device = (VkDevice)(ULONG_PTR)unwrap.native[2];
    loader.instance = H(instance);
    ucall(WXR_VK_LOADER, &loader);
    wlog("xrCreateSession %s: vk instance %p->%p physical %p->%p device %p->%p queue family %u index %u loader %u",
         s->type == TYPE_D3D12 ? "D3D12" : s->type == TYPE_VULKAN ? "Vulkan" : s->gl_device ? "OpenGL on D3D11" : "D3D11", vk_instance, binding.instance, vk_physical,
         binding.physicalDevice, s->vk_device, binding.device, binding.queueFamilyIndex, binding.queueIndex,
         loader.ok);
    if (!loader.ok || !binding.instance || !binding.device) {
        session_free(s);
        return XR_ERROR_RUNTIME_FAILURE;
    }
#ifndef _WIN64
    /* 32-bit: a host handle doesn't fit the binding's pointers; the conversion unwraps the client ones again */
    binding.instance = vk_instance;
    binding.physicalDevice = vk_physical;
    binding.device = s->vk_device;
#endif
    ours = *info;
    ours.next = &binding;
    queue_lock(s, TRUE);
    r = forward(NATIVE(xrCreateSession), H(instance), P(&ours), P(out), 0, 0, 0, 0, 0);
    queue_unlock(s);
    wlog("xrCreateSession -> %d", r);
    if (XR_FAILED(r)) {
        session_free(s);
        return r;
    }
    s->handle = *out;
    EnterCriticalSection(&lock);
    s->next = sessions;
    sessions = s;
    LeaveCriticalSection(&lock);
    return r;
}

static XrResult XRAPI_CALL w_DestroySession(XrSession h)
{
    session *s = session_of(h), **link;
    XrResult r;
    queue_lock(s, TRUE);
    r = forward(NATIVE(xrDestroySession), H(h), 0, 0, 0, 0, 0, 0, 0);
    queue_unlock(s);
    if (s) {
        EnterCriticalSection(&lock);
        for (link = &sessions; *link; link = &(*link)->next)
            if (*link == s) {
                *link = s->next;
                break;
            }
        LeaveCriticalSection(&lock);
        session_free(s);
    }
    return r;
}

/* -- formats --------------------------------------------------------------------- */
#include "formats.h"

static XrResult XRAPI_CALL w_EnumerateSwapchainFormats(XrSession h, uint32_t cap, uint32_t *count, int64_t *out)
{
    session *s = session_of(h);
    uint32_t n = 0, o = 0;
    int64_t *native;
    XrResult r;
    if (!count)
        return XR_ERROR_VALIDATION_FAILURE;
    r = forward(NATIVE(xrEnumerateSwapchainFormats), H(h), 0, P(&n), 0, 0, 0, 0, 0);
    if (XR_FAILED(r))
        return r;
    native = calloc(n ? n : 1, sizeof *native);
    r = forward(NATIVE(xrEnumerateSwapchainFormats), H(h), n, P(&n), P(native), 0, 0, 0, 0);
    if (XR_SUCCEEDED(r) && s && s->type == TYPE_VULKAN)
        for (uint32_t i = 0; i < n; i++) {
            if (cap && o < cap) out[o] = native[i];
            else if (cap) r = XR_ERROR_SIZE_INSUFFICIENT;
            o++;
        }
    else if (XR_SUCCEEDED(r))
        for (uint32_t i = 0; i < n; i++)
            for (size_t f = 0; f < ARRAYSIZE(formats); f++)
                if (formats[f].vk == native[i]) {
                    int64_t give = formats[f].dxgi;
                    if (s && s->gl_device) { /* the OpenGL format that is read back as this one */
                        size_t g = 0;
                        while (g < ARRAYSIZE(gl_formats) && gl_formats[g].dxgi != formats[f].dxgi) g++;
                        if (g == ARRAYSIZE(gl_formats)) continue;
                        give = gl_formats[g].gl;
                    }
                    if (cap && o < cap) out[o] = give;
                    else if (cap) r = XR_ERROR_SIZE_INSUFFICIENT;
                    o++;
                }
    free(native);
    *count = o;
    return r;
}

/* -- swapchains ------------------------------------------------------------------- */
static XrResult XRAPI_CALL w_CreateSwapchain(XrSession h, const XrSwapchainCreateInfo *info, XrSwapchain *out)
{
    session *s = session_of(h);
    swapchain *c;
    XrSwapchainCreateInfo ours, dx;
    XrResult r;
    size_t f;
    int gl = -1;
    if (!s || !info || !out)
        return XR_ERROR_HANDLE_INVALID;
    if (s->gl_device) { /* the D3D11 swapchain behind an OpenGL game's textures */
        if ((gl = gl_format_of(info->format)) < 0)
            return XR_ERROR_SWAPCHAIN_FORMAT_UNSUPPORTED;
        if (info->sampleCount > 1 || info->faceCount != 1)
            return XR_ERROR_FEATURE_UNSUPPORTED;
        dx = *info;
        dx.format = gl_formats[gl].dxgi;
        dx.usageFlags |= XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
        info = &dx;
    }
    ours = *info;
    if (s->type == TYPE_VULKAN) {
        /* the game's VkFormat and usage go to PS5XR as they are */
        c = calloc(1, sizeof *c);
        c->s = s;
        c->info = *info;
    } else {
        for (f = 0; f < ARRAYSIZE(formats) && formats[f].dxgi != (DXGI_FORMAT)info->format; f++);
        if (f == ARRAYSIZE(formats))
            return XR_ERROR_SWAPCHAIN_FORMAT_UNSUPPORTED;
        c = calloc(1, sizeof *c);
        c->s = s;
        c->info = *info;
        c->depth = formats[f].depth;
        ours.format = formats[f].vk;
        ours.usageFlags |= XR_SWAPCHAIN_USAGE_MUTABLE_FORMAT_BIT;
    }
    if (gl >= 0 && (c->gl = calloc(1, sizeof *c->gl)))
        c->gl->format = gl;
    queue_lock(s, FALSE); /* PS5XR records the images' first layout on the queue */
    r = forward(NATIVE(xrCreateSwapchain), H(h), P(&ours), P(out), 0, 0, 0, 0, 0);
    queue_unlock(s);
    wlog("xrCreateSwapchain %ux%u x%u fmt %d samples %u mips %u usage %#llx -> %d", info->width, info->height,
         info->arraySize, (int)info->format, info->sampleCount, info->mipCount,
         (unsigned long long)info->usageFlags, r);
    if (XR_FAILED(r)) {
        free(c->gl);
        free(c);
        return r;
    }
    c->handle = *out;
    EnterCriticalSection(&lock);
    c->next = swapchains;
    swapchains = c;
    LeaveCriticalSection(&lock);
    return r;
}

static UINT d3d11_bind_flags(XrSwapchainUsageFlags usage)
{
    UINT flags = 0;
    if (usage & XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT) flags |= D3D11_BIND_RENDER_TARGET;
    if (usage & XR_SWAPCHAIN_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT) flags |= D3D11_BIND_DEPTH_STENCIL;
    if (usage & XR_SWAPCHAIN_USAGE_SAMPLED_BIT) flags |= D3D11_BIND_SHADER_RESOURCE;
    if (usage & XR_SWAPCHAIN_USAGE_UNORDERED_ACCESS_BIT) flags |= D3D11_BIND_UNORDERED_ACCESS;
    return flags;
}

static VkImageSubresourceRange whole(const swapchain *c)
{
    VkImageSubresourceRange range = {0};
    range.aspectMask = c->depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
    if (c->depth && (c->info.format == DXGI_FORMAT_D24_UNORM_S8_UINT || c->info.format == DXGI_FORMAT_D32_FLOAT_S8X24_UINT))
        range.aspectMask |= VK_IMAGE_ASPECT_STENCIL_BIT;
    range.levelCount = c->info.mipCount;
    range.layerCount = c->info.arraySize * c->info.faceCount;
    return range;
}

static VkImageLayout runtime_layout(const swapchain *c)
{
    return c->depth ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
}

static VkResult record_transition(session *s, VkImage image, VkImageSubresourceRange range, VkImageLayout from,
                                  VkImageLayout to, VkCommandBuffer *out)
{
    VkCommandBufferAllocateInfo ai = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    VkResult vr;
    *out = VK_NULL_HANDLE;
    if (from == to)
        return VK_SUCCESS;
    ai.commandPool = s->pool;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;
    if ((vr = s->vk.AllocateCommandBuffers(s->vk_device, &ai, out)) != VK_SUCCESS)
        return vr;
    s->vk.BeginCommandBuffer(*out, &bi);
    b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange = range;
    s->vk.CmdPipelineBarrier(*out, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL,
                             0, NULL, 1, &b);
    return s->vk.EndCommandBuffer(*out);
}

static XrResult wrap_images(swapchain *c)
{
    session *s = c->s;
    XrSwapchainImageVulkanKHR vk[IMAGES_MAX];
    uint32_t n = 0;
    XrResult r = forward(NATIVE(xrEnumerateSwapchainImages), H(c->handle), 0, P(&n), 0, 0, 0, 0, 0);
    if (XR_FAILED(r))
        return r;
    if (n > IMAGES_MAX)
        return XR_ERROR_RUNTIME_FAILURE;
    for (uint32_t i = 0; i < n; i++) {
        vk[i].type = XR_TYPE_SWAPCHAIN_IMAGE_VULKAN_KHR;
        vk[i].next = NULL;
    }
    r = forward(NATIVE(xrEnumerateSwapchainImages), H(c->handle), n, P(&n), P(vk), 0, 0, 0, 0);
    if (XR_FAILED(r))
        return r;
    char handles[160];
    int at = 0;
    unsigned again = 0;
    for (uint32_t i = 0; i < n; i++) {
        c->vk[i] = vk[i].image;
        for (unsigned g = 0; g < GONE_MAX; g++)
            if (gone_images[g] && gone_images[g] == c->vk[i]) {
                again++;
                break;
            }
        if (at < (int)sizeof handles - 24)
            at += snprintf(handles + at, sizeof handles - at, "%s%#llx", i ? " " : "", (unsigned long long)(uintptr_t)c->vk[i]);
    }
    handles[at] = 0;
    wlog("swapchain %#llx %ux%u: %u Vulkan images %s, %u of them with a destroyed swapchain's handle",
         (unsigned long long)c->handle, c->info.width, c->info.height, n, handles, again);
    if (s->type == TYPE_VULKAN) {
        /* VkImage is not wrapped by winevulkan: the game uses PS5XR's images as they are */
    } else if (s->type == TYPE_D3D11) {
        D3D11_TEXTURE2D_DESC1 desc = {0};
        desc.Width = c->info.width;
        desc.Height = c->info.height;
        desc.MipLevels = c->info.mipCount;
        desc.ArraySize = c->info.arraySize;
        desc.Format = (DXGI_FORMAT)c->info.format;
        desc.SampleDesc.Count = c->info.sampleCount;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = d3d11_bind_flags(c->info.usageFlags);
        if (!c->depth) desc.BindFlags |= D3D11_BIND_RENDER_TARGET;
        for (uint32_t i = 0; i < n; i++) {
            HRESULT hr = s->dxvk->lpVtbl->CreateTexture2DFromVkImage(s->dxvk, &desc, c->vk[i], &c->d3d11[i].texture);
            c->d3d11[i].type = XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR;
            if (FAILED(hr)) {
                wlog("CreateTexture2DFromVkImage failed %#lx", hr);
                return XR_ERROR_RUNTIME_FAILURE;
            }
        }
        if (c->gl) {
            gl_scope g;
            if (!gl_enter(s->gl_dc, s->gl_rc, &g))
                return XR_ERROR_RUNTIME_FAILURE;
            crew_start();
            const BOOL made = gl_make(c->gl, &c->info, n, s->gl_device);
            gl_leave(&g);
            wlog("swapchain %#llx: %u OpenGL textures %ux%u x%u, format %#x, copied into D3D11 ones (%s)",
                 (unsigned long long)c->handle, n, c->info.width, c->info.height, c->info.arraySize,
                 gl_formats[c->gl->format].gl, made ? "ready" : "NOT made");
            if (!made)
                return XR_ERROR_RUNTIME_FAILURE;
        }
    } else {
        ID3D12DeviceExt1 *ext;
        D3D12_RESOURCE_DESC1 desc;
        const D3D12_RESOURCE_STATES state = c->depth ? D3D12_RESOURCE_STATE_DEPTH_WRITE : D3D12_RESOURCE_STATE_RENDER_TARGET;
        if (FAILED(s->d12->lpVtbl->QueryInterface(s->d12, &IID_ID3D12DeviceExt1, (void **)&ext)))
            return XR_ERROR_RUNTIME_FAILURE;
        memset(&desc, 0, sizeof desc);
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width = c->info.width;
        desc.Height = c->info.height;
        desc.DepthOrArraySize = (UINT16)c->info.arraySize;
        desc.MipLevels = (UINT16)c->info.mipCount;
        desc.Format = (DXGI_FORMAT)c->info.format;
        desc.SampleDesc.Count = c->info.sampleCount;
        desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        desc.Flags = c->depth ? D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL : D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        if (c->depth && !(c->info.usageFlags & XR_SWAPCHAIN_USAGE_SAMPLED_BIT))
            desc.Flags |= D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE;
        if (c->info.usageFlags & XR_SWAPCHAIN_USAGE_UNORDERED_ACCESS_BIT)
            desc.Flags |= D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        for (uint32_t i = 0; i < n; i++) {
            HRESULT hr = ext->lpVtbl->CreateResourceFromBorrowedHandle(ext, &desc, H(c->vk[i]), &c->d3d12[i].texture);
            c->d3d12[i].type = XR_TYPE_SWAPCHAIN_IMAGE_D3D12_KHR;
            if (FAILED(hr)) {
                wlog("CreateResourceFromBorrowedHandle failed %#lx", hr);
                ext->lpVtbl->Release(ext);
                return XR_ERROR_RUNTIME_FAILURE;
            }
            s->d12->lpVtbl->GetVulkanImageLayout(s->d12, c->d3d12[i].texture, state, &c->d3d_layout[i]);
            if (record_transition(s, c->vk[i], whole(c), c->d3d_layout[i], runtime_layout(c), &c->cmd_release[i]) ||
                record_transition(s, c->vk[i], whole(c), runtime_layout(c), c->d3d_layout[i], &c->cmd_acquire[i])) {
                ext->lpVtbl->Release(ext);
                return XR_ERROR_RUNTIME_FAILURE;
            }
        }
        ext->lpVtbl->Release(ext);
        wlog("swapchain %#llx: %u D3D12 images, vkd3d layout %d", (unsigned long long)c->handle, n, (int)c->d3d_layout[0]);
    }
    c->count = n;
    return XR_SUCCESS;
}

static XrResult XRAPI_CALL w_EnumerateSwapchainImages(XrSwapchain h, uint32_t cap, uint32_t *count,
                                                      XrSwapchainImageBaseHeader *images)
{
    swapchain *c = swapchain_of(h);
    XrResult r = XR_SUCCESS;
    if (!c || !count)
        return XR_ERROR_HANDLE_INVALID;
    EnterCriticalSection(&lock);
    if (!c->count)
        r = wrap_images(c);
    LeaveCriticalSection(&lock);
    if (XR_FAILED(r))
        return r;
    *count = c->count;
    if (!cap)
        return XR_SUCCESS;
    if (cap < c->count)
        return XR_ERROR_SIZE_INSUFFICIENT;
    for (uint32_t i = 0; i < c->count; i++) {
        if (c->s->type == TYPE_VULKAN)
            ((XrSwapchainImageVulkanKHR *)images)[i].image = c->vk[i];
        else if (c->gl)
            ((XrSwapchainImageOpenGLKHR *)images)[i].image = c->gl->tex[i];
        else if (c->s->type == TYPE_D3D11)
            ((XrSwapchainImageD3D11KHR *)images)[i].texture = c->d3d11[i].texture;
        else
            ((XrSwapchainImageD3D12KHR *)images)[i].texture = c->d3d12[i].texture;
    }
    return XR_SUCCESS;
}

static void submit(session *s, VkCommandBuffer cb)
{
    VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
    if (!cb)
        return;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cb;
    s->vk.QueueSubmit(s->vk_queue, 1, &si, VK_NULL_HANDLE);
}

/* DXVK: the texture rests in DXVK's own layout; hand it over in PS5XR's. */
static void d3d11_transition(swapchain *c, uint32_t index, BOOL to_runtime)
{
    IDXGIVkInteropSurface *surface;
    VkImage image;
    VkImageLayout layout;
    VkImageCreateInfo info = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    VkImageSubresourceRange range = whole(c);
    if (FAILED(ID3D11Texture2D_QueryInterface(c->d3d11[index].texture, &IID_IDXGIVkInteropSurface, (void **)&surface)))
        return;
    surface->lpVtbl->GetVulkanImageInfo(surface, &image, &layout, &info);
    if (layout != runtime_layout(c)) {
        if (to_runtime)
            c->s->dxvk->lpVtbl->TransitionSurfaceLayout(c->s->dxvk, surface, &range, layout, runtime_layout(c));
        else
            c->s->dxvk->lpVtbl->TransitionSurfaceLayout(c->s->dxvk, surface, &range, runtime_layout(c), layout);
    }
    surface->lpVtbl->Release(surface);
}

static XrResult release_image(swapchain *c, const XrSwapchainImageReleaseInfo *info);

/* An OpenGL game's released image, finished: its pixels into the D3D11 image, which PS5XR then has. */
static XrResult gl_finish(swapchain *c)
{
    static LONG failed;
    XrSwapchainImageReleaseInfo info = {XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    gl_scope g;
    BOOL ok = FALSE;
    if (!c->gl || !c->gl->pending)
        return XR_SUCCESS;
    c->gl->pending = FALSE;
    if (gl_enter(c->s->gl_dc, c->s->gl_rc, &g)) {
        ok = gl_write(c->gl, &c->info, c->s->gl_ctx, c->d3d11[c->gl->index].texture);
        gl_leave(&g);
    }
    if (!ok && InterlockedIncrement(&failed) <= 5)
        wlog("OpenGL picture of swapchain %#llx could not be copied", (unsigned long long)c->handle);
    const LONG64 from = ticks();
    const XrResult r = release_image(c, &info);
    gl_took.hand += ticks() - from;
    return r;
}

static void gl_finish_all(const session *s)
{
    for (;;) { /* by handle: the copy itself waits for the GPU and is not done under the lock */
        swapchain *c;
        EnterCriticalSection(&lock);
        for (c = swapchains; c && !(c->s == s && c->gl && c->gl->pending); c = c->next);
        LeaveCriticalSection(&lock);
        if (!c)
            return;
        gl_finish(c);
    }
}

static XrResult XRAPI_CALL w_AcquireSwapchainImage(XrSwapchain h, const XrSwapchainImageAcquireInfo *info,
                                                   uint32_t *index)
{
    swapchain *c = swapchain_of(h);
    XrResult r;
    if (!c)
        return XR_ERROR_HANDLE_INVALID;
    gl_finish(c); /* released and acquired again before the frame ended */
    if (c->held >= c->count && c->count)
        return XR_ERROR_CALL_ORDER_INVALID;
    queue_lock(c->s, FALSE);
    r = forward(NATIVE(xrAcquireSwapchainImage), H(h), P(info), P(index), 0, 0, 0, 0, 0);
    if (XR_SUCCEEDED(r) && *index < c->count && !c->acquired[*index]) {
        if (c->s->type == TYPE_D3D12)
            submit(c->s, c->cmd_acquire[*index]);
        c->acquired[*index] = TRUE;
        c->order[(c->first + c->held) % c->count] = *index;
        c->held++;
    }
    queue_unlock(c->s);
    if (XR_SUCCEEDED(r) && c->s->type == TYPE_D3D11)
        d3d11_transition(c, *index, FALSE);
    return r;
}

static XrResult XRAPI_CALL w_WaitSwapchainImage(XrSwapchain h, const XrSwapchainImageWaitInfo *info)
{
    return forward(NATIVE(xrWaitSwapchainImage), H(h), P(info), 0, 0, 0, 0, 0, 0);
}

static XrResult XRAPI_CALL w_ReleaseSwapchainImage(XrSwapchain h, const XrSwapchainImageReleaseInfo *info)
{
    swapchain *c = swapchain_of(h);
    gl_scope g;
    if (!c)
        return XR_ERROR_HANDLE_INVALID;
    if (!c->held || (c->gl && c->gl->pending && c->held < 2))
        return XR_ERROR_CALL_ORDER_INVALID;
    if (c->gl) {
        gl_finish(c);
        if (gl_enter(c->s->gl_dc, c->s->gl_rc, &g)) {
            gl_read(c->gl, &c->info, c->order[c->first]);
            gl_leave(&g);
            return XR_SUCCESS; /* on to PS5XR as the frame ends: gl_finish */
        }
    }
    return release_image(c, info);
}

static XrResult release_image(swapchain *c, const XrSwapchainImageReleaseInfo *info)
{
    uint32_t index;
    XrResult r;
    index = c->order[c->first];
    if (c->s->type == TYPE_D3D11)
        d3d11_transition(c, index, TRUE);
    queue_lock(c->s, TRUE);
    if (c->s->type == TYPE_D3D12)
        submit(c->s, c->cmd_release[index]);
    r = forward(NATIVE(xrReleaseSwapchainImage), H(c->handle), P(info), 0, 0, 0, 0, 0, 0);
    if (XR_SUCCEEDED(r)) {
        c->acquired[index] = FALSE;
        c->first = (c->first + 1) % c->count;
        c->held--;
    } else if (c->s->type == TYPE_D3D12)
        submit(c->s, c->cmd_acquire[index]);
    queue_unlock(c->s);
    return r;
}

static XrResult XRAPI_CALL w_DestroySwapchain(XrSwapchain h)
{
    swapchain *c = swapchain_of(h), **link;
    XrResult r;
    if (c) {
        EnterCriticalSection(&lock);
        for (link = &swapchains; *link; link = &(*link)->next)
            if (*link == c) {
                *link = c->next;
                break;
            }
        LeaveCriticalSection(&lock);
        if (c->gl) {
            gl_scope g;
            const BOOL current = gl_enter(c->s->gl_dc, c->s->gl_rc, &g);
            gl_free(c->gl, c->count, current);
            if (current)
                gl_leave(&g);
        }
        for (uint32_t i = 0; i < c->count; i++) {
            if (c->d3d11[i].texture) ID3D11Texture2D_Release(c->d3d11[i].texture);
            if (c->d3d12[i].texture) ID3D12Resource_Release(c->d3d12[i].texture);
            if (c->cmd_acquire[i]) c->s->vk.FreeCommandBuffers(c->s->vk_device, c->s->pool, 1, &c->cmd_acquire[i]);
            if (c->cmd_release[i]) c->s->vk.FreeCommandBuffers(c->s->vk_device, c->s->pool, 1, &c->cmd_release[i]);
        }
    }
    queue_lock(c ? c->s : NULL, TRUE);
    r = forward(NATIVE(xrDestroySwapchain), H(h), 0, 0, 0, 0, 0, 0, 0);
    queue_unlock(c ? c->s : NULL);
    if (c) {
        EnterCriticalSection(&lock);
        for (uint32_t i = 0; i < c->count; i++)
            gone_images[gone_next++ % GONE_MAX] = c->vk[i];
        LeaveCriticalSection(&lock);
        wlog("xrDestroySwapchain %#llx %ux%u -> %d: %u of %u images held", (unsigned long long)h, c->info.width,
             c->info.height, r, c->held, c->count);
    }
    free(c);
    return r;
}

/* -- frames -------------------------------------------------------------------------- */
static XrResult XRAPI_CALL w_BeginFrame(XrSession h, const XrFrameBeginInfo *info)
{
    session *s = session_of(h);
    XrResult r;
    queue_lock(s, FALSE);
    r = forward(NATIVE(xrBeginFrame), H(h), P(info), 0, 0, 0, 0, 0, 0);
    queue_unlock(s);
    return r;
}

static XrResult XRAPI_CALL w_EndFrame(XrSession h, const XrFrameEndInfo *info)
{
    static LONG frames;
    session *s = session_of(h);
    XrResult r;
    if (s && s->gl_device) {
        gl_finish_all(s);
        gl_told();
        info = gl_layers(info, s->gl_frame);
    }
    queue_lock(s, FALSE);
    r = forward(NATIVE(xrEndFrame), H(h), P(info), 0, 0, 0, 0, 0, 0);
    queue_unlock(s);
    queue_told(s);
    const LONG n = InterlockedIncrement(&frames);
    if (n % 900 == 1 || XR_FAILED(r))
        wlog("xrEndFrame #%ld layers %u -> %d", n, info ? info->layerCount : 0, r);
    if (n % 30 == 0)
        memory_left_poll(); /* twice a second at 60: a census as the console's memory passes 3 GB, 1 GB, 256 MB */
    return r;
}

/* The rate is a float (xmm1), which the integer trampolines don't carry: this override has to be
 * found under the spec's name, or the request arrives as garbage. */
static XrResult XRAPI_CALL w_RequestDisplayRefreshRateFB(XrSession h, float rate)
{
    struct wxr_call_hf p = {NATIVE(xrRequestDisplayRefreshRateFB), H(h), rate, 0, 0};
    if (!p.fn)
        return XR_ERROR_FUNCTION_UNSUPPORTED;
    ucall(WXR_CALL_HF, &p);
    return (XrResult)(INT32)p.ret;
}

/* -- xrGetInstanceProcAddr --------------------------------------------------------------- */
static XrResult XRAPI_CALL w_GetInstanceProcAddr(XrInstance instance, const char *name, PFN_xrVoidFunction *fn);

static const struct { const char *name; void *fn; } overrides[] = {
    {"xrGetInstanceProcAddr", (void *)w_GetInstanceProcAddr},
    {"xrEnumerateInstanceExtensionProperties", (void *)w_EnumerateInstanceExtensionProperties},
    {"xrEnumerateApiLayerProperties", (void *)w_EnumerateApiLayerProperties},
    {"xrCreateInstance", (void *)w_CreateInstance},
    {"xrDestroyInstance", (void *)w_DestroyInstance},
    {"xrGetD3D11GraphicsRequirementsKHR", (void *)w_GetD3D11GraphicsRequirementsKHR},
    {"xrGetD3D12GraphicsRequirementsKHR", (void *)w_GetD3D12GraphicsRequirementsKHR},
    {"xrGetOpenGLGraphicsRequirementsKHR", (void *)w_GetOpenGLGraphicsRequirementsKHR},
    {"xrGetVulkanGraphicsRequirementsKHR", (void *)w_GetVulkanGraphicsRequirementsKHR},
    {"xrGetVulkanGraphicsRequirements2KHR", (void *)w_GetVulkanGraphicsRequirements2KHR},
    {"xrGetVulkanInstanceExtensionsKHR", (void *)w_GetVulkanInstanceExtensionsKHR},
    {"xrGetVulkanDeviceExtensionsKHR", (void *)w_GetVulkanDeviceExtensionsKHR},
    {"xrGetVulkanGraphicsDeviceKHR", (void *)w_GetVulkanGraphicsDeviceKHR},
    {"xrGetVulkanGraphicsDevice2KHR", (void *)w_GetVulkanGraphicsDevice2KHR},
    {"xrCreateVulkanInstanceKHR", (void *)w_CreateVulkanInstanceKHR},
    {"xrCreateVulkanDeviceKHR", (void *)w_CreateVulkanDeviceKHR},
    {"xrConvertWin32PerformanceCounterToTimeKHR", (void *)w_ConvertWin32PerformanceCounterToTimeKHR},
    {"xrConvertTimeToWin32PerformanceCounterKHR", (void *)w_ConvertTimeToWin32PerformanceCounterKHR},
    {"xrCreateSession", (void *)w_CreateSession},
    {"xrDestroySession", (void *)w_DestroySession},
    {"xrEnumerateSwapchainFormats", (void *)w_EnumerateSwapchainFormats},
    {"xrCreateSwapchain", (void *)w_CreateSwapchain},
    {"xrDestroySwapchain", (void *)w_DestroySwapchain},
    {"xrEnumerateSwapchainImages", (void *)w_EnumerateSwapchainImages},
    {"xrAcquireSwapchainImage", (void *)w_AcquireSwapchainImage},
    {"xrWaitSwapchainImage", (void *)w_WaitSwapchainImage},
    {"xrReleaseSwapchainImage", (void *)w_ReleaseSwapchainImage},
    {"xrBeginFrame", (void *)w_BeginFrame},
    {"xrEndFrame", (void *)w_EndFrame},
    {"xrRequestDisplayRefreshRateFB", (void *)w_RequestDisplayRefreshRateFB},
};

static BOOL blocked(const char *name)
{
    return strstr(name, "DebugUtils") || strstr(name, "Vulkan") || strstr(name, "Timespec") ||
           strstr(name, "PS5XR") || strstr(name, "ApiLayer");
}

static XrResult XRAPI_CALL w_GetInstanceProcAddr(XrInstance instance, const char *name, PFN_xrVoidFunction *fn)
{
    UINT64 native;
    (void)instance;
    if (!name || !fn)
        return XR_ERROR_VALIDATION_FAILURE;
    *fn = NULL;
    for (size_t i = 0; i < ARRAYSIZE(overrides); i++)
        if (!strcmp(overrides[i].name, name)) {
            *fn = (PFN_xrVoidFunction)overrides[i].fn;
            return XR_SUCCESS;
        }
    if (blocked(name) || !(native = native_proc(name)))
        return XR_ERROR_FUNCTION_UNSUPPORTED;
#ifdef _WIN64
    *fn = bind_slot(name, native);
#else
    if (!(*fn = xr32_thunk(name)))
        wlog("32-bit: %s has no conversion, unsupported", name);
    return *fn ? XR_SUCCESS : XR_ERROR_FUNCTION_UNSUPPORTED;
#endif
    return *fn ? XR_SUCCESS : XR_ERROR_RUNTIME_FAILURE;
}

/* -- loader entry points ----------------------------------------------------------------- */
__declspec(dllexport) XrResult XRAPI_CALL xrNegotiateLoaderRuntimeInterface(const XrNegotiateLoaderInfo *info,
                                                                            XrNegotiateRuntimeRequest *request)
{
    if (!info || !request || info->structType != XR_LOADER_INTERFACE_STRUCT_LOADER_INFO ||
        info->structVersion != XR_LOADER_INFO_STRUCT_VERSION || info->structSize != sizeof *info ||
        request->structType != XR_LOADER_INTERFACE_STRUCT_RUNTIME_REQUEST ||
        request->structVersion != XR_RUNTIME_INFO_STRUCT_VERSION || request->structSize != sizeof *request ||
        info->minInterfaceVersion > XR_CURRENT_LOADER_RUNTIME_VERSION ||
        info->maxInterfaceVersion < XR_CURRENT_LOADER_RUNTIME_VERSION ||
        info->minApiVersion > XR_CURRENT_API_VERSION)
        return XR_ERROR_INITIALIZATION_FAILED;
    if (!unix_ready())
        return XR_ERROR_RUNTIME_UNAVAILABLE;
    request->runtimeInterfaceVersion = XR_CURRENT_LOADER_RUNTIME_VERSION;
    request->runtimeApiVersion = info->maxApiVersion < XR_CURRENT_API_VERSION ? info->maxApiVersion
                                                                              : XR_CURRENT_API_VERSION;
    request->getInstanceProcAddr = w_GetInstanceProcAddr;
    wlog("negotiated: loader API %#llx..%#llx, runtime API %#llx", (unsigned long long)info->minApiVersion,
         (unsigned long long)info->maxApiVersion, (unsigned long long)request->runtimeApiVersion);
    return XR_SUCCESS;
}

__declspec(dllexport) XrResult XRAPI_CALL xrGetInstanceProcAddr(XrInstance instance, const char *name,
                                                                PFN_xrVoidFunction *fn)
{
    return w_GetInstanceProcAddr(instance, name, fn);
}

/* For the upscaler DLL in the game (core/upscale.h, pc/upscale): PS5XR's answer, below 0 when there is none */
__declspec(dllexport) INT32 WINAPI gvrUpscale(void *ask);
__declspec(dllexport) INT32 WINAPI gvrUpscale(void *ask)
{
#ifdef _WIN64
    static UINT64 fn;
    if (!fn)
        fn = native_proc("gvrUpscale");
    return fn ? (INT32)forward(fn, (UINT64)(UINT_PTR)ask, 0, 0, 0, 0, 0, 0, 0) : -1;
#else
    (void)ask; /* OptiScaler and the AI upscalers are 64-bit only */
    return -1;
#endif
}

/* For the QSSR back end in the game (core/qssr_ask.h, pc/upscale/gvr_qssr.c): Sony's upscaler on the console's side
 * (pc/upscale/qssr); below 0 when this PS5XR has none. A game without VR gets here too: nothing in it needs a session */
__declspec(dllexport) INT32 WINAPI gvrQssr(void *ask);
__declspec(dllexport) INT32 WINAPI gvrQssr(void *ask)
{
#ifdef _WIN64
    static UINT64 fn;
    if (!fn)
        fn = native_proc("gvrQssr");
    return fn ? (INT32)forward(fn, (UINT64)(UINT_PTR)ask, 0, 0, 0, 0, 0, 0, 0) : -1;
#else
    (void)ask;
    return -1;
#endif
}

/* For our REFramework plugin (pc/refw/gvr_window.c): the game's window in the headset, PS5XR's half (core/winview.h,
 * wv_io); below 0 when this PS5XR has none */
__declspec(dllexport) INT32 WINAPI gvrWindow(void *io);
__declspec(dllexport) INT32 WINAPI gvrWindow(void *io)
{
#ifdef _WIN64
    static UINT64 fn;
    if (!fn)
        fn = native_proc("gvrWindow");
    return fn ? (INT32)forward(fn, (UINT64)(UINT_PTR)io, 0, 0, 0, 0, 0, 0, 0) : -1;
#else
    (void)io; /* REFramework games are 64-bit */
    return -1;
#endif
}

/* For UEVR's loader (pc/uevr_loader): 1 while the game has an OpenXR session, so VR of its own */
__declspec(dllexport) INT32 WINAPI gvrOwnVr(void);
__declspec(dllexport) INT32 WINAPI gvrOwnVr(void)
{
    return sessions != NULL;
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, void *reserved)
{
    if (reason == DLL_PROCESS_ATTACH) {
        self_module = instance;
        InitializeCriticalSection(&lock);
#ifndef _WIN64
        xr32_tls = TlsAlloc();
#endif
        DisableThreadLibraryCalls(instance);
        /* first in line: a game's own vectored handler (Unreal's, Mono's) may end the process or resume it */
        fault_handler = AddVectoredExceptionHandler(1, fault_note);
    }
    /* its code goes with the DLL (FreeLibrary between OpenComposite's probe instances), so the handler goes first */
    if (reason == DLL_PROCESS_DETACH && fault_handler) {
        RemoveVectoredExceptionHandler(fault_handler);
        fault_handler = NULL;
        if (reserved && unix_ok && faults.faults > faults.lines)
            wlog("faults: %ld in the run, the first %ld of them in the log", (long)faults.faults, (long)faults.lines);
    }
    /* The game is ending (ExitProcess: reserved is set; a FreeLibrary between OpenComposite's probe instances
     * leaves it NULL and the headset up). The headset goes down here, while the process is still whole,
     * before any exit handler or library finalizer runs: Sony's tracker threads left live faulted into Wine at
     * exit in 22 reports. The title's exit paths and PS5XR's atexit handler still do it when this never runs
     * (a crash, a kill); a second shutdown does nothing. */
    if (reason == DLL_PROCESS_DETACH && reserved && unix_ok)
        ucall(WXR_SHUTDOWN, NULL);
    return TRUE;
}
