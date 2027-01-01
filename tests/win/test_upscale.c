/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * test_upscale.c: the upscaler DLL (pc/upscale) in a made-up DirectX 12 game, on whatever GPU Wine or Windows gives it. The
 * game draws a scene small and moves its camera as games do; what comes back is held against the true picture.
 *
 *   test_upscale.exe <the DLL> <scenario> [out.ppm]        with the mock wineopenxr.dll beside the test, but for "flat"
 */
#include "gpu.h"
#include <float.h>
#include <math.h>
#include "ffx/ffx_api_dx12.h"
#include "ffx/ffx_upscale.h"
#include "shaders_dxbc.h"
#include "stand_in.h"
#include "upscale.h"
#include "up_plan.h"

static int failed;
static void expect(bool ok, const char *what, ...)
{
    va_list v;
    va_start(v, what);
    printf(ok ? "ok   " : "FAIL ");
    vprintf(what, v);
    printf("\n");
    fflush(stdout);
    va_end(v);
    failed += !ok;
}

static ID3D12Device *dev;
static ID3D12CommandQueue *queue;
static ID3D12CommandAllocator *alloc;
static ID3D12GraphicsCommandList *cl;
static ID3D12Fence *fence;
static HANDLE event;
static UINT64 fence_at;
static pass draw;
static PfnFfxCreateContext up_create;
static PfnFfxDestroyContext up_destroy;
static PfnFfxConfigure up_configure;
static PfnFfxQuery up_query;
static PfnFfxDispatch up_dispatch;
static gvr_upscale *answer, *seen;
static char *said;

static bool gpu_start(void)
{
    if (FAILED(D3D12CreateDevice(NULL, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)&dev)))
        return false;
    D3D12_COMMAND_QUEUE_DESC q = {D3D12_COMMAND_LIST_TYPE_DIRECT, 0, 0, 0};
    event = CreateEventW(NULL, FALSE, FALSE, NULL);
    return SUCCEEDED(ID3D12Device_CreateCommandQueue(dev, &q, &IID_ID3D12CommandQueue, (void **)&queue)) &&
           SUCCEEDED(ID3D12Device_CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator, (void **)&alloc)) &&
           SUCCEEDED(ID3D12Device_CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc, NULL, &IID_ID3D12GraphicsCommandList, (void **)&cl)) &&
           SUCCEEDED(ID3D12Device_CreateFence(dev, 0, 0, &IID_ID3D12Fence, (void **)&fence)) &&
           gpu_pass(dev, &draw, scene_dxbc, sizeof scene_dxbc, 18, 0, 3);
}
static void submit(void)
{
    ID3D12GraphicsCommandList_Close(cl);
    ID3D12CommandQueue_ExecuteCommandLists(queue, 1, (ID3D12CommandList *const *)&cl);
    ID3D12CommandQueue_Signal(queue, fence, ++fence_at);
    if (ID3D12Fence_GetCompletedValue(fence) < fence_at) {
        ID3D12Fence_SetEventOnCompletion(fence, fence_at, event);
        WaitForSingleObject(event, INFINITE);
    }
    ID3D12CommandAllocator_Reset(alloc);
    ID3D12GraphicsCommandList_Reset(cl, alloc, NULL);
}
static float half(uint16_t h)
{
    const int e = h >> 10 & 31, m = h & 1023;
    const float v = e == 31 ? 65504.0f : e ? ldexpf(1.0f + (float)m / 1024, e - 15) : ldexpf((float)m / 1024, -14);
    return h >> 15 ? -v : v;
}
/* three floats a pixel */
static float *read_picture(ID3D12Resource *t, int w, int h)
{
    const UINT pitch = ((UINT)w * 8 + 255) & ~255u;
    ID3D12Resource *b = NULL;
    D3D12_HEAP_PROPERTIES hp = {.Type = D3D12_HEAP_TYPE_READBACK};
    D3D12_RESOURCE_DESC d = {0};
    d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER, d.Width = (UINT64)pitch * h, d.Height = 1, d.DepthOrArraySize = 1, d.MipLevels = 1;
    d.SampleDesc.Count = 1, d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ID3D12Device_CreateCommittedResource(dev, &hp, 0, &d, D3D12_RESOURCE_STATE_COPY_DEST, NULL, &IID_ID3D12Resource, (void **)&b);
    D3D12_TEXTURE_COPY_LOCATION to = {.pResource = b, .Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT}, from = {.pResource = t, .Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX};
    to.PlacedFootprint.Footprint = (D3D12_SUBRESOURCE_FOOTPRINT){DXGI_FORMAT_R16G16B16A16_FLOAT, (UINT)w, (UINT)h, 1, pitch};
    D3D12_BOX box = {0, 0, 0, (UINT)w, (UINT)h, 1};
    gpu_barrier(cl, t, GPU_WRITE, D3D12_RESOURCE_STATE_COPY_SOURCE);
    ID3D12GraphicsCommandList_CopyTextureRegion(cl, &to, 0, 0, 0, &from, &box);
    gpu_barrier(cl, t, D3D12_RESOURCE_STATE_COPY_SOURCE, GPU_WRITE);
    submit();
    uint8_t *p = NULL;
    float *out = malloc((size_t)w * h * 3 * sizeof *out);
    ID3D12Resource_Map(b, 0, NULL, (void **)&p);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            for (int k = 0; k < 3; k++)
                out[(y * w + x) * 3 + k] = half(((uint16_t *)(p + (size_t)y * pitch))[x * 4 + k]);
    ID3D12Resource_Unmap(b, 0, NULL);
    ID3D12Resource_Release(b);
    return out;
}

/* -- the game -- */
typedef struct { int32_t size[2]; float jitter[2], cam[2], cam_was[2], ball[2], ball_was[2]; int32_t samples; float bright; int32_t show; float shape; } scene;
_Static_assert(sizeof(scene) == 64, "scene.hlsl");
typedef struct {
    int in[2], out[2];
    uint32_t flags;
    float speed[2], bright, shift; /* shift: the eye's place, a share of the picture */
    bool display_motion, moving_jitter, no_ball, own_exposure, in_light; /* in_light: its upscaler adds light, not the game's sRGB numbers */
    ID3D12Resource *color, *depth, *motion, *result, *truth, *exposure;
    ffxContext ctx;
    int frame;
    float jitter_was[2];
    double worst_ms;
    uint32_t error;
} game;

static bool game_start(game *g)
{
    const int m[2] = {g->display_motion ? g->out[0] : g->in[0], g->display_motion ? g->out[1] : g->in[1]};
    g->color = gpu_texture(dev, g->in[0] + 8, g->in[1] + 8, DXGI_FORMAT_R16G16B16A16_FLOAT); /* a texture may be bigger than the picture in it */
    g->depth = gpu_texture(dev, g->in[0] + 8, g->in[1] + 8, DXGI_FORMAT_R32_FLOAT);
    g->motion = gpu_texture(dev, m[0], m[1], DXGI_FORMAT_R16G16_FLOAT);
    g->result = gpu_texture(dev, g->out[0], g->out[1], DXGI_FORMAT_R16G16B16A16_FLOAT);
    g->truth = gpu_texture(dev, g->out[0], g->out[1], DXGI_FORMAT_R16G16B16A16_FLOAT);
    g->exposure = g->own_exposure ? gpu_texture(dev, 1, 1, DXGI_FORMAT_R32_FLOAT) : NULL;
    g->bright = g->bright > 0 ? g->bright : 1;
    struct ffxCreateBackendDX12Desc be = {{FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12, NULL}, dev};
    struct ffxCreateContextDescUpscale d = {{FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE, &be.header}};
    d.flags = g->flags | FFX_UPSCALE_ENABLE_DEPTH_INVERTED | (g->own_exposure ? 0 : FFX_UPSCALE_ENABLE_AUTO_EXPOSURE) |
              (g->display_motion ? FFX_UPSCALE_ENABLE_DISPLAY_RESOLUTION_MOTION_VECTORS : 0) |
              (g->moving_jitter ? FFX_UPSCALE_ENABLE_MOTION_VECTORS_JITTER_CANCELLATION : 0);
    d.maxRenderSize.width = d.maxUpscaleSize.width = (uint32_t)g->out[0], d.maxRenderSize.height = d.maxUpscaleSize.height = (uint32_t)g->out[1];
    return up_create(&g->ctx, &d.header, NULL) == FFX_API_RETURN_OK;
}
static void game_stop(game *g)
{
    if (g->ctx)
        up_destroy(&g->ctx, NULL);
    ID3D12Resource *r[6] = {g->color, g->depth, g->motion, g->result, g->truth, g->exposure};
    for (int i = 0; i < 6; i++)
        if (r[i])
            ID3D12Resource_Release(r[i]);
    memset(g, 0, sizeof *g);
}
static scene scene_at(const game *g, int frame)
{
    scene s = {.samples = 1, .bright = g->bright, .shape = (float)g->out[1] / (float)g->out[0]};
    for (int i = 0; i < 2; i++) {
        s.cam[i] = 0.2f + g->speed[i] * (float)frame, s.cam_was[i] = 0.2f + g->speed[i] * (float)(frame - 1);
        s.ball[i] = 0.5f + 0.2f * sinf((float)frame * 0.02f + (float)i), s.ball_was[i] = 0.5f + 0.2f * sinf((float)(frame - 1) * 0.02f + (float)i);
    }
    if (g->no_ball)
        s.ball[0] = s.ball_was[0] = 9;
    s.cam[0] -= g->shift, s.cam_was[0] -= g->shift, s.ball[0] += g->shift, s.ball_was[0] += g->shift;
    return s;
}
static struct FfxApiResource as_ffx(ID3D12Resource *t, uint32_t state)
{
    const D3D12_RESOURCE_DESC d = ID3D12Resource_GetDesc(t);
    struct FfxApiResource r = {t, {0}, state};
    r.description.type = FFX_API_RESOURCE_TYPE_TEXTURE2D, r.description.usage = FFX_API_RESOURCE_USAGE_UAV;
    r.description.width = (uint32_t)d.Width, r.description.height = d.Height, r.description.depth = 1, r.description.mipCount = 1;
    r.description.format = d.Format == DXGI_FORMAT_R32_FLOAT ? FFX_API_SURFACE_FORMAT_R32_FLOAT :
                           d.Format == DXGI_FORMAT_R16G16_FLOAT ? FFX_API_SURFACE_FORMAT_R16G16_FLOAT : FFX_API_SURFACE_FORMAT_R16G16B16A16_FLOAT;
    return r;
}
typedef struct { void **f; } ngx;
static ngx *ngx_params; /* a game that calls NVIDIA's DLSS */
static ffxReturnCode_t ngx_dispatch(const struct ffxDispatchDescUpscale *d);
static void game_frame(game *g)
{
    scene s = scene_at(g, g->frame);
    int32_t phases = 0;
    struct ffxQueryDescUpscaleGetJitterPhaseCount qp = {{FFX_API_QUERY_DESC_TYPE_UPSCALE_GETJITTERPHASECOUNT, NULL}, (uint32_t)g->in[0], (uint32_t)g->out[0], &phases};
    up_query(&g->ctx, &qp.header);
    struct ffxQueryDescUpscaleGetJitterOffset qj = {{FFX_API_QUERY_DESC_TYPE_UPSCALE_GETJITTEROFFSET, NULL}, g->frame, phases, &s.jitter[0], &s.jitter[1]};
    up_query(&g->ctx, &qj.header);
    s.size[0] = g->in[0], s.size[1] = g->in[1];
    for (int i = 0; i < 2 && g->moving_jitter && g->frame; i++) { /* the camera's own trembling is in the motion */
        const float by = (g->jitter_was[i] - s.jitter[i]) / (float)g->in[i];
        s.cam_was[i] -= by, s.ball_was[i] += by;
    }
    memcpy(g->jitter_was, s.jitter, sizeof s.jitter);
    ID3D12Resource *v[3] = {g->color, g->depth, g->motion};
    scene m = s;
    if (g->display_motion) { /* the motion drawn at the finished size, as some games do */
        m.size[0] = g->out[0], m.size[1] = g->out[1], m.jitter[0] = m.jitter[1] = 0;
        ID3D12Resource *only[3] = {g->truth, NULL, g->motion};
        gpu_run(dev, cl, &draw, only, &m, 16, (UINT)g->out[0], (UINT)g->out[1]);
        v[2] = NULL;
    }
    gpu_run(dev, cl, &draw, v, &s, 16, (UINT)g->in[0], (UINT)g->in[1]);
    ID3D12Resource *in[3] = {g->color, g->depth, g->motion};
    for (int i = 0; i < 3; i++)
        gpu_barrier(cl, in[i], GPU_WRITE, GPU_READ);
    struct ffxDispatchDescUpscale d = {{FFX_API_DISPATCH_DESC_TYPE_UPSCALE, NULL}, cl};
    d.color = as_ffx(g->color, FFX_API_RESOURCE_STATE_COMPUTE_READ);
    d.depth = as_ffx(g->depth, FFX_API_RESOURCE_STATE_COMPUTE_READ);
    d.motionVectors = as_ffx(g->motion, FFX_API_RESOURCE_STATE_COMPUTE_READ);
    d.output = as_ffx(g->result, FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
    if (g->exposure)
        d.exposure = as_ffx(g->exposure, FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
    d.jitterOffset.x = s.jitter[0], d.jitterOffset.y = s.jitter[1];
    d.motionVectorScale.x = (float)g->in[0], d.motionVectorScale.y = (float)g->in[1];
    if (g->display_motion)
        d.motionVectorScale.x = (float)g->out[0], d.motionVectorScale.y = (float)g->out[1];
    d.renderSize.width = (uint32_t)g->in[0], d.renderSize.height = (uint32_t)g->in[1];
    d.upscaleSize.width = (uint32_t)g->out[0], d.upscaleSize.height = (uint32_t)g->out[1];
    d.frameTimeDelta = 11.1f, d.preExposure = 1, d.reset = !g->frame, d.cameraNear = FLT_MAX, d.cameraFar = 0.1f;
    d.cameraFovAngleVertical = 1.7f, d.viewSpaceToMetersFactor = 1;
    LARGE_INTEGER a, b, f;
    QueryPerformanceFrequency(&f), QueryPerformanceCounter(&a);
    const ffxReturnCode_t r = ngx_params ? ngx_dispatch(&d) : up_dispatch(&g->ctx, &d.header);
    QueryPerformanceCounter(&b);
    const double ms = 1e3 * (double)(b.QuadPart - a.QuadPart) / (double)f.QuadPart;
    if (g->frame > 2 && ms > g->worst_ms) /* its own passes are made with the first */
        g->worst_ms = ms;
    g->error = r ? r : g->error;
    for (int i = 0; i < 3; i++)
        gpu_barrier(cl, in[i], GPU_READ, GPU_WRITE);
    submit();
    g->frame++;
}
/* the last frame as it truly was, and the plain way: one small picture stretched */
static float *truth(game *g)
{
    scene s = scene_at(g, g->frame - 1);
    s.size[0] = g->out[0], s.size[1] = g->out[1], s.samples = 4;
    ID3D12Resource *v[3] = {g->truth, NULL, NULL};
    if (!g->in_light) {
        gpu_run(dev, cl, &draw, v, &s, 16, (UINT)g->out[0], (UINT)g->out[1]);
        return read_picture(g->truth, g->out[0], g->out[1]);
    }
    const size_t n = (size_t)g->out[0] * (size_t)g->out[1] * 3;
    float *sum = calloc(n, sizeof *sum);
    s.samples = 1;
    for (int k = 0; k < 4; k++) {
        s.jitter[0] = k & 1 ? 0.25f : -0.25f, s.jitter[1] = k & 2 ? 0.25f : -0.25f;
        gpu_run(dev, cl, &draw, v, &s, 16, (UINT)g->out[0], (UINT)g->out[1]);
        float *p = read_picture(g->truth, g->out[0], g->out[1]);
        for (size_t i = 0; i < n; i++)
            sum[i] += 0.25f * powf(fmaxf(p[i], 0), 2.2f);
        free(p);
    }
    for (size_t i = 0; i < n; i++)
        sum[i] = powf(sum[i], 1 / 2.2f);
    return sum;
}
static float *stretched(game *g)
{
    const int w = g->out[0], h = g->out[1], iw = g->in[0], ih = g->in[1];
    scene s = scene_at(g, g->frame - 1);
    s.size[0] = iw, s.size[1] = ih;
    ID3D12Resource *v[3] = {g->color, g->depth, g->display_motion ? NULL : g->motion};
    gpu_run(dev, cl, &draw, v, &s, 16, (UINT)iw, (UINT)ih);
    float *in = read_picture(g->color, iw, ih), *out = malloc((size_t)w * h * 3 * sizeof *out);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const float fx = fmaxf(((float)x + 0.5f) * (float)iw / (float)w - 0.5f, 0), fy = fmaxf(((float)y + 0.5f) * (float)ih / (float)h - 0.5f, 0);
            const int x0 = (int)fx, y0 = (int)fy, x1 = x0 + 1 < iw ? x0 + 1 : x0, y1 = y0 + 1 < ih ? y0 + 1 : y0;
            for (int k = 0; k < 3; k++) {
                const float a = in[(y0 * iw + x0) * 3 + k], b = in[(y0 * iw + x1) * 3 + k], c = in[(y1 * iw + x0) * 3 + k], d = in[(y1 * iw + x1) * 3 + k];
                out[(y * w + x) * 3 + k] = (a + (b - a) * (fx - (float)x0)) * (1 - fy + (float)y0) + (c + (d - c) * (fx - (float)x0)) * (fy - (float)y0);
            }
        }
    free(in);
    return out;
}
/* Decibels above the error, in a box (shares of the picture) or outside of it, of colours 0..bright */
static double quality(const game *g, const float *a, const float *b, const float box[4], bool outside)
{
    double sum = 0;
    long n = 0;
    for (int y = 4; y < g->out[1] - 4; y++)
        for (int x = 4; x < g->out[0] - 4; x++) {
            const float u = ((float)x + 0.5f) / (float)g->out[0], v = ((float)y + 0.5f) / (float)g->out[1];
            if (box && (u > box[0] && v > box[1] && u < box[2] && v < box[3]) == outside)
                continue;
            for (int k = 0; k < 3; k++) {
                const size_t i = (size_t)(y * g->out[0] + x) * 3 + k;
                const double d = (fmin(a[i] / g->bright, 2) - b[i] / g->bright);
                sum += d * d, n++;
            }
        }
    return n ? 10 * log10((double)n / fmax(sum, 1e-12)) : 0;
}
static void save(const char *path, const float *p, int w, int h, float bright)
{
    FILE *f = path ? fopen(path, "wb") : NULL;
    if (!f)
        return;
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int i = 0; i < w * h * 3; i++)
        fputc((int)(255 * powf(fminf(fmaxf(p[i] / bright, 0), 1), 1 / 2.2f) + 0.5f), f);
    fclose(f);
}
static bool said_so(const char *what) { return said && strstr(said, what); }

/* One run of `frames`, against the stretched picture. Returns the gain in decibels. */
static double run_game(game *g, int frames, const char *name, const char *out, double least)
{
    for (int i = 0; i < frames; i++)
        game_frame(g);
    float *got = read_picture(g->result, g->out[0], g->out[1]), *real = truth(g), *plain = stretched(g);
    for (size_t i = 0; g->in_light && i < (size_t)g->out[0] * (size_t)g->out[1] * 3; i++) /* and it is judged by the light */
        got[i] = powf(fmaxf(got[i], 0), 2.2f), real[i] = powf(real[i], 2.2f), plain[i] = powf(fmaxf(plain[i], 0), 2.2f);
    const double q = quality(g, got, real, NULL, false), p = quality(g, plain, real, NULL, false);
    expect(!g->error && q - p >= least, "%s: %.1f dB, stretched %.1f dB (%+.1f, at least %+.1f)%s, longest call %.1f ms", name, q, p, q - p, least, g->error ? " ERROR" : "", g->worst_ms);
    if (out) {
        char path[MAX_PATH];
        snprintf(path, sizeof path, "%s-%s.ppm", out, name);
        for (char *c = path; *c; c++)
            *c = *c == ' ' ? '_' : *c;
        save(path, got, g->out[0], g->out[1], g->bright);
        if (strstr(name, "still") || strstr(name, "0.0 0.0")) {
            snprintf(path, sizeof path, "%s-truth%d.ppm", out, g->in[0]), save(path, real, g->out[0], g->out[1], g->bright);
            snprintf(path, sizeof path, "%s-stretched%d.ppm", out, g->in[0]), save(path, plain, g->out[0], g->out[1], g->bright);
        }
    }
    free(got), free(real), free(plain);
    return q - p;
}

/* -- a game with NVIDIA's DLSS in it: OptiScaler stands where nvngx.dll is looked for, and turns these calls into AMD's -- */
/* Microsoft's compiler lays overloads out the other way round: Set(void*), (12), (11), (int), (uint), (double), (float), (ull), then Get */
static void ngx_ptr(ngx *p, const char *k, void *v) { ((void(*)(ngx *, const char *, void *))p->f[1])(p, k, v); }
static void ngx_int(ngx *p, const char *k, int v) { ((void(*)(ngx *, const char *, int))p->f[3])(p, k, v); }
static void ngx_uint(ngx *p, const char *k, unsigned v) { ((void(*)(ngx *, const char *, unsigned))p->f[4])(p, k, v); }
static void ngx_float(ngx *p, const char *k, float v) { ((void(*)(ngx *, const char *, float))p->f[6])(p, k, v); }
static int (*ngx_evaluate)(ID3D12GraphicsCommandList *, void *, ngx *, void *);
static int (*ngx_create)(ID3D12GraphicsCommandList *, int, ngx *, void **);
static void *ngx_feature;

static bool ngx_start(void)
{
    HMODULE m = LoadLibraryA("nvngx.dll");
    int (*init)(unsigned long long, const wchar_t *, ID3D12Device *, const void *, int) = m ? (void *)GetProcAddress(m, "NVSDK_NGX_D3D12_Init") : NULL;
    int (*params)(ngx **) = m ? (void *)GetProcAddress(m, "NVSDK_NGX_D3D12_AllocateParameters") : NULL;
    ngx_create = m ? (void *)GetProcAddress(m, "NVSDK_NGX_D3D12_CreateFeature") : NULL;
    ngx_evaluate = m ? (void *)GetProcAddress(m, "NVSDK_NGX_D3D12_EvaluateFeature") : NULL;
    if (!init || !params || !ngx_create || !ngx_evaluate)
        return false;
    const int a = init(1234, L".", dev, NULL, 0x15), b = params(&ngx_params);
    printf("NGX init %x, parameters %x\n", a, b);
    return a == 1 && b == 1 && ngx_params;
}
static ffxReturnCode_t ngx_dispatch(const struct ffxDispatchDescUpscale *d)
{
    ngx *p = ngx_params;
    if (!ngx_feature) {
        ngx_uint(p, "Width", d->renderSize.width), ngx_uint(p, "Height", d->renderSize.height);
        ngx_uint(p, "OutWidth", d->upscaleSize.width), ngx_uint(p, "OutHeight", d->upscaleSize.height);
        ngx_int(p, "PerfQualityValue", 0), ngx_uint(p, "CreationNodeMask", 1), ngx_uint(p, "VisibilityNodeMask", 1);
        ngx_int(p, "DLSS.Feature.Create.Flags", 1 | 2 | 8 | 64); /* HDR, small motion, depth inverted, its own exposure */
        const int r = ngx_create(d->commandList, 1, p, &ngx_feature);
        printf("NGX feature %x\n", r);
        if (r != 1)
            return (ffxReturnCode_t)r;
    }
    ngx_ptr(p, "Color", d->color.resource), ngx_ptr(p, "Depth", d->depth.resource);
    ngx_ptr(p, "MotionVectors", d->motionVectors.resource), ngx_ptr(p, "Output", d->output.resource);
    ngx_float(p, "Jitter.Offset.X", d->jitterOffset.x), ngx_float(p, "Jitter.Offset.Y", d->jitterOffset.y);
    ngx_float(p, "MV.Scale.X", d->motionVectorScale.x), ngx_float(p, "MV.Scale.Y", d->motionVectorScale.y);
    ngx_float(p, "Sharpness", 0), ngx_int(p, "Reset", d->reset), ngx_float(p, "FrameTimeDeltaInMsec", d->frameTimeDelta);
    ngx_uint(p, "DLSS.Render.Subrect.Dimensions.Width", d->renderSize.width), ngx_uint(p, "DLSS.Render.Subrect.Dimensions.Height", d->renderSize.height);
    ngx_float(p, "DLSS.Pre.Exposure", 1), ngx_float(p, "DLSS.Exposure.Scale", 1);
    const int r = ngx_evaluate(d->commandList, ngx_feature, p, NULL);
    return r == 1 ? FFX_API_RETURN_OK : (ffxReturnCode_t)r;
}

/* -- QSSR's half on a made-up console (mock_qssr.h) -- */
static struct { int32_t alive, makes, draws, calls, objects; uint32_t in[2], out[2], flags; float near_z, far_z, sharpness, pre_exposure; int32_t exposure, resets; } *console;
static int (*console_left)(void);
static void until_used(game *g, int back_end, int extra)
{
    for (int i = 0; i < 600 && seen->used != back_end; i++)
        game_frame(g), Sleep(2);
    for (int i = 0; i < extra; i++)
        game_frame(g);
}
static void qssr_scenario(const char *what, const char *out)
{
    answer->where = UP_WHOLE, answer->backend = 5; /* only for who picks it */
    if (!strcmp(what, "qssr") || !strcmp(what, "qssrsizes")) {
        static const struct { const char *name; game g; double least; bool sizes; } runs[] = {
            {"qssr, moving", {.in = {800, 832}, .out = {1600, 1664}, .flags = FFX_UPSCALE_ENABLE_HIGH_DYNAMIC_RANGE}, 1.0},
            {"qssr, motion at the finished size", {.in = {800, 832}, .out = {1600, 1664}, .display_motion = true}, 1.0},
            {"qssr, jitter in the motion", {.in = {800, 832}, .out = {1600, 1664}, .moving_jitter = true}, 1.0},
            {"qssr, no multiple of 8", {.in = {803, 829}, .out = {1603, 1661}}, 1.0, true},
            {"qssr, 1.5x", {.in = {1067, 1109}, .out = {1600, 1664}}, 0.5, true},
            {"qssr, 1.5x in sRGB", {.in = {1067, 1109}, .out = {1600, 1664}, .flags = FFX_UPSCALE_ENABLE_NON_LINEAR_COLORSPACE | FFX_UPSCALE_ENABLE_DEPTH_INFINITE, .in_light = true}, 0.5, true},
            {"qssr, more than it draws", {.in = {1100, 1146}, .out = {2200, 2292}}, 0.5, true},
            {"qssr, the game's exposure", {.in = {800, 832}, .out = {1600, 1664}, .flags = FFX_UPSCALE_ENABLE_HIGH_DYNAMIC_RANGE, .own_exposure = true}, 1.0},
        };
        for (size_t i = 0; i < sizeof runs / sizeof *runs; i++) {
            game g = runs[i].g;
            if (runs[i].sizes != !strcmp(what, "qssrsizes"))
                continue;
            g.speed[0] = 0.00216f, g.speed[1] = 0.00085f, g.no_ball = true; /* the stand-in has no eye for what comes out from behind it */
            game_start(&g);
            until_used(&g, UP_QSSR, 0);
            g.frame = 0; /* a cut: how long QSSR took to start must not decide which picture is compared */
            run_game(&g, 40, runs[i].name, out, runs[i].least);
            expect(seen->used == UP_QSSR && console->calls == console->draws && console->draws >= 40, "QSSR drew it: %d pictures, %d of its own commands run", console->draws, console->calls);
            const uint32_t *most = g.out[1] > 2160 ? (const uint32_t[2]){2072, 2160} : (const uint32_t[2]){(uint32_t)(g.out[0] + 7) / 8 * 8, (uint32_t)(g.out[1] + 7) / 8 * 8};
            expect(console->out[0] == most[0] && console->out[1] == most[1], "%dx%d is drawn as %ux%u from %ux%u", g.out[0], g.out[1], console->out[0], console->out[1], console->in[0], console->in[1]);
            expect(console->flags == (1u | (g.own_exposure ? 0 : 2u)) && console->exposure == g.own_exposure && fabsf(console->near_z - 0.1f) < 1e-6f && isinf(console->far_z) && console->pre_exposure == 1, "it is told: flags %x, near %g, far %g, exposure %d", console->flags, (double)console->near_z, (double)console->far_z, console->exposure);
            game_stop(&g);
            console->draws = console->calls = 0;
        }
        expect(console->resets == 8, "one start and the game's one cut each (%d)", console->resets);
    } else if (!strcmp(what, "qssrfit")) {
        /* a game's picture bigger than what it draws: the next best, and QSSR again as soon as it fits */
        game g = {.in = {2100, 2188}, .out = {2200, 2292}, .speed = {0.002f, 0}, .flags = FFX_UPSCALE_ENABLE_HIGH_DYNAMIC_RANGE};
        game_start(&g);
        until_used(&g, UP_FSR4, 3);
        expect(seen->used == UP_FSR4 && seen->has >> UP_QSSR & 1 && said_so("QSSR doesn't draw 2200x2292") && !g.error, "a picture 2188 high: FSR 4 draws it, QSSR stays (used %d, has %x)", seen->used, seen->has);
        answer->where = UP_EYES;
        until_used(&g, UP_QSSR, 12);
        expect(seen->used == UP_QSSR && seen->parts == 1 && console->out[1] <= 2160, "and QSSR the part where the eyes are, %ux%u from %ux%u", console->out[0], console->out[1], console->in[0], console->in[1]);
        const int resets = console->resets;
        answer->at[0][0] -= 0.15f, answer->at[1][0] -= 0.15f; /* as far apart as before: the part's size stays */
        for (int i = 0; i < 5; i++)
            game_frame(&g);
        expect(console->resets == resets, "its memory goes along with the eyes");
        answer->backend = 1;
        until_used(&g, UP_FSR4, 3);
        expect(seen->used == UP_FSR4, "the player picks FSR 4");
        answer->backend = 5;
        until_used(&g, UP_QSSR, 3);
        expect(seen->used == UP_QSSR && !g.error, "and QSSR by name");
        answer->backend = 0;
        until_used(&g, UP_FSR4, 3);
        expect(seen->used == UP_FSR4 && seen->has >> UP_QSSR & 1 && !g.error, "the best there is leaves QSSR out, though it's there");
        game_stop(&g);
    } else if (!strcmp(what, "qssrdepth")) { /* the depth arrives where it belongs */
        game g = {.in = {803, 829}, .out = {1603, 1661}, .flags = FFX_UPSCALE_ENABLE_HIGH_DYNAMIC_RANGE};
        game_start(&g);
        until_used(&g, UP_QSSR, 3);
        const scene s = scene_at(&g, g.frame - 1);
        float *p = read_picture(g.result, g.out[0], g.out[1]);
        int off = 0, ball = 0;
        for (int y = 0; y < g.out[1]; y++)
            for (int x = 0; x < g.out[0]; x++) {
                const float u = ((float)x + 0.5f) / (float)g.out[0] - s.ball[0], v = (((float)y + 0.5f) / (float)g.out[1] - s.ball[1]) * s.shape, r = sqrtf(u * u + v * v);
                const float is = p[(size_t)(y * g.out[0] + x) * 3], should = r < 0.1f ? 0.5f : 0.1f;
                ball += r < 0.1f;
                off += fabsf(r - 0.1f) > 0.002f && fabsf(is - should) > 0.01f;
            }
        free(p);
        expect(seen->used == UP_QSSR && ball > 1000 && !off, "the depth is where the picture is (%d of %d wrong)", off, g.out[0] * g.out[1]);
        game_stop(&g);
    } else { /* something is missing or stops: the next best draws, and the game hears of nothing */
        game g = {.in = {800, 832}, .out = {1600, 1664}, .speed = {0.002f, 0}, .flags = FFX_UPSCALE_ENABLE_HIGH_DYNAMIC_RANGE};
        const char *how = getenv("MOCK_QSSR");
        static const struct { const char *how, *says; } words[] = {{"nolib", "can't be opened"}, {"nomake", "no memory for QSSR"}, {"nodraw", "draws no picture (0x8a8a000e)"},
            {"nodoor", "no way into the driver"}, {"table", "in a way we don't know"}, {"address", "by another address"}};
        game_start(&g);
        until_used(&g, UP_FSR4, 3);
        expect(seen->used == UP_FSR4 && !(seen->has >> UP_QSSR & 1) && !g.error, "%s: FSR 4 draws instead (used %d, has %x)", how, seen->used, seen->has);
        for (size_t i = 0; i < sizeof words / sizeof *words; i++)
            if (!strcmp(words[i].how, how))
                expect(said_so(words[i].says), "and the log says why");
        run_game(&g, 20, "after it", NULL, 0.0);
        game_stop(&g);
    }
    Sleep(300); /* what a thread still makes is let go by it */
    expect(!console_left(), "nothing is left over (%d)", console_left());
    expect(!said_so("WRONG"), "a console would take all of it");
    printf("%s", said);
}

int main(int argc, char **argv)
{
    if (argc < 3)
        return 2;
    const char *what = argv[2], *out = argc > 3 ? argv[3] : NULL;
    if (strcmp(what, "flat")) {
        HMODULE m = LoadLibraryA("wineopenxr.dll");
        answer = m ? (void *)GetProcAddress(m, "mock_answer") : NULL, seen = m ? (void *)GetProcAddress(m, "mock_seen") : NULL;
        said = m ? (void *)GetProcAddress(m, "mock_said") : NULL;
        if (!answer || !seen || !said)
            return printf("no mock runtime\n"), 2;
        *answer = (gvr_upscale){.running = 1, .backend = 0, .where = UP_EYES, .part = 0.4f, .at = {{0.6f, 0.5f}, {0.4f, 0.5f}}, .aspect = 0.96f};
    }
    char full[MAX_PATH]; /* a relative one would be looked for beside the DLL first, and there lies the next one */
    GetFullPathNameA(argv[1], sizeof full, full, NULL);
    HMODULE dll = LoadLibraryExA(full, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    up_create = (void *)GetProcAddress(dll, "ffxCreateContext"), up_destroy = (void *)GetProcAddress(dll, "ffxDestroyContext");
    up_configure = (void *)GetProcAddress(dll, "ffxConfigure"), up_query = (void *)GetProcAddress(dll, "ffxQuery");
    up_dispatch = (void *)GetProcAddress(dll, "ffxDispatch");
    if (!up_create || !up_destroy || !up_configure || !up_query || !up_dispatch)
        return printf("the DLL does not load (%lu)\n", GetLastError()), 2;
    if (!gpu_start())
        return printf("SKIP no DirectX 12 here\n"), 77;

    if (!strncmp(what, "qssr", 4)) {
        HMODULE m = GetModuleHandleA("wineopenxr.dll");
        void (*start)(ID3D12Device *) = (void *)GetProcAddress(m, "mock_console");
        console = (void *)GetProcAddress(m, "mock_qssr"), console_left = (void *)GetProcAddress(m, "mock_left");
        start(dev);
        qssr_scenario(what, out);
        printf("%s\n", failed ? "FAILED" : "all ok");
        return failed ? 1 : 0;
    }
    const int SMALL[2] = {800, 832}, BIG[2] = {1600, 1664};
#define MOVING .speed = {0.00216f, 0.00085f} /* 3.5 and 1.4 finished pixels: between them, the hardest */
#define GAME(...) {.in = {SMALL[0], SMALL[1]}, .out = {BIG[0], BIG[1]}, .flags = FFX_UPSCALE_ENABLE_HIGH_DYNAMIC_RANGE, __VA_ARGS__}
    uint64_t n = 1, id = 0;
    const char *version = NULL;
    struct ffxQueryDescGetVersions qv = {{FFX_API_QUERY_DESC_TYPE_GET_VERSIONS, NULL}, FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE, dev, &n, &id, &version};
    const ffxReturnCode_t listed = up_query(NULL, &qv.header);
    expect(listed == FFX_API_RETURN_OK && n == 1 && version && version[0] == '4', "one version, %s", version ? version : "none");

    if (!strcmp(what, "tune")) { /* numbers only: how it fares at several speeds (finished pixels a picture) */
        static const float px[5][2] = {{0, 0}, {0.4f, 0.2f}, {1.5f, 0.5f}, {3.5f, 1.4f}, {12.5f, 4.5f}};
        for (int k = 0; k < 2; k++)
            for (int i = 0; i < 5; i++) {
                game g = GAME(.speed = {px[i][0] / 1600, px[i][1] / 1664});
                if (k)
                    g.in[0] = 1067, g.in[1] = 1109;
                char name[64];
                snprintf(name, sizeof name, "%s, %.1f %.1f", k ? "1.5x" : "2x", (double)px[i][0], (double)px[i][1]);
                game_start(&g), run_game(&g, 34, name, i == 0 ? out : NULL, 0), game_stop(&g);
            }
    }
    if (!strcmp(what, "light")) {
        game g = GAME(.speed = {0, 0});
        expect(game_start(&g), "a context");
        run_game(&g, 40, "light still", out, 2.0);
        expect(said_so("only the light one") && said_so("light, all of 1600x1664, from 800x832"), "the log names the light one: %s", said);
        expect(seen->used == UP_LIGHT && seen->has == 1 && seen->in[0] == 800 && seen->out[1] == 1664 && !seen->parts, "the runtime hears of it");
        game_stop(&g);
        g = (game)GAME(MOVING);
        game_start(&g), run_game(&g, 40, "light moving", out, 1.0), game_stop(&g);
        g = (game)GAME(MOVING, .display_motion = true);
        game_start(&g), run_game(&g, 40, "light, motion at the finished size", out, 1.0), game_stop(&g);
        g = (game)GAME(MOVING, .moving_jitter = true);
        game_start(&g), run_game(&g, 40, "light, jitter in the motion", out, 1.0), game_stop(&g);
        g = (game)GAME(.speed = {0.001f, 0}, .bright = 20000);
        game_start(&g), run_game(&g, 60, "light, a game in real units", out, 1.0), game_stop(&g);
        g = (game){.in = {1067, 1109}, .out = {1600, 1664}, MOVING};
        game_start(&g), run_game(&g, 40, "light, 1.5x, no HDR", out, 0.5), game_stop(&g);
    }
    if (!strcmp(what, "whole") || !strcmp(what, "flat")) { /* with one real or stand-in upscaler */
        if (answer)
            answer->where = UP_WHOLE;
        game g = GAME(MOVING);
        game_start(&g);
        ULONGLONG t0 = GetTickCount64();
        while (GetTickCount64() - t0 < 60000 && !(seen ? seen->used > 0 : g.frame > 300))
            game_frame(&g);
        run_game(&g, 40, "whole", out, 1.0);
        if (seen)
            expect(seen->used > 0 && !seen->parts, "back end %d drew it, %.2f ms: %s", seen->used, (double)seen->ms, said);
        game_stop(&g);
    }
    if (!strcmp(what, "part")) { /* a sharp part where the eyes are, with one real or stand-in upscaler */
        answer->at[0][0] = answer->at[1][0] = 0.35f, answer->at[0][1] = answer->at[1][1] = 0.6f;
        const float box[4] = {0.2f, 0.45f, 0.5f, 0.75f}, rest[4] = {0.1f, 0.35f, 0.6f, 0.85f};
        for (int moving = 0; moving < 3; moving++) {
            /* the stand-in has no eye for what comes out from behind something: the ball is for AMD's own */
            game g = GAME(.speed = {moving ? 0.00216f : 0, moving ? 0.00085f : 0}, .no_ball = !getenv("GVR_UPSCALE_PARTS"));
            game_start(&g);
            ULONGLONG t0 = GetTickCount64();
            while (GetTickCount64() - t0 < 60000 && (seen->used <= 0 || !seen->parts || g.frame < 5))
                game_frame(&g);
            for (int i = 0; i < 60; i++) {
                if (moving == 2) /* the eyes follow something across the picture */
                    answer->at[0][0] = answer->at[1][0] = 0.65f - 0.3f * (float)(i + 1) / 60;
                game_frame(&g);
            }
            float *got = read_picture(g.result, g.out[0], g.out[1]), *real = truth(&g), *plain = stretched(&g);
            const double in = quality(&g, got, real, box, false), in0 = quality(&g, plain, real, box, false);
            const double off = quality(&g, got, real, rest, true), off0 = quality(&g, plain, real, rest, true);
            const char *k[3] = {"still", "moving", "eyes moving"};
            expect(!g.error && in - in0 > (moving ? 1.0 : 2.0) && off - off0 > (moving ? 1.0 : 2.0), "a part, %s: where the eyes are %+.1f dB over stretched (%.1f), around it %+.1f (%.1f)", k[moving], in - in0, in, off - off0, off);
            if (out) {
                char path[MAX_PATH];
                snprintf(path, sizeof path, "%s-part%d.ppm", out, moving), save(path, got, g.out[0], g.out[1], 1);
                snprintf(path, sizeof path, "%s-truth%d.ppm", out, moving), save(path, real, g.out[0], g.out[1], 1);
            }
            if (moving == 2)
                expect(seen->used > 0 && seen->parts == 1, "back end %d, %.2f ms", seen->used, (double)seen->ms);
            free(got), free(real), free(plain);
            game_stop(&g);
        }
        printf("%s", said);
    }
    if (!strcmp(what, "places")) { /* STAND_FSR4=tint: where the AI draws, and what it is told */
        const stand_seen *four = NULL;
        answer->at[0][0] = answer->at[1][0] = 0.35f, answer->at[0][1] = answer->at[1][1] = 0.6f;
        game g = GAME(.speed = {0.002f, 0});
        game_start(&g);
        float v = 0.5f;
        struct ffxConfigureDescUpscaleKeyValue kv = {{FFX_API_CONFIGURE_DESC_TYPE_UPSCALE_KEYVALUE, NULL}, FFX_API_CONFIGURE_UPSCALE_KEY_FVELOCITYFACTOR, 0, &v};
        expect(up_configure(&g.ctx, &kv.header) == FFX_API_RETURN_OK, "a key is taken");
        for (int i = 0; i < 400 && (seen->used <= 0 || i < 12); i++)
            game_frame(&g), Sleep(2);
        char path[MAX_PATH];
        GetModuleFileNameA(dll, path, MAX_PATH);
        strcpy(strrchr(path, '\\') + 1, "fsr4\\gvr_fsr4.dll");
        HMODULE s4 = GetModuleHandleA(path);
        four = s4 ? (void *)GetProcAddress(s4, "stand") : NULL;
        expect(four && seen->used == UP_FSR4 && (seen->has & 0xF) == 7, "the best there is: FSR 4 of FSR 4 and FSR 3 (used %d, has %x)", seen->used, seen->has);
        if (!four)
            return 1;
        for (int step = 0; step < 4; step++) {
            const float at[4][2] = {{0.35f, 0.6f}, {0.1f, 0.1f}, {0.95f, 0.5f}, {0.5f, 0.97f}};
            answer->at[0][0] = answer->at[1][0] = at[step][0], answer->at[0][1] = answer->at[1][1] = at[step][1];
            const int resets = four->resets;
            for (int i = 0; i < 3; i++)
                game_frame(&g);
            float *p = read_picture(g.result, g.out[0], g.out[1]);
            int sn = 0;
            int x0 = 9999, x1 = 0, y0 = 9999, y1 = 0;
            for (int y = 0; y < g.out[1]; y++)
                for (int x = 0; x < g.out[0]; x++) {
                    const float *c = p + (size_t)(y * g.out[0] + x) * 3;
                    if (c[0] == 1 && c[1] == 0 && c[2] == 1) {
                        sn++;
                        x0 = x < x0 ? x : x0, x1 = x > x1 ? x : x1, y0 = y < y0 ? y : y0, y1 = y > y1 ? y : y1;
                    }
                }
            free(p);
            const up_axis wx = up_axis_for(800, 1600, at[step][0], 0.4f, -1), wy = up_axis_for(832, 1664, at[step][1], 0.4f, -1);
            const int rim = 64;
            const bool fits = x0 >= wx.out0 - 16 && x1 < wx.out0 + wx.out_n + 16 && y0 >= wy.out0 - 16 && y1 < wy.out0 + wy.out_n + 16 &&
                              x1 - x0 > wx.out_n - 2 * rim - 32 && y1 - y0 > wy.out_n - 2 * rim - 32;
            expect(fits && sn, "the eyes at %.2f %.2f: the AI's part is %d..%d, %d..%d (asked %d+%d, %d+%d)", (double)at[step][0], (double)at[step][1], x0, x1, y0, y1, wx.out0, wx.out_n, wy.out0, wy.out_n);
            expect(four->resets == resets, "its memory goes along (no reset)");
        }
        expect(four->in[0] == 320 && four->out[0] == 640 && four->in[1] * 2 == four->out[1] && four->mv_scale[0] == 1 && four->mv_scale[1] == 1 && !(four->flags & (FFX_UPSCALE_ENABLE_DISPLAY_RESOLUTION_MOTION_VECTORS | FFX_UPSCALE_ENABLE_MOTION_VECTORS_JITTER_CANCELLATION)) &&
               four->flags & FFX_UPSCALE_ENABLE_HIGH_DYNAMIC_RANGE && four->flags & FFX_UPSCALE_ENABLE_DEPTH_INVERTED, "it is told %ux%u to %ux%u, flags %x", four->in[0], four->in[1], four->out[0], four->out[1], four->flags);
        expect(fabsf(four->fov - 2 * atanf(tanf(0.85f) * (float)four->in[1] / 832)) < 0.001f, "and the part's field of view, %.3f of 1.7", (double)four->fov);
        expect(four->key == FFX_API_CONFIGURE_UPSCALE_KEY_FVELOCITYFACTOR + 1, "and the key");
        answer->where = UP_WHOLE;
        for (int i = 0; i < 400 && (seen->parts || seen->used != UP_FSR4 || i < 12); i++)
            game_frame(&g), Sleep(2);
        game_frame(&g);
        expect(four->out[0] == 1600 && four->in[0] == 800 && four->output == g.result && four->mv_scale[0] == 800 && four->creates == 2, "the whole picture: the game's own call goes through (%ux%u, %d made)", four->out[0], four->out[1], four->creates);
        answer->backend = 2;
        for (int i = 0; i < 400 && seen->used != UP_FSR3; i++)
            game_frame(&g), Sleep(2);
        game_frame(&g);
        expect(seen->used == UP_FSR3, "the player picks FSR 3 while it runs (used %d)", seen->used);
        for (int i = 0; i < 12; i++)
            game_frame(&g);
        expect(four->alive == 0, "FSR 4's are let go (%d left)", four->alive);
        answer->backend = 4;
        for (int i = 0; i < 3; i++)
            game_frame(&g);
        expect(seen->used == UP_LIGHT && !g.error, "the light one at once (used %d)", seen->used);
        answer->backend = 0, answer->running = 0;
        for (int i = 0; i < 3; i++)
            game_frame(&g);
        expect(seen->used == UP_LIGHT, "and before the headset shows the game nothing else is made");
        game_stop(&g);
    }
    if (!strcmp(what, "fail")) { /* STAND_FSR4=nodispatch or nocreate */
        const bool made = strcmp(getenv("STAND_FSR4"), "nocreate") != 0;
        game g = GAME(.speed = {0.002f, 0});
        game_start(&g);
        int four = 0;
        for (int i = 0; i < 600 && seen->used != UP_FSR3; i++)
            game_frame(&g), four += seen->used == UP_FSR4, Sleep(2);
        expect((four > 0) == made && seen->used == UP_FSR3 && !g.error && said_so(made ? "FSR 4: error" : "FSR 4 FAILED") && !(seen->has >> UP_FSR4 & 1), "one that stops is left out, the next best draws (%d pictures before)", four);
        run_game(&g, 30, "after it", NULL, 0.0); /* a stand-in is no better than that */
        printf("%s", said);
        game_stop(&g);
    }
    if (!strcmp(what, "slow")) { /* STAND_FSR4=slow: 1.5 s to make */
        game g = GAME(.speed = {0.002f, 0});
        game_start(&g);
        int before = 0;
        for (int i = 0; i < 2000 && seen->used != UP_FSR4; i++)
            game_frame(&g), before += seen->used == UP_LIGHT, Sleep(5);
        expect(seen->used == UP_FSR4 && before > 10 && g.worst_ms < 250, "the light one draws %d pictures while it is made, longest call %.1f ms", before, g.worst_ms);
        answer->where = UP_WHOLE; /* one more is being made when the game stops */
        for (int i = 0; i < 4; i++)
            game_frame(&g);
        const ULONGLONG t0 = GetTickCount64();
        game_stop(&g);
        expect(GetTickCount64() - t0 < 500, "the game goes on without waiting for it (%llu ms)", GetTickCount64() - t0);
        Sleep(2200);
        char path[MAX_PATH];
        GetModuleFileNameA(dll, path, MAX_PATH);
        strcpy(strrchr(path, '\\') + 1, "fsr4\\gvr_fsr4.dll");
        const stand_seen *four = (void *)GetProcAddress(GetModuleHandleA(path), "stand");
        expect(four && four->creates == 2 && four->alive == 0, "and nothing is left over (%d made, %d left)", four ? four->creates : -1, four ? four->alive : -1);
    }
    if (!strcmp(what, "eyes")) { /* two contexts, told apart by what they show */
        game l = GAME(.speed = {0.002f, 0}, .shift = 0.1f), r = GAME(.speed = {0.002f, 0}, .shift = -0.1f);
        game_start(&l), game_start(&r);
        for (int i = 0; i < 400 && !(said_so("the left eye") && said_so("the right eye")); i++) /* (the GPU says it of one a picture before the other) */
            game_frame(&l), game_frame(&r);
        expect(said_so("the left eye") && said_so("the right eye"), "told apart after %d pictures", l.frame);
        game_frame(&l);
        const bool once = seen->parts == 1;
        char path[MAX_PATH];
        GetModuleFileNameA(dll, path, MAX_PATH);
        strcpy(strrchr(path, '\\') + 1, "fsr4\\gvr_fsr4.dll");
        const stand_seen *four = (void *)GetProcAddress(GetModuleHandleA(path), "stand");
        for (int e = 0; e < 2 && four; e++) {
            game *g = e ? &r : &l;
            game_frame(g);
            float *p = read_picture(g->result, g->out[0], g->out[1]);
            double sx = 0, sn = 0;
            for (int i = 0; i < g->out[0] * g->out[1]; i++)
                if (p[i * 3] == 1 && p[i * 3 + 1] == 0 && p[i * 3 + 2] == 1)
                    sx += i % g->out[0], sn++;
            free(p);
            const double at = sn ? sx / sn / g->out[0] : 0;
            expect(once && fabs(at - (e ? 0.4 : 0.6)) < 0.03, "the %s eye's part is at its own straight ahead: %.2f", e ? "right" : "left", at);
        }
        printf("%s", said);
        game_stop(&l), game_stop(&r);
    }
    if (!strcmp(what, "opti")) { /* OptiScaler beside the test as dxgi.dll, its settings pointing at the DLL */
        if (!ngx_start())
            return printf("no OptiScaler here\n"), 2;
        game g = GAME(MOVING);
        game_start(&g); /* for its jitter; the pictures go through NVIDIA's calls */
        const ULONGLONG t0 = GetTickCount64();
        while (GetTickCount64() - t0 < 60000 && seen->used <= 0 && !g.error)
            game_frame(&g);
        run_game(&g, 40, "through OptiScaler", out, 0.5);
        expect(seen->used == (argc > 4 ? atoi(argv[4]) : UP_FSR4) && seen->in[0] == 800 && seen->out[0] == 1600, "back end %d drew it, %d parts: %s", seen->used, seen->parts, said);
        answer->backend = 4;
        for (int i = 0; i < 3; i++)
            game_frame(&g);
        expect(seen->used == UP_LIGHT && !g.error, "the menu's light one at once");
        printf("%s\n", failed ? "FAILED" : "all ok");
        fflush(stdout);
        TerminateProcess(GetCurrentProcess(), failed ? 1 : 0); /* OptiScaler's own threads: no tidy end is asked of a game */
    }
    if (!strcmp(what, "pair")) { /* both eyes side by side in one picture */
        game g = {.in = {1600, 832}, .out = {3200, 1664}, .flags = FFX_UPSCALE_ENABLE_HIGH_DYNAMIC_RANGE, .speed = {0.001f, 0}};
        game_start(&g);
        for (int i = 0; i < 400 && (seen->used != UP_FSR4 || i < 8); i++)
            game_frame(&g), Sleep(2);
        game_frame(&g);
        float *p = read_picture(g.result, g.out[0], g.out[1]);
        double sx[2] = {0}, sn[2] = {0};
        for (int i = 0; i < g.out[0] * g.out[1]; i++)
            if (p[i * 3] == 1 && p[i * 3 + 1] == 0 && p[i * 3 + 2] == 1) {
                const int x = i % g.out[0], e = x >= 1600;
                sx[e] += x - 1600 * e, sn[e]++;
            }
        free(p);
        expect(seen->parts == 2 && sn[0] && sn[1] && fabs(sx[0] / sn[0] / 1600 - 0.6) < 0.02 && fabs(sx[1] / sn[1] / 1600 - 0.4) < 0.02, "a part in each half: %.2f and %.2f", sn[0] ? sx[0] / sn[0] / 1600 : 0, sn[1] ? sx[1] / sn[1] / 1600 : 0);
        game_stop(&g);
    }
    if (getenv("UPDBG") && said)
        printf("%s", said);
    printf("%s\n", failed ? "FAILED" : "all ok");
    return failed ? 1 : 0;
}
