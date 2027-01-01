/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * gvr_qssr.c: Sony's QSSR for DirectX 12 games, behind AMD's FidelityFX interface: the `qssr` back end of gvr_upscale.c.
 *
 * QSSR is a PS5 library, the player's own copy beside this DLL (never in Ghost VR). Its half on the console's side
 * (qssr/qssr.c, reached through wineopenxr.dll's gvrQssr) has it write a picture's GPU commands; this half gives it
 * pictures it can read and puts its commands into the game's command list:
 *  - The game's textures may be packed in ways only the driver knows. A pass of ours copies them into plain buffers, QSSR
 *    works on those, and a second pass brings the finished picture into the game's texture.
 *  - The commands go in as a Vulkan "generated commands" call, the one way the driver takes foreign GPU commands. It is
 *    told that a table of generated commands is ready; the table holds one packet, which calls QSSR's. The driver copies
 *    them into its own when the list is sent off, after it has waited for the GPU once.
 * Everything that is not as expected is an error and a line in the log; gvr_upscale.c then draws with the next best.
 */
#include "up_dx.h"
#include "../wineopenxr/include/vkd3d-proton-interop.h"
#include "up_qssr.h"
#include "qssr_shaders.h"

#define API __declspec(dllexport)
enum { KEEP = 8, VIEWS = 8, MAGIC = 0x52535347, VERSION_ID = 0x47515350 };
enum { B_COLOR, B_DEPTH, B_MOTION, B_EXPOSURE, B_OUT, BUFFERS };
static const struct { uint32_t bytes, gpu; DXGI_FORMAT f; } k_kind[BUFFERS] = { /* gpu: qssr_texture's kind */
    [B_COLOR] = {8, QSSR_RGBA16F, DXGI_FORMAT_R16G16B16A16_FLOAT}, [B_DEPTH] = {4, QSSR_R32F, DXGI_FORMAT_R32_FLOAT},
    [B_MOTION] = {4, QSSR_RG16F, DXGI_FORMAT_R16G16_FLOAT},        [B_EXPOSURE] = {4, QSSR_R32F, DXGI_FORMAT_R32_FLOAT},
    [B_OUT] = {8, QSSR_RGBA16F, DXGI_FORMAT_R16G16B16A16_FLOAT},
};
/* -- the driver's side ----------------------------------------------------------------------------------------------------- */
#define VK_CALLS(X) \
    X(CreateIndirectCommandsLayoutEXT) X(DestroyIndirectCommandsLayoutEXT) X(CreateShaderModule) X(DestroyShaderModule) \
    X(CreatePipelineLayout) X(DestroyPipelineLayout) X(CreateComputePipelines) X(DestroyPipeline) \
    X(GetGeneratedCommandsMemoryRequirementsEXT) X(CmdPipelineBarrier) X(CmdExecuteGeneratedCommandsEXT)
typedef struct {
#define X(name) PFN_vk##name name;
    VK_CALLS(X)
#undef X
} vk_calls;

/* Our door into vkd3d-proton, or NULL: Microsoft's DirectX and an older vkd3d have none */
static ID3D12DXVKInteropDevice2 *door(ID3D12Device *dev)
{
    ID3D12DXVKInteropDevice2 *d = NULL;
    return dev && SUCCEEDED(ID3D12Device_QueryInterface(dev, &IID_ID3D12DXVKInteropDevice2, (void **)&d)) ? d : NULL;
}
static bool vk_open(ID3D12DXVKInteropDevice2 *d, VkDevice *dev, vk_calls *f)
{
    VkInstance inst = VK_NULL_HANDLE;
    VkPhysicalDevice phys = VK_NULL_HANDLE;
    HMODULE m = GetModuleHandleW(VULKAN_DLL);
    m = m ? m : LoadLibraryW(VULKAN_DLL);
    const PFN_vkGetInstanceProcAddr get = m ? (PFN_vkGetInstanceProcAddr)(void *)GetProcAddress(m, "vkGetInstanceProcAddr") : NULL;
    if (!get || FAILED(d->lpVtbl->GetVulkanHandles(d, &inst, &phys, dev)) || !*dev)
        return false;
    const PFN_vkGetDeviceProcAddr of = (PFN_vkGetDeviceProcAddr)(void *)get(inst, "vkGetDeviceProcAddr");
    if (!of)
        return false;
#define X(name) if (!(f->name = (PFN_vk##name)(void *)of(*dev, "vk" #name))) return false;
    VK_CALLS(X)
#undef X
    return true;
}
/* Where in the table the driver starts to read when it is told that everything is ready. RADV (get_dgc_cmdbuf_layout) lays it
 * out as a trailer, a start-up part and the commands, each rounded up to `align`; without a count to look up, it reads from
 * where the start-up part would be. The rounding of the commands themselves follows from the size; 0 when nothing fits. */
static uint32_t table_start(uint64_t size, uint64_t align)
{
    uint64_t at = 0;
    if (!align || align & (align - 1))
        return 0;
    for (uint64_t pad = 32; pad <= 4096; pad *= 2) {
        const uint64_t lead = (pad + align - 1) & ~(align - 1), commands = pad < 64 ? 64 : pad;
        if (((2 * lead + commands + align - 1) & ~(align - 1)) != size)
            continue;
        if (at && at != lead)
            return 0;
        at = lead;
    }
    return (uint32_t)at;
}
/* a compute shader that does nothing: the driver wants one to go with the commands */
static const uint32_t k_nothing[] = {
    0x7230203, 0x10300, 0x70000, 0x5, 0x0, 0x20011, 0x1, 0x3000e, 0x0, 0x1, 0x5000f, 0x5, 0x1, 0x6e69616d, 0x0, 0x60010, 0x1,
    0x11, 0x1, 0x1, 0x1, 0x20013, 0x2, 0x30021, 0x3, 0x2, 0x50036, 0x2, 0x1, 0x0, 0x3, 0x200f8, 0x4, 0x100fd, 0x10038};

/* -- a context ------------------------------------------------------------------------------------------------------------- */
/* the shaders' constants: shaders/qssr.hlsl, in its order */
typedef struct {
    int32_t in_size[2], full[2], out_size[2];
    float mv_scale[2], mv_add[2], mv_size[2];
    int32_t row[4], encoding, has_exposure;
    float stretch[2];
    int32_t drawn[2], unused[2];
} job;
_Static_assert(sizeof(job) == 96 && offsetof(job, row) == 48 && offsetof(job, drawn) == 80, "shaders/qssr.hlsl");

typedef struct { ID3D12Resource *r; uint64_t bytes; } room;
typedef struct {
    uint32_t magic, flags;
    ID3D12Device *dev;
    ID3D12DXVKInteropDevice2 *door;
    VkDevice vk;
    vk_calls f;
    VkIndirectCommandsLayoutEXT layout;
    VkPipelineLayout pipe_layout;
    VkPipeline pipe;
    uint64_t handle;  /* QSSR's */
    uint32_t most[2]; /* the biggest finished picture the game asks for */
    uint32_t out[2];  /* the size it draws that one at (qssr_size) */
    ID3D12RootSignature *root;
    ID3D12PipelineState *in, *back;
    ID3D12DescriptorHeap *heap;
    uint32_t step;
    ID3D12Resource *ring; /* KEEP places: QSSR's commands, the driver's table */
    uint8_t *ring_at;
    uint32_t place, table, table_size, table_from;
    room b[BUFFERS];
    uint64_t frame;
    bool drawn;
    float jitter_was[2];
    struct { ID3D12Resource *r; uint64_t after; } bin[4 * BUFFERS];
} context;

static ID3D12Resource *new_buffer(ID3D12Device *dev, uint64_t bytes, bool ours_to_write)
{
    ID3D12Resource *r = NULL;
    D3D12_HEAP_PROPERTIES hp = {.Type = ours_to_write ? D3D12_HEAP_TYPE_UPLOAD : D3D12_HEAP_TYPE_DEFAULT};
    D3D12_RESOURCE_DESC d = {0};
    d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER, d.Width = bytes, d.Height = 1, d.DepthOrArraySize = 1, d.MipLevels = 1;
    d.SampleDesc.Count = 1, d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    d.Flags = ours_to_write ? D3D12_RESOURCE_FLAG_NONE : D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    if (FAILED(ID3D12Device_CreateCommittedResource(dev, &hp, D3D12_HEAP_FLAG_NONE, &d,
                                                    ours_to_write ? D3D12_RESOURCE_STATE_GENERIC_READ : D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                                                    NULL, &IID_ID3D12Resource, (void **)&r)))
        return NULL;
    return r;
}
/* room for a picture; what the GPU may still read stays KEEP pictures longer */
static bool need_room(context *c, int i, uint64_t bytes)
{
    room *b = &c->b[i];
    if (b->r && b->bytes >= bytes)
        return true;
    for (size_t k = 0; k < sizeof c->bin / sizeof *c->bin && b->r; k++)
        if (!c->bin[k].r)
            c->bin[k].r = b->r, c->bin[k].after = c->frame + KEEP, b->r = NULL;
    if (b->r) /* it grows every picture: not now */
        return false;
    b->r = new_buffer(c->dev, bytes, false), b->bytes = b->r ? bytes : 0;
    return b->r != NULL;
}
static bool passes_make(context *c)
{
    const serialize_fn serialize = (serialize_fn)(void *)GetProcAddress(GetModuleHandleW(L"d3d12.dll"), "D3D12SerializeRootSignature");
    D3D12_DESCRIPTOR_RANGE range[2] = {{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 4, 0, 0, 0}, {D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 4, 0, 0, 4}};
    D3D12_ROOT_PARAMETER par[2] = {0};
    par[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS, par[0].Constants.Num32BitValues = sizeof(job) / 4;
    par[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    par[1].DescriptorTable.NumDescriptorRanges = 2, par[1].DescriptorTable.pDescriptorRanges = range;
    D3D12_ROOT_SIGNATURE_DESC rd = {2, par, 0, NULL, D3D12_ROOT_SIGNATURE_FLAG_NONE};
    ID3DBlob *blob = NULL, *err = NULL;
    if (!serialize || FAILED(serialize(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &err)))
        return false;
    const HRESULT hr = ID3D12Device_CreateRootSignature(c->dev, 0, ID3D10Blob_GetBufferPointer(blob), ID3D10Blob_GetBufferSize(blob),
                                                        &IID_ID3D12RootSignature, (void **)&c->root);
    ID3D10Blob_Release(blob);
    if (FAILED(hr))
        return false;
    D3D12_COMPUTE_PIPELINE_STATE_DESC d = {0};
    d.pRootSignature = c->root, d.CS.pShaderBytecode = up_qssr_in, d.CS.BytecodeLength = sizeof up_qssr_in;
    if (FAILED(ID3D12Device_CreateComputePipelineState(c->dev, &d, &IID_ID3D12PipelineState, (void **)&c->in)))
        return false;
    d.CS.pShaderBytecode = up_qssr_out, d.CS.BytecodeLength = sizeof up_qssr_out;
    if (FAILED(ID3D12Device_CreateComputePipelineState(c->dev, &d, &IID_ID3D12PipelineState, (void **)&c->back)))
        return false;
    D3D12_DESCRIPTOR_HEAP_DESC hd = {D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 2 * VIEWS * KEEP, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0};
    if (FAILED(ID3D12Device_CreateDescriptorHeap(c->dev, &hd, &IID_ID3D12DescriptorHeap, (void **)&c->heap)))
        return false;
    c->step = ID3D12Device_GetDescriptorHandleIncrementSize(c->dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    return true;
}
/* What the driver needs to take our commands, and where they lie. NULL when all is well, else what isn't. */
static const char *table_make(context *c)
{
    const VkIndirectCommandsLayoutTokenEXT token = {
        .sType = VK_STRUCTURE_TYPE_INDIRECT_COMMANDS_LAYOUT_TOKEN_EXT, .type = VK_INDIRECT_COMMANDS_TOKEN_TYPE_DISPATCH_EXT};
    const VkPipelineLayoutCreateInfo pl = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    if (c->f.CreatePipelineLayout(c->vk, &pl, NULL, &c->pipe_layout) != VK_SUCCESS)
        return "the driver makes no pipeline layout";
    const VkIndirectCommandsLayoutCreateInfoEXT li = {
        .sType = VK_STRUCTURE_TYPE_INDIRECT_COMMANDS_LAYOUT_CREATE_INFO_EXT,
        .flags = VK_INDIRECT_COMMANDS_LAYOUT_USAGE_EXPLICIT_PREPROCESS_BIT_EXT, /* our word that the table is ready */
        .shaderStages = VK_SHADER_STAGE_COMPUTE_BIT, .indirectStride = sizeof(VkDispatchIndirectCommand),
        .pipelineLayout = c->pipe_layout, .tokenCount = 1, .pTokens = &token};
    if (c->f.CreateIndirectCommandsLayoutEXT(c->vk, &li, NULL, &c->layout) != VK_SUCCESS)
        return "the driver takes no generated commands";
    VkShaderModule m = VK_NULL_HANDLE;
    const VkShaderModuleCreateInfo mi = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = sizeof k_nothing, .pCode = k_nothing};
    if (c->f.CreateShaderModule(c->vk, &mi, NULL, &m) != VK_SUCCESS)
        return "the driver makes no shader";
    const VkPipelineCreateFlags2CreateInfoKHR bindable = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_CREATE_FLAGS_2_CREATE_INFO_KHR, .flags = VK_PIPELINE_CREATE_2_INDIRECT_BINDABLE_BIT_EXT};
    const VkComputePipelineCreateInfo pi = {
        .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .pNext = &bindable,
        .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = m, .pName = "main"},
        .layout = c->pipe_layout};
    const VkResult made = c->f.CreateComputePipelines(c->vk, VK_NULL_HANDLE, 1, &pi, NULL, &c->pipe);
    c->f.DestroyShaderModule(c->vk, m, NULL);
    if (made != VK_SUCCESS)
        return "the driver makes no pipeline";
    const VkGeneratedCommandsPipelineInfoEXT with = {.sType = VK_STRUCTURE_TYPE_GENERATED_COMMANDS_PIPELINE_INFO_EXT, .pipeline = c->pipe};
    const VkGeneratedCommandsMemoryRequirementsInfoEXT ri = {
        .sType = VK_STRUCTURE_TYPE_GENERATED_COMMANDS_MEMORY_REQUIREMENTS_INFO_EXT, .pNext = &with,
        .indirectCommandsLayout = c->layout, .maxSequenceCount = 1};
    VkMemoryRequirements2 need = {.sType = VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2};
    c->f.GetGeneratedCommandsMemoryRequirementsEXT(c->vk, &ri, &need);
    const uint64_t size = need.memoryRequirements.size, align = need.memoryRequirements.alignment;
    c->table_from = size <= 1 << 16 ? table_start(size, align) : 0;
    if (!c->table_from) {
        say("QSSR: the driver's table of commands is %llu bytes, by %llu", (unsigned long long)size, (unsigned long long)align);
        return "the driver lays its commands out in a way we don't know";
    }
    c->table_size = (uint32_t)size, c->table = QSSR_ROOM * 4;
    const uint32_t by = align > 256 ? (uint32_t)align : 256;
    c->table = (c->table + by - 1) & ~(by - 1);
    c->place = (c->table + c->table_size + 16 + by - 1) & ~(by - 1); /* 16: the dispatch the table stands for */
    c->ring = new_buffer(c->dev, (uint64_t)c->place * KEEP, true);
    if (!c->ring || FAILED(ID3D12Resource_Map(c->ring, 0, NULL, (void **)&c->ring_at)))
        return "no memory for its commands";
    if (ID3D12Resource_GetGPUVirtualAddress(c->ring) != (uint64_t)(uintptr_t)c->ring_at || (uintptr_t)c->ring_at & (by - 1))
        return "the GPU knows our memory by another address"; /* QSSR writes its commands where the GPU reads them */
    return NULL;
}

static void context_free(context *c)
{
    if (c->handle) {
        qssr_ask a = {.op = QSSR_FREE, .handle = c->handle};
        qssr(&a);
    }
    if (c->pipe)
        c->f.DestroyPipeline(c->vk, c->pipe, NULL);
    if (c->layout)
        c->f.DestroyIndirectCommandsLayoutEXT(c->vk, c->layout, NULL);
    if (c->pipe_layout)
        c->f.DestroyPipelineLayout(c->vk, c->pipe_layout, NULL);
    for (int i = 0; i < BUFFERS; i++)
        if (c->b[i].r)
            ID3D12Resource_Release(c->b[i].r);
    for (size_t i = 0; i < sizeof c->bin / sizeof *c->bin; i++)
        if (c->bin[i].r)
            ID3D12Resource_Release(c->bin[i].r);
    IUnknown *own[] = {(IUnknown *)c->ring, (IUnknown *)c->heap, (IUnknown *)c->in, (IUnknown *)c->back, (IUnknown *)c->root, (IUnknown *)c->door, (IUnknown *)c->dev};
    for (size_t i = 0; i < sizeof own / sizeof *own; i++)
        if (own[i])
            IUnknown_Release(own[i]);
    c->magic = 0;
    free(c);
}

/* -- a picture ------------------------------------------------------------------------------------------------------------- */
static uint32_t row_bytes(int kind, uint32_t w) { return qssr_row(k_kind[kind].gpu, w); }
static void image_words(uint32_t t[8], const room *b, int kind, uint32_t w, uint32_t h)
{
    qssr_texture(t, ID3D12Resource_GetGPUVirtualAddress(b->r), k_kind[kind].gpu, w, h);
}
static void view_texture(context *c, ID3D12Resource *r, bool write, D3D12_CPU_DESCRIPTOR_HANDLE at)
{
    const DXGI_FORMAT f = r ? view_format(ID3D12Resource_GetDesc(r).Format, write) : DXGI_FORMAT_R8_UNORM;
    if (write) {
        const D3D12_UNORDERED_ACCESS_VIEW_DESC d = {.Format = f, .ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D};
        ID3D12Device_CreateUnorderedAccessView(c->dev, r, NULL, &d, at);
        return;
    }
    D3D12_SHADER_RESOURCE_VIEW_DESC d = {.Format = f, .ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D, .Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING};
    d.Texture2D.MipLevels = 1;
    ID3D12Device_CreateShaderResourceView(c->dev, r, &d, at);
}
static void view_buffer(context *c, int kind, bool write, D3D12_CPU_DESCRIPTOR_HANDLE at)
{
    const UINT n = (UINT)(c->b[kind].bytes / k_kind[kind].bytes);
    if (write) {
        D3D12_UNORDERED_ACCESS_VIEW_DESC d = {.Format = k_kind[kind].f, .ViewDimension = D3D12_UAV_DIMENSION_BUFFER};
        d.Buffer.NumElements = n;
        ID3D12Device_CreateUnorderedAccessView(c->dev, c->b[kind].r, NULL, &d, at);
        return;
    }
    D3D12_SHADER_RESOURCE_VIEW_DESC d = {.Format = k_kind[kind].f, .ViewDimension = D3D12_SRV_DIMENSION_BUFFER, .Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING};
    d.Buffer.NumElements = n;
    ID3D12Device_CreateShaderResourceView(c->dev, c->b[kind].r, &d, at);
}
/* one of our two passes */
static void run(context *c, ID3D12GraphicsCommandList *cl, bool back, ID3D12Resource *const game[4], const job *j)
{
    const UINT base = (UINT)(c->frame % KEEP * 2 + back) * VIEWS;
    D3D12_CPU_DESCRIPTOR_HANDLE cpu = ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(c->heap);
    D3D12_GPU_DESCRIPTOR_HANDLE gpu = ID3D12DescriptorHeap_GetGPUDescriptorHandleForHeapStart(c->heap);
    cpu.ptr += (SIZE_T)base * c->step, gpu.ptr += (UINT64)base * c->step;
    for (int i = 0; i < 4; i++, cpu.ptr += c->step)
        if (back && i == 0)
            view_buffer(c, B_OUT, false, cpu);
        else
            view_texture(c, back ? NULL : game[i], false, cpu);
    for (int i = 0; i < 4; i++, cpu.ptr += c->step)
        if (!back)
            view_buffer(c, B_COLOR + i, true, cpu);
        else
            view_texture(c, i ? NULL : game[0], true, cpu);
    ID3D12GraphicsCommandList_SetDescriptorHeaps(cl, 1, &c->heap);
    ID3D12GraphicsCommandList_SetComputeRootSignature(cl, c->root);
    ID3D12GraphicsCommandList_SetPipelineState(cl, back ? c->back : c->in);
    ID3D12GraphicsCommandList_SetComputeRoot32BitConstants(cl, 0, sizeof *j / 4, j, 0);
    ID3D12GraphicsCommandList_SetComputeRootDescriptorTable(cl, 1, gpu);
    const int32_t *size = back ? j->out_size : j->full;
    ID3D12GraphicsCommandList_Dispatch(cl, (UINT)(size[0] + 7) / 8, (UINT)(size[1] + 7) / 8, 1);
}
/* QSSR's commands into the list, through the driver */
static bool hand_over(context *c, ID3D12GraphicsCommandList *cl, uint32_t place, uint32_t words)
{
    uint32_t *const table = (uint32_t *)(void *)(c->ring_at + place + c->table);
    const uint64_t at = (uint64_t)(uintptr_t)(c->ring_at + place);
    for (uint32_t i = 0; i < c->table_size / 4; i++)
        table[i] = 0xFFFF1000; /* a word that does nothing */
    uint32_t *const call = table + c->table_from / 4;
    call[0] = 0xC0023F00, call[1] = (uint32_t)at, call[2] = (uint32_t)(at >> 32), call[3] = words; /* INDIRECT_BUFFER: do those, come back */
    uint32_t *const one = table + c->table_size / 4;
    one[0] = one[1] = one[2] = 1;

    VkCommandBuffer cmd = VK_NULL_HANDLE;
    if (FAILED(c->door->lpVtbl->BeginVkCommandBufferInterop(c->door, (ID3D12CommandList *)cl, &cmd)) || !cmd)
        return false;
    const VkMemoryBarrier all = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
                                 .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT};
    c->f.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &all, 0, NULL, 0, NULL);
    const VkGeneratedCommandsPipelineInfoEXT with = {.sType = VK_STRUCTURE_TYPE_GENERATED_COMMANDS_PIPELINE_INFO_EXT, .pipeline = c->pipe};
    const VkGeneratedCommandsInfoEXT g = {
        .sType = VK_STRUCTURE_TYPE_GENERATED_COMMANDS_INFO_EXT, .pNext = &with, .shaderStages = VK_SHADER_STAGE_COMPUTE_BIT,
        .indirectCommandsLayout = c->layout, .indirectAddress = (uint64_t)(uintptr_t)one, .indirectAddressSize = sizeof(VkDispatchIndirectCommand),
        .preprocessAddress = (uint64_t)(uintptr_t)table, .preprocessSize = c->table_size, .maxSequenceCount = 1};
    c->f.CmdExecuteGeneratedCommandsEXT(cmd, VK_TRUE, &g);
    c->f.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &all, 0, NULL, 0, NULL);
    return SUCCEEDED(c->door->lpVtbl->EndVkCommandBufferInterop(c->door, (ID3D12CommandList *)cl));
}

static ffxReturnCode_t draw(context *c, const struct ffxDispatchDescUpscale *d)
{
    ID3D12GraphicsCommandList *cl = d->commandList;
    const uint32_t in[2] = {d->renderSize.width, d->renderSize.height};
    const uint32_t out[2] = {d->upscaleSize.width ? d->upscaleSize.width : c->most[0], d->upscaleSize.height ? d->upscaleSize.height : c->most[1]};
    if (!cl || !d->color.resource || !d->depth.resource || !d->motionVectors.resource || !d->output.resource)
        return FFX_API_RETURN_ERROR_PARAMETER;
    job j = {.in_size = {(int32_t)in[0], (int32_t)in[1]}, .out_size = {(int32_t)out[0], (int32_t)out[1]}};
    for (int i = 0; i < 2; i++) {
        if (!in[i] || in[i] > out[i] || out[i] > c->most[i] || in[i] > c->out[i])
            return FFX_API_RETURN_ERROR_PARAMETER;
        j.full[i] = (int32_t)qssr_fill(in[i], out[i], c->out[i], &j.stretch[i]), j.drawn[i] = (int32_t)c->out[i];
    }
    const uint32_t full[2] = {(uint32_t)j.full[0], (uint32_t)j.full[1]};
    c->frame++;
    for (size_t i = 0; i < sizeof c->bin / sizeof *c->bin; i++)
        if (c->bin[i].r && c->frame >= c->bin[i].after)
            ID3D12Resource_Release(c->bin[i].r), c->bin[i].r = NULL;
    static const int8_t k_row[4] = {B_COLOR, B_DEPTH, B_MOTION, B_OUT};
    for (int i = 0; i < 4; i++) {
        const int k = k_row[i];
        const uint32_t row = row_bytes(k, k == B_OUT ? c->out[0] : full[0]);
        j.row[i] = (int32_t)(row / k_kind[k].bytes);
        if (!need_room(c, k, (uint64_t)row * (k == B_OUT ? c->out[1] : full[1])))
            return FFX_API_RETURN_ERROR_MEMORY;
    }
    if (!need_room(c, B_EXPOSURE, 256))
        return FFX_API_RETURN_ERROR_MEMORY;
    j.has_exposure = d->exposure.resource && !(c->flags & FFX_UPSCALE_ENABLE_AUTO_EXPOSURE);
    j.encoding = d->flags & FFX_UPSCALE_FLAG_NON_LINEAR_COLOR_PQ ? 2
               : d->flags & FFX_UPSCALE_FLAG_NON_LINEAR_COLOR_SRGB || c->flags & FFX_UPSCALE_ENABLE_NON_LINEAR_COLORSPACE ? 1 : 0;
    const uint32_t *mv = c->flags & FFX_UPSCALE_ENABLE_DISPLAY_RESOLUTION_MOTION_VECTORS ? out : in;
    const float jitter[2] = {d->jitterOffset.x, d->jitterOffset.y}, mv_scale[2] = {d->motionVectorScale.x, d->motionVectorScale.y};
    for (int i = 0; i < 2; i++) {
        j.mv_size[i] = (float)mv[i], j.mv_scale[i] = mv_scale[i] / (float)mv[i];
        if (c->flags & FFX_UPSCALE_ENABLE_MOTION_VECTORS_JITTER_CANCELLATION)
            j.mv_add[i] = (jitter[i] - c->jitter_was[i]) / (float)in[i];
    }

    /* the commands first: nothing is in the game's list yet when QSSR says no */
    const uint32_t place = (uint32_t)(c->frame % KEEP) * c->place;
    qssr_ask a = {.op = QSSR_DRAW, .handle = c->handle, .in = {full[0], full[1]}, .words = (uint64_t)(uintptr_t)(c->ring_at + place), .room = QSSR_ROOM};
    image_words(a.t[QSSR_T_OUT], &c->b[B_OUT], B_OUT, c->out[0], c->out[1]);
    image_words(a.t[QSSR_T_COLOR], &c->b[B_COLOR], B_COLOR, full[0], full[1]);
    image_words(a.t[QSSR_T_MOTION], &c->b[B_MOTION], B_MOTION, full[0], full[1]);
    image_words(a.t[QSSR_T_DEPTH], &c->b[B_DEPTH], B_DEPTH, full[0], full[1]);
    if (j.has_exposure)
        image_words(a.t[QSSR_T_EXPOSURE], &c->b[B_EXPOSURE], B_EXPOSURE, 1, 1);
    a.pre_exposure = d->preExposure > 0 ? d->preExposure : 1;
    a.jitter[0] = jitter[0], a.jitter[1] = jitter[1], a.mv_scale[0] = a.mv_scale[1] = 1;
    /* AMD's interface has them swapped for a depth that grows toward the camera, and the largest number for no end */
    const float n = d->cameraNear, f = d->cameraFar;
    const bool sound = n > 0 && f > 0 && n != f && fminf(n, f) < 1e30f;
    a.near_z = sound ? fminf(n, f) : 0.1f;
    a.far_z = !sound || c->flags & FFX_UPSCALE_ENABLE_DEPTH_INFINITE || fmaxf(n, f) > 1e30f ? INFINITY : fmaxf(n, f);
    a.flags = (c->flags & FFX_UPSCALE_ENABLE_DEPTH_INVERTED ? QSSR_F_INVERTED : 0) | (c->flags & FFX_UPSCALE_ENABLE_AUTO_EXPOSURE ? QSSR_F_AUTO_EXPOSURE : 0);
    if (d->enableSharpening && d->sharpness > 0)
        a.flags |= QSSR_F_SHARPEN, a.sharpness = d->sharpness < 1 ? d->sharpness : 1;
    a.reset = d->reset || !c->drawn;
    if (!qssr(&a) || !a.used || a.used > QSSR_ROOM) {
        say("QSSR: %s", a.say[0] ? a.say : "no commands");
        return FFX_API_RETURN_ERROR_RUNTIME_ERROR;
    }
    if (a.say[0]) /* (made with this picture) */
        say("%s", a.say);

    const D3D12_RESOURCE_STATES READ = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, WRITE = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    ID3D12Resource *const game[4] = {d->color.resource, d->depth.resource, d->motionVectors.resource, j.has_exposure ? d->exposure.resource : NULL};
    const D3D12_RESOURCE_STATES had[4] = {state_of(d->color.state), state_of(d->depth.state), state_of(d->motionVectors.state), state_of(d->exposure.state)};
    barriers l = {.n = 0};
    for (int i = 0; i < 4; i++)
        change(&l, game[i], had[i], had[i] & READ ? had[i] : READ);
    settle(&l, cl);
    run(c, cl, false, game, &j);
    for (int i = 0; i < 4; i++)
        change(&l, game[i], had[i] & READ ? had[i] : READ, had[i]);
    for (int i = 0; i < B_OUT; i++)
        change(&l, c->b[i].r, WRITE, READ);
    settle(&l, cl);
    const bool done = hand_over(c, cl, place, a.used);
    if (done) {
        change(&l, c->b[B_OUT].r, WRITE, READ);
        change(&l, d->output.resource, state_of(d->output.state), WRITE);
        settle(&l, cl);
        run(c, cl, true, (ID3D12Resource *const[4]){d->output.resource}, &j);
        change(&l, c->b[B_OUT].r, READ, WRITE);
        if (state_of(d->output.state) == WRITE) {
            D3D12_RESOURCE_BARRIER *b = &l.b[l.n++]; /* what the game reads next is written by then */
            memset(b, 0, sizeof *b);
            b->Type = D3D12_RESOURCE_BARRIER_TYPE_UAV, b->UAV.pResource = d->output.resource;
        }
        change(&l, d->output.resource, WRITE, state_of(d->output.state));
    } else {
        say("QSSR: the driver's command list can't be reached");
    }
    for (int i = 0; i < B_OUT; i++)
        change(&l, c->b[i].r, READ, WRITE);
    settle(&l, cl);
    c->drawn = done;
    memcpy(c->jitter_was, jitter, sizeof jitter);
    return done ? FFX_API_RETURN_OK : FFX_API_RETURN_ERROR_RUNTIME_ERROR;
}

/* -- AMD's interface -------------------------------------------------------------------------------------------------------- */
static context *context_of(ffxContext *h)
{
    context *c = h ? *h : NULL;
    return c && c->magic == MAGIC ? c : NULL;
}

API ffxReturnCode_t ffxCreateContext(ffxContext *out, ffxCreateContextDescHeader *desc, const ffxAllocationCallbacks *mem)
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
    if (!out || !u || !dev)
        return FFX_API_RETURN_ERROR_PARAMETER;
    context *c = calloc(1, sizeof *c);
    if (!c)
        return FFX_API_RETURN_ERROR_MEMORY;
    c->magic = MAGIC, c->flags = u->flags, c->dev = dev;
    ID3D12Device_AddRef(dev);
    c->most[0] = u->maxUpscaleSize.width, c->most[1] = u->maxUpscaleSize.height;
    qssr_size(c->most, c->out);
    qssr_ask a = {.op = QSSR_MAKE, .out = {c->out[0], c->out[1]}};
    const char *wrong = !library_open() ? "its library is not in"
                      : !(c->door = door(dev)) || !vk_open(c->door, &c->vk, &c->f) ? "this DirectX has no way into the driver"
                      : !passes_make(c) ? "our own passes can't be made on this GPU" : table_make(c);
    if (!wrong && !qssr(&a))
        wrong = a.say[0] ? a.say : "it makes no context";
    c->handle = wrong ? 0 : a.handle;
    if (wrong || a.say[0])
        say("QSSR: %s", wrong ? wrong : a.say);
    if (wrong) {
        context_free(c);
        return FFX_API_RETURN_ERROR_RUNTIME_ERROR;
    }
    *out = c;
    return FFX_API_RETURN_OK;
}
API ffxReturnCode_t ffxDestroyContext(ffxContext *h, const ffxAllocationCallbacks *mem)
{
    (void)mem;
    context *c = context_of(h);
    if (!c)
        return FFX_API_RETURN_ERROR_PARAMETER;
    context_free(c); /* the GPU is done with it, as the interface asks */
    *h = NULL;
    return FFX_API_RETURN_OK;
}
API ffxReturnCode_t ffxConfigure(ffxContext *h, const ffxConfigureDescHeader *desc)
{
    return !context_of(h) || !desc ? FFX_API_RETURN_ERROR_PARAMETER : FFX_API_RETURN_ERROR_UNKNOWN_DESCTYPE; /* AMD's keys mean nothing to QSSR */
}
API ffxReturnCode_t ffxQuery(ffxContext *h, ffxQueryDescHeader *desc)
{
    (void)h;
    if (!desc)
        return FFX_API_RETURN_ERROR_PARAMETER;
    if (desc->type != FFX_API_QUERY_DESC_TYPE_GET_VERSIONS)
        return FFX_API_RETURN_ERROR_UNKNOWN_DESCTYPE;
    struct ffxQueryDescGetVersions *q = (void *)desc;
    if (!q->outputCount)
        return FFX_API_RETURN_ERROR_PARAMETER;
    /* one version, where the library and the driver are what they have to be */
    ID3D12DXVKInteropDevice2 *d = door(q->device);
    const bool can = d && library_open();
    if (!d)
        say("QSSR: this DirectX has no way into the driver");
    else
        d->lpVtbl->Release(d);
    const uint64_t room_for = *q->outputCount;
    *q->outputCount = can;
    if (can && room_for && q->versionIds)
        q->versionIds[0] = VERSION_ID;
    if (can && room_for && q->versionNames)
        q->versionNames[0] = "2b";
    return FFX_API_RETURN_OK;
}
API ffxReturnCode_t ffxDispatch(ffxContext *h, const ffxDispatchDescHeader *desc)
{
    context *c = context_of(h);
    if (!c || !desc)
        return FFX_API_RETURN_ERROR_PARAMETER;
    for (const ffxApiHeader *d = desc; d; d = d->pNext)
        if (d->type == FFX_API_DISPATCH_DESC_TYPE_UPSCALE)
            return draw(c, (const void *)d);
    return FFX_API_RETURN_ERROR_UNKNOWN_DESCTYPE;
}

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, void *reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = self;
        DisableThreadLibraryCalls(self);
    }
    return TRUE;
}
