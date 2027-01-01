/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * up_dx.h: the DirectX 12 the upscaler DLL (gvr_upscale.c) and its QSSR back end (gvr_qssr.c) share, and their line to PS5XR. */
#ifndef UP_DX_H
#define UP_DX_H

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

/* -- PS5XR ------------------------------------------------------------------------------------------------------------ */
typedef INT32 (WINAPI *ask_fn)(void *);
static ask_fn g_ask;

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
static void say(const char *format, ...) __attribute__((format(printf, 1, 2)));
static void say(const char *format, ...)
{
    gvr_upscale a = {.size = sizeof a, .used = -1};
    va_list v;
    va_start(v, format);
    vsnprintf(a.say, sizeof a.say, format, v);
    va_end(v);
    OutputDebugStringA(a.say);
    ask(&a);
}

/* -- small things --------------------------------------------------------------------------------------------------------- */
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
typedef HRESULT(WINAPI *serialize_fn)(const D3D12_ROOT_SIGNATURE_DESC *, D3D_ROOT_SIGNATURE_VERSION, ID3DBlob **, ID3DBlob **);

#endif
