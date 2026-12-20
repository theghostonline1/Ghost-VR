/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * A game that starts VR, ends it and starts it again, as Unity 5 and 2017 do with OpenVR (Duck Season, /gvr 677): the
 * OpenXR loader frees wineopenxr.dll after each end, while DXVK's tables hold texfit.h's functions. From 1.4.2 to 1.4.4
 * the game's next texture jumped into the freed DLL.
 *
 * One file, two programs (run_unload.sh): with -DRUNTIME wineopenxr.c as a DLL of its own, on a stand-in PS5XR and a
 * stand-in of DXVK's Vulkan interop; without, the game, on DXVK's Direct3D 11 under Wine.
 */
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#ifdef RUNTIME
#define XR32_TEST
#include <windows.h>
#include <d3d11_1.h>
#include <d3d11_3.h>
static HRESULT some_query(ID3D11Device *d, REFIID iid, void **out);
static FARPROC WINAPI no_vk(void *device, const char *name) { (void)device, (void)name; return (FARPROC)no_vk; }
static FARPROC some_proc(HMODULE m, const char *name)
{ return strcmp(name, "vkGetDeviceProcAddr") ? GetProcAddress(m, name) : (FARPROC)no_vk; }
static HRESULT real_query(ID3D11Device *d, REFIID iid, void **out) { return ID3D11Device_QueryInterface(d, iid, out); }
#undef ID3D11Device_QueryInterface
#define ID3D11Device_QueryInterface some_query
#define GetProcAddress some_proc
#include "../pe/wineopenxr.c"

static ULONG STDMETHODCALLTYPE i_ref(IDXGIVkInteropDevice2 *t) { (void)t; return 2; }
static ULONG STDMETHODCALLTYPE i_rel(IDXGIVkInteropDevice2 *t) { (void)t; return 1; }
static void STDMETHODCALLTYPE i_handles(IDXGIVkInteropDevice2 *t, VkInstance *a, VkPhysicalDevice *b, VkDevice *c)
{ (void)t, *a = (void *)0x11, *b = (void *)0x12, *c = (void *)0x13; }
static void STDMETHODCALLTYPE i_queue(IDXGIVkInteropDevice2 *t, VkQueue *q, UINT32 *i, UINT32 *f) { (void)t, *q = (void *)0x14, *i = 0, *f = 0; }
static void STDMETHODCALLTYPE i_nothing(IDXGIVkInteropDevice2 *t) { (void)t; }
static IDXGIVkInteropDevice2Vtbl i_vtbl;
static IDXGIVkInteropDevice2 i_dev = {&i_vtbl};
static HRESULT some_query(ID3D11Device *d, REFIID iid, void **out)
{
    if (!IsEqualGUID(iid, &IID_IDXGIVkInteropDevice2)) return real_query(d, iid, out);
    i_vtbl.AddRef = i_ref, i_vtbl.Release = i_rel, i_vtbl.GetVulkanHandles = i_handles, i_vtbl.GetSubmissionQueue2 = i_queue;
    i_vtbl.FlushRenderingCommands = i_vtbl.LockSubmissionQueue = i_vtbl.ReleaseSubmissionQueue = i_nothing;
    *out = &i_dev;
    return S_OK;
}

/* The stand-in PS5XR, as the real one, is the process's: one instance and one session at a time (kept in the
 * environment, for this DLL may be freed and loaded again). Its textures may be 1024 wide. */
static int held(const char *what) { char v[4]; return GetEnvironmentVariableA(what, v, sizeof v) != 0; }
static void hold(const char *what, int on) { SetEnvironmentVariableA(what, on ? "1" : NULL); }
static XrResult take(const char *what, UINT64 out, UINT64 handle)
{
    if (held(what)) return XR_ERROR_LIMIT_REACHED;
    hold(what, 1);
    *(UINT64 *)(UINT_PTR)out = handle;
    return XR_SUCCESS;
}
static XrResult give(const char *what) { const int had = held(what); hold(what, 0); return had ? XR_SUCCESS : XR_ERROR_HANDLE_INVALID; }
static XrResult m_CreateInstance(UINT64 *a) { return take("M_INSTANCE", a[1], 0x800001234ULL); }
static XrResult m_DestroyInstance(UINT64 *a) { (void)a; return give("M_INSTANCE"); }
static XrResult m_CreateSession(UINT64 *a) { return take("M_SESSION", a[2], 0x800005e55ULL); }
static XrResult m_DestroySession(UINT64 *a) { (void)a; return give("M_SESSION"); }
static XrResult m_Ok(UINT64 *a) { (void)a; return XR_SUCCESS; }
static XrResult m_Limit(UINT64 *a) { (void)a; return (XrResult)1024; }
static const struct { const char *name; XrResult (*fn)(UINT64 *); } mock[] = {
    {"xrCreateInstance", m_CreateInstance}, {"xrDestroyInstance", m_DestroyInstance}, {"xrCreateSession", m_CreateSession},
    {"xrDestroySession", m_DestroySession}, {"xrGetVulkanGraphicsRequirements2KHR", m_Ok}, {"xrTextureLimitPS5XR", m_Limit},
};
NTSTATUS WINAPI xr32_test_dispatcher(unixlib_handle_t lib, unsigned int code, void *params)
{
    (void)lib;
    if (code == WXR_GET_PROC) {
        struct wxr_get_proc *p = params;
        p->fn = 0;
        for (unsigned i = 0; i < ARRAYSIZE(mock); i++)
            if (!strcmp(mock[i].name, p->name)) p->fn = 0x10000 + i;
    } else if (code == WXR_CALL) {
        struct wxr_call *p = params;
        p->ret = (UINT64)(INT64)mock[p->fn - 0x10000].fn(p->a);
    } else if (code == WXR_UNWRAP) {
        struct wxr_unwrap *p = params;
        for (uint32_t i = 0; i < p->count; i++) p->native[i] = p->handle[i];
    } else if (code == WXR_VK_LOADER)
        ((struct wxr_vk_loader *)params)->ok = 1;
    else if (code == WXR_LOG && getenv("UNLOAD_LOG"))
        printf("     log: %s\n", ((struct wxr_log *)params)->text), fflush(stdout);
    return 0;
}

#else
#include <initguid.h>
#include <windows.h>
#include <d3d11_1.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define XR_USE_PLATFORM_WIN32
#define XR_USE_GRAPHICS_API_D3D11
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include <openxr/openxr_loader_negotiation.h>

static int fails, checks;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { fails++; printf("FAIL "); printf(__VA_ARGS__); printf(" (line %d)\n", __LINE__); } } while (0)

static LONG CALLBACK crashed(EXCEPTION_POINTERS *e)
{
    if (e->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION) return EXCEPTION_CONTINUE_SEARCH;
    printf("FAIL the game crashed at %p, where wineopenxr.dll %s\n", e->ExceptionRecord->ExceptionAddress,
           GetModuleHandleA("unload_rt.dll") ? "is" : "was");
    fflush(stdout);
    TerminateProcess(GetCurrentProcess(), 1);
    return EXCEPTION_CONTINUE_SEARCH;
}

static void (STDMETHODCALLTYPE *dxvk_GetDesc)(ID3D11Texture2D *, D3D11_TEXTURE2D_DESC *);   /* DXVK's own, from before */
static UINT real_width(ID3D11Texture2D *t) { D3D11_TEXTURE2D_DESC d = {0}; dxvk_GetDesc(t, &d); return d.Width; }
static ID3D11Device *new_device(void)
{
    ID3D11Device *d = NULL;
    CHECK(SUCCEEDED(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &d, NULL, NULL)), "a device");
    if (!d) exit(2);
    return d;
}
static ID3D11Texture2D *texture(ID3D11Device *d, UINT size)
{
    const D3D11_TEXTURE2D_DESC want = {size, size, 0, 1, DXGI_FORMAT_BC1_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE, 0, 0};
    ID3D11Texture2D *t = NULL;
    CHECK(SUCCEEDED(ID3D11Device_CreateTexture2D(d, &want, NULL, &t)), "a %ux%u texture", size, size);
    return t;
}
/* what a game does with one: asks its size, fills a level, looks at it */
static void use(ID3D11Device *d, ID3D11Texture2D *t, UINT size)
{
    static unsigned char block[2048 * 1024];
    D3D11_TEXTURE2D_DESC is = {0};
    ID3D11DeviceContext *c = NULL;
    ID3D11ShaderResourceView *v = NULL;
    ID3D11Texture2D_GetDesc(t, &is);
    CHECK(is.Width == size, "the game sees %u, its own size (%u)", is.Width, size);
    ID3D11Device_GetImmediateContext(d, &c);
    ID3D11DeviceContext_UpdateSubresource(c, (ID3D11Resource *)t, 3, NULL, block, size / 8 / 4 * 8, 0);
    CHECK(SUCCEEDED(ID3D11Device_CreateShaderResourceView(d, (ID3D11Resource *)t, NULL, &v)), "a view");
    if (v) ID3D11ShaderResourceView_Release(v);
    ID3D11DeviceContext_Flush(c);
    ID3D11DeviceContext_Release(c);
}

struct vr { HMODULE dll; PFN_xrGetInstanceProcAddr get; XrInstance instance; XrSession session; };
/* as the OpenXR loader does: loads the runtime for an instance, frees it when the instance is gone */
static BOOL vr_start(struct vr *vr, ID3D11Device *d, const char *what)
{
    const XrNegotiateLoaderInfo info = {XR_LOADER_INTERFACE_STRUCT_LOADER_INFO, XR_LOADER_INFO_STRUCT_VERSION, sizeof info, 1,
                                        XR_CURRENT_LOADER_RUNTIME_VERSION, XR_MAKE_VERSION(1, 0, 0), XR_MAKE_VERSION(1, 0xfff, 0xfff)};
    XrNegotiateRuntimeRequest rt = {XR_LOADER_INTERFACE_STRUCT_RUNTIME_REQUEST, XR_RUNTIME_INFO_STRUCT_VERSION, sizeof rt};
    const char *ext[] = {XR_KHR_D3D11_ENABLE_EXTENSION_NAME};
    XrInstanceCreateInfo ic = {XR_TYPE_INSTANCE_CREATE_INFO};
    const XrGraphicsBindingD3D11KHR b = {XR_TYPE_GRAPHICS_BINDING_D3D11_KHR, NULL, d};
    const XrSessionCreateInfo sc = {XR_TYPE_SESSION_CREATE_INFO, &b, 0, 1};
    PFN_xrNegotiateLoaderRuntimeInterface negotiate;
    PFN_xrCreateInstance create_instance = NULL;
    PFN_xrCreateSession create_session = NULL;
    memset(vr, 0, sizeof *vr);
    vr->dll = LoadLibraryA("unload_rt.dll");
    negotiate = (void *)GetProcAddress(vr->dll, "xrNegotiateLoaderRuntimeInterface");
    CHECK(negotiate && negotiate(&info, &rt) == XR_SUCCESS, "%s: the runtime loads", what);
    vr->get = rt.getInstanceProcAddr;
    vr->get(0, "xrCreateInstance", (PFN_xrVoidFunction *)&create_instance);
    vr->get(0, "xrCreateSession", (PFN_xrVoidFunction *)&create_session);
    ic.applicationInfo.apiVersion = XR_API_VERSION_1_0;
    strcpy(ic.applicationInfo.applicationName, "unload test");
    ic.enabledExtensionCount = 1, ic.enabledExtensionNames = ext;
    CHECK(create_instance(&ic, &vr->instance) == XR_SUCCESS, "%s: an instance", what);
    CHECK(create_session(vr->instance, &sc, &vr->session) == XR_SUCCESS, "%s: a session", what);
    return vr->session != 0;
}
static void vr_end(struct vr *vr, const char *what)
{
    PFN_xrDestroyInstance destroy_instance = NULL;
    PFN_xrDestroySession destroy_session = NULL;
    vr->get(vr->instance, "xrDestroySession", (PFN_xrVoidFunction *)&destroy_session);
    vr->get(vr->instance, "xrDestroyInstance", (PFN_xrVoidFunction *)&destroy_instance);
    CHECK(destroy_session(vr->session) == XR_SUCCESS, "%s: the session ends", what);
    CHECK(destroy_instance(vr->instance) == XR_SUCCESS, "%s: the instance ends", what);
    FreeLibrary(vr->dll);
}

int main(void)
{
    ID3D11Device *first, *second;
    ID3D11Texture2D *old, *t;
    struct vr vr;
    setvbuf(stdout, NULL, _IONBF, 0);
    AddVectoredExceptionHandler(1, crashed);
    first = new_device();
    t = texture(first, 256);
    dxvk_GetDesc = t->lpVtbl->GetDesc;
    ID3D11Texture2D_Release(t);

    if (!vr_start(&vr, first, "first time")) return printf("unload_test: no session\n"), 1;
    old = texture(first, 4096);
    CHECK(real_width(old) == 1024, "the limit counts (%u)", real_width(old));
    use(first, old, 4096);
    vr_end(&vr, "first time");

    /* VR is off now and the game makes its own device */
    second = new_device();
    t = texture(second, 4096);
    use(second, t, 4096);
    ID3D11Texture2D_Release(t);
    use(first, old, 4096);          /* one from before */
    ID3D11Texture2D_Release(old);
    ID3D11Device_Release(first);

    for (int again = 0; again < 3; again++) {
        if (!vr_start(&vr, second, "again")) break;
        t = texture(second, 4096);
        CHECK(real_width(t) == 1024, "again: the limit counts (%u)", real_width(t));
        use(second, t, 4096);
        vr_end(&vr, "again");
        use(second, t, 4096);
        ID3D11Texture2D_Release(t);
    }
    ID3D11Device_Release(second);
    printf("unload %d-bit: %d checks, %s\n", (int)sizeof(void *) * 8, checks, fails ? "FAILED" : "all pass");
    return fails != 0;
}
#endif
