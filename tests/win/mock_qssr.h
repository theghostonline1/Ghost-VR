/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * mock_qssr.h: what the QSSR back end (pc/upscale/gvr_qssr.c) finds on a console, for Windows or Wine; part of
 * mock_runtime.c. gvrQssr() answers as pc/upscale/qssr does with Sony's library; mock_console() gives the game's DirectX the
 * door vkd3d-proton has and memory the GPU knows by the CPU's address; and the Vulkan behind that door takes generated
 * commands as the console's driver does: it reads the table word by word (Mesa's radv_dgc.c and radv_ps5_dgc_words) and does
 * what it finds. What QSSR's own commands would do, a stand-in (qssr_stand.hlsl) draws. Anything a real console would not
 * take is written to mock_said as "WRONG". MOCK_QSSR says what else goes wrong: nolib, nomake, nodraw, nodoor, table,
 * address; and depth: the finished picture is the depth. */
#include <stdarg.h>
#include "gpu.h"
#include "shaders_dxbc.h"
#include "qssr_ask.h"
#include "../../pc/wineopenxr/include/vkd3d-proton-interop.h"

__declspec(dllexport) struct { int32_t alive, makes, draws, calls, objects; uint32_t in[2], out[2], flags; float near_z, far_z, sharpness, pre_exposure; int32_t exposure, resets; } mock_qssr;

static void wrong(const char *format, ...)
{
    const size_t n = strlen(mock_said);
    va_list v;
    va_start(v, format);
    snprintf(mock_said + n, sizeof mock_said - n, "WRONG: ");
    vsnprintf(mock_said + strlen(mock_said), sizeof mock_said - strlen(mock_said), format, v);
    va_end(v);
    strncat(mock_said, "\n", sizeof mock_said - strlen(mock_said) - 1);
}
static bool told(const char *what)
{
    char v[64] = "";
    GetEnvironmentVariableA("MOCK_QSSR", v, sizeof v);
    return !strcmp(v, what);
}

/* -- memory ---------------------------------------------------------------------------------------------------------------- */
static struct { ID3D12Resource *r; uint64_t at, size; bool cpu; } mems[256];
static HRESULT (WINAPI *real_create)(ID3D12Device *, const D3D12_HEAP_PROPERTIES *, D3D12_HEAP_FLAGS, const D3D12_RESOURCE_DESC *, D3D12_RESOURCE_STATES, const D3D12_CLEAR_VALUE *, REFIID, void **);
static HRESULT (WINAPI *real_query)(ID3D12Device *, REFIID, void **);
static D3D12_GPU_VIRTUAL_ADDRESS (WINAPI *real_address)(ID3D12Resource *);
static ULONG (WINAPI *real_release)(ID3D12Resource *);

static D3D12_GPU_VIRTUAL_ADDRESS WINAPI address(ID3D12Resource *r)
{
    for (int i = 0; i < 256; i++)
        if (mems[i].r == r)
            return mems[i].at + (mems[i].cpu && told("address") ? 0x1000 : 0);
    return real_address(r);
}
static ULONG WINAPI release(ID3D12Resource *r)
{
    const ULONG n = real_release(r);
    for (int i = 0; i < 256 && !n; i++)
        if (mems[i].r == r)
            mems[i].r = NULL;
    return n;
}
static void swap_call(void *slot, void *now, void *was) /* in the object's own table: DirectX here checks whose table it is */
{
    DWORD old;
    VirtualProtect(slot, 8, PAGE_READWRITE, &old);
    memcpy(was, slot, 8), memcpy(slot, &now, 8);
    VirtualProtect(slot, 8, old, &old);
}
static HRESULT WINAPI create(ID3D12Device *d, const D3D12_HEAP_PROPERTIES *hp, D3D12_HEAP_FLAGS f, const D3D12_RESOURCE_DESC *t, D3D12_RESOURCE_STATES s, const D3D12_CLEAR_VALUE *v, REFIID id, void **out)
{
    static uint64_t next = 0x0000004000000000;
    const HRESULT hr = real_create(d, hp, f, t, s, v, id, out);
    if (FAILED(hr) || t->Dimension != D3D12_RESOURCE_DIMENSION_BUFFER || hp->Type == D3D12_HEAP_TYPE_READBACK)
        return hr;
    ID3D12Resource *r = *out;
    if (!real_address) {
        swap_call(&r->lpVtbl->GetGPUVirtualAddress, (void *)address, &real_address);
        swap_call(&r->lpVtbl->Release, (void *)release, &real_release);
    }
    for (int i = 0; i < 256; i++) {
        if (mems[i].r)
            continue;
        void *p = NULL;
        mems[i].cpu = hp->Type == D3D12_HEAP_TYPE_UPLOAD;
        if (mems[i].cpu)
            ID3D12Resource_Map(r, 0, NULL, &p);
        mems[i].at = p ? (uint64_t)(uintptr_t)p : next, mems[i].size = t->Width, mems[i].r = r;
        next += (t->Width + 0x1FFFF) & ~0xFFFFull;
        return hr;
    }
    wrong("256 buffers");
    return hr;
}
/* the buffer a stretch of the GPU's memory is in */
static ID3D12Resource *holds(uint64_t at, uint64_t size, bool cpu)
{
    for (int i = 0; i < 256; i++)
        if (mems[i].r && mems[i].cpu == cpu && at >= mems[i].at && at + size <= mems[i].at + mems[i].size)
            return mems[i].r;
    return NULL;
}

/* -- QSSR ------------------------------------------------------------------------------------------------------------------- */
typedef struct { uint32_t out[2]; ID3D12Resource *hist[2]; int at; bool alive; } holder;
typedef struct { holder *h; ID3D12Resource *t[QSSR_TEXTURES]; uint32_t in[2], row[QSSR_TEXTURES]; float jitter[2], mv[2]; bool reset, drawn; } picture;
static holder holders[64];
static picture pictures[64];
static uint32_t picture_at;
static ID3D12Device *device;
enum { WORDS = 5985, MARK = 0x51535352 };

/* a texture's descriptor, as the library and the GPU read it */
static ID3D12Resource *texture(const uint32_t *t, const char *name, uint32_t format, uint32_t bytes, uint32_t w, uint32_t h, bool at_least, uint32_t *row)
{
    const uint64_t at = ((uint64_t)(t[1] & 0xFF) << 32 | t[0]) << 8;
    const uint32_t tw = (t[1] >> 30 | (t[2] & 0xFFF) << 2) + 1, th = (t[2] >> 14 & 0x3FFF) + 1, pitch = (tw * bytes + 255) & ~255u;
    *row = pitch / bytes;
    if ((t[1] >> 20 & 0x1FF) != format || t[3] >> 28 != 9 || t[3] >> 20 & 0x1F || (t[3] & 7) != 4 || !(t[2] >> 31) || t[4] || t[5] || t[6] || t[7])
        wrong("the %s's words %08x %08x %08x %08x", name, t[0], t[1], t[2], t[3]);
    if (at_least ? tw < w || th < h : tw != w || th != h)
        wrong("the %s is %ux%u, not %ux%u", name, tw, th, w, h);
    ID3D12Resource *r = holds(at, (uint64_t)pitch * th, false);
    if (!r)
        wrong("the %s's %ux%u at %llx are in no buffer", name, tw, th, (unsigned long long)at);
    return r;
}
static int32_t no(qssr_ask *a, int32_t result, const char *what)
{
    snprintf(a->say, sizeof a->say, "%s", what);
    return a->result = result;
}
__declspec(dllexport) INT32 WINAPI gvrQssr(void *p)
{
    qssr_ask *a = p;
    static bool open;
    if (a->size != sizeof *a)
        return -1;
    a->result = 0, a->say[0] = 0;
    if (a->op == QSSR_OPEN) {
        const char *name = strrchr(a->path, '/');
        if (!name || strcmp(name, "/libScePsmlMfsr2b.prx") || told("nolib"))
            return no(a, QSSR_E_FILE, "the library's file can't be opened");
        open = true;
        return no(a, 0, "QSSR's library is in (960 KB)");
    }
    if (!open)
        return no(a, QSSR_E_ASK, "not open");
    if (a->op == QSSR_MAKE || a->op == QSSR_NEED) {
        if (a->out[0] > QSSR_MOST_W || a->out[1] > QSSR_MOST_H || !a->out[0] || !a->out[1] || (a->out[0] | a->out[1]) % QSSR_STEP)
            wrong("asked for %ux%u", a->out[0], a->out[1]);
        if (told("nomake"))
            return no(a, QSSR_E_MEMORY, "no memory for QSSR");
        mock_qssr.makes++;
        for (int i = 0; i < 64; i++)
            if (!holders[i].alive) {
                holders[i] = (holder){.out = {a->out[0], a->out[1]}, .alive = true};
                mock_qssr.alive++, a->handle = 100 + (uint64_t)i;
                return 0;
            }
        return no(a, QSSR_E_MEMORY, "64 contexts");
    }
    holder *const h = a->handle >= 100 && a->handle < 164 ? &holders[a->handle - 100] : NULL;
    if (!h || !h->alive) {
        wrong("a context nobody made: %llu", (unsigned long long)a->handle);
        return no(a, QSSR_E_ASK, "no such context");
    }
    if (a->op == QSSR_FREE) {
        for (int i = 0; i < 2; i++)
            if (h->hist[i])
                ID3D12Resource_Release(h->hist[i]);
        h->alive = false, mock_qssr.alive--;
        return 0;
    }
    if (told("nodraw") && mock_qssr.draws > 5)
        return no(a, QSSR_E_LIBRARY, "QSSR draws no picture (0x8a8a000e)");
    mock_qssr.draws++, mock_qssr.resets += a->reset != 0;
    memcpy(mock_qssr.in, a->in, 8), memcpy(mock_qssr.out, h->out, 8);
    mock_qssr.flags = a->flags, mock_qssr.near_z = a->near_z, mock_qssr.far_z = a->far_z, mock_qssr.sharpness = a->sharpness, mock_qssr.pre_exposure = a->pre_exposure;
    mock_qssr.exposure = a->t[QSSR_T_EXPOSURE][3] != 0;
    if (a->in[0] > h->out[0] || a->in[1] > h->out[1] || a->in[0] * QSSR_LEAST_SHARE < h->out[0] || a->in[1] * QSSR_LEAST_SHARE < h->out[1])
        wrong("a picture of %ux%u for %ux%u", a->in[0], a->in[1], h->out[0], h->out[1]);
    if (!(a->near_z > 0) || !(a->far_z > a->near_z) || a->flags & ~(uint32_t)(QSSR_F_INVERTED | QSSR_F_AUTO_EXPOSURE | QSSR_F_SHARPEN) || !(a->sharpness >= 0 && a->sharpness <= 1))
        wrong("near %g, far %g, flags %x, sharpness %g", (double)a->near_z, (double)a->far_z, a->flags, (double)a->sharpness);
    if (a->room < QSSR_ROOM || a->words & 255 || !holds(a->words, a->room * 4ull, true))
        wrong("%u words at %llx", a->room, (unsigned long long)a->words);
    picture *q = &pictures[++picture_at % 64];
    uint32_t row;
    *q = (picture){.h = h, .in = {a->in[0], a->in[1]}, .jitter = {a->jitter[0], a->jitter[1]}, .mv = {a->mv_scale[0], a->mv_scale[1]}, .reset = a->reset != 0};
    q->t[QSSR_T_OUT] = texture(a->t[QSSR_T_OUT], "finished picture", 71, 8, h->out[0], h->out[1], false, &q->row[QSSR_T_OUT]);
    q->t[QSSR_T_COLOR] = texture(a->t[QSSR_T_COLOR], "colour", 71, 8, a->in[0], a->in[1], true, &q->row[QSSR_T_COLOR]);
    q->t[QSSR_T_MOTION] = texture(a->t[QSSR_T_MOTION], "motion", 29, 4, a->in[0], a->in[1], true, &q->row[QSSR_T_MOTION]);
    q->t[QSSR_T_DEPTH] = texture(a->t[QSSR_T_DEPTH], "depth", 22, 4, a->in[0], a->in[1], true, &q->row[QSSR_T_DEPTH]);
    if (a->t[QSSR_T_EXPOSURE][3])
        texture(a->t[QSSR_T_EXPOSURE], "exposure", 22, 4, 1, 1, false, &row);
    uint32_t *w = (uint32_t *)(uintptr_t)a->words; /* as many as the real one's, all of them one NOP that says which picture */
    w[0] = 0xC0000000u | (WORDS - 2) << 16 | 0x1000, w[1] = MARK, w[2] = picture_at;
    a->used = WORDS;
    return 0;
}

/* -- the Vulkan behind the door --------------------------------------------------------------------------------------------- */
static ID3D12GraphicsCommandList *behind; /* the list whose Vulkan half is open */
static uint64_t align_up(uint64_t x, uint64_t a) { return (x + a - 1) & ~(a - 1); }
/* a table as RADV lays it out: the words' alignment (`by`) and padding */
static const uint32_t TABLE_BY = 256, TABLE_PAD = 32;

static void stand_in(uint32_t id)
{
    static pass p;
    static ID3D12DescriptorHeap *heap;
    static UINT at;
    picture *q = &pictures[id % 64];
    holder *h = q->h;
    if (!h || q->drawn || !h->alive) {
        wrong("the commands of picture %u, %s", id, q->drawn ? "for the second time" : "whose context is gone");
        return;
    }
    q->drawn = true, mock_qssr.calls++;
    if (!q->t[0] || !q->t[1] || !q->t[2] || !q->t[3])
        return;
    if (!heap) {
        gpu_pass(device, &p, qssr_stand_dxbc, sizeof qssr_stand_dxbc, 14, 4, 2);
        heap = p.heap;
    }
    const UINT step = p.step, base = at++ % 64 * 6;
    const uint32_t row = q->row[QSSR_T_OUT], n = row * h->out[1];
    for (int i = 0; i < 2 && !h->hist[i]; i++) {
        D3D12_HEAP_PROPERTIES hp = {.Type = D3D12_HEAP_TYPE_DEFAULT};
        D3D12_RESOURCE_DESC d = {.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER, .Width = n * 16ull, .Height = 1, .DepthOrArraySize = 1, .MipLevels = 1,
                                 .SampleDesc = {1, 0}, .Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR, .Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS};
        real_create(device, &hp, 0, &d, GPU_WRITE, NULL, &IID_ID3D12Resource, (void **)&h->hist[i]);
    }
    ID3D12Resource *had = h->hist[h->at], *keep = h->hist[h->at ^= 1];
    const struct { ID3D12Resource *r; DXGI_FORMAT f; UINT bytes; } v[6] = {
        {q->t[QSSR_T_OUT], DXGI_FORMAT_R16G16B16A16_FLOAT, 8}, {keep, DXGI_FORMAT_R32G32B32A32_FLOAT, 16}, {q->t[QSSR_T_COLOR], DXGI_FORMAT_R16G16B16A16_FLOAT, 8},
        {q->t[QSSR_T_MOTION], DXGI_FORMAT_R16G16_FLOAT, 4}, {q->t[QSSR_T_DEPTH], DXGI_FORMAT_R32_FLOAT, 4}, {had, DXGI_FORMAT_R32G32B32A32_FLOAT, 16}};
    D3D12_CPU_DESCRIPTOR_HANDLE cpu = ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(heap);
    D3D12_GPU_DESCRIPTOR_HANDLE gpu = ID3D12DescriptorHeap_GetGPUDescriptorHandleForHeapStart(heap);
    cpu.ptr += (SIZE_T)base * step, gpu.ptr += (UINT64)base * step;
    for (int i = 0; i < 6; i++, cpu.ptr += step) {
        const UINT many = (UINT)(ID3D12Resource_GetDesc(v[i].r).Width / v[i].bytes);
        if (i < 2) {
            D3D12_UNORDERED_ACCESS_VIEW_DESC d = {.Format = v[i].f, .ViewDimension = D3D12_UAV_DIMENSION_BUFFER};
            d.Buffer.NumElements = many;
            ID3D12Device_CreateUnorderedAccessView(device, v[i].r, NULL, &d, cpu);
        } else {
            D3D12_SHADER_RESOURCE_VIEW_DESC d = {.Format = v[i].f, .ViewDimension = D3D12_SRV_DIMENSION_BUFFER, .Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING};
            d.Buffer.NumElements = many;
            ID3D12Device_CreateShaderResourceView(device, v[i].r, &d, cpu);
        }
    }
    const struct { uint32_t in[2], out[2], row[4]; float jitter[2], mv[2]; int32_t reset, show; } k = {
        {q->in[0], q->in[1]}, {h->out[0], h->out[1]}, {q->row[QSSR_T_COLOR], q->row[QSSR_T_MOTION], q->row[QSSR_T_DEPTH], row},
        {q->jitter[0], q->jitter[1]}, {q->mv[0], q->mv[1]}, q->reset, told("depth")};
    gpu_barrier(behind, had, GPU_WRITE, GPU_READ);
    ID3D12GraphicsCommandList_SetDescriptorHeaps(behind, 1, &heap);
    ID3D12GraphicsCommandList_SetComputeRootSignature(behind, p.root);
    ID3D12GraphicsCommandList_SetPipelineState(behind, p.pipe);
    ID3D12GraphicsCommandList_SetComputeRoot32BitConstants(behind, 0, 14, &k, 0);
    ID3D12GraphicsCommandList_SetComputeRootDescriptorTable(behind, 1, gpu);
    ID3D12GraphicsCommandList_Dispatch(behind, (h->out[0] + 7) / 8, (h->out[1] + 7) / 8, 1);
    gpu_barrier(behind, had, GPU_READ, GPU_WRITE);
}
/* radv_ps5_dgc_words: the words from `va` on, a call's in its place; false when they don't read as commands */
static bool words(uint64_t va, uint32_t n, int depth)
{
    if (va & 3 || !holds(va, n * 4ull, true)) {
        wrong("commands at %llx, %u words, which aren't ours", (unsigned long long)va, n);
        return false;
    }
    const uint32_t *w = (const uint32_t *)(uintptr_t)va;
    for (uint32_t i = 0, len; i < n; i += len) {
        const uint32_t op = w[i] >> 8 & 0xFF;
        len = w[i] == 0xFFFF1000 ? 1 : (w[i] >> 16 & 0x3FFF) + 2;
        if (w[i] >> 30 != 3 || i + len > n) {
            wrong("word %u of %u, %08x, is no command", i, n, w[i]);
            return false;
        }
        if (op == 0x3F) {
            if (len != 4 || depth || w[i + 3] >> 20 & 1) {
                wrong("a call in a call");
                return false;
            }
            if (!words((uint64_t)w[i + 2] << 32 | w[i + 1], w[i + 3] & 0xFFFFF, depth + 1))
                return false;
        } else if (op == 0x10 && len > 2 && w[i + 1] == MARK) {
            stand_in(w[i + 2]);
        } else if (op != 0x10) {
            wrong("command %02x", op);
        }
    }
    return true;
}

#define OBJECT(name, ...) static VKAPI_ATTR VkResult VKAPI_CALL m_Create##name(__VA_ARGS__)
OBJECT(IndirectCommandsLayoutEXT, VkDevice d, const VkIndirectCommandsLayoutCreateInfoEXT *i, const VkAllocationCallbacks *c, VkIndirectCommandsLayoutEXT *out)
{
    (void)d, (void)c;
    if (i->flags != VK_INDIRECT_COMMANDS_LAYOUT_USAGE_EXPLICIT_PREPROCESS_BIT_EXT || i->shaderStages != VK_SHADER_STAGE_COMPUTE_BIT || i->tokenCount != 1 ||
        i->pTokens[0].type != VK_INDIRECT_COMMANDS_TOKEN_TYPE_DISPATCH_EXT || i->indirectStride < 12 || !i->pipelineLayout)
        wrong("a commands layout with %u tokens, flags %x", i->tokenCount, i->flags);
    mock_qssr.objects++;
    *out = (VkIndirectCommandsLayoutEXT)(uintptr_t)0x11;
    return VK_SUCCESS;
}
OBJECT(ShaderModule, VkDevice d, const VkShaderModuleCreateInfo *i, const VkAllocationCallbacks *c, VkShaderModule *out)
{
    (void)d, (void)c;
    if (i->pCode[0] != 0x07230203 || i->codeSize & 3)
        wrong("a shader that is none");
    mock_qssr.objects++;
    *out = (VkShaderModule)(uintptr_t)0x12;
    return VK_SUCCESS;
}
OBJECT(PipelineLayout, VkDevice d, const VkPipelineLayoutCreateInfo *i, const VkAllocationCallbacks *c, VkPipelineLayout *out)
{
    (void)d, (void)c, (void)i;
    mock_qssr.objects++;
    *out = (VkPipelineLayout)(uintptr_t)0x13;
    return VK_SUCCESS;
}
static VKAPI_ATTR VkResult VKAPI_CALL m_CreateComputePipelines(VkDevice d, VkPipelineCache pc, uint32_t n, const VkComputePipelineCreateInfo *i, const VkAllocationCallbacks *c, VkPipeline *out)
{
    (void)d, (void)c, (void)pc;
    const VkPipelineCreateFlags2CreateInfoKHR *f = i->pNext;
    if (n != 1 || !f || f->sType != VK_STRUCTURE_TYPE_PIPELINE_CREATE_FLAGS_2_CREATE_INFO_KHR || !(f->flags & VK_PIPELINE_CREATE_2_INDIRECT_BINDABLE_BIT_EXT))
        wrong("a pipeline that can't go with generated commands");
    mock_qssr.objects++;
    *out = (VkPipeline)(uintptr_t)0x14;
    return VK_SUCCESS;
}
#define GONE(name, type) static VKAPI_ATTR void VKAPI_CALL m_Destroy##name(VkDevice d, type o, const VkAllocationCallbacks *c) { (void)d, (void)c; if (!o) wrong("nothing let go"); mock_qssr.objects--; }
GONE(IndirectCommandsLayoutEXT, VkIndirectCommandsLayoutEXT)
GONE(ShaderModule, VkShaderModule)
GONE(PipelineLayout, VkPipelineLayout)
GONE(Pipeline, VkPipeline)
static VKAPI_ATTR void VKAPI_CALL m_GetGeneratedCommandsMemoryRequirementsEXT(VkDevice d, const VkGeneratedCommandsMemoryRequirementsInfoEXT *i, VkMemoryRequirements2 *r)
{
    (void)d;
    const VkGeneratedCommandsPipelineInfoEXT *p = i->pNext;
    if (!p || p->sType != VK_STRUCTURE_TYPE_GENERATED_COMMANDS_PIPELINE_INFO_EXT || !p->pipeline || i->maxSequenceCount != 1 || !i->indirectCommandsLayout)
        wrong("a table for nothing");
    const uint64_t pad = align_up(16, TABLE_PAD), main = align_up(20 + 16, TABLE_PAD);
    r->memoryRequirements.alignment = TABLE_BY, r->memoryRequirements.memoryTypeBits = 1;
    r->memoryRequirements.size = align_up(align_up(align_up(pad, TABLE_BY) + pad, TABLE_BY) + main, TABLE_BY) + (told("table") ? 256 : 0);
}
static int barriers_in; /* what a console needs around foreign commands */
static VKAPI_ATTR void VKAPI_CALL m_CmdPipelineBarrier(VkCommandBuffer b, VkPipelineStageFlags from, VkPipelineStageFlags to, VkDependencyFlags f, uint32_t n, const VkMemoryBarrier *m, uint32_t nb, const VkBufferMemoryBarrier *bb, uint32_t ni, const VkImageMemoryBarrier *ib)
{
    (void)f, (void)bb, (void)ib;
    if (!b || !behind || n != 1 || nb || ni || from != VK_PIPELINE_STAGE_ALL_COMMANDS_BIT || to != from || !(m->srcAccessMask & VK_ACCESS_MEMORY_WRITE_BIT) || !(m->dstAccessMask & VK_ACCESS_MEMORY_READ_BIT))
        wrong("a barrier that isn't for everything");
    barriers_in++;
}
static VKAPI_ATTR void VKAPI_CALL m_CmdExecuteGeneratedCommandsEXT(VkCommandBuffer b, VkBool32 ready, const VkGeneratedCommandsInfoEXT *i)
{
    const VkGeneratedCommandsPipelineInfoEXT *p = i->pNext;
    if (!b || !behind || barriers_in != 1 || !ready || !p || !p->pipeline || i->shaderStages != VK_SHADER_STAGE_COMPUTE_BIT || i->maxSequenceCount != 1 || i->sequenceCountAddress ||
        i->maxDrawCount || i->preprocessAddress % TABLE_BY || i->indirectAddressSize < 12 || !holds(i->indirectAddress, 12, true) || !holds(i->preprocessAddress, i->preprocessSize, true))
        wrong("generated commands that aren't ready");
    const uint64_t from = align_up(align_up(16, TABLE_PAD), TABLE_BY), main = align_up(20 + 16, TABLE_PAD); /* no count to look up: no start-up part */
    if (i->preprocessSize < from + main)
        wrong("a table of %llu bytes", (unsigned long long)i->preprocessSize);
    const int before = mock_qssr.calls;
    if (words(i->preprocessAddress + from, (uint32_t)main / 4, 0) && mock_qssr.calls != before + 1)
        wrong("the table calls QSSR %d times", mock_qssr.calls - before);
}
static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL m_GetDeviceProcAddr(VkDevice d, const char *name)
{
#define X(n) if (!strcmp(name, "vk" #n)) return (PFN_vkVoidFunction)(void *)m_##n;
    if ((uintptr_t)d != 0x33)
        wrong("another device");
    X(CreateIndirectCommandsLayoutEXT) X(DestroyIndirectCommandsLayoutEXT) X(CreateShaderModule) X(DestroyShaderModule) X(CreatePipelineLayout) X(DestroyPipelineLayout)
    X(CreateComputePipelines) X(DestroyPipeline) X(GetGeneratedCommandsMemoryRequirementsEXT) X(CmdPipelineBarrier) X(CmdExecuteGeneratedCommandsEXT)
#undef X
    wrong("%s asked for", name);
    return NULL;
}
__declspec(dllexport) VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(VkInstance i, const char *name)
{
    (void)i;
    return strcmp(name, "vkGetDeviceProcAddr") ? NULL : (PFN_vkVoidFunction)(void *)m_GetDeviceProcAddr;
}

/* -- the door ---------------------------------------------------------------------------------------------------------------- */
static LONG door_held;
static HRESULT WINAPI d_query(ID3D12DXVKInteropDevice2 *t, REFIID id, void **o) { (void)t, (void)id; *o = NULL; return E_NOINTERFACE; }
static ULONG WINAPI d_ref(ID3D12DXVKInteropDevice2 *t) { (void)t; return (ULONG)InterlockedIncrement(&door_held); }
static ULONG WINAPI d_release(ID3D12DXVKInteropDevice2 *t) { (void)t; return (ULONG)InterlockedDecrement(&door_held); }
static HRESULT WINAPI d_handles(ID3D12DXVKInteropDevice2 *t, VkInstance *i, VkPhysicalDevice *p, VkDevice *d) { (void)t; *i = (VkInstance)(uintptr_t)0x31, *p = (VkPhysicalDevice)(uintptr_t)0x32, *d = (VkDevice)(uintptr_t)0x33; return S_OK; }
static HRESULT WINAPI d_begin(ID3D12DXVKInteropDevice2 *t, ID3D12CommandList *cl, VkCommandBuffer *b)
{
    (void)t;
    if (behind)
        wrong("the door is open already");
    behind = (ID3D12GraphicsCommandList *)cl, barriers_in = 0, *b = (VkCommandBuffer)(uintptr_t)0x34;
    return S_OK;
}
static HRESULT WINAPI d_end(ID3D12DXVKInteropDevice2 *t, ID3D12CommandList *cl)
{
    (void)t;
    if (behind != (ID3D12GraphicsCommandList *)cl || barriers_in != 2)
        wrong("the door closes on another list, or without a barrier (%d)", barriers_in);
    behind = NULL;
    return S_OK;
}
static HRESULT WINAPI query(ID3D12Device *d, REFIID id, void **out)
{
    static ID3D12DXVKInteropDevice2Vtbl calls = {.QueryInterface = d_query, .AddRef = d_ref, .Release = d_release, .GetVulkanHandles = d_handles,
                                                 .BeginVkCommandBufferInterop = d_begin, .EndVkCommandBufferInterop = d_end};
    static ID3D12DXVKInteropDevice2 it = {&calls};
    if (!IsEqualGUID(id, &IID_ID3D12DXVKInteropDevice2) || told("nodoor"))
        return real_query(d, id, out);
    InterlockedIncrement(&door_held);
    *out = &it;
    return S_OK;
}
/* the game's DirectX becomes a console's */
__declspec(dllexport) void mock_console(ID3D12Device *d)
{
    device = d;
    swap_call(&d->lpVtbl->QueryInterface, (void *)query, &real_query);
    swap_call(&d->lpVtbl->CreateCommittedResource, (void *)create, &real_create);
}
/* what is left when the game is done: contexts, the driver's objects, doors held */
__declspec(dllexport) int mock_left(void) { return mock_qssr.alive + mock_qssr.objects + (int)door_held; }
