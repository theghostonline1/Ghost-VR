/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * gvr_xess.c: Sony's QSSR for DirectX 11 games that have an upscaler of their own. OptiScaler has no way to bring one of
 * AMD's into DirectX 11 on a PS5 (it would share the game's pictures with DirectX 12, and the console's driver can't share
 * any), but it does load Intel's XeSS for it as a file of its own, libxess_dx11.dll. This is one with that library's
 * interface and QSSR behind it; nothing of Intel's is in it.
 *
 * DirectX 11 is DXVK here, which lets others put work of their own between the game's (IDXGIVkInteropDevice). So a picture is
 * drawn the way PS5XR does it for games without an upscaler (xr_qssr.c): a pass of ours copies the game's pictures into
 * plain memory, QSSR's commands go to the GPU beside the driver, and a second pass brings the finished picture back.
 *
 * What can't be made is an error at the start, and OptiScaler goes on with AMD's FSR. What fails later is still a picture:
 * the game's own, stretched, since nobody looks at the answer then.
 */
#include "up_qssr.h"
#include <d3d11_3.h>
#include <vulkan/vulkan.h>
#undef WIDL_C_INLINE_WRAPPERS
#include "../wineopenxr/include/dxvk-interop.h"
#include "qssr_vk.h"

/* -- Intel's interface, what of it a DirectX 11 game or OptiScaler asks ------------------------------------------------------ */
enum { XE_OK = 0, XE_DEVICE = -1, XE_NOT_READY = -3, XE_ARGUMENT = -4, XE_MEMORY = -5, XE_CONTEXT = -8, XE_NO_LIBRARY = -11 };
enum { XE_BIG_MOTION = 1, XE_INVERTED = 2, XE_SCREEN_MOTION = 16, XE_ENCODED = 64, XE_JITTERED_MOTION = 128, XE_AUTO_EXPOSURE = 256 };
typedef struct { uint32_t x, y; } xe_2d;
typedef struct { uint16_t major, minor, patch, unused; } xe_version;
typedef struct { xe_2d out; int32_t quality; uint32_t flags; } xe_init;
typedef struct {
    ID3D11Resource *color, *motion, *depth, *exposure, *mask, *out;
    float jitter[2], exposure_scale;
    uint32_t reset, in[2];
    xe_2d color_at, motion_at, depth_at, mask_at, unused, out_at;
} xe_draw;
_Static_assert(sizeof(xe_init) == 16 && sizeof(xe_draw) == 120 && offsetof(xe_draw, jitter) == 48 && offsetof(xe_draw, out_at) == 112, "libxess_dx11.dll's");
#define API __declspec(dllexport)

/* -- the driver -------------------------------------------------------------------------------------------------------------- */
#define VK_CALLS(X) \
    X(QueueSubmit) X(CreateFence) X(DestroyFence) X(ResetFences) X(WaitForFences) X(CreateCommandPool) X(DestroyCommandPool) \
    X(AllocateCommandBuffers) X(ResetCommandBuffer) X(BeginCommandBuffer) X(EndCommandBuffer) X(CreateBuffer) X(DestroyBuffer) \
    X(GetBufferMemoryRequirements) X(AllocateMemory) X(FreeMemory) X(BindBufferMemory) X(MapMemory) X(CreateImageView) \
    X(DestroyImageView) X(CreateShaderModule) X(DestroyShaderModule) X(CreateDescriptorSetLayout) X(DestroyDescriptorSetLayout) \
    X(CreatePipelineLayout) X(DestroyPipelineLayout) X(CreateComputePipelines) X(DestroyPipeline) X(CreateDescriptorPool) \
    X(DestroyDescriptorPool) X(AllocateDescriptorSets) X(UpdateDescriptorSets) X(CmdPipelineBarrier) X(CmdBindPipeline) \
    X(CmdBindDescriptorSets) X(CmdPushConstants) X(CmdDispatch)
typedef struct {
#define X(name) PFN_vk##name name;
    VK_CALLS(X)
#undef X
    PFN_vkGetPhysicalDeviceMemoryProperties memory;
} vk_calls;

enum { KEEP = 4, PATIENCE = 8, MAGIC = 0x51455847 };
enum { COLOR, DEPTH, MOTION, RESULT, PICTURES };
enum { INTO, BACK };
typedef struct { /* the shaders' constants: shaders/qssr_vk.comp, in its order */
    int32_t in_size[4], out_size[4];
    float mv[4], mv_size[4];
    int32_t at[4], row[4], from[4], to[4], how[4];
} job;
typedef struct {
    VkImage image;
    VkImageLayout had, now;
    VkImageAspectFlags parts;
    VkImageView view;
} picture;
typedef struct { /* what a picture needs until the GPU is through with it */
    VkCommandBuffer cb[2];
    VkFence fence[2];
    bool sent[2];
    VkDescriptorSet set;
    VkImageView view[PICTURES];
    ID3D11Resource *held[PICTURES];
} slot;
typedef struct {
    uint32_t magic, flags;
    ID3D11Device *dev;
    IDXGIVkInteropDevice *door;
    VkPhysicalDevice phys;
    VkDevice vk;
    VkQueue queue;
    vk_calls f;
    VkCommandPool pool;
    VkDescriptorPool sets;
    VkDescriptorSetLayout set_layout;
    VkPipelineLayout layout;
    VkPipeline pipe[2];
    VkBuffer buffer;
    VkDeviceMemory mem;
    uint8_t *ptr;       /* the same place to the processor and to the GPU (PS5_Mesa) */
    uint64_t bytes;
    uint64_t handle;    /* QSSR's */
    uint32_t out[2];    /* the finished picture */
    uint32_t drawn[2];  /* the size QSSR draws it at */
    float mv_scale[2], jitter_scale[2], exposure, mask;
    uint64_t frame;
    bool history;
    int trouble;
    float jitter_was[2];
    slot s[KEEP];
} context;

static bool vk_open(context *c)
{
    VkInstance inst = VK_NULL_HANDLE;
    uint32_t family = 0;
    HMODULE m = GetModuleHandleW(VULKAN_DLL);
    m = m ? m : LoadLibraryW(VULKAN_DLL);
    const PFN_vkGetInstanceProcAddr get = m ? (PFN_vkGetInstanceProcAddr)(void *)GetProcAddress(m, "vkGetInstanceProcAddr") : NULL;
    c->door->lpVtbl->GetVulkanHandles(c->door, &inst, &c->phys, &c->vk);
    c->door->lpVtbl->GetSubmissionQueue(c->door, &c->queue, &family);
    if (!get || !c->vk || !c->queue)
        return false;
    const PFN_vkGetDeviceProcAddr of = (PFN_vkGetDeviceProcAddr)(void *)get(inst, "vkGetDeviceProcAddr");
    c->f.memory = (PFN_vkGetPhysicalDeviceMemoryProperties)(void *)get(inst, "vkGetPhysicalDeviceMemoryProperties");
    if (!of || !c->f.memory)
        return false;
#define X(name) if (!(c->f.name = (PFN_vk##name)(void *)of(c->vk, "vk" #name))) return false;
    VK_CALLS(X)
#undef X
    const VkCommandPoolCreateInfo pi = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
                                        .queueFamilyIndex = family};
    return c->f.CreateCommandPool(c->vk, &pi, NULL, &c->pool) == VK_SUCCESS;
}
static bool passes(context *c)
{
    VkDescriptorSetLayoutBinding b[PICTURES + 1];
    for (uint32_t i = 0; i <= PICTURES; i++)
        b[i] = (VkDescriptorSetLayoutBinding){i, i == PICTURES ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : i == RESULT ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                                              1, VK_SHADER_STAGE_COMPUTE_BIT, NULL};
    const VkDescriptorSetLayoutCreateInfo li = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = PICTURES + 1, .pBindings = b};
    if (c->f.CreateDescriptorSetLayout(c->vk, &li, NULL, &c->set_layout) != VK_SUCCESS)
        return false;
    const VkPushConstantRange push = {VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(job)};
    const VkPipelineLayoutCreateInfo pl = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &c->set_layout,
                                           .pushConstantRangeCount = 1, .pPushConstantRanges = &push};
    const VkShaderModuleCreateInfo mi = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = sizeof qssr_vk_spv, .pCode = qssr_vk_spv};
    VkShaderModule m = VK_NULL_HANDLE;
    if (c->f.CreatePipelineLayout(c->vk, &pl, NULL, &c->layout) != VK_SUCCESS || c->f.CreateShaderModule(c->vk, &mi, NULL, &m) != VK_SUCCESS)
        return false;
    bool good = true;
    for (int32_t i = 0; i < 2 && good; i++) {
        const VkSpecializationMapEntry e = {0, 0, 4};
        const VkSpecializationInfo si = {1, &e, 4, &i};
        const VkComputePipelineCreateInfo ci = {
            .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = c->layout,
            .stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_COMPUTE_BIT, m, "main", &si}};
        good = c->f.CreateComputePipelines(c->vk, VK_NULL_HANDLE, 1, &ci, NULL, &c->pipe[i]) == VK_SUCCESS;
    }
    c->f.DestroyShaderModule(c->vk, m, NULL);
    const VkDescriptorPoolSize sizes[3] = {{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 3 * KEEP}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, KEEP}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, KEEP}};
    const VkDescriptorPoolCreateInfo di = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = KEEP, .poolSizeCount = 3, .pPoolSizes = sizes};
    good = good && c->f.CreateDescriptorPool(c->vk, &di, NULL, &c->sets) == VK_SUCCESS;
    for (int i = 0; i < KEEP && good; i++) {
        slot *const s = &c->s[i];
        const VkCommandBufferAllocateInfo ca = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = c->pool, .commandBufferCount = 2};
        const VkDescriptorSetAllocateInfo da = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = c->sets, .descriptorSetCount = 1, .pSetLayouts = &c->set_layout};
        const VkFenceCreateInfo fi = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        good = c->f.AllocateCommandBuffers(c->vk, &ca, s->cb) == VK_SUCCESS && c->f.AllocateDescriptorSets(c->vk, &da, &s->set) == VK_SUCCESS &&
               c->f.CreateFence(c->vk, &fi, NULL, &s->fence[0]) == VK_SUCCESS && c->f.CreateFence(c->vk, &fi, NULL, &s->fence[1]) == VK_SUCCESS;
    }
    return good;
}

/* The GPU is through with a place's work: what it held may go. False: it isn't, after a second. */
static bool settled(context *c, slot *s)
{
    for (int i = 0; i < 2; i++)
        if (s->sent[i]) {
            if (c->f.WaitForFences(c->vk, 1, &s->fence[i], VK_TRUE, 1000000000ull) != VK_SUCCESS)
                return false;
            c->f.ResetFences(c->vk, 1, &s->fence[i]);
            s->sent[i] = false;
        }
    for (int i = 0; i < PICTURES; i++) {
        if (s->view[i])
            c->f.DestroyImageView(c->vk, s->view[i], NULL);
        if (s->held[i])
            ID3D11Resource_Release(s->held[i]);
        s->view[i] = VK_NULL_HANDLE, s->held[i] = NULL;
    }
    return true;
}
static bool all_settled(context *c)
{
    bool all = true;
    for (int i = 0; i < KEEP; i++)
        all = settled(c, &c->s[i]) && all;
    return all;
}
/* room for the pictures in plain memory */
static bool need_room(context *c, uint64_t bytes)
{
    if (c->bytes >= bytes)
        return true;
    if (!all_settled(c))
        return false;
    if (c->buffer)
        c->f.DestroyBuffer(c->vk, c->buffer, NULL);
    if (c->mem)
        c->f.FreeMemory(c->vk, c->mem, NULL);
    c->buffer = VK_NULL_HANDLE, c->mem = VK_NULL_HANDLE, c->bytes = 0;
    const VkBufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = bytes, .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT};
    VkMemoryRequirements mr;
    VkPhysicalDeviceMemoryProperties mp;
    if (c->f.CreateBuffer(c->vk, &bi, NULL, &c->buffer) != VK_SUCCESS)
        return false;
    c->f.GetBufferMemoryRequirements(c->vk, c->buffer, &mr);
    c->f.memory(c->phys, &mp);
    int best = -1, points = 0;
    for (uint32_t i = 0; i < mp.memoryTypeCount; i++) {
        const VkMemoryPropertyFlags p = mp.memoryTypes[i].propertyFlags, must = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        const int n = 1 + !!(p & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if ((mr.memoryTypeBits >> i & 1) && (p & must) == must && n > points)
            best = (int)i, points = n;
    }
    const VkMemoryAllocateInfo ma = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size + 256, .memoryTypeIndex = (uint32_t)best};
    if (best < 0 || c->f.AllocateMemory(c->vk, &ma, NULL, &c->mem) != VK_SUCCESS || c->f.BindBufferMemory(c->vk, c->buffer, c->mem, 0) != VK_SUCCESS ||
        c->f.MapMemory(c->vk, c->mem, 0, VK_WHOLE_SIZE, 0, (void **)&c->ptr) != VK_SUCCESS || (uintptr_t)c->ptr & 255)
        return false;
    c->bytes = bytes;
    return true;
}

static void context_empty(context *c)
{
    if (c->pool)
        all_settled(c);
    if (c->handle) {
        qssr_ask a = {.op = QSSR_FREE, .handle = c->handle};
        qssr(&a);
    }
    for (int i = 0; i < KEEP; i++)
        for (int k = 0; k < 2; k++)
            if (c->s[i].fence[k])
                c->f.DestroyFence(c->vk, c->s[i].fence[k], NULL);
    for (int i = 0; i < 2; i++)
        if (c->pipe[i])
            c->f.DestroyPipeline(c->vk, c->pipe[i], NULL);
    if (c->sets)
        c->f.DestroyDescriptorPool(c->vk, c->sets, NULL);
    if (c->layout)
        c->f.DestroyPipelineLayout(c->vk, c->layout, NULL);
    if (c->set_layout)
        c->f.DestroyDescriptorSetLayout(c->vk, c->set_layout, NULL);
    if (c->pool)
        c->f.DestroyCommandPool(c->vk, c->pool, NULL);
    if (c->buffer)
        c->f.DestroyBuffer(c->vk, c->buffer, NULL);
    if (c->mem)
        c->f.FreeMemory(c->vk, c->mem, NULL);
    ID3D11Device *const dev = c->dev;
    IDXGIVkInteropDevice *const door = c->door;
    memset(c, 0, sizeof *c);
    c->magic = MAGIC, c->dev = dev, c->door = door, c->mv_scale[0] = c->mv_scale[1] = c->jitter_scale[0] = c->jitter_scale[1] = c->exposure = c->mask = 1;
}

/* -- a picture --------------------------------------------------------------------------------------------------------------- */
static bool encoded(VkFormat f)
{
    return f == VK_FORMAT_R8G8B8A8_SRGB || f == VK_FORMAT_B8G8R8A8_SRGB || f == VK_FORMAT_A8B8G8R8_SRGB_PACK32;
}
static VkImageAspectFlags parts_of(VkFormat f)
{
    switch (f) {
    case VK_FORMAT_D16_UNORM: case VK_FORMAT_X8_D24_UNORM_PACK32: case VK_FORMAT_D32_SFLOAT: return VK_IMAGE_ASPECT_DEPTH_BIT;
    case VK_FORMAT_D16_UNORM_S8_UINT: case VK_FORMAT_D24_UNORM_S8_UINT: case VK_FORMAT_D32_SFLOAT_S8_UINT: return VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
    default: return VK_IMAGE_ASPECT_COLOR_BIT;
    }
}
/* One of the game's textures as the driver knows it, and a view of it for our passes; held until they are done. */
static bool look_at(context *c, slot *s, int which, ID3D11Resource *r, picture *p, VkFormat *format)
{
    static const char *const name[PICTURES] = {"picture", "depth", "motion", "finished picture"};
    const bool write = which == RESULT;
    IDXGIVkInteropSurface *surface = NULL;
    VkImageCreateInfo info = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    if (FAILED(ID3D11Resource_QueryInterface(r, &IID_IDXGIVkInteropSurface, (void **)&surface)))
        return false;
    const HRESULT hr = surface->lpVtbl->GetVulkanImageInfo(surface, &p->image, &p->had, &info);
    surface->lpVtbl->Release(surface);
    const VkImageUsageFlags use = write ? VK_IMAGE_USAGE_STORAGE_BIT : VK_IMAGE_USAGE_SAMPLED_BIT;
    if (FAILED(hr) || !p->image || !(info.usage & use) || info.imageType != VK_IMAGE_TYPE_2D || info.samples != VK_SAMPLE_COUNT_1_BIT) {
        if (c->trouble < 2)
            say("QSSR: the game's %s can't be %s (format %d, use 0x%x, %u samples)", name[which], write ? "written" : "read", info.format, info.usage, info.samples);
        return false;
    }
    *format = info.format;
    p->parts = parts_of(info.format);
    p->now = write || p->had == VK_IMAGE_LAYOUT_GENERAL ? VK_IMAGE_LAYOUT_GENERAL
           : p->parts & VK_IMAGE_ASPECT_DEPTH_BIT       ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    const VkFormat f = !write || !encoded(info.format) ? info.format : info.format == VK_FORMAT_B8G8R8A8_SRGB ? VK_FORMAT_B8G8R8A8_UNORM : VK_FORMAT_R8G8B8A8_UNORM;
    const VkImageViewUsageCreateInfo only = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO, .usage = use};
    const VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .pNext = &only, .image = p->image, .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = f,
                                      .subresourceRange = {p->parts & ~VK_IMAGE_ASPECT_STENCIL_BIT, 0, 1, 0, 1}};
    if (c->f.CreateImageView(c->vk, &vi, NULL, &p->view) != VK_SUCCESS)
        return false;
    s->view[which] = p->view, s->held[which] = r;
    ID3D11Resource_AddRef(r);
    return true;
}
static void turn(context *c, VkCommandBuffer cb, const picture *p, bool back)
{
    const bool write = p->now == VK_IMAGE_LAYOUT_GENERAL;
    const VkAccessFlags all = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT, ours = VK_ACCESS_SHADER_READ_BIT | (write ? VK_ACCESS_SHADER_WRITE_BIT : 0);
    const VkImageMemoryBarrier b = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .srcAccessMask = back ? ours : VK_ACCESS_MEMORY_WRITE_BIT, .dstAccessMask = back ? all : ours,
        .oldLayout = back ? p->now : p->had, .newLayout = back ? p->had : p->now, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = p->image, .subresourceRange = {p->parts, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS}};
    const VkPipelineStageFlags us = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, them = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    c->f.CmdPipelineBarrier(cb, back ? us : them, back ? them : us, 0, 0, NULL, 0, NULL, 1, &b);
}
static bool record(context *c, slot *s, int pass, const picture *p, const job *j)
{
    const VkCommandBuffer cb = s->cb[pass];
    const VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    const int32_t *const size = pass == BACK ? j->out_size : j->in_size + 2;
    c->f.ResetCommandBuffer(cb, 0);
    if (c->f.BeginCommandBuffer(cb, &bi) != VK_SUCCESS)
        return false;
    const VkMemoryBarrier before = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT, .dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT};
    c->f.CmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &before, 0, NULL, 0, NULL);
    for (int i = pass == BACK ? RESULT : 0; i < (pass == BACK ? PICTURES : RESULT); i++)
        if (p[i].image)
            turn(c, cb, &p[i], false);
    c->f.CmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, c->pipe[pass]);
    c->f.CmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, c->layout, 0, 1, &s->set, 0, NULL);
    c->f.CmdPushConstants(cb, c->layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof *j, j);
    c->f.CmdDispatch(cb, (uint32_t)(size[0] + 7) / 8, (uint32_t)(size[1] + 7) / 8, 1);
    for (int i = pass == BACK ? RESULT : 0; i < (pass == BACK ? PICTURES : RESULT); i++)
        if (p[i].image)
            turn(c, cb, &p[i], true);
    const VkMemoryBarrier after = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT, .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_HOST_READ_BIT};
    c->f.CmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &after, 0, NULL, 0, NULL);
    return c->f.EndCommandBuffer(cb) == VK_SUCCESS;
}
static bool send(context *c, slot *s, int pass)
{
    const VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &s->cb[pass]};
    return s->sent[pass] = c->f.QueueSubmit(c->queue, 1, &si, s->fence[pass]) == VK_SUCCESS;
}
/* Our copy of the game's pictures to the GPU, then QSSR's commands. Those go in beside the driver, so it has to have sent
 * ours off by then: PS5XR sees that, and where it can't, we wait for them. NULL when all is well, else what isn't. */
static const char *draw_qssr(context *c, slot *s, qssr_ask *a)
{
    if (!qssr(a)) /* first: nothing was sent yet when it says no */
        return a->say;
    if (a->say[0]) /* (made with this picture) */
        say("%s", a->say);
    qssr_ask w = {.op = QSSR_WATCH};
    qssr(&w);
    const bool in = send(c, s, INTO);
    w.op = QSSR_WATCHED;
    const bool there = in && (qssr(&w) || c->f.WaitForFences(c->vk, 1, &s->fence[INTO], VK_TRUE, 500000000ull) == VK_SUCCESS);
    a->op = QSSR_SEND; /* (always: its commands don't stay behind) */
    return !qssr(a) ? a->say : there ? NULL : "the GPU doesn't get to our commands";
}

static int draw(context *c, const xe_draw *d)
{
    const uint32_t *const in = d->in, *const out = c->out;
    slot *const s = &c->s[c->frame++ % KEEP];
    gvr_upscale told = {.size = sizeof told, .used = c->frame < 2 ? -1 : c->history ? UP_QSSR : UP_LIGHT, .has = 1u << UP_LIGHT | 1u << UP_QSSR,
                        .in = {in[0], in[1]}, .out = {out[0], out[1]}}; /* the last picture's, and what the player picked for this one */
    if (!d->color || !d->motion || !d->out || !in[0] || !in[1] || in[0] > out[0] || in[1] > out[1])
        return XE_ARGUMENT;
    if (!settled(c, s))
        return XE_DEVICE;
    ask(&told);
    bool sharp = c->handle && c->trouble < PATIENCE && up_picked(told.backend) != UP_LIGHT && in[0] <= c->drawn[0] && in[1] <= c->drawn[1];

    job j = {.in_size = {(int32_t)in[0], (int32_t)in[1]}, .out_size = {(int32_t)out[0], (int32_t)out[1], (int32_t)c->drawn[0], (int32_t)c->drawn[1]},
             .from = {(int32_t)d->color_at.x, (int32_t)d->color_at.y, (int32_t)d->depth_at.x, (int32_t)d->depth_at.y},
             .to = {(int32_t)d->motion_at.x, (int32_t)d->motion_at.y, (int32_t)d->out_at.x, (int32_t)d->out_at.y}, .how = {0, 0, d->depth != NULL, 0}};
    const float jitter[2] = {d->jitter[0] * c->jitter_scale[0], d->jitter[1] * c->jitter_scale[1]};
    float stretch[2];
    uint32_t full[2];
    for (int i = 0; i < 2; i++) {
        full[i] = qssr_fill(in[i], out[i], c->drawn[i], &stretch[i]), j.in_size[2 + i] = (int32_t)full[i];
        const float size = (float)(c->flags & XE_BIG_MOTION ? out[i] : in[i]);
        j.mv_size[i] = size;
        j.mv[i] = c->flags & XE_SCREEN_MOTION ? c->mv_scale[i] * (i ? -0.5f : 0.5f) : c->mv_scale[i] / size; /* (up is up there) */
        if (c->flags & XE_JITTERED_MOTION)
            j.mv[2 + i] = (jitter[i] - c->jitter_was[i]) / (float)in[i];
    }
    static const uint8_t kind[PICTURES] = {QSSR_RGBA16F, QSSR_R32F, QSSR_RG16F, QSSR_RGBA16F};
    uint64_t bytes = 0, at[PICTURES];
    for (int i = 0; i < PICTURES; i++) {
        const uint32_t *const size = i == RESULT ? c->drawn : full;
        at[i] = bytes, bytes += (uint64_t)qssr_row(kind[i], size[0]) * size[1];
        j.at[i] = (int32_t)(at[i] / 4), j.row[i] = (int32_t)(qssr_row(kind[i], size[0]) / 4);
    }
    if (!need_room(c, bytes))
        return XE_MEMORY;

    picture p[PICTURES] = {0};
    VkFormat f[PICTURES] = {0};
    ID3D11Resource *const game[PICTURES] = {d->color, d->depth, d->motion, d->out};
    for (int i = 0; i < PICTURES; i++)
        if (game[i] && !look_at(c, s, i, game[i], &p[i], &f[i])) {
            c->trouble++;
            if (i == COLOR || i == RESULT)
                return XE_ARGUMENT;
            p[i] = (picture){0}, sharp = false;
        }
    /* light: a texture of the _SRGB kind gives linear light when it is read, and takes what is written as it is */
    j.how[0] = (c->flags & XE_ENCODED) && !encoded(f[COLOR]), j.how[1] = (c->flags & XE_ENCODED) || encoded(f[RESULT]);
    const VkDescriptorBufferInfo whole = {c->buffer, 0, VK_WHOLE_SIZE};
    VkDescriptorImageInfo view[PICTURES];
    VkWriteDescriptorSet w[PICTURES + 1];
    uint32_t n = 0;
    for (int i = 0; i < PICTURES; i++) {
        const picture *const q = p[i].image ? &p[i] : &p[COLOR]; /* (one that isn't there is never seen) */
        view[i] = (VkDescriptorImageInfo){VK_NULL_HANDLE, q->view, q->now};
        w[n++] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = s->set, .dstBinding = (uint32_t)i, .descriptorCount = 1,
                                        .descriptorType = i == RESULT ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, .pImageInfo = &view[i]};
    }
    w[n++] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = s->set, .dstBinding = PICTURES, .descriptorCount = 1,
                                    .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &whole};
    c->f.UpdateDescriptorSets(c->vk, n, w, 0, NULL);
    if (!record(c, s, INTO, p, &j))
        return XE_DEVICE;

    qssr_ask a = {.op = QSSR_DRAW, .handle = c->handle, .in = {full[0], full[1]}, .out = {c->drawn[0], c->drawn[1]}, .pre_exposure = 1, .mv_scale = {1, 1},
                  .jitter = {jitter[0], jitter[1]}, .near_z = 0.1f, .far_z = d->depth ? INFINITY : 1000, .reset = d->reset || !c->history};
    const uint64_t base = (uint64_t)(uintptr_t)c->ptr;
    qssr_texture(a.t[QSSR_T_COLOR], base + at[COLOR], QSSR_RGBA16F, full[0], full[1]);
    qssr_texture(a.t[QSSR_T_DEPTH], base + at[DEPTH], QSSR_R32F, full[0], full[1]);
    qssr_texture(a.t[QSSR_T_MOTION], base + at[MOTION], QSSR_RG16F, full[0], full[1]);
    qssr_texture(a.t[QSSR_T_OUT], base + at[RESULT], QSSR_RGBA16F, c->drawn[0], c->drawn[1]);
    a.flags = (d->depth && (c->flags & XE_INVERTED) ? QSSR_F_INVERTED : 0) | ((c->flags & XE_AUTO_EXPOSURE) && !(c->flags & XE_ENCODED) ? QSSR_F_AUTO_EXPOSURE : 0);

    /* between the game's commands: what it asked for so far goes to the GPU, and nobody else sends until ours are in */
    c->door->lpVtbl->FlushRenderingCommands(c->door);
    c->door->lpVtbl->LockSubmissionQueue(c->door);
    if (sharp) {
        const char *const wrong = draw_qssr(c, s, &a);
        sharp = !wrong;
        if (wrong && (++c->trouble < 4 || c->trouble == PATIENCE))
            say("QSSR: %s%s", wrong[0] ? wrong : "no picture", c->trouble == PATIENCE ? ": not again" : "");
    }
    memset(j.mv, 0, sizeof j.mv);
    if (!sharp) { /* the game's picture, stretched, and held still */
        j.how[3] = 1;
        for (int i = 0; i < 2; i++)
            stretch[i] = (float)in[i] / (float)out[i], j.mv[2 + i] = jitter[i];
        if (!s->sent[INTO])
            send(c, s, INTO);
    }
    j.mv_size[2] = stretch[0], j.mv_size[3] = stretch[1];
    const bool done = s->sent[INTO] && record(c, s, BACK, p, &j) && send(c, s, BACK);
    c->door->lpVtbl->ReleaseSubmissionQueue(c->door);

    c->history = sharp;
    if (sharp)
        c->trouble = 0;
    memcpy(c->jitter_was, jitter, sizeof jitter);
    return done ? XE_OK : XE_DEVICE;
}

/* -- the interface ----------------------------------------------------------------------------------------------------------- */
static context *context_of(void *h)
{
    context *c = h;
    return c && c->magic == MAGIC ? c : NULL;
}
API int xessD3D11CreateContext(ID3D11Device *dev, void **out)
{
    IDXGIVkInteropDevice *door = NULL;
    if (!dev || !out)
        return XE_ARGUMENT;
    if (!library_open())
        return XE_NO_LIBRARY;
    if (FAILED(ID3D11Device_QueryInterface(dev, &IID_IDXGIVkInteropDevice, (void **)&door))) {
        say("QSSR: this DirectX 11 has no way into the driver");
        return XE_DEVICE;
    }
    context *c = calloc(1, sizeof *c);
    if (!c)
        return door->lpVtbl->Release(door), XE_MEMORY;
    c->dev = dev, c->door = door;
    ID3D11Device_AddRef(dev);
    context_empty(c);
    *out = c;
    return XE_OK;
}
API int xessD3D11Init(void *h, const xe_init *i)
{
    context *c = context_of(h);
    if (!c)
        return XE_CONTEXT;
    if (!i || !i->out.x || !i->out.y)
        return XE_ARGUMENT;
    const float scale[2] = {c->mv_scale[0], c->mv_scale[1]};
    context_empty(c);
    memcpy(c->mv_scale, scale, sizeof scale);
    c->flags = i->flags, c->out[0] = i->out.x, c->out[1] = i->out.y;
    qssr_size(c->out, c->drawn);
    qssr_ask a = {.op = QSSR_MAKE, .out = {c->drawn[0], c->drawn[1]}};
    const char *const wrong = !vk_open(c) ? "this DirectX 11 has no way into the driver" : !passes(c) ? "our own passes can't be made on this GPU"
                            : !qssr(&a)   ? a.say[0] ? a.say : "it makes no context" : NULL;
    if (wrong) {
        say("QSSR: %s", wrong);
        context_empty(c);
        return XE_DEVICE;
    }
    c->handle = a.handle;
    say("QSSR for this DirectX 11 game: %ux%u%s%s%s", c->out[0], c->out[1], c->flags & XE_ENCODED ? ", colours as shown" : "", a.say[0] ? ". " : "", a.say);
    return XE_OK;
}
API int xessD3D11GetInitParams(void *h, xe_init *i)
{
    const context *c = context_of(h);
    if (!c || !i)
        return XE_ARGUMENT;
    *i = (xe_init){{c->out[0], c->out[1]}, 102, c->flags};
    return c->out[0] ? XE_OK : XE_NOT_READY;
}
API int xessD3D11Execute(void *h, const xe_draw *d)
{
    context *c = context_of(h);
    return !c ? XE_CONTEXT : !d ? XE_ARGUMENT : !c->pool ? XE_NOT_READY : draw(c, d);
}
API int xessDestroyContext(void *h)
{
    context *c = context_of(h);
    if (!c)
        return XE_CONTEXT;
    context_empty(c);
    c->door->lpVtbl->Release(c->door);
    ID3D11Device_Release(c->dev);
    c->magic = 0;
    free(c);
    return XE_OK;
}
API int xessGetVersion(xe_version *v)
{
    if (!v)
        return XE_ARGUMENT;
    *v = (xe_version){2, 0, 1, 0};
    return XE_OK;
}
API int xessGetIntelXeFXVersion(void *h, xe_version *v) { (void)h; return xessGetVersion(v); }
API int xessIsOptimalDriver(void *h) { return context_of(h) ? XE_OK : XE_CONTEXT; }
API int xessSetLoggingCallback(void *h, int level, void *call) { (void)level, (void)call; return xessIsOptimalDriver(h); }
API int xessGetProperties(void *h, const xe_2d *out, uint64_t *p)
{
    (void)out;
    if (p)
        p[0] = p[1] = p[2] = 0; /* it asks for no memory of the game's */
    return xessIsOptimalDriver(h);
}
#define PAIR(What, field)                                                            \
    API int xessSet##What(void *h, float x, float y)                                 \
    {                                                                                \
        context *c = context_of(h);                                                  \
        return c ? c->field[0] = x, c->field[1] = y, XE_OK : XE_CONTEXT;             \
    }                                                                                \
    API int xessGet##What(void *h, float *x, float *y)                               \
    {                                                                                \
        const context *c = context_of(h);                                            \
        return !c ? XE_CONTEXT : !x || !y ? XE_ARGUMENT : (*x = c->field[0], *y = c->field[1], XE_OK); \
    }
#define ONE(What, field)                                                                                                               \
    API int xessSet##What(void *h, float x) { context *c = context_of(h); return c ? c->field = x, XE_OK : XE_CONTEXT; }              \
    API int xessGet##What(void *h, float *x) { const context *c = context_of(h); return !c ? XE_CONTEXT : !x ? XE_ARGUMENT : (*x = c->field, XE_OK); }
PAIR(VelocityScale, mv_scale)
PAIR(JitterScale, jitter_scale)
ONE(ExposureMultiplier, exposure)
ONE(MaxResponsiveMaskValue, mask)
/* the game's picture for a finished one of `out`, by Intel's names for how sharp: 100 the fastest to 106 the full size */
API int xessGetOptimalInputResolution(void *h, const xe_2d *out, int quality, xe_2d *best, xe_2d *least, xe_2d *most)
{
    static const float less[7] = {3, 2.3f, 2, 1.7f, 1.5f, 1.3f, 1};
    if (!context_of(h))
        return XE_CONTEXT;
    if (!out || quality < 100 || quality > 106)
        return XE_ARGUMENT;
    const xe_2d in = {(uint32_t)((float)out->x / less[quality - 100] + 0.5f), (uint32_t)((float)out->y / less[quality - 100] + 0.5f)};
    if (best)
        *best = in;
    if (least)
        *least = (xe_2d){(out->x + QSSR_LEAST_SHARE - 1) / QSSR_LEAST_SHARE, (out->y + QSSR_LEAST_SHARE - 1) / QSSR_LEAST_SHARE};
    if (most)
        *most = *out;
    return XE_OK;
}
API int xessGetInputResolution(void *h, const xe_2d *out, int quality, xe_2d *in) { return xessGetOptimalInputResolution(h, out, quality, in, NULL, NULL); }
API int xessForceLegacyScaleFactors(void *h, bool on) { (void)on; return xessIsOptimalDriver(h); }
API int xessGetPipelineBuildStatus(void *h) { return xessIsOptimalDriver(h); }
API int xessSelectNetworkModel(void *h, int model) { (void)model; return xessIsOptimalDriver(h); }

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, void *reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = self;
        DisableThreadLibraryCalls(self);
    }
    return TRUE;
}
