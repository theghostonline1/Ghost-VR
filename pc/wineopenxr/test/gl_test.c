/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * An OpenGL game on wineopenxr.dll (pe/gl.h, XR_KHR_opengl_enable), as Time Crisis VR is (reports 637, 638), under Wine
 * on the Mac: wineopenxr.c built in, the game's window and OpenGL context Wine's, the D3D11 device DXVK's, PS5XR and
 * DXVK's Vulkan interop stand-ins. The stand-in PS5XR looks at the D3D11 image at the moment the real one gets it
 * (xrReleaseSwapchainImage) and at the layers at xrEndFrame.
 */
#define XR32_TEST
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11_1.h>
#include <d3d11_3.h>
static HRESULT fake_query(ID3D11Device *d, REFIID iid, void **out);
#undef ID3D11Device_QueryInterface
#define ID3D11Device_QueryInterface fake_query
/* the Vulkan device is a stand-in's too: its functions aren't called in a D3D11 session, only looked up */
static FARPROC WINAPI no_vk(void *device, const char *name) { return (FARPROC)no_vk; }
static FARPROC fake_proc(HMODULE m, const char *name)
{ return strcmp(name, "vkGetDeviceProcAddr") ? GetProcAddress(m, name) : (FARPROC)no_vk; }
#define GetProcAddress fake_proc
#include "../pe/wineopenxr.c"

static int fails, checks;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { fails++; printf("FAIL "); printf(__VA_ARGS__); printf(" (line %d)\n", __LINE__); } } while (0)

/* -- DXVK's interop, over ordinary textures ------------------------------------------------------------------------- */
static ID3D11Device *g_dev;
static ID3D11Texture2D *g_image[8];      /* by the stand-in's VkImage number */
static int g_locked, g_drained;
static ULONG STDMETHODCALLTYPE i_ref(IDXGIVkInteropDevice2 *t) { return 2; }
static ULONG STDMETHODCALLTYPE i_rel(IDXGIVkInteropDevice2 *t) { return 1; }
static void STDMETHODCALLTYPE i_handles(IDXGIVkInteropDevice2 *t, VkInstance *a, VkPhysicalDevice *b, VkDevice *c)
{ *a = (void *)0x11, *b = (void *)0x12, *c = (void *)0x13; }
static void STDMETHODCALLTYPE i_queue(IDXGIVkInteropDevice2 *t, VkQueue *q, UINT32 *i, UINT32 *f) { *q = (void *)0x14, *i = 0, *f = 0; }
static void STDMETHODCALLTYPE i_flush(IDXGIVkInteropDevice2 *t) { g_drained++; }
static void STDMETHODCALLTYPE i_lock(IDXGIVkInteropDevice2 *t) { g_locked++; }
static void STDMETHODCALLTYPE i_unlock(IDXGIVkInteropDevice2 *t) { g_locked--; }
static HRESULT STDMETHODCALLTYPE i_create(IDXGIVkInteropDevice2 *t, const D3D11_TEXTURE2D_DESC1 *d, VkImage image, ID3D11Texture2D **out)
{
    D3D11_TEXTURE2D_DESC desc = {d->Width, d->Height, d->MipLevels, d->ArraySize, d->Format, d->SampleDesc, d->Usage, d->BindFlags,
                                 d->CPUAccessFlags, d->MiscFlags};
    HRESULT hr = ID3D11Device_CreateTexture2D(g_dev, &desc, NULL, out);
    if (SUCCEEDED(hr)) g_image[(UINT64)image & 7] = *out, ID3D11Texture2D_AddRef(*out);
    return hr;
}
static IDXGIVkInteropDevice2Vtbl i_vtbl;
static IDXGIVkInteropDevice2 i_dev = {&i_vtbl};
static HRESULT fake_query(ID3D11Device *d, REFIID iid, void **out)
{
    i_vtbl.AddRef = i_ref, i_vtbl.Release = i_rel, i_vtbl.GetVulkanHandles = i_handles, i_vtbl.GetSubmissionQueue2 = i_queue;
    i_vtbl.FlushRenderingCommands = i_flush, i_vtbl.LockSubmissionQueue = i_lock, i_vtbl.ReleaseSubmissionQueue = i_unlock;
    i_vtbl.CreateTexture2DFromVkImage = i_create;
    g_dev = d;
    *out = &i_dev;
    return S_OK;
}

/* -- PS5XR ---------------------------------------------------------------------------------------------------------- */
static struct { int64_t format; uint32_t w, h, layers; XrSwapchainUsageFlags usage; uint32_t next, held; } m_chain[4];
static int m_chains, m_released, m_end, m_end_held;
static XrCompositionLayerProjectionView m_view[2];
static XrCompositionLayerQuad m_quad;
static uint32_t m_layers;
static uint8_t m_pixel[4][4][4][16]; /* chain, layer, corner (top left, top right, bottom left, bottom right) */
static unsigned m_bytes;

static UINT64 m_instance, m_instances;   /* PS5XR has one at a time, each with a handle of its own */
static XrResult m_CreateInstance(UINT64 *a)
{
    if (m_instance) return XR_ERROR_LIMIT_REACHED;
    *(XrInstance *)(UINT_PTR)a[1] = (XrInstance)(m_instance = 0x77 + m_instances++);
    return XR_SUCCESS;
}
static XrResult m_DestroyInstance(UINT64 *a)
{
    if (!m_instance || a[0] != m_instance) return XR_ERROR_HANDLE_INVALID;
    m_instance = 0;
    return XR_SUCCESS;
}
static XrResult m_Extensions(UINT64 *a) { *(uint32_t *)(UINT_PTR)a[2] = 0; return XR_SUCCESS; }
static XrResult m_Requirements(UINT64 *a) { return XR_SUCCESS; }
static XrResult m_CreateSession(UINT64 *a) { *(XrSession *)(UINT_PTR)a[2] = (XrSession)0x5e55; return XR_SUCCESS; }
static XrResult m_Ok(UINT64 *a) { return XR_SUCCESS; }
static XrResult m_Formats(UINT64 *a)
{
    static const int64_t f[] = {VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_B8G8R8A8_UNORM,
                                VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_A2B10G10R10_UNORM_PACK32, VK_FORMAT_D32_SFLOAT};
    *(uint32_t *)(UINT_PTR)a[2] = ARRAYSIZE(f);
    if (a[1]) memcpy((void *)(UINT_PTR)a[3], f, sizeof f);
    return XR_SUCCESS;
}
static XrResult m_CreateSwapchain(UINT64 *a)
{
    const XrSwapchainCreateInfo *i = (void *)(UINT_PTR)a[1];
    m_chain[m_chains].format = i->format, m_chain[m_chains].w = i->width, m_chain[m_chains].h = i->height;
    m_chain[m_chains].layers = i->arraySize, m_chain[m_chains].usage = i->usageFlags;
    *(XrSwapchain *)(UINT_PTR)a[2] = (XrSwapchain)(UINT_PTR)(0x100 + m_chains++);
    return XR_SUCCESS;
}
static XrResult m_Images(UINT64 *a)
{
    XrSwapchainImageVulkanKHR *out = (void *)(UINT_PTR)a[3];
    *(uint32_t *)(UINT_PTR)a[2] = 2;
    for (uint32_t i = 0; i < a[1]; i++) out[i].image = (VkImage)(UINT_PTR)((a[0] - 0x100) * 2 + i);
    return XR_SUCCESS;
}
static XrResult m_Acquire(UINT64 *a)
{
    int c = (int)(a[0] - 0x100);
    if (m_chain[c].held) return XR_ERROR_CALL_ORDER_INVALID;
    *(uint32_t *)(UINT_PTR)a[2] = m_chain[c].next;
    m_chain[c].held = 1;
    return XR_SUCCESS;
}
/* PS5XR has the image from here on: what is in it now is what the headset shows */
static XrResult m_Release(UINT64 *a)
{
    int c = (int)(a[0] - 0x100);
    if (!m_chain[c].held) return XR_ERROR_CALL_ORDER_INVALID;
    CHECK(g_locked == 1, "DXVK's queue is held while PS5XR takes the image");
    ID3D11Texture2D *image = g_image[c * 2 + m_chain[c].next], *copy = NULL;
    ID3D11DeviceContext *ctx;
    D3D11_TEXTURE2D_DESC d;
    ID3D11Device_GetImmediateContext(g_dev, &ctx);
    ID3D11Texture2D_GetDesc(image, &d);
    d.Usage = D3D11_USAGE_STAGING, d.BindFlags = 0, d.CPUAccessFlags = D3D11_CPU_ACCESS_READ, d.MiscFlags = 0;
    ID3D11Device_CreateTexture2D(g_dev, &d, NULL, &copy);
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)copy, (ID3D11Resource *)image);
    for (uint32_t l = 0; l < d.ArraySize; l++) {
        D3D11_MAPPED_SUBRESOURCE at;
        ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)copy, l, D3D11_MAP_READ, 0, &at);
        for (int k = 0; k < 4; k++)
            memcpy(m_pixel[c][l][k], (uint8_t *)at.pData + (k & 2 ? d.Height - 1 : 0) * (size_t)at.RowPitch + (k & 1 ? d.Width - 1 : 0) * m_bytes, m_bytes);
        ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)copy, l);
    }
    ID3D11Texture2D_Release(copy);
    ID3D11DeviceContext_Release(ctx);
    m_chain[c].held = 0, m_chain[c].next ^= 1, m_released++;
    return XR_SUCCESS;
}
static XrResult m_EndFrame(UINT64 *a)
{
    const XrFrameEndInfo *i = (void *)(UINT_PTR)a[1];
    m_end++, m_layers = i->layerCount, m_end_held = 0;
    for (int c = 0; c < m_chains; c++) m_end_held += m_chain[c].held;
    for (uint32_t l = 0; l < i->layerCount; l++) {
        if (i->layers[l]->type == XR_TYPE_COMPOSITION_LAYER_PROJECTION)
            memcpy(m_view, ((const XrCompositionLayerProjection *)i->layers[l])->views, sizeof m_view);
        if (i->layers[l]->type == XR_TYPE_COMPOSITION_LAYER_QUAD)
            m_quad = *(const XrCompositionLayerQuad *)i->layers[l];
    }
    return XR_SUCCESS;
}
static const struct { const char *name; XrResult (*fn)(UINT64 *); } mock[] = {
    {"xrCreateInstance", m_CreateInstance}, {"xrDestroyInstance", m_DestroyInstance}, {"xrEnumerateInstanceExtensionProperties", m_Extensions},
    {"xrGetVulkanGraphicsRequirements2KHR", m_Requirements}, {"xrCreateSession", m_CreateSession}, {"xrDestroySession", m_Ok},
    {"xrEnumerateSwapchainFormats", m_Formats}, {"xrCreateSwapchain", m_CreateSwapchain}, {"xrDestroySwapchain", m_Ok},
    {"xrEnumerateSwapchainImages", m_Images}, {"xrAcquireSwapchainImage", m_Acquire}, {"xrWaitSwapchainImage", m_Ok},
    {"xrReleaseSwapchainImage", m_Release}, {"xrBeginFrame", m_Ok}, {"xrEndFrame", m_EndFrame},
};
NTSTATUS WINAPI xr32_test_dispatcher(unixlib_handle_t lib, unsigned int code, void *params)
{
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
    else if (code == WXR_LOG)
        printf("     log: %s\n", ((struct wxr_log *)params)->text);
    return 0;
}

/* -- the game ------------------------------------------------------------------------------------------------------- */
#define GET(name) PFN_##name name = NULL; w_GetInstanceProcAddr((XrInstance)0x1234, #name, (PFN_xrVoidFunction *)&name); \
    CHECK(name != NULL, "%s is there", #name)

/* a picture whose corners tell which way up it is, drawn as the game does: into the texture through a framebuffer */
static void (WINAPI *p_ClearColor)(float, float, float, float);
static void (WINAPI *p_Clear)(GLbitfield);
static void (WINAPI *p_Scissor)(GLint, GLint, GLsizei, GLsizei);
static void (WINAPI *p_Enable)(GLenum);
static void (WINAPI *p_Disable)(GLenum);
static GLenum (WINAPI *p_GetError)(void);
static void draw(GLuint tex, int layers, int layer, int w, int h, float blue)
{
    GLuint fbo;
    glf.GenFramebuffers(1, &fbo);
    glf.BindFramebuffer(0x8D40, fbo);
    if (layers > 1) glf.FramebufferTextureLayer(0x8D40, GLX_COLOR_ATTACHMENT0, tex, 0, layer);
    else glf.FramebufferTexture2D(0x8D40, GLX_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    for (int k = 0; k < 4; k++) { /* OpenGL's y: up. top left red, top right green, bottom left white, bottom right black */
        p_Enable(GL_SCISSOR_TEST);
        p_Scissor(k & 1 ? w / 2 : 0, k & 2 ? 0 : h / 2, w / 2, h / 2);
        p_ClearColor(k == 0 || k == 2, k == 1 || k == 2, k == 2 ? 1.0f : blue, 1);
        p_Clear(GL_COLOR_BUFFER_BIT);
    }
    p_Disable(GL_SCISSOR_TEST);
    glf.BindFramebuffer(0x8D40, 0);
    glf.DeleteFramebuffers(1, &fbo);
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    DllMain(GetModuleHandleA(NULL), DLL_PROCESS_ATTACH, NULL);

    WNDCLASSA wc = {CS_OWNDC, DefWindowProcA, 0, 0, GetModuleHandleA(NULL), 0, 0, 0, 0, "gl_test"};
    RegisterClassA(&wc);
    HWND win = CreateWindowA("gl_test", "gl_test", WS_OVERLAPPEDWINDOW, 0, 0, 64, 64, 0, 0, wc.hInstance, 0);
    HDC dc = GetDC(win);
    PIXELFORMATDESCRIPTOR pfd = {sizeof pfd, 1, PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, PFD_TYPE_RGBA, 32};
    HMODULE gl = LoadLibraryA("opengl32.dll");
    HGLRC (WINAPI *create)(HDC) = (void *)GetProcAddress(gl, "wglCreateContext");
    BOOL (WINAPI *make)(HDC, HGLRC) = (void *)GetProcAddress(gl, "wglMakeCurrent");
    void *(WINAPI *proc)(const char *) = (void *)GetProcAddress(gl, "wglGetProcAddress");
    p_ClearColor = (void *)GetProcAddress(gl, "glClearColor"), p_Clear = (void *)GetProcAddress(gl, "glClear");
    p_Scissor = (void *)GetProcAddress(gl, "glScissor"), p_Enable = (void *)GetProcAddress(gl, "glEnable");
    p_Disable = (void *)GetProcAddress(gl, "glDisable"), p_GetError = (void *)GetProcAddress(gl, "glGetError");
    SetPixelFormat(dc, ChoosePixelFormat(dc, &pfd), &pfd);
    HGLRC rc = create(dc);
    make(dc, rc);
    HGLRC (WINAPI *attribs)(HDC, HGLRC, const int *) = proc("wglCreateContextAttribsARB");
    if (attribs) { /* an OpenGL 4.1 core context, as SDL gives a modern game */
        const int want[] = {0x2091, 4, 0x2092, 1, 0x9126, 1, 0x2094, 2, 0}; /* macOS wants it forward compatible */
        HGLRC core = attribs(dc, NULL, want);
        if (core) make(dc, rc = core);
    }
    printf("     OpenGL %s\n", (const char *)((const GLubyte *(WINAPI *)(GLenum))GetProcAddress(gl, "glGetString"))(GL_VERSION));

    /* the extension is listed and taken: the report's error was -9 here */
    uint32_t n = 0;
    XrExtensionProperties props[16];
    w_EnumerateInstanceExtensionProperties(NULL, 0, &n, NULL);
    for (uint32_t i = 0; i < 16; i++) props[i] = (XrExtensionProperties){XR_TYPE_EXTENSION_PROPERTIES};
    w_EnumerateInstanceExtensionProperties(NULL, n, &n, props);
    BOOL listed = FALSE;
    for (uint32_t i = 0; i < n; i++) listed |= !strcmp(props[i].extensionName, XR_KHR_OPENGL_ENABLE_EXTENSION_NAME);
    CHECK(listed, "XR_KHR_opengl_enable is listed");
    const char *ext[] = {XR_KHR_OPENGL_ENABLE_EXTENSION_NAME};
    XrInstanceCreateInfo ic = {XR_TYPE_INSTANCE_CREATE_INFO};
    ic.enabledExtensionCount = 1, ic.enabledExtensionNames = ext;
    XrInstance instance;
    CHECK(w_CreateInstance(&ic, &instance) == XR_SUCCESS, "xrCreateInstance with XR_KHR_opengl_enable");
    /* A second instance while this one lives (UEVR in a game with VR of its own, EXD 660) */
    const char *d3d[] = {XR_KHR_D3D11_ENABLE_EXTENSION_NAME};
    XrInstanceCreateInfo second = {XR_TYPE_INSTANCE_CREATE_INFO};
    second.enabledExtensionCount = 1, second.enabledExtensionNames = d3d;
    strcpy(second.applicationInfo.applicationName, "Another");
    XrInstance other = 0;
    CHECK(w_CreateInstance(&second, &other) == XR_ERROR_LIMIT_REACHED && ext_opengl && !ext_d3d11, "a refused second instance leaves the first as it was");
    CHECK(gvrOwnVr() == 0, "an instance alone isn't VR of the game's own");
    GET(xrGetOpenGLGraphicsRequirementsKHR); GET(xrCreateSession); GET(xrEnumerateSwapchainFormats); GET(xrCreateSwapchain);
    GET(xrEnumerateSwapchainImages); GET(xrAcquireSwapchainImage); GET(xrWaitSwapchainImage); GET(xrReleaseSwapchainImage);
    GET(xrBeginFrame); GET(xrEndFrame); GET(xrDestroySwapchain); GET(xrDestroySession);
    XrGraphicsRequirementsOpenGLKHR req = {XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_KHR};
    CHECK(xrGetOpenGLGraphicsRequirementsKHR(instance, 1, &req) == XR_SUCCESS && req.minApiVersionSupported <= XR_MAKE_VERSION(3, 3, 0) &&
          req.maxApiVersionSupported >= XR_MAKE_VERSION(4, 5, 0), "OpenGL 3.3 to 4.5 is in range");
    XrGraphicsBindingOpenGLWin32KHR b = {XR_TYPE_GRAPHICS_BINDING_OPENGL_WIN32_KHR, NULL, dc, rc};
    XrSessionCreateInfo sc = {XR_TYPE_SESSION_CREATE_INFO, &b};
    XrSession session = 0;
    CHECK(xrCreateSession(instance, &sc, &session) == XR_SUCCESS, "a session on the game's OpenGL context");
    if (!session) return printf("gl_test: no session\n"), 1;
    CHECK(glf.GetCurrentContext() == rc, "the game's context is current again");
    strcpy(second.applicationInfo.applicationName, "UEVR_EXD-Win64-Shipping");
    CHECK(gvrOwnVr() == 1, "a session is: UEVR's loader stays out");
    CHECK(w_CreateInstance(&second, &other) == XR_ERROR_LIMIT_REACHED && ext_opengl && m_instance == (UINT64)instance, "UEVR doesn't get a running game's place");

    int64_t formats[16];
    CHECK(xrEnumerateSwapchainFormats(session, 0, &n, NULL) == XR_SUCCESS && n == 4, "four formats (%u)", n);
    CHECK(xrEnumerateSwapchainFormats(session, 16, &n, formats) == XR_SUCCESS && formats[0] == GLX_SRGB8_ALPHA8 && formats[1] == GLX_RGBA8 &&
          formats[2] == GLX_RGBA16F && formats[3] == GLX_RGB10_A2, "OpenGL's formats in PS5XR's order, no depth");
    XrSwapchain chain[4];
    XrSwapchainCreateInfo ci = {XR_TYPE_SWAPCHAIN_CREATE_INFO};
    ci.sampleCount = ci.faceCount = ci.arraySize = 1, ci.mipCount = 1, ci.format = DXGI_FORMAT_R8G8B8A8_UNORM;
    ci.width = 130, ci.height = 70, ci.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT;
    CHECK(xrCreateSwapchain(session, &ci, &chain[0]) == XR_ERROR_SWAPCHAIN_FORMAT_UNSUPPORTED, "a D3D format isn't OpenGL's");
    static const struct { int64_t gl; VkFormat vk; unsigned bytes; int layers; uint8_t red[8], half[8]; } k[] = {
        {GLX_SRGB8_ALPHA8, VK_FORMAT_R8G8B8A8_SRGB, 4, 1, {255, 0, 128, 255}, {0}},
        {GLX_RGBA8, VK_FORMAT_R8G8B8A8_UNORM, 4, 1, {255, 0, 128, 255}, {0}},
        {GLX_RGB10_A2, VK_FORMAT_A2B10G10R10_UNORM_PACK32, 4, 2, {0xff, 0x03, 0x00, 0xe0}, {0}},
        {GLX_RGBA16F, VK_FORMAT_R16G16B16A16_SFLOAT, 8, 1, {0x00, 0x3c, 0x00, 0x00, 0x00, 0x38, 0x00, 0x3c}, {0}},
    };
    for (int f = 0; f < 4; f++) {
        uint32_t count = 0, index = 9;
        ci.format = k[f].gl, ci.arraySize = (uint32_t)k[f].layers, m_bytes = k[f].bytes;
        CHECK(xrCreateSwapchain(session, &ci, &chain[f]) == XR_SUCCESS && m_chain[f].format == k[f].vk, "format %#x reaches PS5XR as %d", (int)k[f].gl, k[f].vk);
        CHECK(xrEnumerateSwapchainImages(chain[f], 0, &count, NULL) == XR_SUCCESS && count == 2, "two images");
        XrSwapchainImageOpenGLKHR image[2] = {{XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_KHR}, {XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_KHR}};
        CHECK(xrEnumerateSwapchainImages(chain[f], 2, &count, (void *)image) == XR_SUCCESS && image[0].image && image[1].image && image[0].image != image[1].image,
              "two OpenGL textures");
        for (int frame = 0; frame < 3; frame++) { /* each image once, and the first again */
            const int before = m_released;
            /* state of the game's that has to be as it was */
            GLuint mine;
            GLint a = 0, r = 0, p = 0;
            glf.GenBuffers(1, &mine);
            glf.BindBuffer(GLX_PIXEL_PACK_BUFFER, mine);
            glf.PixelStorei(GL_PACK_ALIGNMENT, 2), glf.PixelStorei(GLX_PACK_ROW_LENGTH, 7);
            CHECK(xrAcquireSwapchainImage(chain[f], NULL, &index) == XR_SUCCESS && index == (uint32_t)(frame & 1), "image %u", index);
            XrSwapchainImageWaitInfo wi = {XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
            xrWaitSwapchainImage(chain[f], &wi);
            for (int l = 0; l < k[f].layers; l++)
                draw(image[index].image, k[f].layers, l, 130, 70, l ? 1.0f : f == 0 ? 128 / 255.0f : 0.5f);
            CHECK(xrReleaseSwapchainImage(chain[f], NULL) == XR_SUCCESS, "released");
            CHECK(m_released == before, "PS5XR has it only when the copy is done");
            glf.GetIntegerv(GLX_PIXEL_PACK_BUFFER_BINDING, &p), glf.GetIntegerv(GL_PACK_ALIGNMENT, &a), glf.GetIntegerv(GLX_PACK_ROW_LENGTH, &r);
            CHECK((GLuint)p == mine && a == 2 && r == 7 && !p_GetError(), "the game's OpenGL state is as it was, no error");
            glf.BindBuffer(GLX_PIXEL_PACK_BUFFER, 0), glf.DeleteBuffers(1, &mine);
            glf.PixelStorei(GL_PACK_ALIGNMENT, 4), glf.PixelStorei(GLX_PACK_ROW_LENGTH, 0);
            XrCompositionLayerProjectionView v[2] = {{XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW}, {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW}};
            v[0].subImage = (XrSwapchainSubImage){chain[f], {{0, 0}, {130, 70}}, 0};
            v[1].subImage = (XrSwapchainSubImage){chain[f], {{10, 5}, {50, 20}}, 0};
            XrCompositionLayerProjection pl = {XR_TYPE_COMPOSITION_LAYER_PROJECTION, NULL, 0, (XrSpace)1, 2, v};
            XrCompositionLayerQuad q = {XR_TYPE_COMPOSITION_LAYER_QUAD};
            q.subImage = (XrSwapchainSubImage){chain[f], {{0, 50}, {130, 20}}, 0};
            const XrCompositionLayerBaseHeader *ls[] = {(void *)&pl, (void *)&q};
            XrFrameEndInfo end = {XR_TYPE_FRAME_END_INFO, NULL, 1, XR_ENVIRONMENT_BLEND_MODE_OPAQUE, 2, ls};
            XrFrameBeginInfo bi = {XR_TYPE_FRAME_BEGIN_INFO};
            xrBeginFrame(session, &bi);
            CHECK(xrEndFrame(session, &end) == XR_SUCCESS && m_released == before + 1 && !m_end_held, "the image is PS5XR's before the frame is");
            CHECK(m_layers == 2 && m_view[0].subImage.imageRect.offset.y == 0 && m_view[0].subImage.imageRect.extent.height == 70 &&
                  m_view[1].subImage.imageRect.offset.x == 10 && m_view[1].subImage.imageRect.offset.y == 45 && m_quad.subImage.imageRect.offset.y == 0,
                  "rectangles from the top: %d %d %d", m_view[0].subImage.imageRect.offset.y, m_view[1].subImage.imageRect.offset.y, m_quad.subImage.imageRect.offset.y);
            CHECK(v[1].subImage.imageRect.offset.y == 5, "the game's own layers aren't written to");
            /* GL clears a framebuffer of an sRGB texture without conversion unless the game turns it on */
            int alike = 1;
            for (unsigned i = 0; i < k[f].bytes; i++)
                alike &= abs((int)m_pixel[f][0][0][i] - (int)k[f].red[i]) <= (k[f].bytes == 4 && f < 2 ? 1 : k[f].red[i] == 0xe0 ? 1 : 0);
            CHECK(alike, "%#x: top left is red: %02x %02x %02x %02x %02x %02x %02x %02x", (int)k[f].gl, m_pixel[f][0][0][0], m_pixel[f][0][0][1], m_pixel[f][0][0][2],
                  m_pixel[f][0][0][3], m_pixel[f][0][0][4], m_pixel[f][0][0][5], m_pixel[f][0][0][6], m_pixel[f][0][0][7]);
            if (f < 2)
                CHECK(m_pixel[f][0][1][1] == 255 && !m_pixel[f][0][1][0] && m_pixel[f][0][2][0] == 255 && m_pixel[f][0][2][1] == 255 && m_pixel[f][0][2][2] == 255 &&
                      !m_pixel[f][0][3][0] && !m_pixel[f][0][3][1], "the other corners: green, white, black");
            if (k[f].layers > 1)
                CHECK(m_pixel[f][1][0][0] == 0xff && m_pixel[f][1][0][3] == 0xff, "the second layer is its own picture");
        }
        /* released and acquired again within a frame: the first picture goes first */
        const int before = m_released;
        xrAcquireSwapchainImage(chain[f], NULL, &index), xrReleaseSwapchainImage(chain[f], NULL);
        CHECK(xrAcquireSwapchainImage(chain[f], NULL, &index) == XR_SUCCESS && m_released == before + 1, "acquired twice in a frame");
        xrReleaseSwapchainImage(chain[f], NULL);
        CHECK(xrReleaseSwapchainImage(chain[f], NULL) == XR_ERROR_CALL_ORDER_INVALID, "released twice is an error");
        XrFrameEndInfo none = {XR_TYPE_FRAME_END_INFO, NULL, 1, XR_ENVIRONMENT_BLEND_MODE_OPAQUE, 0, NULL};
        CHECK(xrEndFrame(session, &none) == XR_SUCCESS && m_released == before + 2, "a frame without layers");
    }
    /* a thread with no context of its own (a game that lets its context go before xrEndFrame) */
    make(NULL, NULL);
    uint32_t index;
    const int before = m_released;
    CHECK(xrAcquireSwapchainImage(chain[1], NULL, &index) == XR_SUCCESS && xrReleaseSwapchainImage(chain[1], NULL) == XR_SUCCESS, "no context current");
    XrFrameEndInfo none = {XR_TYPE_FRAME_END_INFO, NULL, 1, XR_ENVIRONMENT_BLEND_MODE_OPAQUE, 0, NULL};
    CHECK(xrEndFrame(session, &none) == XR_SUCCESS && m_released == before + 1 && !glf.GetCurrentContext(), "and none after");
    make(dc, rc);
    for (int f = 0; f < 4; f++) CHECK(xrDestroySwapchain(chain[f]) == XR_SUCCESS, "swapchain gone");
    CHECK(xrDestroySession(session) == XR_SUCCESS && !p_GetError() && !g_locked, "session gone, no OpenGL error left");
    /* no session: UEVR takes the place of an instance that only asked about the headset */
    CHECK(gvrOwnVr() == 0 && w_CreateInstance(&second, &other) == XR_SUCCESS && other != instance && ext_d3d11 && !ext_opengl, "UEVR gets an idle instance's place");
    CHECK(w_DestroyInstance(instance) == XR_ERROR_HANDLE_INVALID && m_instance == (UINT64)other, "the old handle is refused");
    CHECK(w_DestroyInstance(other) == XR_SUCCESS && w_CreateInstance(&ic, &instance) == XR_SUCCESS, "gone, and a new one");
    printf(fails ? "GL TEST: %d of %d FAILED\n" : "GL TEST PASS (%d checks)\n", fails ? fails : checks, checks);
    return fails != 0;
}
