/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * test_xess.c: QSSR for DirectX 11 games (pc/upscale/gvr_xess.c) in a made-up one, on a real DXVK. The game draws the scene
 * of test_upscale.c small and moves its camera; what comes back is held against the true picture.
 *
 *   test_xess.exe <the DLL> draw|sizes|sent|fail|opti [out.ppm]      with the mock wineopenxr.dll beside the test
 */
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <initguid.h>
#include <windows.h>
#include <d3d11.h>
#include <math.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "shaders_dxbc.h"
#include "upscale.h"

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

/* -- libxess_dx11.dll's interface, as OptiScaler calls it -- */
enum { BIG_MOTION = 1, INVERTED = 2, ENCODED = 64, JITTERED = 128, AUTO_EXPOSURE = 256 };
typedef struct { uint32_t out[2]; int32_t quality; uint32_t flags; } xe_init;
typedef struct { ID3D11Resource *color, *motion, *depth, *exposure, *mask, *out; float jitter[2], scale; uint32_t reset, in[2], at[12]; } xe_draw;
static int (*xe_create)(ID3D11Device *, void **), (*xe_start)(void *, const xe_init *), (*xe_execute)(void *, const xe_draw *), (*xe_destroy)(void *), (*xe_scale)(void *, float, float);

static gvr_upscale *answer, *seen;
static char *said;
static struct { int32_t alive, makes, draws, sends, resets, late; uint32_t in[2], out[2], flags; float near_z, far_z; } *console;
static bool said_so(const char *what) { return strstr(said, what); }

/* -- the GPU -- */
static ID3D11Device *dev;
static ID3D11DeviceContext *cx;
static ID3D11ComputeShader *draw;
static ID3D11Buffer *constants;
static ID3D11Texture2D *texture(int w, int h, DXGI_FORMAT f)
{
    ID3D11Texture2D *t = NULL;
    const D3D11_TEXTURE2D_DESC d = {.Width = (UINT)w, .Height = (UINT)h, .MipLevels = 1, .ArraySize = 1, .Format = f, .SampleDesc = {1, 0},
                                    .BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS};
    const HRESULT hr = ID3D11Device_CreateTexture2D(dev, &d, NULL, &t);
    if (FAILED(hr))
        printf("texture %dx%d format %d: %lx\n", w, h, f, hr);
    return t;
}
static bool gpu_start(void)
{
    const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    const D3D11_BUFFER_DESC b = {.ByteWidth = 64, .BindFlags = D3D11_BIND_CONSTANT_BUFFER};
    return SUCCEEDED(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, &level, 1, D3D11_SDK_VERSION, &dev, NULL, &cx)) &&
           SUCCEEDED(ID3D11Device_CreateComputeShader(dev, scene_dxbc, sizeof scene_dxbc, NULL, &draw)) &&
           SUCCEEDED(ID3D11Device_CreateBuffer(dev, &b, NULL, &constants));
}
static float half(uint16_t h)
{
    const union { uint32_t u; float f; } big = {(h & 0x7FFFu) << 13}, by = {0x77800000}; /* 2^112 */
    return h >> 15 ? -(big.f * by.f) : big.f * by.f;
}
/* three floats a pixel, from its corner `at` on */
static float *read_picture(ID3D11Texture2D *t, int w, int h, const int at[2])
{
    D3D11_TEXTURE2D_DESC d;
    D3D11_MAPPED_SUBRESOURCE m = {0};
    ID3D11Texture2D *b = NULL;
    ID3D11Texture2D_GetDesc(t, &d);
    d.Usage = D3D11_USAGE_STAGING, d.BindFlags = 0, d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    float *out = calloc((size_t)w * (size_t)h * 3, sizeof *out);
    if (FAILED(ID3D11Device_CreateTexture2D(dev, &d, NULL, &b)))
        return out;
    ID3D11DeviceContext_CopyResource(cx, (ID3D11Resource *)b, (ID3D11Resource *)t);
    ID3D11DeviceContext_Map(cx, (ID3D11Resource *)b, 0, D3D11_MAP_READ, 0, &m);
    for (int y = 0; y < h && m.pData; y++)
        for (int x = 0; x < w; x++)
            for (int k = 0; k < 3; k++) {
                const uint8_t *const p = (const uint8_t *)m.pData + (size_t)(y + at[1]) * m.RowPitch;
                out[(y * w + x) * 3 + k] = d.Format == DXGI_FORMAT_R16G16B16A16_FLOAT ? half(((const uint16_t *)p)[(x + at[0]) * 4 + k]) : (float)p[(x + at[0]) * 4 + k] / 255;
            }
    ID3D11DeviceContext_Unmap(cx, (ID3D11Resource *)b, 0);
    ID3D11Texture2D_Release(b);
    return out;
}

/* -- the game -- */
typedef struct { int32_t size[2]; float jitter[2], cam[2], cam_was[2], ball[2], ball_was[2]; int32_t samples; float bright; int32_t show; float shape; } scene;
_Static_assert(sizeof(scene) == 64, "scene.hlsl");
typedef struct {
    int in[2], out[2];
    uint32_t flags;
    int at[2];     /* where in its texture the game wants the finished picture */
    bool bytes;    /* 8 bits a colour, as shown: what a game without HDR has */
    bool ball;
    ID3D11Texture2D *color, *depth, *motion, *result, *truth;
    void *ctx;
    int frame, error;
    float jitter_was[2];
} game;

static scene scene_at(const game *g, int frame)
{
    scene s = {.samples = 1, .bright = 1, .shape = (float)g->out[1] / (float)g->out[0]};
    static const float speed[2] = {0.00216f, 0.00085f};
    for (int i = 0; i < 2; i++) {
        s.cam[i] = 0.2f + speed[i] * (float)frame, s.cam_was[i] = 0.2f + speed[i] * (float)(frame - 1);
        s.ball[i] = s.ball_was[i] = g->ball ? 0.5f : 9;
    }
    return s;
}
static void run(const scene *s, ID3D11Texture2D *const t[3])
{
    ID3D11UnorderedAccessView *v[3] = {0}, *none[3] = {0};
    for (int i = 0; i < 3; i++)
        if (t[i])
            ID3D11Device_CreateUnorderedAccessView(dev, (ID3D11Resource *)t[i], NULL, &v[i]);
    ID3D11DeviceContext_UpdateSubresource(cx, (ID3D11Resource *)constants, 0, NULL, s, 0, 0);
    ID3D11DeviceContext_CSSetShader(cx, draw, NULL, 0);
    ID3D11DeviceContext_CSSetConstantBuffers(cx, 0, 1, &constants);
    ID3D11DeviceContext_CSSetUnorderedAccessViews(cx, 0, 3, v, NULL);
    ID3D11DeviceContext_Dispatch(cx, (UINT)(s->size[0] + 7) / 8, (UINT)(s->size[1] + 7) / 8, 1);
    ID3D11DeviceContext_CSSetUnorderedAccessViews(cx, 0, 3, none, NULL);
    for (int i = 0; i < 3; i++)
        if (v[i])
            ID3D11UnorderedAccessView_Release(v[i]);
}
static void game_textures(game *g)
{
    const DXGI_FORMAT f = g->bytes ? DXGI_FORMAT_R8G8B8A8_UNORM : DXGI_FORMAT_R16G16B16A16_FLOAT;
    g->color = texture(g->in[0] + 8, g->in[1] + 8, f);
    g->depth = texture(g->in[0] + 8, g->in[1] + 8, DXGI_FORMAT_R32_FLOAT);
    g->motion = texture(g->flags & BIG_MOTION ? g->out[0] : g->in[0], g->flags & BIG_MOTION ? g->out[1] : g->in[1], DXGI_FORMAT_R16G16_FLOAT);
    g->result = texture(g->out[0] + g->at[0], g->out[1] + g->at[1], f);
    g->truth = texture(g->out[0], g->out[1], f);
}
static int game_start(game *g)
{
    game_textures(g);
    return xe_create(dev, &g->ctx);
}
static int game_init(game *g)
{
    const xe_init i = {{(uint32_t)g->out[0], (uint32_t)g->out[1]}, 103, g->flags | INVERTED | AUTO_EXPOSURE | (g->bytes ? ENCODED : 0)};
    return xe_start(g->ctx, &i);
}
static void game_stop(game *g)
{
    if (g->ctx)
        xe_destroy(g->ctx);
    ID3D11Texture2D *const t[5] = {g->color, g->depth, g->motion, g->result, g->truth};
    ULONG held = 0;
    for (int i = 0; i < 5; i++)
        if (t[i])
            held += ID3D11Texture2D_Release(t[i]);
    expect(!held, "the game's textures are its own again");
    memset(g, 0, sizeof *g);
}
static float halton(int i, int base)
{
    float f = 1, r = 0;
    for (; i; i /= base)
        f /= (float)base, r += f * (float)(i % base);
    return r;
}
typedef struct { void **f; } ngx;
static ngx *ngx_params; /* a game that calls NVIDIA's DLSS */
static int ngx_dispatch(const game *g, const scene *s, const float mv[2]);
static void game_frame(game *g)
{
    scene s = scene_at(g, g->frame);
    const float mv[2] = {(float)(g->flags & BIG_MOTION ? g->out : g->in)[0], (float)(g->flags & BIG_MOTION ? g->out : g->in)[1]};
    s.jitter[0] = halton(g->frame % 32 + 1, 2) - 0.5f, s.jitter[1] = halton(g->frame % 32 + 1, 3) - 0.5f;
    memcpy(s.size, g->in, sizeof s.size);
    for (int i = 0; i < 2 && (g->flags & JITTERED) && g->frame; i++) /* the camera's own trembling is in the motion */
        s.cam_was[i] -= (g->jitter_was[i] - s.jitter[i]) / (float)g->in[i];
    memcpy(g->jitter_was, s.jitter, sizeof s.jitter);
    if (g->flags & BIG_MOTION) {
        scene m = s;
        memcpy(m.size, g->out, sizeof m.size), m.jitter[0] = m.jitter[1] = 0;
        run(&m, (ID3D11Texture2D *const[3]){NULL, NULL, g->motion});
    }
    run(&s, (ID3D11Texture2D *const[3]){g->color, g->depth, g->flags & BIG_MOTION ? NULL : g->motion});
    if (ngx_params) {
        g->error |= ngx_dispatch(g, &s, mv) != 1;
    } else {
        const xe_draw d = {(ID3D11Resource *)g->color, (ID3D11Resource *)g->motion, (ID3D11Resource *)g->depth, NULL, NULL, (ID3D11Resource *)g->result,
                           {s.jitter[0], s.jitter[1]}, 1, !g->frame, {(uint32_t)g->in[0], (uint32_t)g->in[1]}, {[10] = (uint32_t)g->at[0], [11] = (uint32_t)g->at[1]}};
        xe_scale(g->ctx, mv[0], mv[1]);
        g->error |= xe_execute(g->ctx, &d);
    }
    g->frame++;
}
static double quality(const game *g, const float *a, const float *b)
{
    double sum = 0;
    for (int y = 4; y < g->out[1] - 4; y++)
        for (int x = 4 * 3; x < (g->out[0] - 4) * 3; x++) {
            const double d = a[y * g->out[0] * 3 + x] - b[y * g->out[0] * 3 + x];
            sum += d * d;
        }
    return 10 * log10((double)(g->out[1] - 8) * (g->out[0] - 8) * 3 / fmax(sum, 1e-12));
}
static void save(const char *path, const char *name, const float *p, int w, int h)
{
    char full[MAX_PATH];
    snprintf(full, sizeof full, "%s-%s.ppm", path, name);
    for (char *c = full; *c; c++)
        *c = *c == ' ' ? '_' : *c;
    FILE *f = path ? fopen(full, "wb") : NULL;
    if (!f)
        return;
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int i = 0; i < w * h * 3; i++)
        fputc((int)(255 * powf(fminf(fmaxf(p[i], 0), 1), 1 / 2.2f) + 0.5f), f);
    fclose(f);
}
/* `frames` more, against the game's picture stretched; the gain in decibels */
static double run_game(game *g, int frames, const char *name, const char *out, double least)
{
    static const int corner[2] = {0, 0};
    for (int i = 0; i < frames; i++)
        game_frame(g);
    scene s = scene_at(g, g->frame - 1);
    memcpy(s.size, g->out, sizeof s.size), s.samples = 4;
    run(&s, (ID3D11Texture2D *const[3]){g->truth, NULL, NULL});
    float *got = read_picture(g->result, g->out[0], g->out[1], g->at), *real = read_picture(g->truth, g->out[0], g->out[1], corner);
    float *in = read_picture(g->color, g->in[0], g->in[1], corner), *plain = malloc((size_t)g->out[0] * (size_t)g->out[1] * 3 * sizeof *plain);
    for (int y = 0; y < g->out[1]; y++)
        for (int x = 0; x < g->out[0]; x++) {
            const float fx = fmaxf(((float)x + 0.5f) * (float)g->in[0] / (float)g->out[0] - 0.5f, 0), fy = fmaxf(((float)y + 0.5f) * (float)g->in[1] / (float)g->out[1] - 0.5f, 0);
            const int x0 = (int)fx, y0 = (int)fy, x1 = x0 + 1 < g->in[0] ? x0 + 1 : x0, y1 = y0 + 1 < g->in[1] ? y0 + 1 : y0;
            for (int k = 0; k < 3; k++) {
                const float a = in[(y0 * g->in[0] + x0) * 3 + k], b = in[(y0 * g->in[0] + x1) * 3 + k], c = in[(y1 * g->in[0] + x0) * 3 + k], d = in[(y1 * g->in[0] + x1) * 3 + k];
                plain[(y * g->out[0] + x) * 3 + k] = (a + (b - a) * (fx - (float)x0)) * (1 - fy + (float)y0) + (c + (d - c) * (fx - (float)x0)) * (fy - (float)y0);
            }
        }
    const double q = quality(g, got, real), p = quality(g, plain, real);
    expect(!g->error && q - p >= least, "%s: %.1f dB, stretched %.1f dB (%+.1f, at least %+.1f)%s", name, q, p, q - p, least, g->error ? " ERROR" : "");
    if (out)
        save(out, name, got, g->out[0], g->out[1]);
    free(got), free(real), free(in), free(plain);
    return q - p;
}

/* -- a game with NVIDIA's DLSS in it: OptiScaler stands where nvngx.dll is looked for (test_upscale.c) -- */
static int (*ngx_evaluate)(ID3D11DeviceContext *, void *, ngx *, void *);
static int (*ngx_create)(ID3D11DeviceContext *, int, ngx *, void **);
static void ngx_tex(ngx *p, const char *k, ID3D11Texture2D *v) { ((void(*)(ngx *, const char *, void *))p->f[2])(p, k, v); }
static void ngx_int(ngx *p, const char *k, int v) { ((void(*)(ngx *, const char *, int))p->f[3])(p, k, v); }
static void ngx_uint(ngx *p, const char *k, unsigned v) { ((void(*)(ngx *, const char *, unsigned))p->f[4])(p, k, v); }
static void ngx_float(ngx *p, const char *k, float v) { ((void(*)(ngx *, const char *, float))p->f[6])(p, k, v); }
static bool ngx_start(void)
{
    HMODULE m = LoadLibraryA("nvngx.dll");
    int (*init)(unsigned long long, const wchar_t *, ID3D11Device *, const void *, int) = m ? (void *)GetProcAddress(m, "NVSDK_NGX_D3D11_Init") : NULL;
    int (*params)(ngx **) = m ? (void *)GetProcAddress(m, "NVSDK_NGX_D3D11_AllocateParameters") : NULL;
    ngx_create = m ? (void *)GetProcAddress(m, "NVSDK_NGX_D3D11_CreateFeature") : NULL;
    ngx_evaluate = m ? (void *)GetProcAddress(m, "NVSDK_NGX_D3D11_EvaluateFeature") : NULL;
    if (!init || !params || !ngx_create || !ngx_evaluate)
        return false;
    const int a = init(1234, L".", dev, NULL, 0x15), b = params(&ngx_params);
    printf("NGX init %x, parameters %x\n", a, b);
    return a == 1 && b == 1 && ngx_params;
}
static int ngx_dispatch(const game *g, const scene *s, const float mv[2])
{
    static void *feature;
    ngx *const p = ngx_params;
    if (!feature) {
        ngx_uint(p, "Width", (unsigned)g->in[0]), ngx_uint(p, "Height", (unsigned)g->in[1]);
        ngx_uint(p, "OutWidth", (unsigned)g->out[0]), ngx_uint(p, "OutHeight", (unsigned)g->out[1]), ngx_int(p, "PerfQualityValue", 0);
        ngx_int(p, "DLSS.Feature.Create.Flags", 1 | 2 | 8 | 64); /* HDR, small motion, depth inverted, its own exposure */
        const int r = ngx_create(cx, 1, p, &feature);
        printf("NGX feature %x\n", r);
        if (r != 1)
            return r;
    }
    ngx_tex(p, "Color", g->color), ngx_tex(p, "Depth", g->depth), ngx_tex(p, "MotionVectors", g->motion), ngx_tex(p, "Output", g->result);
    ngx_float(p, "Jitter.Offset.X", s->jitter[0]), ngx_float(p, "Jitter.Offset.Y", s->jitter[1]);
    ngx_float(p, "MV.Scale.X", mv[0]), ngx_float(p, "MV.Scale.Y", mv[1]), ngx_float(p, "Sharpness", 0), ngx_int(p, "Reset", !g->frame);
    ngx_float(p, "FrameTimeDeltaInMsec", 11.1f), ngx_float(p, "DLSS.Pre.Exposure", 1), ngx_float(p, "DLSS.Exposure.Scale", 1);
    ngx_uint(p, "DLSS.Render.Subrect.Dimensions.Width", (unsigned)g->in[0]), ngx_uint(p, "DLSS.Render.Subrect.Dimensions.Height", (unsigned)g->in[1]);
    return ngx_evaluate(cx, feature, p, NULL);
}

int main(int argc, char **argv)
{
    if (argc < 3)
        return 2;
    const char *what = argv[2], *out = argc > 3 ? argv[3] : NULL, *how = getenv("MOCK_QSSR");
    HMODULE m = LoadLibraryA("wineopenxr.dll");
    answer = m ? (void *)GetProcAddress(m, "mock_answer") : NULL, seen = m ? (void *)GetProcAddress(m, "mock_seen") : NULL;
    said = m ? (void *)GetProcAddress(m, "mock_said") : NULL, console = m ? (void *)GetProcAddress(m, "mock_xess") : NULL;
    if (!answer || !seen || !said || !console)
        return printf("no mock runtime\n"), 2;
    *answer = (gvr_upscale){.running = 1};
    if (!strcmp(what, "opti")) { /* OptiScaler beside the test as dxgi.dll, its settings pointing at the DLL */
        if (!gpu_start() || !ngx_start())
            return printf("no OptiScaler here\n"), 2;
        game g = {.in = {400, 416}, .out = {800, 832}};
        game_textures(&g);
        run_game(&g, 24, "through OptiScaler", out, how && !strcmp(how, "nolib") ? 0 : 1.5);
        if (how && !strcmp(how, "nolib"))
            expect(!console->draws && said_so("can't be opened"), "no library: AMD's FSR 2 drew it");
        else
            expect(seen->used == UP_QSSR && console->draws >= 24 && console->sends == console->draws && console->in[0] == 400 && console->out[1] == 832,
                   "a DLSS call of DirectX 11 is drawn by QSSR (%d, %d drawn)", seen->used, console->draws);
        expect(!said_so("WRONG"), "a console would take all of it");
        printf("%s%s\n", said, failed ? "FAILED" : "all ok");
        fflush(stdout);
        TerminateProcess(GetCurrentProcess(), failed ? 1 : 0); /* OptiScaler's own threads: no tidy end is asked of a game */
    }
    HMODULE dll = LoadLibraryA(argv[1]);
    xe_create = (void *)GetProcAddress(dll, "xessD3D11CreateContext"), xe_start = (void *)GetProcAddress(dll, "xessD3D11Init");
    xe_execute = (void *)GetProcAddress(dll, "xessD3D11Execute"), xe_destroy = (void *)GetProcAddress(dll, "xessDestroyContext");
    xe_scale = (void *)GetProcAddress(dll, "xessSetVelocityScale");
    if (!xe_create || !xe_start || !xe_execute || !xe_destroy || !xe_scale)
        return printf("the DLL does not load (%lu)\n", GetLastError()), 2;
    if (!gpu_start())
        return printf("SKIP no DirectX 11 here\n"), 77;
    const ULONG refs = (ID3D11Device_AddRef(dev), ID3D11Device_Release(dev));

    if (strcmp(what, "fail")) {
        static const struct { const char *name; game g; double least; bool sizes; uint32_t drawn[2]; } runs[] = {
            {"dx11, moving", {.in = {400, 416}, .out = {800, 832}}, 1.5, false, {800, 832}},
            {"dx11, 8 bits as shown", {.in = {400, 416}, .out = {800, 832}, .bytes = true}, 1.0, false, {800, 832}},
            {"dx11, motion at the finished size", {.in = {400, 416}, .out = {800, 832}, .flags = BIG_MOTION}, 1.5, false, {800, 832}},
            {"dx11, jitter in the motion", {.in = {400, 416}, .out = {800, 832}, .flags = JITTERED}, 1.5, false, {800, 832}},
            {"dx11, a corner of its texture", {.in = {400, 416}, .out = {800, 832}, .at = {24, 40}}, 1.5, false, {800, 832}},
            {"dx11, no multiple of 8", {.in = {403, 419}, .out = {803, 837}}, 1.0, true, {808, 840}},
            {"dx11, 1.5x", {.in = {533, 555}, .out = {800, 832}}, 1.0, true, {800, 832}},
            {"dx11, more than it draws", {.in = {1100, 1146}, .out = {2200, 2292}}, 1.0, true, {2072, 2160}},
        };
        for (size_t i = 0; i < sizeof runs / sizeof *runs; i++) {
            game g = runs[i].g;
            if (runs[i].sizes != !strcmp(what, "sizes") || (!strcmp(what, "sent") && i))
                continue;
            console->draws = console->sends = console->late = console->resets = 0;
            const int a = game_start(&g), b = a ? a : game_init(&g);
            expect(!b, "%s: a context (%d, %d)", runs[i].name, a, b);
            const int frames = !strcmp(what, "sizes") ? 16 : 24;
            run_game(&g, frames, runs[i].name, out, runs[i].least);
            expect(seen->used == UP_QSSR && console->draws == frames && console->sends == frames && console->resets == 1 && console->late == (how && !strcmp(how, "sent") ? 0 : frames),
                   "QSSR drew it: %d pictures, %d sent, %d waited for, %d starts", console->draws, console->sends, console->late, console->resets);
            expect(console->out[0] == runs[i].drawn[0] && console->out[1] == runs[i].drawn[1], "%dx%d is drawn as %ux%u from %ux%u", g.out[0], g.out[1], console->out[0], console->out[1], console->in[0], console->in[1]);
            expect(console->flags == (g.bytes ? 1u : 3u) && isinf(console->far_z), "it is told: flags %x, far %g", console->flags, (double)console->far_z);
            if (!i) {
                answer->backend = 4;
                game_frame(&g);
                game_frame(&g);
                expect(seen->used == UP_LIGHT && console->draws == frames, "the menu's light one at once");
                run_game(&g, 1, "stretched for the light one", NULL, 0);
                answer->backend = 0;
                run_game(&g, 12, "and QSSR again", NULL, 0.8);
                expect(console->resets == 2, "from the start");
            }
            game_stop(&g);
        }
    } else {
        game g = {.in = {400, 416}, .out = {800, 832}};
        const int a = game_start(&g), b = a ? a : game_init(&g);
        if (!strcmp(how, "nolib") || !strcmp(how, "nomake")) {
            expect(b < 0 && !strcmp(how, "nolib") == !!a, "%s: an error at the start, so OptiScaler takes the next best (%d, %d)", how, a, b);
            expect(said_so(!strcmp(how, "nolib") ? "can't be opened" : "no memory for QSSR"), "and the log says why");
        } else {
            run_game(&g, 24, "it stops drawing", out, -0.2);
            expect(console->draws == 6 && seen->used == UP_LIGHT && said_so("draws no picture (0x8a8a000e)") && said_so("not again"), "the game's picture, stretched; it is asked 8 times and no more: %d", console->draws);
        }
        game_stop(&g);
    }
    expect(!console->alive, "no context is left over");
    expect((ID3D11Device_AddRef(dev), ID3D11Device_Release(dev)) == refs, "the device is the game's again");
    expect(!said_so("WRONG"), "a console would take all of it");
    printf("%s%s\n", said, failed ? "FAILED" : "all ok");
    fflush(stdout);
    TerminateProcess(GetCurrentProcess(), failed ? 1 : 0); /* DXVK for the Mac isn't always done with its threads here */
}
