/* SPDX-License-Identifier: GPL-3.0-or-later */
/* OpenGL games (XR_KHR_opengl_enable), included by wineopenxr.c.
 *
 * PS5XR takes Vulkan images, and Mesa's OpenGL (Zink) and DXVK each have a Vulkan device of their own, with no memory
 * the two can share: the PS5's driver has no VK_KHR_external_memory_win32. So an OpenGL session is a D3D11 one on a
 * DXVK device made here. The game draws into OpenGL textures; a released one is read into a pixel buffer, and goes
 * to the D3D11 swapchain image as the frame ends (OpenComposite's OpenGL bridge does the same for OpenVR games).
 * The copy waits for xrEndFrame because it waits for the GPU: with both eyes asked for by then it waits once.
 *
 * OpenGL's first row is the bottom one, D3D's the top: the copy turns the picture over, and the layers' rectangles,
 * which an OpenGL game measures from the bottom, are turned with it.
 *
 * Time Crisis VR and Time Crisis 2 VR (reports 637, 638): "xrCreateInstance -9 ... select an OpenXR runtime with
 * OpenGL support". */
#ifndef WINEOPENXR_GL_H
#define WINEOPENXR_GL_H
#include <GL/gl.h>

enum {
    GLX_READ_FRAMEBUFFER = 0x8CA8, GLX_READ_FRAMEBUFFER_BINDING = 0x8CAA, GLX_COLOR_ATTACHMENT0 = 0x8CE0,
    GLX_PIXEL_PACK_BUFFER = 0x88EB, GLX_PIXEL_PACK_BUFFER_BINDING = 0x88ED, GLX_STREAM_READ = 0x88E1,
    GLX_MAP_READ_BIT = 1, GLX_PACK_ROW_LENGTH = 0x0D02, GLX_PACK_SKIP_ROWS = 0x0D03, GLX_PACK_SKIP_PIXELS = 0x0D04,
    GLX_TEXTURE_2D_ARRAY = 0x8C1A, GLX_TEXTURE_BINDING_2D_ARRAY = 0x8C1D, GLX_TEXTURE_MAX_LEVEL = 0x813D,
    GLX_HALF_FLOAT = 0x140B, GLX_UNSIGNED_INT_2_10_10_10_REV = 0x8368, GLX_CLAMP_TO_EDGE = 0x812F,
    GLX_SRGB8_ALPHA8 = 0x8C43, GLX_RGBA8 = 0x8058, GLX_RGB10_A2 = 0x8059, GLX_RGBA16F = 0x881A, GLX_RGBA32F = 0x8814,
};

/* what an OpenGL game may ask for: the D3D11 swapchain behind it, and how a pixel is read so that its bytes are the
 * D3D11 format's */
static const struct { GLenum gl; DXGI_FORMAT dxgi; GLenum layout, type; unsigned bytes; } gl_formats[] = {
    {GLX_SRGB8_ALPHA8, DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, GL_RGBA, GL_UNSIGNED_BYTE, 4},
    {GLX_RGBA8, DXGI_FORMAT_R8G8B8A8_UNORM, GL_RGBA, GL_UNSIGNED_BYTE, 4},
    {GLX_RGBA16F, DXGI_FORMAT_R16G16B16A16_FLOAT, GL_RGBA, GLX_HALF_FLOAT, 8},
    {GLX_RGB10_A2, DXGI_FORMAT_R10G10B10A2_UNORM, GL_RGBA, GLX_UNSIGNED_INT_2_10_10_10_REV, 4},
    {GLX_RGBA32F, DXGI_FORMAT_R32G32B32A32_FLOAT, GL_RGBA, GL_FLOAT, 16},
};

static int gl_format_of(int64_t gl)
{
    for (size_t i = 0; i < ARRAYSIZE(gl_formats); i++)
        if (gl_formats[i].gl == (GLenum)gl && gl == (int64_t)(GLenum)gl)
            return (int)i;
    return -1;
}

/* -- opengl32, the one the game has loaded: not imported, as a D3D game's process has no use for it ---------------- */
static struct {
    BOOL ok;
    HGLRC (WINAPI *GetCurrentContext)(void);
    HDC (WINAPI *GetCurrentDC)(void);
    BOOL (WINAPI *MakeCurrent)(HDC, HGLRC);
    PROC (WINAPI *GetProcAddress)(LPCSTR);
    void (WINAPI *GetIntegerv)(GLenum, GLint *);
    void (WINAPI *BindTexture)(GLenum, GLuint);
    void (WINAPI *GenTextures)(GLsizei, GLuint *);
    void (WINAPI *DeleteTextures)(GLsizei, const GLuint *);
    void (WINAPI *TexParameteri)(GLenum, GLenum, GLint);
    void (WINAPI *TexImage2D)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *);
    void (WINAPI *PixelStorei)(GLenum, GLint);
    void (WINAPI *ReadPixels)(GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *);
    /* OpenGL 3: from the game's own context */
    void (WINAPI *TexImage3D)(GLenum, GLint, GLint, GLsizei, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *);
    void (WINAPI *GenFramebuffers)(GLsizei, GLuint *);
    void (WINAPI *DeleteFramebuffers)(GLsizei, const GLuint *);
    void (WINAPI *BindFramebuffer)(GLenum, GLuint);
    void (WINAPI *FramebufferTexture2D)(GLenum, GLenum, GLenum, GLuint, GLint);
    void (WINAPI *FramebufferTextureLayer)(GLenum, GLenum, GLuint, GLint, GLint);
    void (WINAPI *GenBuffers)(GLsizei, GLuint *);
    void (WINAPI *DeleteBuffers)(GLsizei, const GLuint *);
    void (WINAPI *BindBuffer)(GLenum, GLuint);
    void (WINAPI *BufferData)(GLenum, ptrdiff_t, const void *, GLenum);
    void *(WINAPI *MapBufferRange)(GLenum, ptrdiff_t, ptrdiff_t, GLbitfield);
    GLboolean (WINAPI *UnmapBuffer)(GLenum);
} glf;

static BOOL gl_load_core(void)
{
    HMODULE gl = LoadLibraryA("opengl32.dll");
    if (glf.GetCurrentContext)
        return TRUE;
    if (!gl)
        return FALSE;
#define G(field, name) { FARPROC p = GetProcAddress(gl, name); if (!p) return FALSE; memcpy(&glf.field, &p, sizeof p); }
    G(GetCurrentDC, "wglGetCurrentDC") G(MakeCurrent, "wglMakeCurrent") G(GetProcAddress, "wglGetProcAddress")
    G(GetIntegerv, "glGetIntegerv") G(BindTexture, "glBindTexture") G(GenTextures, "glGenTextures")
    G(DeleteTextures, "glDeleteTextures") G(TexParameteri, "glTexParameteri") G(TexImage2D, "glTexImage2D")
    G(PixelStorei, "glPixelStorei") G(ReadPixels, "glReadPixels") G(GetCurrentContext, "wglGetCurrentContext")
#undef G
    return TRUE;
}

/* with a context of the game's current */
static BOOL gl_load_three(void)
{
    if (glf.ok)
        return TRUE;
#define G(name) { PROC p = glf.GetProcAddress("gl" #name); if (!p) { wlog("OpenGL: no gl" #name); return FALSE; } memcpy(&glf.name, &p, sizeof p); }
    G(TexImage3D) G(GenFramebuffers) G(DeleteFramebuffers) G(BindFramebuffer) G(FramebufferTexture2D)
    G(FramebufferTextureLayer) G(GenBuffers) G(DeleteBuffers) G(BindBuffer) G(BufferData) G(MapBufferRange) G(UnmapBuffer)
#undef G
    return glf.ok = TRUE;
}

/* The session's context is current inside, the thread's own again after. A context that is current on another thread
 * can't be taken: the one current here is used then, which shares the game's textures. */
typedef struct { HDC dc; HGLRC rc; BOOL changed; } gl_scope;
static BOOL gl_enter(HDC dc, HGLRC rc, gl_scope *g)
{
    g->dc = glf.GetCurrentDC(), g->rc = glf.GetCurrentContext(), g->changed = FALSE;
    if (g->rc == rc)
        return TRUE;
    if (glf.MakeCurrent(dc, rc))
        return g->changed = TRUE;
    if (!g->rc)
        return FALSE;
    return glf.MakeCurrent(g->dc, g->rc);
}
static void gl_leave(gl_scope *g)
{
    if (g->changed)
        glf.MakeCurrent(g->rc ? g->dc : NULL, g->rc);
}

/* -- a swapchain's OpenGL half -------------------------------------------------------------------------------------- */
typedef struct gl_chain {
    int format;                      /* in gl_formats */
    GLuint tex[IMAGES_MAX], pbo;
    ID3D11Texture2D *staging;        /* the picture on its way into the D3D11 image, a slice per layer */
    BOOL pending;                    /* a released image whose copy has not been finished ... */
    uint32_t index;                  /* ... this one */
} gl_chain;

static size_t gl_layer_bytes(const XrSwapchainCreateInfo *info, int format)
{
    return (size_t)info->width * info->height * gl_formats[format].bytes;
}

/* the game's textures, the pixel buffer and the staging texture; the context is current */
static BOOL gl_make(gl_chain *g, const XrSwapchainCreateInfo *info, uint32_t count, ID3D11Device *device)
{
    const GLenum target = info->arraySize > 1 ? GLX_TEXTURE_2D_ARRAY : GL_TEXTURE_2D;
    const GLenum layout = gl_formats[g->format].layout, type = gl_formats[g->format].type;
    D3D11_TEXTURE2D_DESC desc = {0};
    GLint bound = 0, pack = 0;
    glf.GetIntegerv(target == GL_TEXTURE_2D ? GL_TEXTURE_BINDING_2D : GLX_TEXTURE_BINDING_2D_ARRAY, &bound);
    glf.GenTextures((GLsizei)count, g->tex);
    for (uint32_t i = 0; i < count; i++) {
        glf.BindTexture(target, g->tex[i]);
        for (uint32_t m = 0; m < info->mipCount; m++) {
            const GLsizei w = info->width >> m ? (GLsizei)(info->width >> m) : 1, h = info->height >> m ? (GLsizei)(info->height >> m) : 1;
            if (target == GL_TEXTURE_2D)
                glf.TexImage2D(target, (GLint)m, (GLint)gl_formats[g->format].gl, w, h, 0, layout, type, NULL);
            else
                glf.TexImage3D(target, (GLint)m, (GLint)gl_formats[g->format].gl, w, h, (GLsizei)info->arraySize, 0, layout, type, NULL);
        }
        /* complete without further mip levels, as the game may sample it too (its window's mirror) */
        glf.TexParameteri(target, GLX_TEXTURE_MAX_LEVEL, (GLint)info->mipCount - 1);
        glf.TexParameteri(target, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glf.TexParameteri(target, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glf.TexParameteri(target, GL_TEXTURE_WRAP_S, GLX_CLAMP_TO_EDGE);
        glf.TexParameteri(target, GL_TEXTURE_WRAP_T, GLX_CLAMP_TO_EDGE);
    }
    glf.BindTexture(target, (GLuint)bound);
    glf.GetIntegerv(GLX_PIXEL_PACK_BUFFER_BINDING, &pack);
    glf.GenBuffers(1, &g->pbo);
    glf.BindBuffer(GLX_PIXEL_PACK_BUFFER, g->pbo);
    glf.BufferData(GLX_PIXEL_PACK_BUFFER, (ptrdiff_t)(gl_layer_bytes(info, g->format) * info->arraySize), NULL, GLX_STREAM_READ);
    glf.BindBuffer(GLX_PIXEL_PACK_BUFFER, (GLuint)pack);
    desc.Width = info->width, desc.Height = info->height;
    desc.MipLevels = 1, desc.ArraySize = info->arraySize;
    desc.Format = gl_formats[g->format].dxgi;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_STAGING;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    return g->pbo && SUCCEEDED(ID3D11Device_CreateTexture2D(device, &desc, NULL, &g->staging));
}

static void gl_free(gl_chain *g, uint32_t count, BOOL context)
{
    if (context && glf.ok) {
        glf.DeleteTextures((GLsizei)count, g->tex);
        glf.DeleteBuffers(1, &g->pbo);
    }
    if (g->staging) ID3D11Texture2D_Release(g->staging);
    free(g);
}

/* ask for a released image's pixels: the GPU copies them once the game's drawing is done */
static void gl_read(gl_chain *g, const XrSwapchainCreateInfo *info, uint32_t index)
{
    const GLenum names[] = {GL_PACK_ALIGNMENT, GLX_PACK_ROW_LENGTH, GLX_PACK_SKIP_ROWS, GLX_PACK_SKIP_PIXELS};
    GLint kept[4] = {0}, fb = 0, pack = 0;
    GLuint fbo = 0; /* a framebuffer belongs to one context, and the game may release from another */
    glf.GetIntegerv(GLX_READ_FRAMEBUFFER_BINDING, &fb);
    glf.GetIntegerv(GLX_PIXEL_PACK_BUFFER_BINDING, &pack);
    for (int i = 0; i < 4; i++) {
        glf.GetIntegerv(names[i], &kept[i]);
        glf.PixelStorei(names[i], i ? 0 : 1);
    }
    glf.GenFramebuffers(1, &fbo);
    glf.BindFramebuffer(GLX_READ_FRAMEBUFFER, fbo);
    glf.BindBuffer(GLX_PIXEL_PACK_BUFFER, g->pbo);
    for (uint32_t layer = 0; layer < info->arraySize; layer++) {
        if (info->arraySize > 1)
            glf.FramebufferTextureLayer(GLX_READ_FRAMEBUFFER, GLX_COLOR_ATTACHMENT0, g->tex[index], 0, (GLint)layer);
        else
            glf.FramebufferTexture2D(GLX_READ_FRAMEBUFFER, GLX_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g->tex[index], 0);
        glf.ReadPixels(0, 0, (GLsizei)info->width, (GLsizei)info->height, gl_formats[g->format].layout, gl_formats[g->format].type,
                       (void *)(ULONG_PTR)(gl_layer_bytes(info, g->format) * layer));
    }
    glf.BindBuffer(GLX_PIXEL_PACK_BUFFER, (GLuint)pack);
    glf.BindFramebuffer(GLX_READ_FRAMEBUFFER, (GLuint)fb);
    glf.DeleteFramebuffers(1, &fbo);
    for (int i = 0; i < 4; i++)
        glf.PixelStorei(names[i], kept[i]);
    g->pending = TRUE, g->index = index;
}

/* the asked pixels into the D3D11 image, the right way up */
static BOOL gl_write(gl_chain *g, const XrSwapchainCreateInfo *info, ID3D11DeviceContext *ctx, ID3D11Texture2D *image)
{
    const size_t row = (size_t)info->width * gl_formats[g->format].bytes, layer_bytes = gl_layer_bytes(info, g->format);
    const uint8_t *pixels;
    GLint pack = 0;
    BOOL ok = FALSE;
    glf.GetIntegerv(GLX_PIXEL_PACK_BUFFER_BINDING, &pack);
    glf.BindBuffer(GLX_PIXEL_PACK_BUFFER, g->pbo);
    pixels = glf.MapBufferRange(GLX_PIXEL_PACK_BUFFER, 0, (ptrdiff_t)(layer_bytes * info->arraySize), GLX_MAP_READ_BIT);
    for (uint32_t layer = 0; pixels && layer < info->arraySize; layer++) {
        D3D11_MAPPED_SUBRESOURCE to;
        if (FAILED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)g->staging, layer, D3D11_MAP_WRITE, 0, &to)))
            break;
        for (uint32_t y = 0; y < info->height; y++)
            memcpy((uint8_t *)to.pData + (size_t)y * to.RowPitch, pixels + layer_bytes * layer + (size_t)(info->height - 1 - y) * row, row);
        ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)g->staging, layer);
        ID3D11DeviceContext_CopySubresourceRegion(ctx, (ID3D11Resource *)image, layer * info->mipCount, 0, 0, 0,
                                                  (ID3D11Resource *)g->staging, layer, NULL);
        ok = layer + 1 == info->arraySize;
    }
    if (pixels)
        glf.UnmapBuffer(GLX_PIXEL_PACK_BUFFER);
    glf.BindBuffer(GLX_PIXEL_PACK_BUFFER, (GLuint)pack);
    return ok;
}

/* -- layers: rectangles measured from the bottom ------------------------------------------------------------------- */
static swapchain *swapchain_of(XrSwapchain h);
static void gl_turn(XrSwapchainSubImage *sub)
{
    const swapchain *c = swapchain_of(sub->swapchain);
    if (c)
        sub->imageRect.offset.y = (int32_t)c->info.height - sub->imageRect.offset.y - sub->imageRect.extent.height;
}

typedef union {
    XrCompositionLayerBaseHeader base;
    XrCompositionLayerProjection projection;
    XrCompositionLayerQuad quad;
    XrCompositionLayerCylinderKHR cylinder;
    XrCompositionLayerEquirectKHR equirect;
    XrCompositionLayerEquirect2KHR equirect2;
} gl_layer;
enum { GL_LAYERS_MAX = 32, GL_VIEWS_MAX = 4 };
typedef struct gl_frame {
    XrFrameEndInfo info;
    const XrCompositionLayerBaseHeader *list[GL_LAYERS_MAX];
    gl_layer layer[GL_LAYERS_MAX];
    XrCompositionLayerProjectionView view[GL_LAYERS_MAX][GL_VIEWS_MAX];
} gl_frame;

/* The game's layers are const: a copy with the rectangles turned. Anything else goes on as it is. */
static const XrFrameEndInfo *gl_layers(const XrFrameEndInfo *info, gl_frame *f)
{
    if (!info || !info->layers || info->layerCount > GL_LAYERS_MAX)
        return info;
    f->info = *info;
    f->info.layers = f->list;
    for (uint32_t i = 0; i < info->layerCount; i++) {
        const XrCompositionLayerBaseHeader *from = f->list[i] = info->layers[i];
        gl_layer *to = &f->layer[i];
        if (!from)
            continue;
        switch (from->type) {
        case XR_TYPE_COMPOSITION_LAYER_PROJECTION:
            to->projection = *(const XrCompositionLayerProjection *)from;
            if (to->projection.viewCount > GL_VIEWS_MAX || !to->projection.views)
                continue;
            for (uint32_t v = 0; v < to->projection.viewCount; v++) {
                f->view[i][v] = to->projection.views[v];
                gl_turn(&f->view[i][v].subImage);
            }
            to->projection.views = f->view[i];
            break;
        case XR_TYPE_COMPOSITION_LAYER_QUAD:
            to->quad = *(const XrCompositionLayerQuad *)from;
            gl_turn(&to->quad.subImage);
            break;
        case XR_TYPE_COMPOSITION_LAYER_CYLINDER_KHR:
            to->cylinder = *(const XrCompositionLayerCylinderKHR *)from;
            gl_turn(&to->cylinder.subImage);
            break;
        case XR_TYPE_COMPOSITION_LAYER_EQUIRECT_KHR:
            to->equirect = *(const XrCompositionLayerEquirectKHR *)from;
            gl_turn(&to->equirect.subImage);
            break;
        case XR_TYPE_COMPOSITION_LAYER_EQUIRECT2_KHR:
            to->equirect2 = *(const XrCompositionLayerEquirect2KHR *)from;
            gl_turn(&to->equirect2.subImage);
            break;
        default:
            continue;
        }
        f->list[i] = &to->base;
    }
    return &f->info;
}

#endif
