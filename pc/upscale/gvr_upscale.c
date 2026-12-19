/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * gvr_upscale.c: an upscaler for DirectX 12 games behind AMD's FidelityFX interface (amd_fidelityfx_upscaler_dx12.dll).
 *
 * OptiScaler turns a game's own DLSS, FSR or XeSS option into calls to that interface and finds this DLL through
 * OptiScaler.ini (FfxDx12SRPath). Behind it are the real upscalers, one folder each beside this DLL, all speaking the same
 * interface: fsr4, fsr3, dlss (the player's own files), qssr (its slot). What this DLL adds:
 *  - Where you look. An AI upscaler at a headset's full size costs more than a frame has. Here it draws only a part of the
 *    picture, where the eyes are, and a light upscaler of our own draws the rest (shaders/wide.hlsl). The game's pictures
 *    are cut for it (take.hlsl), as the interface knows no rectangles; its memory follows the part as it moves.
 *  - The player's settings live: which one, where and how big come from PS5XR with every picture (core/upscale.h), so the
 *    menu in the headset switches them while the game runs.
 *  - Nothing waits for shaders: an upscaler is made on a thread of its own, and the light one draws until it is ready.
 *  - One that fails is left out and the next best draws.
 *
 * Threads: a context is used by one thread at a time, as the interface asks. Lifetimes: what the GPU may still read is
 * let go KEEP pictures later.
 */
#define COBJMACROS
#define WIDL_C_INLINE_WRAPPERS /* the calls that return a struct */
#define WIN32_LEAN_AND_MEAN
#include <initguid.h>
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_5.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ffx/ffx_api_dx12.h"
#include "ffx/ffx_upscale.h"
#include "upscale.h"
#include "up_plan.h"
#include "up_shaders.h"

#define API __declspec(dllexport)
enum { KEEP = 8, SLOTS = 8, PASSES = 4, VIEWS = 11, KEYS = 8, MAGIC = 0x50555647 };
enum { VERSION_ID = 0x47565550u };
static const char VERSION_NAME[] = "4.1.1"; /* OptiScaler reads a number: from 4 on it names every format and brings the exposure */

static HMODULE g_self;
static CRITICAL_SECTION g_lock, g_load; /* the eyes; a DLL being loaded (which a picture never waits for) */

/* -- PS5XR ------------------------------------------------------------------------------------------------------------ */
typedef INT32 (WINAPI *ask_fn)(void *);
static ask_fn g_ask;

static void say(const char *format, ...) __attribute__((format(printf, 1, 2)));
static void say(const char *format, ...)
{
    gvr_upscale a = {.size = sizeof a, .used = -1};
    va_list v;
    va_start(v, format);
    vsnprintf(a.say, sizeof a.say, format, v);
    va_end(v);
    OutputDebugStringA(a.say);
    if (g_ask)
        g_ask(&a);
}
/* false when no headset runtime is in the game */
static bool ask(gvr_upscale *a)
{
    if (!g_ask) {
        const HMODULE m = GetModuleHandleW(L"wineopenxr.dll");
        if (m)
            g_ask = (ask_fn)(void *)GetProcAddress(m, "gvrUpscale");
    }
    return g_ask && g_ask(a) == 0;
}

/* -- the real upscalers ------------------------------------------------------------------------------------------------ */
typedef struct {
    int state; /* 0 not looked for, 1 there, -1 not */
    uint64_t version;
    PfnFfxCreateContext create;
    PfnFfxDestroyContext destroy;
    PfnFfxConfigure configure;
    PfnFfxQuery query;
    PfnFfxDispatch dispatch;
    char name[48];
} backend;
static backend g_backends[UP_BACKENDS];
/* Names of their own: OptiScaler watches the game load DLLs and answers AMD's names with the one it already has, this one. */
static const struct { const wchar_t *file; char version; const char *name; } k_backends[UP_BACKENDS] = {
    [UP_FSR4] = {L"fsr4\\gvr_fsr4.dll", '4', "FSR 4"},
    [UP_FSR3] = {L"fsr3\\gvr_fsr3.dll", '3', "FSR 3"},
    [UP_DLSS] = {L"dlss\\gvr_dlss.dll", 0, "DLSS"},
    [UP_QSSR] = {L"qssr\\gvr_qssr.dll", 0, "QSSR"},
};
static const char *backend_name(int b) { return b > UP_LIGHT && b < UP_BACKENDS ? k_backends[b].name : "light"; }

static bool file_there(const wchar_t *path) { return GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES; }
static bool backend_path(int b, wchar_t out[MAX_PATH])
{
    wchar_t dir[MAX_PATH];
    const DWORD n = GetModuleFileNameW(g_self, dir, MAX_PATH);
    if (!n || n >= MAX_PATH)
        return false;
    wchar_t *slash = wcsrchr(dir, L'\\');
    slash = slash ? slash + 1 : dir;
    *slash = 0;
    if (wcslen(dir) + wcslen(k_backends[b].file) >= MAX_PATH)
        return false;
    wcscpy(out, dir), wcscat(out, k_backends[b].file);
    return file_there(out);
}
/* the ones whose files are there (nothing is loaded yet) */
static uint32_t backends_there(void)
{
    static uint32_t has;
    static bool looked;
    if (!looked) {
        wchar_t p[MAX_PATH];
        for (int b = UP_LIGHT + 1; b < UP_BACKENDS; b++)
            if (backend_path(b, p))
                has |= 1u << b;
        looked = true;
    }
    return has;
}
/* Loads it and picks its version: a DLL can hold several (AMD's has FSR 4, 3 and 2, and lists what the GPU can run). */
static backend *backend_load(int b, ID3D12Device *dev)
{
    backend *k = &g_backends[b];
    wchar_t path[MAX_PATH];
    EnterCriticalSection(&g_load);
    if (!k->state) {
        k->state = -1;
        HMODULE m = backend_path(b, path) ? LoadLibraryExW(path, NULL, LOAD_WITH_ALTERED_SEARCH_PATH) : NULL;
        if (m == g_self)
            m = NULL;
        if (m) {
            k->create = (PfnFfxCreateContext)(void *)GetProcAddress(m, "ffxCreateContext");
            k->destroy = (PfnFfxDestroyContext)(void *)GetProcAddress(m, "ffxDestroyContext");
            k->configure = (PfnFfxConfigure)(void *)GetProcAddress(m, "ffxConfigure");
            k->query = (PfnFfxQuery)(void *)GetProcAddress(m, "ffxQuery");
            k->dispatch = (PfnFfxDispatch)(void *)GetProcAddress(m, "ffxDispatch");
        }
        if (m && k->create && k->destroy && k->dispatch && k->query) {
            uint64_t ids[16], n = 0;
            const char *names[16] = {0};
            struct ffxQueryDescGetVersions q = {{FFX_API_QUERY_DESC_TYPE_GET_VERSIONS, NULL},
                                                FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE, dev, &n, NULL, NULL};
            if (k->query(NULL, &q.header) == FFX_API_RETURN_OK && n) {
                n = n > 16 ? 16 : n;
                q.versionIds = ids, q.versionNames = names;
                if (k->query(NULL, &q.header) == FFX_API_RETURN_OK)
                    for (uint64_t i = 0; i < n && k->state != 1; i++)
                        if (!k_backends[b].version || (names[i] && names[i][0] == k_backends[b].version)) {
                            k->version = ids[i], k->state = 1;
                            snprintf(k->name, sizeof k->name, "%s", names[i] ? names[i] : "");
                        }
            }
            if (k->state != 1)
                say("%s: its file has no version this GPU can run (%llu listed, first %s)", k_backends[b].name,
                    (unsigned long long)n, n && names[0] ? names[0] : "none");
        } else {
            say("%s: its file does not load (error %lu)", k_backends[b].name, m ? 0 : GetLastError());
        }
        if (k->state == 1)
            say("%s: loaded, version %s", k_backends[b].name, k->name);
    }
    LeaveCriticalSection(&g_load);
    return k->state == 1 ? k : NULL;
}

/* -- a context ---------------------------------------------------------------------------------------------------------- */
typedef struct {
    ID3D12Resource *r;
    D3D12_RESOURCE_STATES state;
    uint32_t w, h;
    DXGI_FORMAT f;
} tex;

/* One of the real upscalers for pictures up to `cap`: made on a thread */
enum { AI_MAKING, AI_READY, AI_FAILED, AI_LEFT };
typedef struct {
    int b;
    uint32_t cap[2], flags;
    ID3D12Device *dev;
    ffxContext ctx;
    volatile LONG state; /* AI_LEFT: nobody waits for it, its thread clears it away */
    struct { uint64_t u64; float f; bool set; } keys[KEYS];
    bool fresh;      /* it has drawn nothing yet */
} ai;

typedef struct { tex color, depth, motion, reactive, mask, out; } part_set;
typedef struct { IUnknown *obj; ai *gone; uint64_t after; } trash;

/* the shaders' constants: shaders/common.hlsl, in its order */
typedef struct {
    int32_t out_size[2], in_size[2];
    float jitter[2], mv_scale[2], mv_add[2], mv_size[2], hist_size[2], rim[2];
    float exposure, re_expose;
    uint32_t flags, frame;
    int32_t part[2][4];
    int32_t from[2], part_in[2];
    float depth_share[2];
} job;
_Static_assert(sizeof(job) == 136 && offsetof(job, part) == 80, "shaders/common.hlsl");
enum { JOB_FRESH = 1, JOB_INVERTED = 2 };

typedef struct {
    uint32_t magic;
    ID3D12Device *dev;
    uint32_t flags, max_in[2], max_out[2];
    struct { uint64_t u64; float f; bool set; } keys[KEYS];
    uint64_t frame;
    /* our passes */
    ID3D12RootSignature *root;
    ID3D12PipelineState *take, *wide, *cells;
    ID3D12DescriptorHeap *heap;
    uint32_t step, pass;
    bool ready, broken;
    tex hist[2];
    int hist_at;
    bool hist_good;
    float exposure, exposure_was, jitter_was[2]; /* ours: brings a bright game's colours into the curve */
    /* the AI */
    ai *a[2];
    part_set set[2];
    up_parts was;
    bool was_whole;
    uint32_t failed; /* back ends that failed in this game */
    bool parts_always; /* a test's wish: FSR 3 in parts, to judge them by AMD's own */
    int32_t used;
    char said[160];
    /* read back: the cells, the GPU's time */
    ID3D12Resource *cells_buf, *cells_back, *time_back;
    ID3D12QueryHeap *times;
    uint8_t *cells_map;
    uint64_t *time_map;
    uint32_t cells_id[SLOTS];
    float cells_exposure[SLOTS];
    uint64_t slot_frame[SLOTS];
    ULONGLONG slot_time[SLOTS];
    double ms, ms_sum;
    uint32_t ms_n;
    trash bin[64];
} up_ctx;

static up_eyes g_eyes;

static void let_go(up_ctx *c, void *obj, ai *gone)
{
    if (!obj && !gone)
        return;
    for (int i = 0; i < 64; i++)
        if (!c->bin[i].obj && !c->bin[i].gone) {
            c->bin[i] = (trash){obj, gone, c->frame + KEEP};
            return;
        }
    /* 64 things in eight pictures: never seen; kept rather than torn from under the GPU */
}
static void ai_free(ai *a)
{
    if (!a || InterlockedCompareExchange(&a->state, AI_LEFT, AI_MAKING) == AI_MAKING)
        return;
    if (a->state == AI_READY)
        g_backends[a->b].destroy(&a->ctx, NULL);
    ID3D12Device_Release(a->dev);
    free(a);
}
static void empty_bin(up_ctx *c, bool all)
{
    for (int i = 0; i < 64; i++)
        if ((c->bin[i].obj || c->bin[i].gone) && (all || c->frame >= c->bin[i].after)) {
            if (c->bin[i].obj)
                IUnknown_Release(c->bin[i].obj);
            ai_free(c->bin[i].gone);
            c->bin[i] = (trash){0};
        }
}
static void drop_tex(up_ctx *c, tex *t)
{
    let_go(c, t->r, NULL);
    *t = (tex){0};
}
static bool need_tex(up_ctx *c, tex *t, uint32_t w, uint32_t h, DXGI_FORMAT f)
{
    if (t->r && t->w == w && t->h == h && t->f == f)
        return true;
    drop_tex(c, t);
    D3D12_HEAP_PROPERTIES hp = {.Type = D3D12_HEAP_TYPE_DEFAULT};
    D3D12_RESOURCE_DESC d = {0};
    d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    d.Width = w, d.Height = h, d.DepthOrArraySize = 1, d.MipLevels = 1, d.Format = f, d.SampleDesc.Count = 1;
    d.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    if (FAILED(ID3D12Device_CreateCommittedResource(c->dev, &hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                                                    NULL, &IID_ID3D12Resource, (void **)&t->r)))
        return false;
    t->state = D3D12_RESOURCE_STATE_UNORDERED_ACCESS, t->w = w, t->h = h, t->f = f;
    return true;
}

static DWORD WINAPI ai_make(void *arg)
{
    ai *a = arg;
    const ULONGLONG t0 = GetTickCount64();
    backend *k = backend_load(a->b, a->dev);
    LONG state = AI_FAILED;
    if (k) {
        struct ffxOverrideVersion v = {{FFX_API_DESC_TYPE_OVERRIDE_VERSION, NULL}, k->version};
        struct ffxCreateBackendDX12Desc be = {{FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12, &v.header}, a->dev};
        struct ffxCreateContextDescUpscale d = {{FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE, &be.header}};
        d.flags = a->flags;
        d.maxRenderSize.width = d.maxUpscaleSize.width = a->cap[0];
        d.maxRenderSize.height = d.maxUpscaleSize.height = a->cap[1];
        const ffxReturnCode_t r = k->create(&a->ctx, &d.header, NULL);
        if (r == FFX_API_RETURN_OK) {
            state = AI_READY;
            for (int i = 0; i < KEYS && k->configure; i++)
                if (a->keys[i].set) {
                    struct ffxConfigureDescUpscaleKeyValue kv = {{FFX_API_CONFIGURE_DESC_TYPE_UPSCALE_KEYVALUE, NULL},
                                                                 (uint64_t)i, a->keys[i].u64, &a->keys[i].f};
                    k->configure(&a->ctx, &kv.header); /* one the version doesn't know changes nothing */
                }
        }
        say("%s %s for %ux%u after %.1f s%s", k_backends[a->b].name, state == AI_READY ? "ready" : "FAILED", a->cap[0],
            a->cap[1], (double)(GetTickCount64() - t0) / 1000.0, state == AI_READY ? "" : ", left out");
    }
    if (InterlockedCompareExchange(&a->state, state, AI_MAKING) == AI_LEFT) {
        a->state = state;
        ai_free(a);
    }
    return 0;
}
/* A real upscaler for pictures of up to w x h; 0 until it is ready */
static ai *need_ai(up_ctx *c, int i, int b, uint32_t w, uint32_t h, uint32_t flags)
{
    ai *a = c->a[i];
    if (a && (a->b != b || a->flags != flags || w > a->cap[0] || h > a->cap[1] || w * 4 < a->cap[0] * 3 || h * 4 < a->cap[1] * 3)) {
        let_go(c, NULL, a);
        a = c->a[i] = NULL;
    }
    if (!a) {
        if (!(a = calloc(1, sizeof *a)))
            return NULL;
        a->b = b, a->cap[0] = w, a->cap[1] = h, a->flags = flags, a->dev = c->dev, a->fresh = true, a->state = AI_MAKING;
        memcpy(a->keys, c->keys, sizeof a->keys);
        ID3D12Device_AddRef(a->dev);
        c->a[i] = a;
        HMODULE stay; /* this DLL, for as long as the game runs: the thread is in it */
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (const wchar_t *)(void *)ai_make, &stay);
        const HANDLE t = CreateThread(NULL, 0, ai_make, a, 0, NULL);
        if (t)
            CloseHandle(t);
        else
            a->state = AI_FAILED;
    }
    if (a->state == AI_FAILED) {
        c->failed |= 1u << b;
        let_go(c, NULL, a);
        c->a[i] = NULL;
        return NULL;
    }
    return a->state == AI_READY ? a : NULL;
}

/* -- our passes ----------------------------------------------------------------------------------------------------------- */
static ID3D12PipelineState *pipeline(up_ctx *c, const void *code, size_t size)
{
    ID3D12PipelineState *p = NULL;
    D3D12_COMPUTE_PIPELINE_STATE_DESC d = {0};
    d.pRootSignature = c->root;
    d.CS.pShaderBytecode = code, d.CS.BytecodeLength = size;
    if (FAILED(ID3D12Device_CreateComputePipelineState(c->dev, &d, &IID_ID3D12PipelineState, (void **)&p)))
        return NULL;
    return p;
}
static ID3D12Resource *buffer(up_ctx *c, UINT64 size, bool back)
{
    ID3D12Resource *r = NULL;
    D3D12_HEAP_PROPERTIES hp = {.Type = back ? D3D12_HEAP_TYPE_READBACK : D3D12_HEAP_TYPE_DEFAULT};
    D3D12_RESOURCE_DESC d = {0};
    d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    d.Width = size, d.Height = 1, d.DepthOrArraySize = 1, d.MipLevels = 1, d.SampleDesc.Count = 1;
    d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    d.Flags = back ? D3D12_RESOURCE_FLAG_NONE : D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    ID3D12Device_CreateCommittedResource(c->dev, &hp, D3D12_HEAP_FLAG_NONE, &d,
                                         back ? D3D12_RESOURCE_STATE_COPY_DEST : D3D12_RESOURCE_STATE_UNORDERED_ACCESS, NULL,
                                         &IID_ID3D12Resource, (void **)&r);
    return r;
}
typedef HRESULT(WINAPI *serialize_fn)(const D3D12_ROOT_SIGNATURE_DESC *, D3D_ROOT_SIGNATURE_VERSION, ID3DBlob **, ID3DBlob **);
static bool passes_ready(up_ctx *c)
{
    if (c->ready || c->broken)
        return c->ready;
    c->broken = true;
    serialize_fn serialize = (serialize_fn)(void *)GetProcAddress(GetModuleHandleW(L"d3d12.dll"), "D3D12SerializeRootSignature");
    D3D12_DESCRIPTOR_RANGE range[2] = {{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 6, 0, 0, 0}, {D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 5, 0, 0, 6}};
    D3D12_ROOT_PARAMETER par[2] = {0};
    par[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    par[0].Constants.Num32BitValues = sizeof(job) / 4;
    par[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    par[1].DescriptorTable.NumDescriptorRanges = 2, par[1].DescriptorTable.pDescriptorRanges = range;
    D3D12_STATIC_SAMPLER_DESC sm = {0};
    sm.Filter = D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    sm.AddressU = sm.AddressV = sm.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sm.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER, sm.MaxLOD = D3D12_FLOAT32_MAX, sm.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    D3D12_ROOT_SIGNATURE_DESC rd = {2, par, 1, &sm, D3D12_ROOT_SIGNATURE_FLAG_NONE};
    ID3DBlob *blob = NULL, *err = NULL;
    if (!serialize || FAILED(serialize(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &err)))
        return false;
    HRESULT hr = ID3D12Device_CreateRootSignature(c->dev, 0, ID3D10Blob_GetBufferPointer(blob), ID3D10Blob_GetBufferSize(blob),
                                                  &IID_ID3D12RootSignature, (void **)&c->root);
    ID3D10Blob_Release(blob);
    if (FAILED(hr))
        return false;
    c->take = pipeline(c, up_take, sizeof up_take);
    c->wide = pipeline(c, up_wide, sizeof up_wide);
    c->cells = pipeline(c, up_cells, sizeof up_cells);
    D3D12_DESCRIPTOR_HEAP_DESC hd = {D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, VIEWS * PASSES * SLOTS,
                                     D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0};
    ID3D12Device_CreateDescriptorHeap(c->dev, &hd, &IID_ID3D12DescriptorHeap, (void **)&c->heap);
    c->step = ID3D12Device_GetDescriptorHandleIncrementSize(c->dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    if (!c->take || !c->wide || !c->cells || !c->heap)
        return false;
    /* what is read back is an extra: without it the eyes stay unknown and the time unmeasured */
    c->cells_buf = buffer(c, 4096, false);
    c->cells_back = buffer(c, 4096 * SLOTS, true);
    c->time_back = buffer(c, 16 * SLOTS, true);
    D3D12_QUERY_HEAP_DESC qd = {D3D12_QUERY_HEAP_TYPE_TIMESTAMP, 2 * SLOTS, 0};
    ID3D12Device_CreateQueryHeap(c->dev, &qd, &IID_ID3D12QueryHeap, (void **)&c->times);
    if (c->cells_back && FAILED(ID3D12Resource_Map(c->cells_back, 0, NULL, (void **)&c->cells_map)))
        c->cells_map = NULL;
    if (c->time_back && FAILED(ID3D12Resource_Map(c->time_back, 0, NULL, (void **)&c->time_map)))
        c->time_map = NULL;
    if (c->time_map)
        memset(c->time_map, 0, 16 * SLOTS);
    c->broken = false, c->ready = true;
    return true;
}

typedef struct { D3D12_RESOURCE_BARRIER b[24]; UINT n; } barriers;
static void change(barriers *l, ID3D12Resource *r, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to)
{
    if (!r || from == to || l->n == 24)
        return;
    D3D12_RESOURCE_BARRIER *b = &l->b[l->n++];
    memset(b, 0, sizeof *b);
    b->Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b->Transition.pResource = r, b->Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b->Transition.StateBefore = from, b->Transition.StateAfter = to;
}
static void change_tex(barriers *l, tex *t, D3D12_RESOURCE_STATES to)
{
    change(l, t->r, t->state, to);
    t->state = to;
}
static void settle(barriers *l, ID3D12GraphicsCommandList *cl)
{
    if (l->n)
        ID3D12GraphicsCommandList_ResourceBarrier(cl, l->n, l->b);
    l->n = 0;
}

/* a format a shader can read from or write to */
static DXGI_FORMAT view_format(DXGI_FORMAT f, bool write)
{
    switch (f) {
    case DXGI_FORMAT_R32G32B32A32_TYPELESS: return DXGI_FORMAT_R32G32B32A32_FLOAT;
    case DXGI_FORMAT_R16G16B16A16_TYPELESS: return DXGI_FORMAT_R16G16B16A16_FLOAT;
    case DXGI_FORMAT_R32G32_TYPELESS: return DXGI_FORMAT_R32G32_FLOAT;
    case DXGI_FORMAT_R16G16_TYPELESS: return DXGI_FORMAT_R16G16_FLOAT;
    case DXGI_FORMAT_R10G10B10A2_TYPELESS: return DXGI_FORMAT_R10G10B10A2_UNORM;
    case DXGI_FORMAT_R8G8B8A8_TYPELESS: return DXGI_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: return write ? DXGI_FORMAT_R8G8B8A8_UNORM : f;
    case DXGI_FORMAT_B8G8R8A8_TYPELESS: return DXGI_FORMAT_B8G8R8A8_UNORM;
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: return write ? DXGI_FORMAT_B8G8R8A8_UNORM : f;
    case DXGI_FORMAT_R32_TYPELESS: case DXGI_FORMAT_D32_FLOAT: return DXGI_FORMAT_R32_FLOAT;
    case DXGI_FORMAT_R32G8X24_TYPELESS: case DXGI_FORMAT_D32_FLOAT_S8X24_UINT: return DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;
    case DXGI_FORMAT_R24G8_TYPELESS: case DXGI_FORMAT_D24_UNORM_S8_UINT: return DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
    case DXGI_FORMAT_R16_TYPELESS: case DXGI_FORMAT_D16_UNORM: return DXGI_FORMAT_R16_UNORM;
    case DXGI_FORMAT_R8_TYPELESS: return DXGI_FORMAT_R8_UNORM;
    default: return f;
    }
}
typedef struct { ID3D12Resource *srv[6], *uav[5]; bool buffer; } views;
/* One pass: its views into the heap's next place, its constants, go. */
static void run(up_ctx *c, ID3D12GraphicsCommandList *cl, ID3D12PipelineState *p, const views *v, const job *j, UINT x, UINT y)
{
    const UINT slot = (UINT)(c->frame % SLOTS) * PASSES + (c->pass++ % PASSES), base = slot * VIEWS;
    D3D12_CPU_DESCRIPTOR_HANDLE cpu = ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(c->heap);
    D3D12_GPU_DESCRIPTOR_HANDLE gpu = ID3D12DescriptorHeap_GetGPUDescriptorHandleForHeapStart(c->heap);
    cpu.ptr += (SIZE_T)base * c->step, gpu.ptr += (UINT64)base * c->step;
    for (int i = 0; i < 6; i++, cpu.ptr += c->step) {
        D3D12_SHADER_RESOURCE_VIEW_DESC d = {0};
        d.Format = v->srv[i] ? view_format(ID3D12Resource_GetDesc(v->srv[i]).Format, false) : DXGI_FORMAT_R8_UNORM;
        d.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        d.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        d.Texture2D.MipLevels = 1;
        ID3D12Device_CreateShaderResourceView(c->dev, v->srv[i], &d, cpu);
    }
    for (int i = 0; i < 5; i++, cpu.ptr += c->step) {
        D3D12_UNORDERED_ACCESS_VIEW_DESC d = {0};
        if (v->buffer && i == 0) {
            d.Format = DXGI_FORMAT_R32_TYPELESS, d.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
            d.Buffer.NumElements = 1024, d.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;
        } else {
            d.Format = v->uav[i] ? view_format(ID3D12Resource_GetDesc(v->uav[i]).Format, true) : DXGI_FORMAT_R8_UNORM;
            d.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
        }
        ID3D12Device_CreateUnorderedAccessView(c->dev, v->uav[i], NULL, &d, cpu);
    }
    ID3D12GraphicsCommandList_SetDescriptorHeaps(cl, 1, &c->heap);
    ID3D12GraphicsCommandList_SetComputeRootSignature(cl, c->root);
    ID3D12GraphicsCommandList_SetPipelineState(cl, p);
    ID3D12GraphicsCommandList_SetComputeRoot32BitConstants(cl, 0, sizeof *j / 4, j, 0);
    ID3D12GraphicsCommandList_SetComputeRootDescriptorTable(cl, 1, gpu);
    ID3D12GraphicsCommandList_Dispatch(cl, x, y, 1);
}

static D3D12_RESOURCE_STATES state_of(uint32_t s)
{
    D3D12_RESOURCE_STATES d = D3D12_RESOURCE_STATE_COMMON;
    if (s & FFX_API_RESOURCE_STATE_UNORDERED_ACCESS)
        return D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    if (s & FFX_API_RESOURCE_STATE_RENDER_TARGET)
        return D3D12_RESOURCE_STATE_RENDER_TARGET;
    if (s & FFX_API_RESOURCE_STATE_COPY_DEST)
        return D3D12_RESOURCE_STATE_COPY_DEST;
    if (s & FFX_API_RESOURCE_STATE_COMPUTE_READ)
        d |= D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    if (s & FFX_API_RESOURCE_STATE_PIXEL_READ)
        d |= D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    if (s & FFX_API_RESOURCE_STATE_COPY_SRC)
        d |= D3D12_RESOURCE_STATE_COPY_SOURCE;
    if (s & FFX_API_RESOURCE_STATE_INDIRECT_ARGUMENT)
        d |= D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT;
    if (s & FFX_API_RESOURCE_STATE_DEPTH_ATTACHMENT)
        return D3D12_RESOURCE_STATE_DEPTH_WRITE;
    return d;
}
static struct FfxApiResource to_ffx(const tex *t, uint32_t state)
{
    struct FfxApiResource r = {t->r, {0}, state};
    r.description.type = FFX_API_RESOURCE_TYPE_TEXTURE2D;
    r.description.width = t->w, r.description.height = t->h, r.description.depth = 1, r.description.mipCount = 1;
    r.description.usage = FFX_API_RESOURCE_USAGE_UAV;
    r.description.format = t->f == DXGI_FORMAT_R16G16B16A16_FLOAT ? FFX_API_SURFACE_FORMAT_R16G16B16A16_FLOAT
                         : t->f == DXGI_FORMAT_R16G16_FLOAT ? FFX_API_SURFACE_FORMAT_R16G16_FLOAT
                         : t->f == DXGI_FORMAT_R32_FLOAT ? FFX_API_SURFACE_FORMAT_R32_FLOAT : FFX_API_SURFACE_FORMAT_R8_UNORM;
    return r;
}

/* what earlier pictures left for the processor: the cells (which eye), the GPU's time */
static void read_back(up_ctx *c)
{
    for (int i = 0; i < SLOTS; i++) {
        if (!c->slot_frame[i] || c->frame < c->slot_frame[i] + 4)
            continue;
        if (c->cells_map && c->cells_id[i]) {
            const uint32_t *b = (const uint32_t *)(c->cells_map + 4096 * (size_t)i);
            if (b[UP_CELLS] == c->cells_id[i]) {
                static uint32_t last;
                static ULONGLONG last_time;
                EnterCriticalSection(&g_lock);
                /* in the order they were drawn, over all contexts: the numbers are. One that is missing or long ago
                 * says nothing about this one (the head has moved). */
                if (last + 1 != b[UP_CELLS] || c->slot_time[i] - last_time > 50)
                    g_eyes.last = NULL;
                last = b[UP_CELLS], last_time = c->slot_time[i];
                up_eyes_saw(&g_eyes, c, (const float *)b);
                LeaveCriticalSection(&g_lock);
                if (c->flags & FFX_UPSCALE_ENABLE_HIGH_DYNAMIC_RANGE)
                    c->exposure = up_expose((const float *)b, c->cells_exposure[i], c->exposure);
            }
            c->cells_id[i] = 0;
        }
        if (c->time_map) {
            uint64_t *t = c->time_map + 2 * i;
            if (t[1] > t[0] && t[0]) {
                static double tick;
                if (tick == 0) { /* RADV and vkd3d-proton count nanoseconds, others say */
                    tick = 1e-6;
                    ID3D12CommandQueue *q = NULL;
                    D3D12_COMMAND_QUEUE_DESC qd = {D3D12_COMMAND_LIST_TYPE_DIRECT, 0, D3D12_COMMAND_QUEUE_FLAG_NONE, 0};
                    UINT64 hz = 0;
                    if (SUCCEEDED(ID3D12Device_CreateCommandQueue(c->dev, &qd, &IID_ID3D12CommandQueue, (void **)&q))) {
                        if (SUCCEEDED(ID3D12CommandQueue_GetTimestampFrequency(q, &hz)) && hz)
                            tick = 1000.0 / (double)hz;
                        ID3D12CommandQueue_Release(q);
                    }
                }
                c->ms_sum += (double)(t[1] - t[0]) * tick, c->ms_n++;
                if (c->ms_n >= 60)
                    c->ms = c->ms_sum / c->ms_n, c->ms_sum = 0, c->ms_n = 0;
            }
            t[0] = t[1] = 0;
        }
        c->slot_frame[i] = 0;
    }
}

static void tell(up_ctx *c, int used, const struct ffxDispatchDescUpscale *d, const int32_t out[2], const up_parts *p, int which)
{
    char now[160];
    if (p->n)
        snprintf(now, sizeof now, "%s in %s %dx%d of %dx%d, from %ux%u%s", backend_name(used), p->n == 2 ? "two parts of" : "a part of",
                 p->x[0].out_n, p->y[0].out_n, out[0], out[1], d->renderSize.width, d->renderSize.height,
                 p->n == 2 ? "" : which == 0 ? ", the left eye" : which == 1 ? ", the right eye" : ", either eye");
    else
        snprintf(now, sizeof now, "%s, all of %dx%d, from %ux%u", backend_name(used), out[0], out[1], d->renderSize.width,
                 d->renderSize.height);
    if (strcmp(now, c->said)) {
        strcpy(c->said, now);
        say("%s", now);
    }
    if (c->ms > 0 && c->frame % 1800 == 0)
        say("%s: %.2f ms of the GPU a picture", backend_name(used), c->ms);
}

static ffxReturnCode_t upscale(up_ctx *c, const struct ffxDispatchDescUpscale *d)
{
    ID3D12GraphicsCommandList *cl = d->commandList;
    const int32_t in[2] = {(int32_t)d->renderSize.width, (int32_t)d->renderSize.height};
    const int32_t out[2] = {(int32_t)(d->upscaleSize.width ? d->upscaleSize.width : c->max_out[0]),
                            (int32_t)(d->upscaleSize.height ? d->upscaleSize.height : c->max_out[1])};
    if (!cl || !d->color.resource || !d->motionVectors.resource || !d->output.resource || in[0] < 1 || in[1] < 1 || out[0] < 1 ||
        out[1] < 1)
        return FFX_API_RETURN_ERROR_PARAMETER;
    c->frame++, c->pass = 0;
    const int slot = (int)(c->frame % SLOTS);
    empty_bin(c, false);
    if (!passes_ready(c)) {
        say("our own passes can't be made on this GPU");
        return FFX_API_RETURN_ERROR_RUNTIME_ERROR;
    }
    read_back(c);

    /* what the player wants */
    const uint32_t has = backends_there();
    gvr_upscale a = {.size = sizeof a, .used = c->used, .has = 1u << UP_LIGHT | (has & ~c->failed)};
    a.in[0] = (uint32_t)in[0], a.in[1] = (uint32_t)in[1], a.out[0] = (uint32_t)out[0], a.out[1] = (uint32_t)out[1];
    a.parts = (uint32_t)c->was.n, a.ms = (float)c->ms;
    const bool headset = ask(&a);
    if (!headset) /* no headset runtime: all of the picture */
        a.backend = 0, a.where = UP_WHOLE, a.running = 1;
    int want = a.running ? up_choose(a.backend, has, c->failed) : UP_LIGHT; /* before the headset shows it, nothing is made for it */
    if (!d->depth.resource)
        want = UP_LIGHT;

    EnterCriticalSection(&g_lock);
    const int which = up_eyes_which(&g_eyes, c);
    LeaveCriticalSection(&g_lock);
    up_parts p = {0};
    bool whole = false;
    if (want != UP_LIGHT) {
        /* FSR 3 is no AI and costs about what our own pass does: a part of it would save nothing */
        if (a.where != UP_WHOLE && (want != UP_FSR3 || c->parts_always))
            p = up_parts_for(in, out, (const float(*)[2])a.at, a.part, a.aspect, which, &c->was);
        whole = !p.n;
    }
    /* the real upscalers it takes; the light one until they are there */
    ai *use[2] = {NULL, NULL};
    const uint32_t low = FFX_UPSCALE_ENABLE_DISPLAY_RESOLUTION_MOTION_VECTORS | FFX_UPSCALE_ENABLE_MOTION_VECTORS_JITTER_CANCELLATION;
    if (whole)
        use[0] = need_ai(c, 0, want, (uint32_t)out[0], (uint32_t)out[1], c->flags);
    for (int i = 0; i < p.n; i++)
        use[i] = need_ai(c, i, want, (uint32_t)p.x[i].out_n, (uint32_t)p.y[i].out_n, c->flags & ~low);
    if ((whole && !use[0]) || (p.n && !use[0]) || (p.n == 2 && !use[1]))
        want = UP_LIGHT, whole = false, p.n = 0;
    if (p.n < 2 && c->a[1] && want != UP_LIGHT)
        let_go(c, NULL, c->a[1]), c->a[1] = NULL;

    if (c->times)
        ID3D12GraphicsCommandList_EndQuery(cl, c->times, D3D12_QUERY_TYPE_TIMESTAMP, (UINT)slot * 2);
    c->slot_frame[slot] = c->frame;
    const D3D12_RESOURCE_STATES READ = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, WRITE = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    ffxReturnCode_t ret = FFX_API_RETURN_OK;
    bool drawn = false;
    if (whole) {
        /* all of it: as the game asked, only by the one the player wants */
        struct ffxDispatchDescUpscale w = *d;
        w.header.pNext = NULL;
        w.reset |= use[0]->fresh || !c->was_whole;
        ret = g_backends[want].dispatch(&use[0]->ctx, &w.header);
        drawn = ret == FFX_API_RETURN_OK;
        use[0]->fresh = !drawn;
        c->hist_good = false;
        if (!drawn) {
            say("%s: error %u, left out", backend_name(want), ret);
            c->failed |= 1u << want;
            want = UP_LIGHT;
        }
    }
    if (!drawn) {
        const struct FfxApiResource *game[5] = {&d->color, &d->depth, &d->motionVectors, &d->reactive, &d->transparencyAndComposition};
        barriers l = {.n = 0};
        for (int i = 0; i < 5; i++) {
            bool twice = false; /* one texture for two masks */
            for (int k = 0; k < i; k++)
                twice |= game[k]->resource == game[i]->resource;
            if (!twice)
                change(&l, game[i]->resource, state_of(game[i]->state) | 0, state_of(game[i]->state) & READ ? state_of(game[i]->state) : READ);
        }
        change(&l, d->output.resource, state_of(d->output.state), WRITE);

        const bool display_mv = c->flags & FFX_UPSCALE_ENABLE_DISPLAY_RESOLUTION_MOTION_VECTORS;
        job j = {{out[0], out[1]}, {in[0], in[1]}};
        j.jitter[0] = d->jitterOffset.x, j.jitter[1] = d->jitterOffset.y;
        j.mv_size[0] = (float)(display_mv ? out[0] : in[0]), j.mv_size[1] = (float)(display_mv ? out[1] : in[1]);
        j.mv_scale[0] = d->motionVectorScale.x / j.mv_size[0], j.mv_scale[1] = d->motionVectorScale.y / j.mv_size[1];
        if (c->flags & FFX_UPSCALE_ENABLE_MOTION_VECTORS_JITTER_CANCELLATION)
            for (int i = 0; i < 2; i++)
                j.mv_add[i] = (j.jitter[i] - c->jitter_was[i]) / (float)in[i];
        /* the game's own exposure is in its colours already; what changed since the last picture is undone in the history */
        const float exposed = (d->preExposure > 0 ? d->preExposure : 1.0f) * c->exposure;
        j.exposure = c->exposure;
        j.re_expose = c->exposure_was > 0 ? exposed / c->exposure_was : 1.0f;
        c->exposure_was = exposed;
        j.flags = (c->flags & FFX_UPSCALE_ENABLE_DEPTH_INVERTED ? JOB_INVERTED : 0) | (uint32_t)p.n << 4;
        j.depth_share[0] = j.depth_share[1] = 1;
        if (d->depth.resource) {
            const D3D12_RESOURCE_DESC dd = ID3D12Resource_GetDesc(d->depth.resource);
            j.depth_share[0] = (float)in[0] / (float)dd.Width, j.depth_share[1] = (float)in[1] / (float)dd.Height;
        }

        /* the sharp parts */
        for (int i = 0; i < p.n; i++) {
            part_set *s = &c->set[i];
            const up_axis x = p.x[i], y = p.y[i];
            const uint32_t cw = (use[i]->cap[0] + 7) & ~7u, ch = (use[i]->cap[1] + 7) & ~7u;
            if (!need_tex(c, &s->color, cw, ch, DXGI_FORMAT_R16G16B16A16_FLOAT) || !need_tex(c, &s->depth, cw, ch, DXGI_FORMAT_R32_FLOAT) ||
                !need_tex(c, &s->motion, cw, ch, DXGI_FORMAT_R16G16_FLOAT) || !need_tex(c, &s->reactive, cw, ch, DXGI_FORMAT_R8_UNORM) ||
                !need_tex(c, &s->mask, cw, ch, DXGI_FORMAT_R8_UNORM) ||
                !need_tex(c, &s->out, cw, ch, DXGI_FORMAT_R16G16B16A16_FLOAT)) {
                say("no memory for a part of %ux%u: the light one draws", cw, ch);
                c->failed |= 1u << want;
                want = UP_LIGHT, p.n = 0, j.flags &= ~0x30u;
                break;
            }
            tex *t[6] = {&s->color, &s->depth, &s->motion, &s->reactive, &s->mask, &s->out};
            for (int k = 0; k < 6; k++)
                change_tex(&l, t[k], WRITE);
            j.part[i][0] = x.out0, j.part[i][1] = y.out0, j.part[i][2] = x.out0 + x.out_n, j.part[i][3] = y.out0 + y.out_n;
        }
        settle(&l, cl);
        for (int i = 0; i < p.n; i++) {
            part_set *s = &c->set[i];
            const up_axis x = p.x[i], y = p.y[i];
            const bool same = c->was.n == p.n && c->was.x[i].out_n == x.out_n && c->was.y[i].out_n == y.out_n && !use[i]->fresh;
            job t = j;
            t.from[0] = x.in0, t.from[1] = y.in0, t.part_in[0] = x.in_n, t.part_in[1] = y.in_n;
            if (same) { /* the part itself moved: its memory lies that much elsewhere */
                t.mv_add[0] += (float)(x.out0 - c->was.x[i].out0) / (float)out[0];
                t.mv_add[1] += (float)(y.out0 - c->was.y[i].out0) / (float)out[1];
            }
            const views v = {{d->color.resource, d->depth.resource, d->motionVectors.resource, d->reactive.resource,
                              d->transparencyAndComposition.resource}, {s->color.r, s->depth.r, s->motion.r, s->reactive.r, s->mask.r}};
            run(c, cl, c->take, &v, &t, (UINT)(x.in_n + 7) / 8, (UINT)(y.in_n + 7) / 8);
        }
        for (int i = 0; i < p.n; i++) {
            tex *t[5] = {&c->set[i].color, &c->set[i].depth, &c->set[i].motion, &c->set[i].reactive, &c->set[i].mask};
            for (int k = 0; k < 5; k++)
                change_tex(&l, t[k], READ);
        }
        settle(&l, cl);
        for (int i = 0; i < p.n; i++) {
            part_set *s = &c->set[i];
            const up_axis x = p.x[i], y = p.y[i];
            const bool same = c->was.n == p.n && c->was.x[i].out_n == x.out_n && c->was.y[i].out_n == y.out_n && !use[i]->fresh;
            struct ffxDispatchDescUpscale w = *d;
            w.header.pNext = NULL;
            w.color = to_ffx(&s->color, FFX_API_RESOURCE_STATE_COMPUTE_READ);
            w.depth = to_ffx(&s->depth, FFX_API_RESOURCE_STATE_COMPUTE_READ);
            w.motionVectors = to_ffx(&s->motion, FFX_API_RESOURCE_STATE_COMPUTE_READ);
            w.output = to_ffx(&s->out, FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
            if (d->reactive.resource)
                w.reactive = to_ffx(&s->reactive, FFX_API_RESOURCE_STATE_COMPUTE_READ);
            if (d->transparencyAndComposition.resource)
                w.transparencyAndComposition = to_ffx(&s->mask, FFX_API_RESOURCE_STATE_COMPUTE_READ);
            w.jitterOffset.x += x.slip, w.jitterOffset.y += y.slip;
            w.motionVectorScale.x = w.motionVectorScale.y = 1;
            w.renderSize.width = (uint32_t)x.in_n, w.renderSize.height = (uint32_t)y.in_n;
            w.upscaleSize.width = (uint32_t)x.out_n, w.upscaleSize.height = (uint32_t)y.out_n;
            w.cameraFovAngleVertical = 2.0f * atanf(tanf(d->cameraFovAngleVertical * 0.5f) * (float)y.in_n / (float)in[1]);
            w.reset |= !same;
            ret = g_backends[want].dispatch(&use[i]->ctx, &w.header);
            if (ret != FFX_API_RETURN_OK) { /* this picture goes on without it, the next ones with the next best */
                say("%s: error %u, left out", backend_name(want), ret);
                c->failed |= 1u << want;
                p.n = 0, want = UP_LIGHT, j.flags &= ~0x30u;
                break;
            }
            use[i]->fresh = false;
            change_tex(&l, &s->out, READ);
        }

        /* all of the picture */
        tex *keep = &c->hist[c->hist_at ^ 1], *had = &c->hist[c->hist_at];
        const bool sized = had->r && had->w == (uint32_t)out[0] && had->h == (uint32_t)out[1];
        if (!need_tex(c, keep, (uint32_t)out[0], (uint32_t)out[1], DXGI_FORMAT_R16G16B16A16_FLOAT)) {
            say("no memory for a picture of %dx%d", out[0], out[1]);
            settle(&l, cl);
            return FFX_API_RETURN_ERROR_MEMORY;
        }
        change_tex(&l, keep, WRITE);
        if (sized)
            change_tex(&l, had, READ);
        settle(&l, cl);
        if (d->reset || !c->hist_good || !sized)
            j.flags |= JOB_FRESH;
        j.hist_size[0] = (float)out[0], j.hist_size[1] = (float)out[1];
        j.rim[0] = p.n ? fmaxf((float)p.x[0].out_n * 0.1f, 8) : 1, j.rim[1] = p.n ? fmaxf((float)p.y[0].out_n * 0.1f, 8) : 1;
        const views v = {{d->color.resource, d->depth.resource, d->motionVectors.resource, sized ? had->r : NULL,
                          p.n > 0 ? c->set[0].out.r : NULL, p.n > 1 ? c->set[1].out.r : NULL}, {d->output.resource, keep->r}};
        run(c, cl, c->wide, &v, &j, (UINT)(out[0] + 7) / 8, (UINT)(out[1] + 7) / 8);
        c->hist_at ^= 1, c->hist_good = true;

        /* which eye this is, until it is known, then a look now and then; and how bright the game's colours are */
        const bool eye = headset && a.where == UP_EYES && (which < 0 || c->frame % 64 < 2);
        if (c->cells_map && (eye || (c->flags & FFX_UPSCALE_ENABLE_HIGH_DYNAMIC_RANGE && c->frame % 16 == 1))) {
            static uint32_t number;
            EnterCriticalSection(&g_lock);
            c->cells_id[slot] = j.frame = ++number ? number : ++number;
            LeaveCriticalSection(&g_lock);
            c->cells_exposure[slot] = c->exposure, c->slot_time[slot] = GetTickCount64();
            const views e = {{d->color.resource}, {c->cells_buf}, true};
            run(c, cl, c->cells, &e, &j, 1, 1);
            change(&l, c->cells_buf, WRITE, D3D12_RESOURCE_STATE_COPY_SOURCE);
            settle(&l, cl);
            ID3D12GraphicsCommandList_CopyBufferRegion(cl, c->cells_back, 4096 * (UINT64)slot, c->cells_buf, 0, UP_CELLS * 4 + 4);
            change(&l, c->cells_buf, D3D12_RESOURCE_STATE_COPY_SOURCE, WRITE);
        }
        for (int i = 0; i < 5; i++) {
            bool twice = false;
            for (int k = 0; k < i; k++)
                twice |= game[k]->resource == game[i]->resource;
            if (!twice)
                change(&l, game[i]->resource, state_of(game[i]->state) & READ ? state_of(game[i]->state) : READ, state_of(game[i]->state));
        }
        /* what the game reads next is written by then, as an upscaler leaves it */
        if (state_of(d->output.state) == WRITE && l.n < 24) {
            D3D12_RESOURCE_BARRIER *b = &l.b[l.n++];
            memset(b, 0, sizeof *b);
            b->Type = D3D12_RESOURCE_BARRIER_TYPE_UAV, b->UAV.pResource = d->output.resource;
        }
        change(&l, d->output.resource, WRITE, state_of(d->output.state));
        settle(&l, cl);
        ret = FFX_API_RETURN_OK;
    }
    if (c->times && c->time_back) {
        ID3D12GraphicsCommandList_EndQuery(cl, c->times, D3D12_QUERY_TYPE_TIMESTAMP, (UINT)slot * 2 + 1);
        ID3D12GraphicsCommandList_ResolveQueryData(cl, c->times, D3D12_QUERY_TYPE_TIMESTAMP, (UINT)slot * 2, 2, c->time_back,
                                                   16 * (UINT64)slot);
    }
    c->was = p, c->was_whole = whole && drawn, c->used = want;
    c->jitter_was[0] = d->jitterOffset.x, c->jitter_was[1] = d->jitterOffset.y;
    tell(c, want, d, out, &p, which);
    return ret;
}

/* -- AMD's interface -------------------------------------------------------------------------------------------------------- */
static up_ctx *context(ffxContext *h)
{
    up_ctx *c = h ? *h : NULL;
    return c && c->magic == MAGIC ? c : NULL;
}

API ffxReturnCode_t ffxCreateContext(ffxContext *context, ffxCreateContextDescHeader *desc, const ffxAllocationCallbacks *mem)
{
    (void)mem;
    const struct ffxCreateContextDescUpscale *u = NULL;
    ID3D12Device *dev = NULL;
    for (const ffxApiHeader *h = desc; h; h = h->pNext) {
        if (h->type == FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE)
            u = (const void *)h;
        else if (h->type == FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12)
            dev = ((const struct ffxCreateBackendDX12Desc *)h)->device;
    }
    if (!context || !desc)
        return FFX_API_RETURN_ERROR_PARAMETER;
    if (!u)
        return FFX_API_RETURN_NO_PROVIDER;
    if (!dev)
        return FFX_API_RETURN_ERROR_PARAMETER;
    up_ctx *c = calloc(1, sizeof *c);
    if (!c)
        return FFX_API_RETURN_ERROR_MEMORY;
    c->magic = MAGIC, c->dev = dev, c->flags = u->flags & ~FFX_UPSCALE_ENABLE_DEBUG_CHECKING, c->used = -1, c->exposure = 1;
    c->max_in[0] = u->maxRenderSize.width, c->max_in[1] = u->maxRenderSize.height;
    c->max_out[0] = u->maxUpscaleSize.width, c->max_out[1] = u->maxUpscaleSize.height;
    ID3D12Device_AddRef(dev);
    *context = c;
    gvr_upscale a = {.size = sizeof a, .used = -1};
    ask(&a); /* finds the runtime, so the lines below reach its log */
    c->parts_always = getenv("GVR_UPSCALE_PARTS") != NULL;
    say("a game's upscaler for %ux%u; here:%s%s%s%s", c->max_out[0], c->max_out[1], backends_there() >> UP_FSR4 & 1 ? " FSR 4" : "",
        backends_there() >> UP_FSR3 & 1 ? " FSR 3" : "", backends_there() >> UP_DLSS & 1 ? " DLSS" : "",
        backends_there() ? "" : " only the light one");
    return FFX_API_RETURN_OK;
}

API ffxReturnCode_t ffxDestroyContext(ffxContext *h, const ffxAllocationCallbacks *mem)
{
    (void)mem;
    up_ctx *c = context(h);
    if (!c)
        return FFX_API_RETURN_ERROR_PARAMETER;
    /* the game has waited for the GPU, as the interface asks */
    EnterCriticalSection(&g_lock);
    up_eyes_gone(&g_eyes, c);
    LeaveCriticalSection(&g_lock);
    for (int i = 0; i < 2; i++) {
        ai_free(c->a[i]);
        tex *t[6] = {&c->set[i].color, &c->set[i].depth, &c->set[i].motion, &c->set[i].reactive, &c->set[i].mask, &c->set[i].out};
        for (int k = 0; k < 6; k++)
            if (t[k]->r)
                ID3D12Resource_Release(t[k]->r);
        if (c->hist[i].r)
            ID3D12Resource_Release(c->hist[i].r);
    }
    empty_bin(c, true);
    IUnknown *own[] = {(IUnknown *)c->take, (IUnknown *)c->wide, (IUnknown *)c->cells, (IUnknown *)c->root, (IUnknown *)c->heap,
                       (IUnknown *)c->cells_buf, (IUnknown *)c->cells_back, (IUnknown *)c->time_back, (IUnknown *)c->times,
                       (IUnknown *)c->dev};
    for (size_t i = 0; i < sizeof own / sizeof *own; i++)
        if (own[i])
            IUnknown_Release(own[i]);
    c->magic = 0;
    free(c);
    *h = NULL;
    return FFX_API_RETURN_OK;
}

API ffxReturnCode_t ffxConfigure(ffxContext *h, const ffxConfigureDescHeader *desc)
{
    if (!desc)
        return FFX_API_RETURN_ERROR_PARAMETER;
    if (desc->type == FFX_API_CONFIGURE_DESC_TYPE_GLOBALDEBUG || desc->type == FFX_API_CONFIGURE_DESC_TYPE_GLOBALDEBUG1)
        return FFX_API_RETURN_OK;
    up_ctx *c = context(h);
    if (!c)
        return FFX_API_RETURN_ERROR_PARAMETER;
    if (desc->type != FFX_API_CONFIGURE_DESC_TYPE_UPSCALE_KEYVALUE)
        return FFX_API_RETURN_ERROR_UNKNOWN_DESCTYPE;
    const struct ffxConfigureDescUpscaleKeyValue *kv = (const void *)desc;
    if (kv->key >= KEYS)
        return FFX_API_RETURN_ERROR_PARAMETER;
    c->keys[kv->key].u64 = kv->u64, c->keys[kv->key].f = kv->ptr ? *(const float *)kv->ptr : 0, c->keys[kv->key].set = true;
    for (int i = 0; i < 2; i++)
        if (c->a[i] && c->a[i]->state == AI_READY && g_backends[c->a[i]->b].configure)
            g_backends[c->a[i]->b].configure(&c->a[i]->ctx, desc);
    return FFX_API_RETURN_OK;
}

API ffxReturnCode_t ffxQuery(ffxContext *h, ffxQueryDescHeader *desc)
{
    static const float ratio[5] = {1.0f, 1.5f, 1.7f, 2.0f, 3.0f};
    (void)h;
    if (!desc)
        return FFX_API_RETURN_ERROR_PARAMETER;
    switch (desc->type) {
    case FFX_API_QUERY_DESC_TYPE_GET_VERSIONS: {
        struct ffxQueryDescGetVersions *q = (void *)desc;
        if (!q->outputCount)
            return FFX_API_RETURN_ERROR_PARAMETER;
        const bool upscaler = (q->createDescType & FFX_API_EFFECT_MASK) == FFX_API_EFFECT_ID_UPSCALE;
        const uint64_t room = *q->outputCount;
        *q->outputCount = upscaler;
        if (upscaler && room && q->versionIds)
            q->versionIds[0] = VERSION_ID;
        if (upscaler && room && q->versionNames)
            q->versionNames[0] = VERSION_NAME;
        return FFX_API_RETURN_OK;
    }
    case FFX_API_QUERY_DESC_TYPE_GET_PROVIDER_VERSION: {
        struct ffxQueryGetProviderVersion *q = (void *)desc;
        q->versionId = VERSION_ID, q->versionName = VERSION_NAME;
        return FFX_API_RETURN_OK;
    }
    case FFX_API_QUERY_DESC_TYPE_UPSCALE_GETUPSCALERATIOFROMQUALITYMODE: {
        struct ffxQueryDescUpscaleGetUpscaleRatioFromQualityMode *q = (void *)desc;
        if (q->qualityMode > 4 || !q->pOutUpscaleRatio)
            return FFX_API_RETURN_ERROR_PARAMETER;
        *q->pOutUpscaleRatio = ratio[q->qualityMode];
        return FFX_API_RETURN_OK;
    }
    case FFX_API_QUERY_DESC_TYPE_UPSCALE_GETRENDERRESOLUTIONFROMQUALITYMODE: {
        struct ffxQueryDescUpscaleGetRenderResolutionFromQualityMode *q = (void *)desc;
        if (q->qualityMode > 4)
            return FFX_API_RETURN_ERROR_PARAMETER;
        if (q->pOutRenderWidth)
            *q->pOutRenderWidth = (uint32_t)((float)q->displayWidth / ratio[q->qualityMode]);
        if (q->pOutRenderHeight)
            *q->pOutRenderHeight = (uint32_t)((float)q->displayHeight / ratio[q->qualityMode]);
        return FFX_API_RETURN_OK;
    }
    case FFX_API_QUERY_DESC_TYPE_UPSCALE_GETJITTERPHASECOUNT: {
        struct ffxQueryDescUpscaleGetJitterPhaseCount *q = (void *)desc;
        if (!q->pOutPhaseCount || !q->renderWidth)
            return FFX_API_RETURN_ERROR_PARAMETER;
        const float s = (float)q->displayWidth / (float)q->renderWidth;
        *q->pOutPhaseCount = (int32_t)(8.0f * s * s);
        return FFX_API_RETURN_OK;
    }
    case FFX_API_QUERY_DESC_TYPE_UPSCALE_GETJITTEROFFSET: {
        struct ffxQueryDescUpscaleGetJitterOffset *q = (void *)desc;
        if (q->phaseCount < 1 || q->index < 0)
            return FFX_API_RETURN_ERROR_PARAMETER;
        const int32_t i = q->index % q->phaseCount + 1;
        if (q->pOutX)
            *q->pOutX = up_halton(i, 2) - 0.5f;
        if (q->pOutY)
            *q->pOutY = up_halton(i, 3) - 0.5f;
        return FFX_API_RETURN_OK;
    }
    case FFX_API_QUERY_DESC_TYPE_UPSCALE_GET_RESOURCE_REQUIREMENTS: {
        struct ffxQueryDescUpscaleGetResourceRequirements *q = (void *)desc;
        q->required_resources = FFX_API_QUERY_RESOURCE_INPUT_COLOR | FFX_API_QUERY_RESOURCE_INPUT_DEPTH | FFX_API_QUERY_RESOURCE_INPUT_MV;
        q->optional_resources = FFX_API_QUERY_RESOURCE_INPUT_EXPOSURE | FFX_API_QUERY_RESOURCE_INPUT_REACTIVEMASK |
                                FFX_API_QUERY_RESOURCE_INPUT_TRANSPARENCYCOMPOSITION;
        return FFX_API_RETURN_OK;
    }
    default:
        return FFX_API_RETURN_ERROR_UNKNOWN_DESCTYPE;
    }
}

API ffxReturnCode_t ffxDispatch(ffxContext *h, const ffxDispatchDescHeader *desc)
{
    up_ctx *c = context(h);
    if (!c || !desc)
        return FFX_API_RETURN_ERROR_PARAMETER;
    for (const ffxApiHeader *d = desc; d; d = d->pNext)
        if (d->type == FFX_API_DISPATCH_DESC_TYPE_UPSCALE)
            return upscale(c, (const void *)d);
    return FFX_API_RETURN_ERROR_UNKNOWN_DESCTYPE;
}

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, void *reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = self;
        InitializeCriticalSection(&g_lock);
        InitializeCriticalSection(&g_load);
        DisableThreadLibraryCalls(self);
    }
    return TRUE;
}
