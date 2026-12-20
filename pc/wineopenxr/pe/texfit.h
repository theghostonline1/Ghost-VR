// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
/*
 * Large textures a size smaller when the console's memory runs low, for every Direct3D 11 game (Kayak VR 598, Arizona
 * Sunshine Remake 661, Gunman Contracts 572, MADiSON 581, Blade and Sorcery 591: a PC's textures loaded until nothing
 * was left of the 12 GB the game, Wine and the graphics share, then the game stopped).
 *
 * PS5XR says how large a new texture may be (xrTextureLimitPS5XR). A texture over that is made without its largest mip
 * levels, and the game goes on seeing the one it asked for: its size (GetDesc), its mip levels by number in views,
 * uploads and copies. What it writes to a level that isn't there is dropped. A shader samples by 0..1, so the picture is
 * the same at half the detail, with a quarter of the memory.
 *
 * Only what games load from disk: block compressed (BC1-BC7), read by shaders alone, with mip levels, never mapped.
 * The limit only goes down while a game runs, so a level copied out of an older texture into a larger one (Unreal's and
 * Unity's texture streaming) is always there: texture sizes are cut to the same side, not by the same number of levels.
 *
 * The methods are replaced in the device's, contexts' and textures' tables, which all objects of a kind share.
 * The includer gives: UINT texfit_limit(void) and void texfit_log(const char *format, ...).
 */
#ifndef TEXFIT_H
#define TEXFIT_H
#include <windows.h>
#include <d3d11_1.h>
#include <d3d11_3.h>

/* one texture without its first `cut` levels; it goes when the texture does (its private data) */
struct texfit
{
    IUnknown iface;
    LONG refs;
    struct texfit *next;
    ID3D11Resource *key;
    UINT cut;
    D3D11_TEXTURE2D_DESC asked;
};

#define TEXFIT_BUCKETS 4096u
static struct texfit *texfit_table[TEXFIT_BUCKETS];
static SRWLOCK texfit_lock = SRWLOCK_INIT;
static LONG texfit_count;          /* textures cut that are alive */
static LONG64 texfit_saved;        /* bytes their missing levels would have taken */
static DWORD texfit_inside = TLS_OUT_OF_INDEXES;   /* a replaced method calling another of DXVK's */
static const GUID texfit_guid = {0x6f1cbe0a, 0x2a53, 0x4d1c, {0x9c, 0x7e, 0x31, 0x0d, 0x5b, 0x77, 0x42, 0x19}};

static UINT texfit_limit(void);
#ifndef texfit_log
static void texfit_log(const char *format, ...);
#endif

static UINT texfit_bucket(const void *p) { return (UINT)(((ULONG_PTR)p >> 4) ^ ((ULONG_PTR)p >> 16)) & (TEXFIT_BUCKETS - 1); }

static HRESULT STDMETHODCALLTYPE texfit_QueryInterface(IUnknown *iface, REFIID iid, void **out)
{
    if (!IsEqualIID(iid, &IID_IUnknown)) { *out = NULL; return E_NOINTERFACE; }
    IUnknown_AddRef(iface);
    *out = iface;
    return S_OK;
}
static ULONG STDMETHODCALLTYPE texfit_AddRef(IUnknown *iface) { return InterlockedIncrement(&((struct texfit *)iface)->refs); }
static ULONG STDMETHODCALLTYPE texfit_Release(IUnknown *iface)
{
    struct texfit *t = (struct texfit *)iface, **at;
    const ULONG left = InterlockedDecrement(&t->refs);
    if (left) return left;
    AcquireSRWLockExclusive(&texfit_lock);
    for (at = &texfit_table[texfit_bucket(t->key)]; *at && *at != t; at = &(*at)->next) {}
    if (*at) { *at = t->next; InterlockedDecrement(&texfit_count); }
    ReleaseSRWLockExclusive(&texfit_lock);
    HeapFree(GetProcessHeap(), 0, t);
    return 0;
}
static CONST_VTBL IUnknownVtbl texfit_vtbl = {texfit_QueryInterface, texfit_AddRef, texfit_Release};

/* What was asked for a texture that was cut; FALSE for any other resource. */
static BOOL texfit_of(const void *resource, UINT *cut, D3D11_TEXTURE2D_DESC *asked)
{
    const struct texfit *t;
    BOOL found = FALSE;
    if (!resource || !*(volatile LONG *)&texfit_count) return FALSE;
    AcquireSRWLockShared(&texfit_lock);
    for (t = texfit_table[texfit_bucket(resource)]; t && t->key != resource; t = t->next) {}
    if (t)
    {
        *cut = t->cut;
        if (asked) *asked = t->asked;
        found = TRUE;
    }
    ReleaseSRWLockShared(&texfit_lock);
    return found;
}

static BOOL texfit_enter(void)
{
    if (TlsGetValue(texfit_inside)) return FALSE;
    TlsSetValue(texfit_inside, (void *)1);
    return TRUE;
}
static void texfit_leave(BOOL entered) { if (entered) TlsSetValue(texfit_inside, NULL); }

static BOOL texfit_block_format(DXGI_FORMAT f)
{
    return (f >= DXGI_FORMAT_BC1_TYPELESS && f <= DXGI_FORMAT_BC5_SNORM) || (f >= DXGI_FORMAT_BC6H_TYPELESS && f <= DXGI_FORMAT_BC7_UNORM_SRGB);
}
static UINT64 texfit_level_bytes(const D3D11_TEXTURE2D_DESC *d, UINT level)
{
    const UINT w = d->Width >> level ? d->Width >> level : 1, h = d->Height >> level ? d->Height >> level : 1;
    const BOOL half = (d->Format >= DXGI_FORMAT_BC1_TYPELESS && d->Format <= DXGI_FORMAT_BC1_UNORM_SRGB) ||
                      (d->Format >= DXGI_FORMAT_BC4_TYPELESS && d->Format <= DXGI_FORMAT_BC4_SNORM);
    return (UINT64)((w + 3) / 4) * ((h + 3) / 4) * (half ? 8 : 16);
}

/* How many of a texture's first levels go: until its longer side is within the limit, with three left at least. */
static UINT texfit_cut(const D3D11_TEXTURE2D_DESC *d, UINT *levels, UINT limit)
{
    const UINT side = d->Width > d->Height ? d->Width : d->Height;
    UINT full = 1, n = 0;
    while (side >> full) full++;
    *levels = d->MipLevels ? d->MipLevels : full;
    if (!limit || side <= limit || d->Usage == D3D11_USAGE_DYNAMIC || d->Usage == D3D11_USAGE_STAGING || d->CPUAccessFlags ||
        d->BindFlags != D3D11_BIND_SHADER_RESOURCE || d->SampleDesc.Count > 1 || !texfit_block_format(d->Format) ||
        (d->MiscFlags & ~(UINT)(D3D11_RESOURCE_MISC_RESOURCE_CLAMP | D3D11_RESOURCE_MISC_TEXTURECUBE))) return 0;
    while (side >> n > limit && n + 3 < *levels) n++;
    /* a block compressed texture's largest level is made of whole blocks */
    while (n && ((d->Width >> n) % 4 || (d->Height >> n) % 4 || d->Width % (1u << n) || d->Height % (1u << n))) n--;
    return n;
}

/* -- the replaced methods ------------------------------------------------------------ */
static struct
{
    HRESULT (STDMETHODCALLTYPE *CreateTexture2D)(ID3D11Device *, const D3D11_TEXTURE2D_DESC *, const D3D11_SUBRESOURCE_DATA *, ID3D11Texture2D **);
    HRESULT (STDMETHODCALLTYPE *CreateShaderResourceView)(ID3D11Device *, ID3D11Resource *, const D3D11_SHADER_RESOURCE_VIEW_DESC *, ID3D11ShaderResourceView **);
    HRESULT (STDMETHODCALLTYPE *CreateDeferredContext)(ID3D11Device *, UINT, ID3D11DeviceContext **);
    HRESULT (STDMETHODCALLTYPE *CreateTexture2D1)(ID3D11Device3 *, const D3D11_TEXTURE2D_DESC1 *, const D3D11_SUBRESOURCE_DATA *, ID3D11Texture2D1 **);
    HRESULT (STDMETHODCALLTYPE *CreateShaderResourceView1)(ID3D11Device3 *, ID3D11Resource *, const D3D11_SHADER_RESOURCE_VIEW_DESC1 *, ID3D11ShaderResourceView1 **);
    void (STDMETHODCALLTYPE *GetDesc)(ID3D11Texture2D *, D3D11_TEXTURE2D_DESC *);
    void (STDMETHODCALLTYPE *GetDesc1)(ID3D11Texture2D1 *, D3D11_TEXTURE2D_DESC1 *);
} texfit_real;

/* DXVK's immediate and deferred contexts are two classes: each table keeps its own methods. */
struct texfit_context
{
    const void *table;
    void (STDMETHODCALLTYPE *UpdateSubresource)(ID3D11DeviceContext *, ID3D11Resource *, UINT, const D3D11_BOX *, const void *, UINT, UINT);
    void (STDMETHODCALLTYPE *CopySubresourceRegion)(ID3D11DeviceContext *, ID3D11Resource *, UINT, UINT, UINT, UINT, ID3D11Resource *, UINT, const D3D11_BOX *);
    void (STDMETHODCALLTYPE *CopyResource)(ID3D11DeviceContext *, ID3D11Resource *, ID3D11Resource *);
    void (STDMETHODCALLTYPE *SetResourceMinLOD)(ID3D11DeviceContext *, ID3D11Resource *, FLOAT);
    FLOAT (STDMETHODCALLTYPE *GetResourceMinLOD)(ID3D11DeviceContext *, ID3D11Resource *);
    void (STDMETHODCALLTYPE *UpdateSubresource1)(ID3D11DeviceContext1 *, ID3D11Resource *, UINT, const D3D11_BOX *, const void *, UINT, UINT, UINT);
    void (STDMETHODCALLTYPE *CopySubresourceRegion1)(ID3D11DeviceContext1 *, ID3D11Resource *, UINT, UINT, UINT, UINT, ID3D11Resource *, UINT, const D3D11_BOX *, UINT);
};
static struct texfit_context texfit_contexts[4];
static const struct texfit_context *texfit_context_of(const void *iface)
{
    const void *table = *(const void *const *)iface;
    UINT i;
    for (i = 0; i < 3 && texfit_contexts[i].table != table; i++) {}
    return &texfit_contexts[i];
}

/* A level's number in the texture that was made, FALSE when it isn't there. */
static BOOL texfit_sub(UINT cut, const D3D11_TEXTURE2D_DESC *asked, UINT *sub)
{
    const UINT level = *sub % asked->MipLevels, slice = *sub / asked->MipLevels;
    if (level < cut) return FALSE;
    *sub = level - cut + slice * (asked->MipLevels - cut);
    return TRUE;
}

static void texfit_keep(ID3D11Texture2D *texture, const D3D11_TEXTURE2D_DESC *asked, UINT levels, UINT cut)
{
    struct texfit *t = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *t);
    UINT64 saved = 0;
    UINT i, n;
    if (!t) return;
    t->iface.lpVtbl = (void *)&texfit_vtbl;
    t->refs = 1;
    t->key = (ID3D11Resource *)texture;
    t->cut = cut;
    t->asked = *asked;
    t->asked.MipLevels = levels;
    for (i = 0; i < cut; i++) saved += texfit_level_bytes(asked, i) * asked->ArraySize;
    n = texfit_bucket(texture);
    AcquireSRWLockExclusive(&texfit_lock);
    t->next = texfit_table[n];
    texfit_table[n] = t;
    InterlockedIncrement(&texfit_count);
    ReleaseSRWLockExclusive(&texfit_lock);
    ID3D11Texture2D_SetPrivateDataInterface(texture, &texfit_guid, &t->iface);
    texfit_Release(&t->iface);   /* the texture holds it now */
    {
        const LONG64 all = InterlockedExchangeAdd64(&texfit_saved, (LONG64)saved) + (LONG64)saved;
        static LONG told;   /* at 64 MB, then at every doubling */
        const LONG at = told;
        if ((all >> 26) >> at && InterlockedCompareExchange(&told, at + 1, at) == at)
            texfit_log("textures: %ld made smaller so far, %lld MB less memory (the last %ux%u as %ux%u)", texfit_count,
                       (long long)(all >> 20), asked->Width, asked->Height, asked->Width >> cut, asked->Height >> cut);
    }
}

/* The game's data without the levels that go; NULL when there was none (or no memory for the list). */
static D3D11_SUBRESOURCE_DATA *texfit_data(const D3D11_SUBRESOURCE_DATA *data, UINT levels, UINT slices, UINT cut)
{
    D3D11_SUBRESOURCE_DATA *out = data ? HeapAlloc(GetProcessHeap(), 0, (SIZE_T)(levels - cut) * slices * sizeof *out) : NULL;
    UINT s, l;
    if (out)
        for (s = 0; s < slices; s++)
            for (l = cut; l < levels; l++) out[s * (levels - cut) + l - cut] = data[s * levels + l];
    return out;
}

static void STDMETHODCALLTYPE texfit_GetDesc(ID3D11Texture2D *iface, D3D11_TEXTURE2D_DESC *out)
{
    D3D11_TEXTURE2D_DESC asked;
    UINT cut;
    texfit_real.GetDesc(iface, out);
    if (texfit_of(iface, &cut, &asked)) out->Width = asked.Width, out->Height = asked.Height, out->MipLevels = asked.MipLevels;
}
static void STDMETHODCALLTYPE texfit_GetDesc1(ID3D11Texture2D1 *iface, D3D11_TEXTURE2D_DESC1 *out)
{
    D3D11_TEXTURE2D_DESC asked;
    UINT cut;
    texfit_real.GetDesc1(iface, out);
    if (texfit_of(iface, &cut, &asked)) out->Width = asked.Width, out->Height = asked.Height, out->MipLevels = asked.MipLevels;
}

/* puts ours in a table's place, once; keeps what was there */
static void texfit_put(void *slot, void *ours, void *real)
{
    void **at = slot;
    DWORD was;
    if (*at == ours || !VirtualProtect(at, sizeof *at, PAGE_READWRITE, &was)) return;
    *(void **)real = *at;
    InterlockedExchangePointer(at, ours);
    VirtualProtect(at, sizeof *at, was, &was);
}

static void texfit_texture_table(ID3D11Texture2D *texture)
{
    ID3D11Texture2D1 *one;
    texfit_put(&((ID3D11Texture2DVtbl *)texture->lpVtbl)->GetDesc, texfit_GetDesc, &texfit_real.GetDesc);
    if (SUCCEEDED(ID3D11Texture2D_QueryInterface(texture, &IID_ID3D11Texture2D1, (void **)&one)))
    {
        texfit_put(&((ID3D11Texture2D1Vtbl *)one->lpVtbl)->GetDesc1, texfit_GetDesc1, &texfit_real.GetDesc1);
        ID3D11Texture2D1_Release(one);
    }
}

static HRESULT STDMETHODCALLTYPE texfit_CreateTexture2D(ID3D11Device *iface, const D3D11_TEXTURE2D_DESC *desc, const D3D11_SUBRESOURCE_DATA *data, ID3D11Texture2D **out)
{
    const BOOL first = texfit_enter();
    UINT levels, cut = first && desc && out ? texfit_cut(desc, &levels, texfit_limit()) : 0;
    D3D11_SUBRESOURCE_DATA *less = NULL;
    HRESULT hr = E_FAIL;
    if (cut && !(data && !(less = texfit_data(data, levels, desc->ArraySize, cut))))
    {
        D3D11_TEXTURE2D_DESC small = *desc;
        small.Width >>= cut, small.Height >>= cut, small.MipLevels = levels - cut;
        if (SUCCEEDED(hr = texfit_real.CreateTexture2D(iface, &small, less, out)))
        {
            texfit_texture_table(*out);
            texfit_keep(*out, desc, levels, cut);
        }
        HeapFree(GetProcessHeap(), 0, less);
    }
    if (FAILED(hr)) hr = texfit_real.CreateTexture2D(iface, desc, data, out);
    texfit_leave(first);
    return hr;
}
static HRESULT STDMETHODCALLTYPE texfit_CreateTexture2D1(ID3D11Device3 *iface, const D3D11_TEXTURE2D_DESC1 *desc, const D3D11_SUBRESOURCE_DATA *data, ID3D11Texture2D1 **out)
{
    const BOOL first = texfit_enter();
    D3D11_TEXTURE2D_DESC plain = {0};
    D3D11_SUBRESOURCE_DATA *less = NULL;
    HRESULT hr = E_FAIL;
    UINT levels, cut = 0;
    if (desc) memcpy(&plain, desc, sizeof plain);   /* TEXTURE2D_DESC1 is the same with TextureLayout after it */
    if (first && desc && out && desc->TextureLayout == D3D11_TEXTURE_LAYOUT_UNDEFINED) cut = texfit_cut(&plain, &levels, texfit_limit());
    if (cut && !(data && !(less = texfit_data(data, levels, desc->ArraySize, cut))))
    {
        D3D11_TEXTURE2D_DESC1 small = *desc;
        small.Width >>= cut, small.Height >>= cut, small.MipLevels = levels - cut;
        if (SUCCEEDED(hr = texfit_real.CreateTexture2D1(iface, &small, less, out)))
        {
            texfit_texture_table((ID3D11Texture2D *)*out);
            texfit_keep((ID3D11Texture2D *)*out, &plain, levels, cut);
        }
        HeapFree(GetProcessHeap(), 0, less);
    }
    if (FAILED(hr)) hr = texfit_real.CreateTexture2D1(iface, desc, data, out);
    texfit_leave(first);
    return hr;
}

/* A view's first level and how many, of the texture that was made. Levels that aren't there show as its first. */
static void texfit_range(UINT cut, UINT *most, UINT *count)
{
    const UINT end = *count == ~0u ? ~0u : *most + *count;
    *most = *most > cut ? *most - cut : 0;
    if (end != ~0u) *count = end > cut && end - cut > *most ? end - cut - *most : 1;
}
#define TEXFIT_VIEW(d, cut)                                                                                                     \
    do {                                                                                                                        \
        switch ((d).ViewDimension)                                                                                              \
        {                                                                                                                       \
            case D3D11_SRV_DIMENSION_TEXTURE2D: texfit_range(cut, &(d).Texture2D.MostDetailedMip, &(d).Texture2D.MipLevels); break; \
            case D3D11_SRV_DIMENSION_TEXTURE2DARRAY:                                                                            \
                texfit_range(cut, &(d).Texture2DArray.MostDetailedMip, &(d).Texture2DArray.MipLevels); break;                   \
            case D3D11_SRV_DIMENSION_TEXTURECUBE: texfit_range(cut, &(d).TextureCube.MostDetailedMip, &(d).TextureCube.MipLevels); break; \
            case D3D11_SRV_DIMENSION_TEXTURECUBEARRAY:                                                                          \
                texfit_range(cut, &(d).TextureCubeArray.MostDetailedMip, &(d).TextureCubeArray.MipLevels); break;               \
            default: break;                                                                                                     \
        }                                                                                                                       \
    } while (0)

static HRESULT STDMETHODCALLTYPE texfit_CreateShaderResourceView(ID3D11Device *iface, ID3D11Resource *resource, const D3D11_SHADER_RESOURCE_VIEW_DESC *desc, ID3D11ShaderResourceView **out)
{
    const BOOL first = texfit_enter();
    D3D11_SHADER_RESOURCE_VIEW_DESC own;
    HRESULT hr;
    UINT cut;
    if (first && desc && texfit_of(resource, &cut, NULL))
    {
        own = *desc;
        TEXFIT_VIEW(own, cut);
        desc = &own;
    }
    hr = texfit_real.CreateShaderResourceView(iface, resource, desc, out);
    texfit_leave(first);
    return hr;
}
static HRESULT STDMETHODCALLTYPE texfit_CreateShaderResourceView1(ID3D11Device3 *iface, ID3D11Resource *resource, const D3D11_SHADER_RESOURCE_VIEW_DESC1 *desc, ID3D11ShaderResourceView1 **out)
{
    const BOOL first = texfit_enter();
    D3D11_SHADER_RESOURCE_VIEW_DESC1 own;
    HRESULT hr;
    UINT cut;
    if (first && desc && texfit_of(resource, &cut, NULL))
    {
        own = *desc;
        TEXFIT_VIEW(own, cut);
        desc = &own;
    }
    hr = texfit_real.CreateShaderResourceView1(iface, resource, desc, out);
    texfit_leave(first);
    return hr;
}

static void STDMETHODCALLTYPE texfit_UpdateSubresource(ID3D11DeviceContext *iface, ID3D11Resource *to, UINT sub, const D3D11_BOX *box, const void *data, UINT row, UINT depth)
{
    const BOOL first = texfit_enter();
    D3D11_TEXTURE2D_DESC asked;
    UINT cut;
    if (!first || !texfit_of(to, &cut, &asked) || texfit_sub(cut, &asked, &sub))
        texfit_context_of(iface)->UpdateSubresource(iface, to, sub, box, data, row, depth);
    texfit_leave(first);
}
static void STDMETHODCALLTYPE texfit_UpdateSubresource1(ID3D11DeviceContext1 *iface, ID3D11Resource *to, UINT sub, const D3D11_BOX *box, const void *data, UINT row, UINT depth, UINT flags)
{
    const BOOL first = texfit_enter();
    D3D11_TEXTURE2D_DESC asked;
    UINT cut;
    if (!first || !texfit_of(to, &cut, &asked) || texfit_sub(cut, &asked, &sub))
        texfit_context_of(iface)->UpdateSubresource1(iface, to, sub, box, data, row, depth, flags);
    texfit_leave(first);
}

static BOOL texfit_copy_subs(ID3D11Resource *to, UINT *to_sub, ID3D11Resource *from, UINT *from_sub)
{
    D3D11_TEXTURE2D_DESC asked;
    UINT cut;
    if (texfit_of(to, &cut, &asked) && !texfit_sub(cut, &asked, to_sub)) return FALSE;
    return !texfit_of(from, &cut, &asked) || texfit_sub(cut, &asked, from_sub);
}
static void STDMETHODCALLTYPE texfit_CopySubresourceRegion(ID3D11DeviceContext *iface, ID3D11Resource *to, UINT to_sub, UINT x, UINT y, UINT z, ID3D11Resource *from, UINT from_sub, const D3D11_BOX *box)
{
    const BOOL first = texfit_enter();
    if (!first || texfit_copy_subs(to, &to_sub, from, &from_sub))
        texfit_context_of(iface)->CopySubresourceRegion(iface, to, to_sub, x, y, z, from, from_sub, box);
    texfit_leave(first);
}
static void STDMETHODCALLTYPE texfit_CopySubresourceRegion1(ID3D11DeviceContext1 *iface, ID3D11Resource *to, UINT to_sub, UINT x, UINT y, UINT z, ID3D11Resource *from, UINT from_sub, const D3D11_BOX *box, UINT flags)
{
    const BOOL first = texfit_enter();
    if (!first || texfit_copy_subs(to, &to_sub, from, &from_sub))
        texfit_context_of(iface)->CopySubresourceRegion1(iface, to, to_sub, x, y, z, from, from_sub, box, flags);
    texfit_leave(first);
}
static void STDMETHODCALLTYPE texfit_CopyResource(ID3D11DeviceContext *iface, ID3D11Resource *to, ID3D11Resource *from)
{
    const BOOL first = texfit_enter();
    const struct texfit_context *c = texfit_context_of(iface);
    D3D11_TEXTURE2D_DESC a = {0}, b = {0};
    UINT to_cut = 0, from_cut = 0;
    const BOOL to_is = first && texfit_of(to, &to_cut, &a), from_is = first && texfit_of(from, &from_cut, &b);
    if (to_cut == from_cut) c->CopyResource(iface, to, from);
    else
    {
        /* one was made before the limit came down: level by level, what both have */
        const D3D11_TEXTURE2D_DESC *d = to_is ? &a : &b;
        UINT i;
        (void)from_is;
        for (i = 0; i < d->MipLevels * d->ArraySize; i++)
        {
            UINT to_sub = i, from_sub = i;
            if (texfit_copy_subs(to, &to_sub, from, &from_sub)) c->CopySubresourceRegion(iface, to, to_sub, 0, 0, 0, from, from_sub, NULL);
        }
    }
    texfit_leave(first);
}
static void STDMETHODCALLTYPE texfit_SetResourceMinLOD(ID3D11DeviceContext *iface, ID3D11Resource *resource, FLOAT lod)
{
    UINT cut;
    if (texfit_of(resource, &cut, NULL)) lod = lod > (FLOAT)cut ? lod - (FLOAT)cut : 0.0f;
    texfit_context_of(iface)->SetResourceMinLOD(iface, resource, lod);
}
static FLOAT STDMETHODCALLTYPE texfit_GetResourceMinLOD(ID3D11DeviceContext *iface, ID3D11Resource *resource)
{
    const FLOAT lod = texfit_context_of(iface)->GetResourceMinLOD(iface, resource);
    UINT cut;
    return texfit_of(resource, &cut, NULL) ? lod + (FLOAT)cut : lod;
}

static void texfit_context_table(ID3D11DeviceContext *context)
{
    const void *table = context->lpVtbl;
    ID3D11DeviceContextVtbl *v = (ID3D11DeviceContextVtbl *)context->lpVtbl;
    struct texfit_context *c = NULL;
    ID3D11DeviceContext1 *one;
    UINT i;
    AcquireSRWLockExclusive(&texfit_lock);
    for (i = 0; i < 3 && !c; i++)
    {
        if (texfit_contexts[i].table == table) break;
        if (!texfit_contexts[i].table) c = &texfit_contexts[i];
    }
    if (c)
    {
        /* what the hooks call is in place before the first of them is: another thread may be drawing */
        c->UpdateSubresource = v->UpdateSubresource, c->CopySubresourceRegion = v->CopySubresourceRegion;
        c->CopyResource = v->CopyResource, c->SetResourceMinLOD = v->SetResourceMinLOD, c->GetResourceMinLOD = v->GetResourceMinLOD;
        if (SUCCEEDED(ID3D11DeviceContext_QueryInterface(context, &IID_ID3D11DeviceContext1, (void **)&one)))
        {
            ID3D11DeviceContext1Vtbl *v1 = (ID3D11DeviceContext1Vtbl *)one->lpVtbl;
            if ((const void *)v1 == table)
            {
                c->UpdateSubresource1 = v1->UpdateSubresource1, c->CopySubresourceRegion1 = v1->CopySubresourceRegion1;
            }
            ID3D11DeviceContext1_Release(one);
        }
        InterlockedExchangePointer((void **)&c->table, (void *)table);
        {
            void *was;
            texfit_put(&v->UpdateSubresource, texfit_UpdateSubresource, &was);
            texfit_put(&v->CopySubresourceRegion, texfit_CopySubresourceRegion, &was);
            texfit_put(&v->CopyResource, texfit_CopyResource, &was);
            texfit_put(&v->SetResourceMinLOD, texfit_SetResourceMinLOD, &was);
            texfit_put(&v->GetResourceMinLOD, texfit_GetResourceMinLOD, &was);
            if (c->UpdateSubresource1)
            {
                ID3D11DeviceContext1Vtbl *v1 = (ID3D11DeviceContext1Vtbl *)v;
                texfit_put(&v1->UpdateSubresource1, texfit_UpdateSubresource1, &was);
                texfit_put(&v1->CopySubresourceRegion1, texfit_CopySubresourceRegion1, &was);
            }
        }
    }
    ReleaseSRWLockExclusive(&texfit_lock);
}

static HRESULT STDMETHODCALLTYPE texfit_CreateDeferredContext(ID3D11Device *iface, UINT flags, ID3D11DeviceContext **out)
{
    const HRESULT hr = texfit_real.CreateDeferredContext(iface, flags, out);
    if (SUCCEEDED(hr) && out && *out) texfit_context_table(*out);
    return hr;
}

/* For a device the game draws with: every device and context of its kind from here. */
static void texfit_install(ID3D11Device *device)
{
    static LONG done;
    ID3D11DeviceVtbl *v = (ID3D11DeviceVtbl *)device->lpVtbl;
    ID3D11DeviceContext *context = NULL;
    ID3D11Device3 *three;
    HMODULE self;

    if (InterlockedCompareExchange(&done, 1, 0)) return;
    /* The tables hold this DLL's functions from here, and cut textures objects of its own: it stays loaded for the
     * process. The OpenXR loader frees it whenever a game ends VR, and Unity 5 and 2017 end it once before they make the
     * device they play on: their first texture jumped into the freed DLL (Duck Season, /gvr 677; 1.4.2 to 1.4.4). */
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (const WCHAR *)&done, &self)) return;
    if ((texfit_inside = TlsAlloc()) == TLS_OUT_OF_INDEXES) return;
    ID3D11Device_GetImmediateContext(device, &context);
    if (!context) return;
    texfit_context_table(context);
    ID3D11DeviceContext_Release(context);
    texfit_put(&v->CreateShaderResourceView, texfit_CreateShaderResourceView, &texfit_real.CreateShaderResourceView);
    texfit_put(&v->CreateDeferredContext, texfit_CreateDeferredContext, &texfit_real.CreateDeferredContext);
    if (SUCCEEDED(ID3D11Device_QueryInterface(device, &IID_ID3D11Device3, (void **)&three)))
    {
        ID3D11Device3Vtbl *v3 = (ID3D11Device3Vtbl *)three->lpVtbl;
        texfit_put(&v3->CreateShaderResourceView1, texfit_CreateShaderResourceView1, &texfit_real.CreateShaderResourceView1);
        texfit_put(&v3->CreateTexture2D1, texfit_CreateTexture2D1, &texfit_real.CreateTexture2D1);
        ID3D11Device3_Release(three);
    }
    texfit_put(&v->CreateTexture2D, texfit_CreateTexture2D, &texfit_real.CreateTexture2D);   /* last: the others are ready */
}
#endif
