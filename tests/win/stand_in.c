/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * stand_in.c: a stand-in for a real upscaler behind AMD's FidelityFX interface, for tests/win/test_upscale.c. The folder it
 * lies in says which one it plays; STAND_FSR4 and STAND_FSR3 say how it behaves: nocreate, nodispatch, slow, tint. */
#include "gpu.h"
#include "ffx/ffx_api_dx12.h"
#include "ffx/ffx_upscale.h"
#include "stand_in.h"
#include "shaders_dxbc.h"

static HMODULE self;
__declspec(dllexport) stand_seen stand;

typedef struct {
    ID3D12Device *dev;
    pass p;
    ID3D12Resource *hist[2];
    uint32_t w, h, at;
} ctx;

static int plays(void)
{
    char path[MAX_PATH];
    GetModuleFileNameA(self, path, MAX_PATH);
    return strstr(path, "fsr4") ? 4 : 3;
}
static bool told(const char *what)
{
    char v[64] = "";
    GetEnvironmentVariableA(plays() == 4 ? "STAND_FSR4" : "STAND_FSR3", v, sizeof v);
    return strstr(v, what) != NULL;
}
__declspec(dllexport) ffxReturnCode_t ffxCreateContext(ffxContext *out, ffxCreateContextDescHeader *desc, const ffxAllocationCallbacks *m)
{
    (void)m;
    stand.creates++;
    if (told("slow"))
        Sleep(1500);
    if (told("nocreate"))
        return FFX_API_RETURN_ERROR_RUNTIME_ERROR;
    ctx *c = calloc(1, sizeof *c);
    for (const ffxApiHeader *h = desc; h; h = h->pNext) {
        if (h->type == FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE) {
            const struct ffxCreateContextDescUpscale *u = (const void *)h;
            c->w = (u->maxUpscaleSize.width + 7) & ~7u, c->h = (u->maxUpscaleSize.height + 7) & ~7u, stand.flags = u->flags;
            stand.cap[0] = u->maxUpscaleSize.width, stand.cap[1] = u->maxUpscaleSize.height;
        } else if (h->type == FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12) {
            c->dev = ((const struct ffxCreateBackendDX12Desc *)h)->device;
        }
    }
    if (!c->dev || !c->w || !gpu_pass(c->dev, &c->p, stand_dxbc, sizeof stand_dxbc, 12, 3, 2))
        return FFX_API_RETURN_ERROR_PARAMETER;
    for (int i = 0; i < 2; i++)
        c->hist[i] = gpu_texture(c->dev, c->w, c->h, DXGI_FORMAT_R16G16B16A16_FLOAT);
    *out = c;
    stand.alive++;
    return FFX_API_RETURN_OK;
}
__declspec(dllexport) ffxReturnCode_t ffxDestroyContext(ffxContext *h, const ffxAllocationCallbacks *m)
{
    (void)m;
    ctx *c = *h;
    gpu_pass_free(&c->p);
    for (int i = 0; i < 2; i++)
        ID3D12Resource_Release(c->hist[i]);
    free(c);
    stand.alive--;
    return FFX_API_RETURN_OK;
}
__declspec(dllexport) ffxReturnCode_t ffxConfigure(ffxContext *h, const ffxConfigureDescHeader *d)
{
    (void)h;
    if (d->type == FFX_API_CONFIGURE_DESC_TYPE_UPSCALE_KEYVALUE)
        stand.key = (int)((const struct ffxConfigureDescUpscaleKeyValue *)d)->key + 1;
    return FFX_API_RETURN_OK;
}
__declspec(dllexport) ffxReturnCode_t ffxQuery(ffxContext *h, ffxQueryDescHeader *d)
{
    (void)h;
    if (d->type != FFX_API_QUERY_DESC_TYPE_GET_VERSIONS)
        return FFX_API_RETURN_ERROR_UNKNOWN_DESCTYPE;
    struct ffxQueryDescGetVersions *q = (void *)d;
    const uint64_t room = *q->outputCount;
    *q->outputCount = 2; /* the one that fits is the second */
    for (uint64_t i = 0; i < room && i < 2 && q->versionIds; i++)
        q->versionIds[i] = 100 + i, q->versionNames[i] = !i ? "1.0.0" : plays() == 4 ? "4.9.9" : "3.9.9";
    return FFX_API_RETURN_OK;
}
__declspec(dllexport) ffxReturnCode_t ffxDispatch(ffxContext *h, const ffxDispatchDescHeader *desc)
{
    ctx *c = *h;
    const struct ffxDispatchDescUpscale *d = (const void *)desc;
    stand.dispatches++;
    if (d->reset)
        stand.resets++;
    stand.in[0] = d->renderSize.width, stand.in[1] = d->renderSize.height, stand.out[0] = d->upscaleSize.width, stand.out[1] = d->upscaleSize.height;
    stand.jitter[0] = d->jitterOffset.x, stand.jitter[1] = d->jitterOffset.y, stand.mv_scale[0] = d->motionVectorScale.x, stand.mv_scale[1] = d->motionVectorScale.y;
    stand.fov = d->cameraFovAngleVertical, stand.output = d->output.resource;
    if (told("nodispatch") && stand.dispatches > 5)
        return FFX_API_RETURN_ERROR_RUNTIME_ERROR;
    struct { int32_t in[2], out[2]; float jitter[2], mv[2]; int32_t reset, tint; float had[2]; } k = {
        {(int32_t)d->renderSize.width, (int32_t)d->renderSize.height}, {(int32_t)d->upscaleSize.width, (int32_t)d->upscaleSize.height},
        {d->jitterOffset.x, d->jitterOffset.y}, {d->motionVectorScale.x, d->motionVectorScale.y}, d->reset, told("tint"), {(float)c->w, (float)c->h}};
    ID3D12Resource *keep = c->hist[c->at ^ 1], *had = c->hist[c->at];
    c->at ^= 1;
    gpu_barrier(d->commandList, had, GPU_WRITE, GPU_READ);
    ID3D12Resource *v[5] = {d->output.resource, keep, d->color.resource, d->motionVectors.resource, had};
    gpu_run(c->dev, d->commandList, &c->p, v, &k, 12, d->upscaleSize.width, d->upscaleSize.height);
    gpu_barrier(d->commandList, had, GPU_READ, GPU_WRITE);
    gpu_barrier(d->commandList, d->output.resource, GPU_WRITE, GPU_WRITE);
    return FFX_API_RETURN_OK;
}
BOOL WINAPI DllMain(HINSTANCE s, DWORD why, void *r)
{
    (void)r;
    if (why == DLL_PROCESS_ATTACH)
        self = s;
    return TRUE;
}
