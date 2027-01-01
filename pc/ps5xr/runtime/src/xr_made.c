/*
 * The passes behind a made picture (xr_made.h, shaders/made.comp): pipelines, the small pictures they work on, and
 * their order. Nothing here knows about frames or time.
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 */
#include "xr_made.h"

#include <stdlib.h>
#include <string.h>

#include "made_comp.h"

enum { HALF, TURN, SHRINK, MATCH, CALM, PICK, DRAW, PASSES }; /* made.comp */
#define LEVELS 5  /* quarter size and down */
#define BINDS 14
#define SETS 40   /* passes of one job: 2 x (1 + LEVELS) + 2 + LEVELS + 2 x MADE_MAX at most */

typedef struct { VkImage img; VkDeviceMemory mem; VkImageView all, one[LEVELS]; uint32_t w, h, mips; } pict;
typedef struct { int32_t size[4]; float k[4]; } made_push;

struct made_state {
    bool ready, fresh; /* fresh: the pictures' layouts are still undefined */
    uint32_t w, h;     /* an eye's picture */
    VkDescriptorSetLayout set_layout;
    VkPipelineLayout layout;
    VkPipeline pipe[PASSES];
    VkDescriptorPool pool;
    VkDescriptorSet sets[SETS];
    int used;
    VkSampler sampler;
    pict half[3], pyr[3]; /* the last two pictures by turns, and the older as the newer view sees it */
    pict field, calm, dense;
    uint32_t id[2];       /* which picture is in half[], pyr[]; 0 none */
    VkBuffer turn, found;
    VkDeviceMemory turn_mem, found_mem;
    void *turn_ptr, *found_ptr;
};

static bool make_buffer(ps5xr_session *s, VkDeviceSize size, VkBuffer *b, VkDeviceMemory *m, void **p)
{
    const vkfns *v = &s->vk;
    VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = size;
    bi.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    if (v->CreateBuffer(s->vk_device, &bi, NULL, b) != VK_SUCCESS)
        return false;
    VkMemoryRequirements mr;
    v->GetBufferMemoryRequirements(s->vk_device, *b, &mr);
    const int32_t type = vk_memory_type(s, mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, 0);
    VkMemoryAllocateInfo ma = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, mr.size, (uint32_t)type};
    if (type < 0 || v->AllocateMemory(s->vk_device, &ma, NULL, m) != VK_SUCCESS ||
        v->BindBufferMemory(s->vk_device, *b, *m, 0) != VK_SUCCESS || v->MapMemory(s->vk_device, *m, 0, VK_WHOLE_SIZE, 0, p) != VK_SUCCESS)
        return false;
    memset(*p, 0, (size_t)size);
    return true;
}

static VkResult make_pict(ps5xr_session *s, pict *p, VkFormat f, uint32_t w, uint32_t h, uint32_t mips, uint64_t *bytes)
{
    const vkfns *v = &s->vk;
    VkImageCreateInfo ii = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = f;
    ii.extent = (VkExtent3D){w, h, 1};
    ii.mipLevels = mips;
    ii.arrayLayers = 2;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    VkResult r = v->CreateImage(s->vk_device, &ii, NULL, &p->img);
    if (r != VK_SUCCESS)
        return r;
    VkMemoryRequirements mr;
    v->GetImageMemoryRequirements(s->vk_device, p->img, &mr);
    const int32_t type = vk_memory_type(s, mr.memoryTypeBits, 0, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    VkMemoryAllocateInfo ma = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, mr.size, (uint32_t)type};
    if (type < 0)
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    if ((r = v->AllocateMemory(s->vk_device, &ma, NULL, &p->mem)) != VK_SUCCESS ||
        (r = v->BindImageMemory(s->vk_device, p->img, p->mem, 0)) != VK_SUCCESS)
        return r;
    *bytes += mr.size;
    VkImageViewCreateInfo vi = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = p->img;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    vi.format = f;
    vi.subresourceRange = (VkImageSubresourceRange){VK_IMAGE_ASPECT_COLOR_BIT, 0, mips, 0, 2};
    r = v->CreateImageView(s->vk_device, &vi, NULL, &p->all);
    for (uint32_t i = 0; i < mips && r == VK_SUCCESS; i++) {
        vi.subresourceRange.baseMipLevel = i;
        vi.subresourceRange.levelCount = 1;
        r = v->CreateImageView(s->vk_device, &vi, NULL, &p->one[i]);
    }
    p->w = w, p->h = h, p->mips = mips;
    return r;
}

static void free_pict(ps5xr_session *s, pict *p)
{
    const vkfns *v = &s->vk;
    if (p->all)
        v->DestroyImageView(s->vk_device, p->all, NULL);
    for (int i = 0; i < LEVELS; i++)
        if (p->one[i])
            v->DestroyImageView(s->vk_device, p->one[i], NULL);
    if (p->img)
        v->DestroyImage(s->vk_device, p->img, NULL);
    if (p->mem)
        v->FreeMemory(s->vk_device, p->mem, NULL);
}

void made_end(ps5xr_session *s, made_state *m)
{
    const vkfns *v = &s->vk;
    if (!m)
        return;
    for (int i = 0; i < 3; i++)
        free_pict(s, &m->half[i]), free_pict(s, &m->pyr[i]);
    free_pict(s, &m->field), free_pict(s, &m->calm), free_pict(s, &m->dense);
    const VkBuffer b[2] = {m->turn, m->found};
    const VkDeviceMemory mem[2] = {m->turn_mem, m->found_mem};
    for (int i = 0; i < 2; i++) {
        if (b[i])
            v->DestroyBuffer(s->vk_device, b[i], NULL);
        if (mem[i])
            v->FreeMemory(s->vk_device, mem[i], NULL);
    }
    for (int i = 0; i < PASSES; i++)
        if (m->pipe[i])
            v->DestroyPipeline(s->vk_device, m->pipe[i], NULL);
    if (m->pool)
        v->DestroyDescriptorPool(s->vk_device, m->pool, NULL);
    if (m->layout)
        v->DestroyPipelineLayout(s->vk_device, m->layout, NULL);
    if (m->set_layout)
        v->DestroyDescriptorSetLayout(s->vk_device, m->set_layout, NULL);
    if (m->sampler)
        v->DestroySampler(s->vk_device, m->sampler, NULL);
    free(m);
}

void made_free(ps5xr_session *s)
{
    made_end(s, s->made);
    s->made = NULL;
}

static VkDescriptorType bind_type(uint32_t b)
{
    return b < 6 || b == 13 ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : b < 8 ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
}

/* draws: pictures are made too, not only the motion found */
static made_state *make_state(ps5xr_session *s, uint32_t w, uint32_t h, bool tenbit, bool draws)
{
    made_state *m = calloc(1, sizeof *m);
    const vkfns *v = &s->vk;
    if (!m || !v->CreateComputePipelines || !v->CmdDispatch) {
        free(m);
        return NULL;
    }
    m->w = w, m->h = h;
    VkSamplerCreateInfo si = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.magFilter = si.minFilter = VK_FILTER_LINEAR;
    si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.maxLod = LEVELS;
    VkDescriptorSetLayoutBinding bind[BINDS];
    memset(bind, 0, sizeof bind);
    for (uint32_t i = 0; i < BINDS; i++)
        bind[i] = (VkDescriptorSetLayoutBinding){i, bind_type(i), 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL};
    VkDescriptorSetLayoutCreateInfo dl = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dl.bindingCount = BINDS;
    dl.pBindings = bind;
    const VkPushConstantRange push = {VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(made_push)};
    VkPipelineLayoutCreateInfo pl = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.setLayoutCount = 1;
    pl.pSetLayouts = &m->set_layout;
    pl.pushConstantRangeCount = 1;
    pl.pPushConstantRanges = &push;
    const VkDescriptorPoolSize sizes[3] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 7 * SETS}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 2 * SETS},
                                           {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 5 * SETS}};
    VkDescriptorPoolCreateInfo dp = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dp.maxSets = SETS;
    dp.poolSizeCount = 3;
    dp.pPoolSizes = sizes;
    VkShaderModuleCreateInfo mi = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    mi.codeSize = sizeof made_comp_spv;
    mi.pCode = made_comp_spv;
    VkShaderModule module = VK_NULL_HANDLE;
    const char *what = "pipeline";
    uint64_t bytes = 0;
    VkResult r;
    if ((r = v->CreateSampler(s->vk_device, &si, NULL, &m->sampler)) != VK_SUCCESS ||
        (r = v->CreateDescriptorSetLayout(s->vk_device, &dl, NULL, &m->set_layout)) != VK_SUCCESS ||
        (r = v->CreatePipelineLayout(s->vk_device, &pl, NULL, &m->layout)) != VK_SUCCESS ||
        (r = v->CreateDescriptorPool(s->vk_device, &dp, NULL, &m->pool)) != VK_SUCCESS ||
        (r = v->CreateShaderModule(s->vk_device, &mi, NULL, &module)) != VK_SUCCESS)
        goto fail;
    for (int i = 0; i < (draws ? PASSES : PICK) && r == VK_SUCCESS; i++) {
        const int32_t spec[2] = {i, tenbit};
        const VkSpecializationMapEntry e[2] = {{0, 0, 4}, {1, 4, 4}};
        const VkSpecializationInfo sp = {2, e, sizeof spec, spec};
        VkComputePipelineCreateInfo cp = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        cp.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        cp.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        cp.stage.module = module;
        cp.stage.pName = "main";
        cp.stage.pSpecializationInfo = &sp;
        cp.layout = m->layout;
        r = v->CreateComputePipelines(s->vk_device, VK_NULL_HANDLE, 1, &cp, NULL, &m->pipe[i]);
    }
    v->DestroyShaderModule(s->vk_device, module, NULL);
    VkDescriptorSetLayout all[SETS];
    for (int i = 0; i < SETS; i++)
        all[i] = m->set_layout;
    VkDescriptorSetAllocateInfo ai = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool = m->pool;
    ai.descriptorSetCount = SETS;
    ai.pSetLayouts = all;
    if (r != VK_SUCCESS || (r = v->AllocateDescriptorSets(s->vk_device, &ai, m->sets)) != VK_SUCCESS)
        goto fail;
    what = "memory";
    const uint32_t hw = (w + 1) / 2, hh = (h + 1) / 2, qw = (hw + 1) / 2, qh = (hh + 1) / 2;
    for (int i = 0; i < 3; i++)
        if ((r = make_pict(s, &m->half[i], VK_FORMAT_R8G8B8A8_UNORM, hw, hh, 1, &bytes)) != VK_SUCCESS ||
            (r = make_pict(s, &m->pyr[i], VK_FORMAT_R16G16B16A16_SFLOAT, qw, qh, LEVELS, &bytes)) != VK_SUCCESS)
            goto fail;
    if ((r = make_pict(s, &m->field, VK_FORMAT_R16G16B16A16_SFLOAT, (qw + 3) / 4, (qh + 3) / 4, LEVELS, &bytes)) != VK_SUCCESS ||
        (r = make_pict(s, &m->calm, VK_FORMAT_R16G16B16A16_SFLOAT, (qw + 3) / 4, (qh + 3) / 4, 1, &bytes)) != VK_SUCCESS ||
        (r = make_pict(s, &m->dense, VK_FORMAT_R16G16B16A16_SFLOAT, draws ? hw : 1, draws ? hh : 1, 1, &bytes)) != VK_SUCCESS)
        goto fail;
    if (!make_buffer(s, sizeof(float) * 4 * TURN_GRID * TURN_GRID * 2, &m->turn, &m->turn_mem, &m->turn_ptr) ||
        !make_buffer(s, 256, &m->found, &m->found_mem, &m->found_ptr)) {
        r = VK_ERROR_OUT_OF_HOST_MEMORY;
        goto fail;
    }
    m->fresh = m->ready = true;
    XRLOG("%s: ready at %ux%u an eye, %lu MB", draws ? "made pictures" : "motion search", w, h, (unsigned long)(bytes >> 20));
    return m;
fail:
    XRLOG("%s: no %s (Vulkan %d): off", draws ? "made pictures" : "motion search", what, r);
    made_end(s, m);
    return NULL;
}

bool made_ready(ps5xr_session *s)
{
    if (!s->made && !(s->made = make_state(s, s->eye_w, s->eye_h, s->tenbit, true)))
        s->made = calloc(1, sizeof *s->made); /* not tried again this session */
    return s->made && s->made->ready;
}

made_state *made_new(ps5xr_session *s, uint32_t w, uint32_t h) { return make_state(s, w, h, false, false); }

void made_lose(made_state *m) { m->id[0] = m->id[1] = 0; }

void made_forget(ps5xr_session *s)
{
    if (s->made)
        made_lose(s->made);
}

/* One pass. in: the sampled pictures' views for bindings 0 to 5; outf, outh: the one it writes; w, h: its threads. */
static void pass(ps5xr_session *s, made_state *m, VkCommandBuffer cb, int what, const VkImageView in[6], VkImageView outf,
                 VkImageView outh, const VkBuffer buf[3], uint32_t w, uint32_t h, const made_push *pc)
{
    const vkfns *v = &s->vk;
    VkDescriptorSet set = m->sets[m->used++ % SETS];
    VkDescriptorImageInfo ii[9];
    VkDescriptorBufferInfo bi[5];
    VkWriteDescriptorSet wr[BINDS];
    memset(wr, 0, sizeof wr);
    for (uint32_t i = 0; i < BINDS; i++) {
        wr[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        wr[i].dstSet = set;
        wr[i].dstBinding = i;
        wr[i].descriptorCount = 1;
        wr[i].descriptorType = bind_type(i);
        if (i < 8) {
            ii[i] = (VkDescriptorImageInfo){i < 6 ? m->sampler : VK_NULL_HANDLE, i < 6 ? in[i] : i == 6 ? outf : outh, VK_IMAGE_LAYOUT_GENERAL};
            wr[i].pImageInfo = &ii[i];
        } else if (i == 13) {
            ii[8] = (VkDescriptorImageInfo){m->sampler, m->calm.all, VK_IMAGE_LAYOUT_GENERAL};
            wr[i].pImageInfo = &ii[8];
        } else {
            bi[i - 8] = (VkDescriptorBufferInfo){i < 11 ? buf[i - 8] : i == 11 ? m->turn : m->found, 0, VK_WHOLE_SIZE};
            wr[i].pBufferInfo = &bi[i - 8];
        }
    }
    v->UpdateDescriptorSets(s->vk_device, BINDS, wr, 0, NULL);
    v->CmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, m->pipe[what]);
    v->CmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, m->layout, 0, 1, &set, 0, NULL);
    v->CmdPushConstants(cb, m->layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof *pc, pc);
    v->CmdDispatch(cb, (w + 7) / 8, (h + 7) / 8, 2);
}

static void sync(ps5xr_session *s, VkCommandBuffer cb) /* the next pass reads what the last ones wrote */
{
    VkMemoryBarrier b = {VK_STRUCTURE_TYPE_MEMORY_BARRIER, NULL, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT};
    s->vk.CmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &b, 0, NULL, 0, NULL);
}

static uint32_t mip(uint32_t n, uint32_t l) { return n >> l ? n >> l : 1; }

static void part_done(ps5xr_session *s, VkCommandBuffer cb, const made_job *j, uint32_t part)
{
    if (j->ts)
        s->vk.CmdWriteTimestamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, j->ts, j->ts_at + part);
}

void made_find(ps5xr_session *s, made_state *m, VkCommandBuffer cb, const made_job *j, made_motion *out)
{
    m->used = 0;
    if (m->fresh) {
        VkImageMemoryBarrier ib[9];
        pict *const all[9] = {&m->half[0], &m->half[1], &m->half[2], &m->pyr[0], &m->pyr[1], &m->pyr[2], &m->field, &m->calm, &m->dense};
        for (int i = 0; i < 9; i++) {
            ib[i] = (VkImageMemoryBarrier){VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
            ib[i].dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
            ib[i].newLayout = VK_IMAGE_LAYOUT_GENERAL;
            ib[i].srcQueueFamilyIndex = ib[i].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            ib[i].image = all[i]->img;
            ib[i].subresourceRange = (VkImageSubresourceRange){VK_IMAGE_ASPECT_COLOR_BIT, 0, all[i]->mips, 0, 2};
        }
        s->vk.CmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, NULL, 0, NULL, 9, ib);
        m->fresh = false;
    }
    made_push pc = {{(int32_t)m->w, (int32_t)m->h, 0, (j->turn != NULL) | (j->seen != NULL) << 1}, {0, j->m, 0, 0.002f}};
    const size_t set = sizeof(float) * 2 * TURN_GRID * TURN_GRID * 2;
    if (j->turn)
        memcpy(m->turn_ptr, j->turn, set);
    if (j->seen)
        memcpy((char *)m->turn_ptr + set, j->seen, set);
    memset(m->found_ptr, 0, sizeof(turn_found));
    const pict *const anyh = &m->half[0], *const anyp = &m->pyr[0];
    VkBuffer buf[3] = {j->older, j->newer, j->out[0]};
    /* the two pictures, made small; the older is usually there from the last time */
    int b = m->id[0] == j->newer_id ? 0 : m->id[1] == j->newer_id ? 1 : m->id[0] == j->older_id ? 1 : 0;
    int a = !b;
    const uint32_t ids[2] = {j->older_id, j->newer_id};
    for (int i = 0; i < 2; i++) {
        const int to = i ? b : a;
        if (m->id[to] == ids[i])
            continue;
        const VkBuffer from[3] = {buf[0], i ? j->newer : j->older, buf[2]};
        const VkImageView in[6] = {anyh->all, m->half[to].all, anyp->all, m->pyr[to].all, m->field.all, m->dense.all};
        pass(s, m, cb, HALF, in, m->field.one[0], m->half[to].one[0], from, m->half[to].w, m->half[to].h, &pc);
        sync(s, cb);
        for (int l = 1; l <= LEVELS; l++) {
            pc.size[2] = l;
            pass(s, m, cb, SHRINK, in, m->pyr[to].one[l - 1], m->half[2].one[0], buf, mip(m->pyr[to].w, (uint32_t)l - 1), mip(m->pyr[to].h, (uint32_t)l - 1), &pc);
            sync(s, cb);
        }
        m->id[to] = ids[i];
    }
    if (j->turn) { /* the older as the newer view sees it */
        const VkImageView in[6] = {m->half[a].all, m->half[2].all, anyp->all, m->pyr[2].all, m->field.all, m->dense.all};
        pass(s, m, cb, TURN, in, m->field.one[0], m->half[2].one[0], buf, m->half[2].w, m->half[2].h, &pc);
        sync(s, cb);
        for (int l = 1; l <= LEVELS; l++) {
            pc.size[2] = l;
            pass(s, m, cb, SHRINK, in, m->pyr[2].one[l - 1], m->half[b].one[0], buf, mip(m->pyr[2].w, (uint32_t)l - 1), mip(m->pyr[2].h, (uint32_t)l - 1), &pc);
            sync(s, cb);
        }
        a = 2;
    }
    part_done(s, cb, j, MADE_SMALL);
    const VkImageView in[6] = {m->half[a].all, m->half[b].all, m->pyr[a].all, m->pyr[b].all, m->field.all, m->dense.all};
    const int idle = a == 2 ? !b : 2; /* half[] nobody reads now: something has to be bound to write to */
    for (int l = LEVELS; l >= 1; l--) {
        pc.size[2] = l;
        pc.k[2] = l == LEVELS;
        pass(s, m, cb, MATCH, in, m->field.one[l - 1], m->half[idle].one[0], buf, mip(m->field.w, (uint32_t)l - 1), mip(m->field.h, (uint32_t)l - 1), &pc);
        sync(s, cb);
    }
    pass(s, m, cb, CALM, in, m->calm.one[0], m->half[idle].one[0], buf, m->calm.w, m->calm.h, &pc);
    sync(s, cb);
    part_done(s, cb, j, MADE_MOTION);
    for (int i = 0; i < j->count; i++) {
        pc.k[0] = j->t[i][0];
        memcpy(&pc.size[2], &j->t[i][1], 4);
        buf[2] = j->out[i];
        pass(s, m, cb, PICK, in, m->dense.one[0], m->half[idle].one[0], buf, m->dense.w, m->dense.h, &pc);
        sync(s, cb);
        pass(s, m, cb, DRAW, in, m->field.one[LEVELS - 1], m->half[idle].one[0], buf, m->w, m->h, &pc);
        sync(s, cb);
    }
    part_done(s, cb, j, MADE_DRAWN);
    if (out)
        *out = (made_motion){m->half[a].all, m->half[b].all, m->pyr[b].all, m->pyr[a].all, m->field.all, m->calm.all, m->half[idle].one[0], m->turn};
}

void made_record(ps5xr_session *s, VkCommandBuffer cb, const made_job *j) { made_find(s, s->made, cb, j, NULL); }

turn_found made_saw(const made_state *m)
{
    turn_found f = {0, 0, 0, 0};
    if (m && m->found_ptr)
        memcpy(&f, m->found_ptr, sizeof f);
    return f;
}

turn_found made_read(ps5xr_session *s) { return made_saw(s->made); }
