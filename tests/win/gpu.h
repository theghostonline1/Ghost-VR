/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * gpu.h: the little of DirectX 12 the upscaler's test and its stand-in need. */
#ifndef TEST_GPU_H
#define TEST_GPU_H
#define COBJMACROS
#define WIDL_C_INLINE_WRAPPERS
#define WIN32_LEAN_AND_MEAN
#include <initguid.h>
#include <windows.h>
#include <d3d12.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    ID3D12RootSignature *root;
    ID3D12PipelineState *pipe;
    ID3D12DescriptorHeap *heap;
    UINT step, at, n, srv, uav;
} pass;

static ID3D12Resource *gpu_texture(ID3D12Device *d, UINT w, UINT h, DXGI_FORMAT f)
{
    ID3D12Resource *r = NULL;
    D3D12_HEAP_PROPERTIES hp = {.Type = D3D12_HEAP_TYPE_DEFAULT};
    D3D12_RESOURCE_DESC t = {0};
    t.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D, t.Width = w, t.Height = h, t.DepthOrArraySize = 1, t.MipLevels = 1;
    t.Format = f, t.SampleDesc.Count = 1, t.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    const HRESULT hr = ID3D12Device_CreateCommittedResource(d, &hp, D3D12_HEAP_FLAG_NONE, &t, D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                                                            NULL, &IID_ID3D12Resource, (void **)&r);
    if (FAILED(hr))
        printf("texture %ux%u format %d: %lx\n", w, h, f, hr);
    return r;
}
static bool gpu_pass(ID3D12Device *d, pass *p, const void *code, size_t size, UINT dwords, UINT srv, UINT uav)
{
    HRESULT(WINAPI *serialize)(const D3D12_ROOT_SIGNATURE_DESC *, D3D_ROOT_SIGNATURE_VERSION, ID3DBlob **, ID3DBlob **) =
        (void *)GetProcAddress(GetModuleHandleW(L"d3d12.dll"), "D3D12SerializeRootSignature");
    D3D12_DESCRIPTOR_RANGE r[2] = {{D3D12_DESCRIPTOR_RANGE_TYPE_UAV, uav, 0, 0, 0}, {D3D12_DESCRIPTOR_RANGE_TYPE_SRV, srv, 0, 0, uav}};
    D3D12_ROOT_PARAMETER par[2] = {0};
    par[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS, par[0].Constants.Num32BitValues = dwords;
    par[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    par[1].DescriptorTable.NumDescriptorRanges = srv ? 2 : 1, par[1].DescriptorTable.pDescriptorRanges = r;
    D3D12_STATIC_SAMPLER_DESC s = {0};
    s.Filter = D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT, s.AddressU = s.AddressV = s.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    s.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
    D3D12_ROOT_SIGNATURE_DESC rd = {2, par, 1, &s, 0};
    ID3DBlob *blob = NULL;
    if (!serialize || FAILED(serialize(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &blob, NULL)))
        return false;
    HRESULT hr = ID3D12Device_CreateRootSignature(d, 0, ID3D10Blob_GetBufferPointer(blob), ID3D10Blob_GetBufferSize(blob),
                                                  &IID_ID3D12RootSignature, (void **)&p->root);
    ID3D10Blob_Release(blob);
    D3D12_COMPUTE_PIPELINE_STATE_DESC pd = {0};
    pd.pRootSignature = p->root, pd.CS.pShaderBytecode = code, pd.CS.BytecodeLength = size;
    if (SUCCEEDED(hr))
        hr = ID3D12Device_CreateComputePipelineState(d, &pd, &IID_ID3D12PipelineState, (void **)&p->pipe);
    p->srv = srv, p->uav = uav, p->n = 64;
    D3D12_DESCRIPTOR_HEAP_DESC hd = {D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, p->n * (srv + uav), D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0};
    if (SUCCEEDED(hr))
        hr = ID3D12Device_CreateDescriptorHeap(d, &hd, &IID_ID3D12DescriptorHeap, (void **)&p->heap);
    p->step = ID3D12Device_GetDescriptorHandleIncrementSize(d, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    return SUCCEEDED(hr);
}
static void gpu_pass_free(pass *p)
{
    if (p->pipe)
        ID3D12PipelineState_Release(p->pipe);
    if (p->root)
        ID3D12RootSignature_Release(p->root);
    if (p->heap)
        ID3D12DescriptorHeap_Release(p->heap);
    memset(p, 0, sizeof *p);
}
/* views: the written ones first, then the read ones */
static void gpu_run(ID3D12Device *d, ID3D12GraphicsCommandList *cl, pass *p, ID3D12Resource *const *v, const void *c, UINT dwords, UINT w, UINT h)
{
    const UINT each = p->srv + p->uav, base = p->at++ % p->n * each;
    D3D12_CPU_DESCRIPTOR_HANDLE cpu = ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(p->heap);
    D3D12_GPU_DESCRIPTOR_HANDLE gpu = ID3D12DescriptorHeap_GetGPUDescriptorHandleForHeapStart(p->heap);
    cpu.ptr += (SIZE_T)base * p->step, gpu.ptr += (UINT64)base * p->step;
    for (UINT i = 0; i < each; i++, cpu.ptr += p->step)
        if (i < p->uav) {
            D3D12_UNORDERED_ACCESS_VIEW_DESC u = {v[i] ? DXGI_FORMAT_UNKNOWN : DXGI_FORMAT_R8_UNORM, D3D12_UAV_DIMENSION_TEXTURE2D};
            ID3D12Device_CreateUnorderedAccessView(d, v[i], NULL, v[i] ? NULL : &u, cpu);
        } else {
            D3D12_SHADER_RESOURCE_VIEW_DESC s = {DXGI_FORMAT_R8_UNORM, D3D12_SRV_DIMENSION_TEXTURE2D, D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING};
            s.Texture2D.MipLevels = 1;
            ID3D12Device_CreateShaderResourceView(d, v[i], v[i] ? NULL : &s, cpu);
        }
    ID3D12GraphicsCommandList_SetDescriptorHeaps(cl, 1, &p->heap);
    ID3D12GraphicsCommandList_SetComputeRootSignature(cl, p->root);
    ID3D12GraphicsCommandList_SetPipelineState(cl, p->pipe);
    ID3D12GraphicsCommandList_SetComputeRoot32BitConstants(cl, 0, dwords, c, 0);
    ID3D12GraphicsCommandList_SetComputeRootDescriptorTable(cl, 1, gpu);
    ID3D12GraphicsCommandList_Dispatch(cl, (w + 7) / 8, (h + 7) / 8, 1);
}
static void gpu_barrier(ID3D12GraphicsCommandList *cl, ID3D12Resource *r, D3D12_RESOURCE_STATES a, D3D12_RESOURCE_STATES b)
{
    D3D12_RESOURCE_BARRIER x = {0};
    x.Type = a == b ? D3D12_RESOURCE_BARRIER_TYPE_UAV : D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    if (a == b) {
        x.UAV.pResource = r;
    } else {
        x.Transition.pResource = r, x.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        x.Transition.StateBefore = a, x.Transition.StateAfter = b;
    }
    ID3D12GraphicsCommandList_ResourceBarrier(cl, 1, &x);
}
#define GPU_READ D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE
#define GPU_WRITE D3D12_RESOURCE_STATE_UNORDERED_ACCESS
#endif
