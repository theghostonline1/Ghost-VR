/*
 * texfit.h on a real Direct3D 11 (DXVK under Wine on the Mac): textures made smaller when the limit says so, and the
 * game none the wiser. Every mip level has its own colour, so what a shader samples tells which level is there.
 *   asked     GetDesc gives the size and levels asked for
 *   uploads   with the data at creation, with UpdateSubresource level by level, copied from a staging texture, copied
 *             from another texture as engines stream (an older full one into a larger cut one)
 *   views     of everything, of chosen levels, of levels that are gone
 *   left be   no limit, small textures, uncompressed, render targets, textures without levels
 *   gone      a released texture leaves nothing behind, and one at the same address isn't taken for it
 */
#define COBJMACROS
#include <initguid.h>
#include <windows.h>
#include <d3d11_1.h>
#include <d3d11_3.h>
#include <d3dcompiler.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static UINT limit_now;
#include "texfit.h"
static UINT texfit_limit(void) { return limit_now; }
static char logged[4096];
static void texfit_log(const char *format, ...)
{
    va_list a;
    const size_t n = strlen(logged);
    va_start(a, format);
    vsnprintf(logged + n, sizeof logged - n, format, a);
    va_end(a);
    strncat(logged, "\n", sizeof logged - strlen(logged) - 1);
}

static int failed, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { failed++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); fflush(stdout); } } while (0)

static ID3D11Device *device;
static ID3D11DeviceContext *context;
static ID3D11Texture2D *target, *readback;
static ID3D11RenderTargetView *rtv;
static ID3D11Buffer *cb;

/* BC1: one colour for a whole level. Level l: red 8*l + 3 (of 31) */
static void level_block(unsigned char *b, UINT l, UINT slice)
{
    const unsigned short c = (unsigned short)(((8 * (l & 3) + 3) << 11) | ((slice * 16 + (l >> 2) * 8) & 63) << 5 | 5);
    memcpy(b, &c, 2), memcpy(b + 2, &c, 2), memset(b + 4, 0, 4);
}
static unsigned char *level_data(UINT w, UINT h, UINT l, UINT slice, UINT *row)
{
    const UINT bw = ((w >> l ? w >> l : 1) + 3) / 4, bh = ((h >> l ? h >> l : 1) + 3) / 4;
    unsigned char *p = malloc((size_t)bw * bh * 8);
    for (UINT i = 0; i < bw * bh; i++) level_block(p + i * 8, l, slice);
    *row = bw * 8;
    return p;
}
static int level_of(unsigned pixel)   /* RGBA8 the shader drew -> the level (and slice * 100) */
{
    const int r = ((pixel & 255) * 31 + 127) / 255, g = (((pixel >> 8) & 255) * 63 + 127) / 255;
    return (r - 3) / 8 + (g % 16) / 8 * 4 + (g / 16) * 100;
}

static int sample(ID3D11ShaderResourceView *v, float lod)   /* the level a shader gets at this level of detail */
{
    const float data[4] = {lod};
    const FLOAT clear[4] = {0};
    D3D11_MAPPED_SUBRESOURCE m;
    unsigned pixel = 0;
    ID3D11DeviceContext_UpdateSubresource(context, (ID3D11Resource *)cb, 0, NULL, data, 0, 0);
    ID3D11DeviceContext_ClearRenderTargetView(context, rtv, clear);
    ID3D11DeviceContext_PSSetShaderResources(context, 0, 1, &v);
    ID3D11DeviceContext_Draw(context, 3, 0);
    ID3D11DeviceContext_CopyResource(context, (ID3D11Resource *)readback, (ID3D11Resource *)target);
    if (SUCCEEDED(ID3D11DeviceContext_Map(context, (ID3D11Resource *)readback, 0, D3D11_MAP_READ, 0, &m)))
    {
        pixel = *(unsigned *)m.pData;
        ID3D11DeviceContext_Unmap(context, (ID3D11Resource *)readback, 0);
    }
    return level_of(pixel);
}

static D3D11_TEXTURE2D_DESC desc_of(UINT w, UINT h, UINT mips)
{
    D3D11_TEXTURE2D_DESC d = {w, h, mips, 1, DXGI_FORMAT_BC1_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE, 0, 0};
    return d;
}
static UINT real_width(ID3D11Texture2D *t)
{
    D3D11_TEXTURE2D_DESC d;
    if (texfit_real.GetDesc) texfit_real.GetDesc(t, &d); else ID3D11Texture2D_GetDesc(t, &d);
    return d.Width;
}
static ID3D11Texture2D *made_with_data(UINT w, UINT h, UINT mips, UINT slices)
{
    D3D11_TEXTURE2D_DESC d = desc_of(w, h, mips);
    D3D11_SUBRESOURCE_DATA *data = calloc((size_t)mips * slices, sizeof *data);
    ID3D11Texture2D *t = NULL;
    d.ArraySize = slices, d.Usage = D3D11_USAGE_IMMUTABLE;
    for (UINT s = 0; s < slices; s++)
        for (UINT l = 0; l < mips; l++) data[s * mips + l].pSysMem = level_data(w, h, l, s, &data[s * mips + l].SysMemPitch);
    CHECK(SUCCEEDED(ID3D11Device_CreateTexture2D(device, &d, data, &t)), "a %ux%u texture with its data", w, h);
    for (UINT i = 0; i < mips * slices; i++) free((void *)data[i].pSysMem);
    free(data);
    return t;
}
static ID3D11Texture2D *made_empty(UINT w, UINT h, UINT mips)
{
    const D3D11_TEXTURE2D_DESC d = desc_of(w, h, mips);
    ID3D11Texture2D *t = NULL;
    CHECK(SUCCEEDED(ID3D11Device_CreateTexture2D(device, &d, NULL, &t)), "an empty %ux%u texture", w, h);
    return t;
}
static void upload(ID3D11Texture2D *t, UINT w, UINT h, UINT mips)
{
    for (UINT l = 0; l < mips; l++)
    {
        UINT row;
        unsigned char *p = level_data(w, h, l, 0, &row);
        ID3D11DeviceContext_UpdateSubresource(context, (ID3D11Resource *)t, l, NULL, p, row, 0);
        free(p);
    }
}
static int seen(ID3D11Texture2D *t, const D3D11_SHADER_RESOURCE_VIEW_DESC *vd, float lod)
{
    ID3D11ShaderResourceView *v = NULL;
    int l;
    if (FAILED(ID3D11Device_CreateShaderResourceView(device, (ID3D11Resource *)t, vd, &v))) return -1;
    l = sample(v, lod);
    ID3D11ShaderResourceView_Release(v);
    return l;
}

static int setup(void)
{
    static const char vs[] = "float4 main(uint i : SV_VertexID) : SV_Position { return float4(i == 2 ? 3 : -1, i == 1 ? 3 : -1, 0, 1); }";
    static const char ps[] = "Texture2D t : register(t0); SamplerState s : register(s0); cbuffer c : register(b0) { float lod; };"
                             "float4 main(float4 p : SV_Position) : SV_Target { return t.SampleLevel(s, float2(0.5, 0.5), lod); }";
    const D3D_FEATURE_LEVEL want = D3D_FEATURE_LEVEL_11_0;
    ID3DBlob *b = NULL, *e = NULL;
    ID3D11VertexShader *v;
    ID3D11PixelShader *p;
    ID3D11SamplerState *s;
    D3D11_TEXTURE2D_DESC d = {4, 4, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0};
    D3D11_BUFFER_DESC bd = {16, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0};
    D3D11_SAMPLER_DESC sd = {D3D11_FILTER_MIN_MAG_MIP_POINT, D3D11_TEXTURE_ADDRESS_CLAMP, D3D11_TEXTURE_ADDRESS_CLAMP, D3D11_TEXTURE_ADDRESS_CLAMP,
                             0, 1, D3D11_COMPARISON_NEVER, {0}, 0, 100};
    const D3D11_VIEWPORT view = {0, 0, 4, 4, 0, 1};
    if (FAILED(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, &want, 1, D3D11_SDK_VERSION, &device, NULL, &context))) return 0;
    if (FAILED(D3DCompile(vs, sizeof vs - 1, NULL, NULL, NULL, "main", "vs_5_0", 0, 0, &b, &e))) return 0;
    ID3D11Device_CreateVertexShader(device, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &v);
    if (FAILED(D3DCompile(ps, sizeof ps - 1, NULL, NULL, NULL, "main", "ps_5_0", 0, 0, &b, &e))) return 0;
    ID3D11Device_CreatePixelShader(device, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &p);
    ID3D11Device_CreateSamplerState(device, &sd, &s);
    ID3D11Device_CreateTexture2D(device, &d, NULL, &target);
    ID3D11Device_CreateRenderTargetView(device, (ID3D11Resource *)target, NULL, &rtv);
    d.Usage = D3D11_USAGE_STAGING, d.BindFlags = 0, d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ID3D11Device_CreateTexture2D(device, &d, NULL, &readback);
    ID3D11Device_CreateBuffer(device, &bd, NULL, &cb);
    ID3D11DeviceContext_VSSetShader(context, v, NULL, 0);
    ID3D11DeviceContext_PSSetShader(context, p, NULL, 0);
    ID3D11DeviceContext_PSSetSamplers(context, 0, 1, &s);
    ID3D11DeviceContext_PSSetConstantBuffers(context, 0, 1, &cb);
    ID3D11DeviceContext_OMSetRenderTargets(context, 1, &rtv, NULL);
    ID3D11DeviceContext_RSSetViewports(context, 1, &view);
    ID3D11DeviceContext_IASetPrimitiveTopology(context, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    return 1;
}

int main(void)
{
    ID3D11Texture2D *old, *t, *u, *staging;
    D3D11_TEXTURE2D_DESC d;
    D3D11_SHADER_RESOURCE_VIEW_DESC v = {DXGI_FORMAT_BC1_UNORM, D3D11_SRV_DIMENSION_TEXTURE2D};
    if (!setup()) { printf("texfit: no Direct3D 11 here\n"); return 2; }

    /* before: what the shader reads is what the test thinks it is */
    old = made_with_data(1024, 1024, 11, 1);
    CHECK(seen(old, NULL, 0) == 0 && seen(old, NULL, 3) == 3 && seen(old, NULL, 6) == 6, "the test reads levels right (%d %d %d)",
          seen(old, NULL, 0), seen(old, NULL, 3), seen(old, NULL, 6));
    texfit_install(device);
    texfit_install(device);

    /* no limit: nothing changes */
    t = made_with_data(4096, 2048, 13, 1);
    CHECK(real_width(t) == 4096 && seen(t, NULL, 0) == 0, "no limit: as asked (%u, level %d)", real_width(t), seen(t, NULL, 0));
    ID3D11Texture2D_Release(t);

    limit_now = 1024;
    t = made_with_data(4096, 2048, 13, 1);
    ID3D11Texture2D_GetDesc(t, &d);
    CHECK(real_width(t) == 1024, "a 4096x2048 texture is 1024 wide (%u)", real_width(t));
    CHECK(d.Width == 4096 && d.Height == 2048 && d.MipLevels == 13, "the game sees its own: %ux%u, %u levels", d.Width, d.Height, d.MipLevels);
    CHECK(seen(t, NULL, 0) == 2 && seen(t, NULL, 1) == 3 && seen(t, NULL, 4) == 6, "its levels from the third on (%d %d %d)", seen(t, NULL, 0),
          seen(t, NULL, 1), seen(t, NULL, 4));
    v.Texture2D.MostDetailedMip = 3, v.Texture2D.MipLevels = 2;
    CHECK(seen(t, &v, 0) == 3 && seen(t, &v, 1) == 4 && seen(t, &v, 9) == 4, "a view of levels 3 and 4 (%d %d %d)", seen(t, &v, 0), seen(t, &v, 1), seen(t, &v, 9));
    v.Texture2D.MostDetailedMip = 1, v.Texture2D.MipLevels = 3;
    CHECK(seen(t, &v, 0) == 2 && seen(t, &v, 9) == 3, "a view of levels 1 to 3: what is left of them (%d %d)", seen(t, &v, 0), seen(t, &v, 9));
    v.Texture2D.MostDetailedMip = 0, v.Texture2D.MipLevels = 1;
    CHECK(seen(t, &v, 0) == 2 && seen(t, &v, 9) == 2, "a view of a level that is gone: the largest there is (%d %d)", seen(t, &v, 0), seen(t, &v, 9));
    v.Texture2D.MostDetailedMip = 4, v.Texture2D.MipLevels = ~0u;
    CHECK(seen(t, &v, 0) == 4, "a view from level 4 to the end (%d)", seen(t, &v, 0));
    ID3D11Texture2D_Release(t);

    /* filled after it was made */
    t = made_empty(2048, 2048, 0);
    ID3D11Texture2D_GetDesc(t, &d);
    CHECK(real_width(t) == 1024 && d.Width == 2048 && d.MipLevels == 12, "all levels asked with 0: %u wide, the game sees %u levels", real_width(t), d.MipLevels);
    upload(t, 2048, 2048, 12);
    CHECK(seen(t, NULL, 0) == 1 && seen(t, NULL, 3) == 4, "uploaded level by level (%d %d)", seen(t, NULL, 0), seen(t, NULL, 3));

    /* as engines stream: the older texture's levels into a larger one's, one level down */
    u = made_empty(2048, 2048, 12);
    for (UINT l = 1; l < 12; l++) ID3D11DeviceContext_CopySubresourceRegion(context, (ID3D11Resource *)u, l, 0, 0, 0, (ID3D11Resource *)old, l - 1, NULL);
    CHECK(seen(u, NULL, 0) == 0 && seen(u, NULL, 2) == 2, "levels copied from an older texture, not cut (%d %d)", seen(u, NULL, 0), seen(u, NULL, 2));
    ID3D11Texture2D_Release(u);
    u = made_empty(4096, 4096, 13);
    for (UINT l = 1; l < 13; l++) ID3D11DeviceContext_CopySubresourceRegion(context, (ID3D11Resource *)u, l, 0, 0, 0, (ID3D11Resource *)t, l - 1, NULL);
    CHECK(real_width(u) == 1024 && seen(u, NULL, 0) == 1 && seen(u, NULL, 2) == 3, "levels copied from one cut less (%d %d)", seen(u, NULL, 0), seen(u, NULL, 2));
    ID3D11Texture2D_Release(u);

    /* CopyResource: both cut the same; and one from before the limit came down */
    u = made_empty(2048, 2048, 12);
    ID3D11DeviceContext_CopyResource(context, (ID3D11Resource *)u, (ID3D11Resource *)t);
    CHECK(seen(u, NULL, 0) == 1 && seen(u, NULL, 3) == 4, "CopyResource between two (%d %d)", seen(u, NULL, 0), seen(u, NULL, 3));
    ID3D11Texture2D_Release(u);
    limit_now = 512;
    u = made_empty(2048, 2048, 12);
    ID3D11DeviceContext_CopyResource(context, (ID3D11Resource *)u, (ID3D11Resource *)t);
    CHECK(real_width(u) == 512 && seen(u, NULL, 0) == 2 && seen(u, NULL, 3) == 5, "CopyResource into one made later, smaller (%d %d)", seen(u, NULL, 0), seen(u, NULL, 3));
    ID3D11Texture2D_Release(u);
    limit_now = 1024;

    /* from a staging texture, as Unity uploads */
    d = desc_of(2048, 2048, 12);
    d.Usage = D3D11_USAGE_STAGING, d.BindFlags = 0, d.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    CHECK(SUCCEEDED(ID3D11Device_CreateTexture2D(device, &d, NULL, &staging)) && real_width(staging) == 2048, "a staging texture stays as asked");
    for (UINT l = 0; l < 12; l++)
    {
        D3D11_MAPPED_SUBRESOURCE m;
        if (FAILED(ID3D11DeviceContext_Map(context, (ID3D11Resource *)staging, l, D3D11_MAP_WRITE, 0, &m))) { CHECK(0, "mapping level %u", l); break; }
        for (UINT y = 0; y < ((2048u >> l) + 3) / 4; y++)
            for (UINT x = 0; x < ((2048u >> l) + 3) / 4; x++) level_block((unsigned char *)m.pData + y * m.RowPitch + x * 8, l, 0);
        ID3D11DeviceContext_Unmap(context, (ID3D11Resource *)staging, l);
    }
    u = made_empty(2048, 2048, 12);
    for (UINT l = 0; l < 12; l++) ID3D11DeviceContext_CopySubresourceRegion(context, (ID3D11Resource *)u, l, 0, 0, 0, (ID3D11Resource *)staging, l, NULL);
    CHECK(seen(u, NULL, 0) == 1 && seen(u, NULL, 3) == 4, "copied from staging (%d %d)", seen(u, NULL, 0), seen(u, NULL, 3));
    ID3D11Texture2D_Release(u);
    u = made_empty(2048, 2048, 12);
    ID3D11DeviceContext_CopyResource(context, (ID3D11Resource *)u, (ID3D11Resource *)staging);
    CHECK(seen(u, NULL, 0) == 1 && seen(u, NULL, 3) == 4, "CopyResource from staging (%d %d)", seen(u, NULL, 0), seen(u, NULL, 3));
    ID3D11DeviceContext_SetResourceMinLOD(context, (ID3D11Resource *)old, 3.0f);
    const BOOL min_lod = ID3D11DeviceContext_GetResourceMinLOD(context, (ID3D11Resource *)old) == 3.0f;   /* DXVK 1.10.3 has none */
    ID3D11DeviceContext_SetResourceMinLOD(context, (ID3D11Resource *)old, 0.0f);
    ID3D11DeviceContext_SetResourceMinLOD(context, (ID3D11Resource *)u, 3.0f);
    CHECK(!min_lod || ID3D11DeviceContext_GetResourceMinLOD(context, (ID3D11Resource *)u) == 3.0f, "the least level of detail reads back as set (%g)",
          ID3D11DeviceContext_GetResourceMinLOD(context, (ID3D11Resource *)u));
    ID3D11Texture2D_Release(u);
    ID3D11Texture2D_Release(staging);

    /* on a deferred context */
    {
        ID3D11DeviceContext *later = NULL;
        ID3D11CommandList *list = NULL;
        u = made_empty(2048, 2048, 12);
        CHECK(SUCCEEDED(ID3D11Device_CreateDeferredContext(device, 0, &later)), "a deferred context");
        if (later)
        {
            for (UINT l = 0; l < 12; l++)
            {
                UINT row;
                unsigned char *p = level_data(2048, 2048, l, 0, &row);
                ID3D11DeviceContext_UpdateSubresource(later, (ID3D11Resource *)u, l, NULL, p, row, 0);
                free(p);
            }
            ID3D11DeviceContext_FinishCommandList(later, FALSE, &list);
            ID3D11DeviceContext_ExecuteCommandList(context, list, TRUE);
            CHECK(seen(u, NULL, 0) == 1 && seen(u, NULL, 3) == 4, "uploaded on a deferred context (%d %d)", seen(u, NULL, 0), seen(u, NULL, 3));
            ID3D11CommandList_Release(list);
            ID3D11DeviceContext_Release(later);
        }
        ID3D11Texture2D_Release(u);
    }

    /* an array: each slice its own levels */
    u = made_with_data(2048, 2048, 12, 3);
    memset(&v, 0, sizeof v);
    v.Format = DXGI_FORMAT_BC1_UNORM, v.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    {
        D3D11_SHADER_RESOURCE_VIEW_DESC a = {DXGI_FORMAT_BC1_UNORM, D3D11_SRV_DIMENSION_TEXTURE2DARRAY};
        ID3D11Texture2D *flat = made_empty(2048, 2048, 12);
        ID3D11ShaderResourceView *av = NULL;
        a.Texture2DArray.MostDetailedMip = 2, a.Texture2DArray.MipLevels = 4, a.Texture2DArray.FirstArraySlice = 1, a.Texture2DArray.ArraySize = 2;
        CHECK(real_width(u) == 1024 && SUCCEEDED(ID3D11Device_CreateShaderResourceView(device, (ID3D11Resource *)u, &a, &av)), "an array's view");
        if (av) ID3D11ShaderResourceView_Release(av);
        for (UINT l = 0; l < 12; l++) ID3D11DeviceContext_CopySubresourceRegion(context, (ID3D11Resource *)flat, l, 0, 0, 0, (ID3D11Resource *)u, 2 * 12 + l, NULL);
        CHECK(seen(flat, NULL, 0) == 201 && seen(flat, NULL, 3) == 204, "the third slice's levels (%d %d)", seen(flat, NULL, 0), seen(flat, NULL, 3));
        ID3D11Texture2D_Release(flat);
    }
    ID3D11Texture2D_Release(u);

    /* what stays as asked */
    {
        struct { const char *what; UINT w, h, mips; DXGI_FORMAT f; UINT bind; } keep[] = {
            {"a small one", 1024, 1024, 11, DXGI_FORMAT_BC1_UNORM, D3D11_BIND_SHADER_RESOURCE},
            {"an uncompressed one", 2048, 2048, 12, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_SHADER_RESOURCE},
            {"a render target", 2048, 2048, 12, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET},
            {"one without levels", 2048, 2048, 1, DXGI_FORMAT_BC1_UNORM, D3D11_BIND_SHADER_RESOURCE},
            {"one with three levels", 2048, 2048, 3, DXGI_FORMAT_BC1_UNORM, D3D11_BIND_SHADER_RESOURCE},
        };
        for (size_t i = 0; i < sizeof keep / sizeof *keep; i++)
        {
            d = desc_of(keep[i].w, keep[i].h, keep[i].mips);
            d.Format = keep[i].f, d.BindFlags = keep[i].bind;
            u = NULL;
            CHECK(SUCCEEDED(ID3D11Device_CreateTexture2D(device, &d, NULL, &u)) && real_width(u) == keep[i].w, "%s stays (%u)", keep[i].what, u ? real_width(u) : 0);
            if (u) ID3D11Texture2D_Release(u);
        }
        /* a size whose half isn't made of whole blocks: cut as far as it goes */
        u = made_empty(2056, 2056, 12);
        CHECK(real_width(u) == 1028, "2056 a side goes to 1028, not 514 (%u)", real_width(u));
        ID3D11Texture2D_Release(u);
    }

    /* what a game loads: hundreds of megabytes less, and the log says it */
    {
        ID3D11Texture2D *large[4];
        for (int i = 0; i < 4; i++) large[i] = made_empty(8192, 8192, 14);
        for (int i = 0; i < 4; i++) ID3D11Texture2D_Release(large[i]);
    }

    /* Direct3D 11.1 and 11.3's versions of the same methods */
    {
        ID3D11DeviceContext1 *c1 = NULL;
        ID3D11Device3 *d3 = NULL;
        u = made_empty(2048, 2048, 12);
        if (SUCCEEDED(ID3D11DeviceContext_QueryInterface(context, &IID_ID3D11DeviceContext1, (void **)&c1)))
        {
            for (UINT l = 0; l < 12; l++)
            {
                UINT row;
                unsigned char *p = level_data(2048, 2048, l, 0, &row);
                if (l & 1) ID3D11DeviceContext1_UpdateSubresource1(c1, (ID3D11Resource *)u, l, NULL, p, row, 0, 0);
                else ID3D11DeviceContext1_CopySubresourceRegion1(c1, (ID3D11Resource *)u, l, 0, 0, 0, (ID3D11Resource *)t, l, NULL, 0);
                free(p);
            }
            CHECK(seen(u, NULL, 0) == 1 && seen(u, NULL, 1) == 2 && seen(u, NULL, 2) == 3, "UpdateSubresource1 and CopySubresourceRegion1 (%d %d %d)",
                  seen(u, NULL, 0), seen(u, NULL, 1), seen(u, NULL, 2));
            ID3D11DeviceContext1_Release(c1);
        }
        ID3D11Texture2D_Release(u);
        if (SUCCEEDED(ID3D11Device_QueryInterface(device, &IID_ID3D11Device3, (void **)&d3)))
        {
            D3D11_TEXTURE2D_DESC1 d1 = {2048, 2048, 12, 1, DXGI_FORMAT_BC1_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE, 0, 0, 0};
            ID3D11Texture2D1 *t1 = NULL;
            CHECK(SUCCEEDED(ID3D11Device3_CreateTexture2D1(d3, &d1, NULL, &t1)) && real_width((ID3D11Texture2D *)t1) == 1024, "CreateTexture2D1");
            if (t1)
            {
                memset(&d1, 0, sizeof d1);
                ID3D11Texture2D1_GetDesc1(t1, &d1);
                CHECK(d1.Width == 2048 && d1.MipLevels == 12, "GetDesc1 (%u, %u levels)", d1.Width, d1.MipLevels);
                ID3D11Texture2D1_Release(t1);
            }
            ID3D11Device3_Release(d3);
        }
        else printf("texfit: no ID3D11Device3 in this DXVK, its methods not run\n");
    }

    ID3D11Texture2D_Release(t);
    ID3D11DeviceContext_ClearState(context);
    ID3D11DeviceContext_Flush(context);
    CHECK(texfit_count == 0, "nothing kept for textures that are gone (%ld)", texfit_count);
    CHECK(strstr(logged, "made smaller"), "the log says so");
    printf("%s", logged);
    printf("texfit: %d checks, %s\n", checks, failed ? "FAILED" : "all passed");
    return failed != 0;
}
