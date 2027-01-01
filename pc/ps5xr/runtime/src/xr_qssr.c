/*
 * QSSR in every VR game (xr_qssr.h). SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * A frame goes like this: the game's pictures are copied out and the motion in them is found (the first command buffer),
 * QSSR's own commands follow on the console's queue (qssr.c, QSSR_SEND), and the compositor's commands begin with the
 * finished pictures (qsr_give) and go on as if the game had drawn them so. All three are one after the other on the GPU.
 *
 * Three frustums belong to a picture. The one a game was meant to draw with, still from frame to frame, is what the finished
 * picture shows. The one it did draw with is that one moved by less than a pixel, another way each time, which is where the
 * library gets its detail from while the head is still. And the one it says it drew with is either. Which of the last few
 * moves a picture has, if any, is measured (qsr_follows): some games read their frustum a frame early, some only once.
 */
#include "xr_qssr.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* A part of a picture's frustum: rect is left, top, width, height in its pixels, px its width and height. */
void qsr_window(float out[4], const float whole[4], const float px[2], const int32_t rect[4])
{
    for (int axis = 0; axis < 2; axis++) {
        const float lo = whole[axis * 2], all = lo + whole[axis * 2 + 1];
        const float from = (float)rect[axis] / px[axis], to = (float)(rect[axis] + rect[axis + 2]) / px[axis];
        out[axis * 2] = lo - from * all, out[axis * 2 + 1] = to * all - lo;
    }
}

/* moved: what the search found all of the picture to do since the last one, beyond the head's turn and what the shifts
 * `used` explain. guess: what each guess says they should have been. With the right one, things go on moving as they did;
 * with a wrong one they jump by most of a pixel each time. Back: the best guess, once it is clear. */
int qsr_follows(qsr_follow *f, const float moved[2], const float guess[QSR_LAGS][2], const float used[2])
{
    enum { FRAMES = 40 };
    for (int i = 0; i < QSR_LAGS; i++) {
        float off = 0;
        for (int k = 0; k < 2; k++) {
            const float left = moved[k] - (used[k] - guess[i][k]), d = left - f->last[i][k];
            f->last[i][k] = left, off += d * d;
        }
        if (f->have)
            f->sum[i] += off < 4.0f ? off : 4.0f; /* a jolt says as much against each */
    }
    f->have = 1;
    if (++f->seen < FRAMES)
        return f->lag;
    int best = f->lag;
    for (int i = 0; i < QSR_LAGS; i++)
        if (f->sum[i] < f->sum[best])
            best = i;
    if (best != f->lag && f->sum[best] < 0.6f * f->sum[f->lag])
        f->lag = best;
    memset(f->sum, 0, sizeof f->sum);
    f->seen = 0;
    return f->lag;
}

#ifdef PS5XR_QSSR
#include "qssr_ask.h"
#include "qssr_comp.h"
#include "xr_cost.h"
#include "xr_gpustart.h"
#include "xr_made.h"
#include "xr_perf.h"
#include "xr_set.h"

enum { TAKE, DEEP, FILL, SUM, SOLVE, PICK, MOVE, GIVE, STIR, REFINE, HALF, PASSES }; /* qssr.comp */
enum { B_COLOR, B_DONE, B_SEEN, B_MOTION, B_LOST, B_DEPTH, B_SUMS, B_MODEL, B_DEEP, BUFFERS };
enum { BINDS = 16, SETS = 4, TERMS = 44, KNOWN = 32, TOLD = 64, FOUND = 80, MODEL = 96 };
#define FAR 1000.0f
#define NEAR 0.1f
#define DEPTH 0.995f /* one for the whole picture, some 20 m away: the motion says all there is to say */
/* how the camera moved, a flat thing's motion: each time trusting less in what doesn't go with it; below 0: from the
 * pictures themselves, laid upon each other. The search's motions are all a little too short */
static const float k_round[] = {0, 4, 1.5f, -1.5f, -1.5f};

typedef struct { int32_t rect[4], size[4], row[4]; float shift[4]; int32_t mode[4]; float k[4]; } stage_push;
typedef struct { uint32_t in[2], out[2]; bool light; int work; } shape; /* in: the biggest the game's gets */

struct qsr_state {
    bool off, said[8];
    int trouble;            /* frames in a row that QSSR didn't draw */
    /* made once */
    VkSampler sampler;
    VkDescriptorSetLayout set_layout;
    VkPipelineLayout layout;
    VkPipeline pipe[PASSES];
    VkDescriptorPool pool;
    VkDescriptorSet sets[SETS]; /* each eye's TAKE, the work between, GIVE */
    VkCommandBuffer cb;
    VkFence fence;
    bool sent;              /* the fence is on its way */
    /* made for a size */
    bool built, layouts;    /* layouts: dense has one */
    shape now, wish;
    int wished, wait;       /* frames in a row that asked for `wish`; how many it takes */
    uint64_t handle[2];
    VkDeviceMemory mem, dense_mem;
    uint8_t *ptr;
    VkBuffer buf[BUFFERS];
    uint64_t at[BUFFERS];
    VkImage dense;
    VkImageView dense_view;
    made_state *find;
    ps5xr_swapchain done;   /* the finished pictures, an eye a layer; never handed out */
    /* the last picture */
    bool history, shown;    /* history: the next one goes on from it; shown: `done` holds it */
    uint64_t at_us;
    uint32_t id;
    ps5xr_swapchain *src[2];
    uint32_t releases[2];
    int turns;              /* frames in a row that brought one eye's picture alone */
    XrSpace space;          /* the game's own; its eyes' turns in that, and in the room */
    xpose own[2], eye[2];
    float window[2][4], used[2]; /* what the search saw it with; its shift, in the search's pixels */
    bool based;
    float base[2][4];       /* the frustum a two-view game was meant to draw with */
    int32_t corner[2][2];   /* where the sharp part was, in shares of 1/65536 of the picture */
    XrFovf fov[2];          /* the finished pictures' */
    bool part;
    qsr_follow follow;
    struct { float by[6]; int n; } stick[2]; /* what a stick moves each eye by in a second: in the game's own space, and as a turn (the
                             * shader's three numbers); a mean of so many pictures, 0: none */
    float head[2][3];       /* how far the head itself went for the last picture, in the eye's directions */
    XrTime when;            /* the last picture's; and seconds from the one before to it */
    float gone;
    float step[2], guess[QSR_LAGS][2]; /* the last two pictures' shifts, one from the other: the ones used, the guesses' */
};

/* A stick moves the player on as it did: what the pictures said of that is kept, a mean of the last few while it goes on
 * alike, and from it comes what is expected of the next picture. */
static void stick_goes(qsr_state *q, const float *model, int e, float per)
{
    float now[6], in[3];
    for (int k = 0; k < 6; k++)
        now[k] = (model[FOUND + e * 8 + k] - (k < 3 ? q->head[e][k] : 0)) / q->gone;
    memcpy(in, now, sizeof in);
    xq_rot(q->own[e].q, in, now);
    int *const n = &q->stick[e].n;
    const bool jolt = model[e * 16 + 12] > 0.5f;
    if (!*n && !jolt)
        return; /* it stands */
    float *const by = q->stick[e].by;
    const float pixels = q->gone * per * 0.5f * sqrtf(now[0] * now[0] + now[1] * now[1] + now[2] * now[2]); /* of a thing 2 m away */
    const bool turns = q->gone * hypotf(now[3], now[4]) >= 0.15f;
    if (pixels < 0.1f && !turns) {
        memset(&q->stick[e], 0, sizeof q->stick[e]);
        return;
    }
    const int most = turns ? 2 : 8; /* (who turns goes another way in each picture) */
    *n = jolt ? 1 : *n < most ? *n + 1 : most;
    for (int k = 0; k < 6; k++)
        by[k] = k > 2 && !turns ? 0 : by[k] + (now[k] - by[k]) / (float)*n;
}

/* -- the library ------------------------------------------------------------------------------------------------------------ */
static bool ask(qssr_ask *a, int op)
{
    a->size = sizeof *a, a->op = op;
    return qssr_answer(a) == 0;
}
static bool library(void)
{
    static int there; /* 1 yes, -1 no */
    if (!there) {
        qssr_ask a = {0};
        there = ask(&a, QSSR_OPEN) ? 1 : -1; /* no path: where players have it */
        XRLOG("qssr: %s", there > 0 ? a.say : a.say[0] ? a.say : "not there");
    }
    return there > 0;
}
/* A finished picture's side has steps of 8 and an end: the biggest of the same shape. */
static void finished(const float want[2], uint32_t out[2])
{
    uint32_t w[2];
    for (int i = 0; i < 2; i++)
        w[i] = ((uint32_t)(want[i] + 0.5f) + QSSR_STEP / 2) / QSSR_STEP * QSSR_STEP;
    qssr_size(w, out);
}

void qsr_size(uint32_t *w, uint32_t *h)
{
    static const float less[5] = {1, 1.5f, 1.7f, 2, 1};
    const int how = (int)set_early(VRSET_QSSR);
    if (how <= 0 || how > 4 || !library())
        return;
    uint32_t most[2];
    finished((const float[2]){(float)*w, (float)*h}, most);
    const uint32_t was[2] = {*w, *h};
    uint32_t *const side[2] = {w, h};
    for (int i = 0; i < 2; i++) {
        const uint32_t px = ((uint32_t)((float)(was[i] < most[i] ? was[i] : most[i]) / less[how]) + 4) & ~7u;
        *side[i] = px < 64 ? 64 : px;
    }
}

static float halton(uint32_t i, uint32_t b)
{
    float f = 1, r = 0;
    for (; i; i /= b)
        f /= (float)b, r += f * (float)(i % b);
    return r;
}
void qsr_shift(ps5xr_session *s, head_sample *h)
{
    if (!(s->shift_px[0] > 0) || !s->shift_many)
        return;
    const uint32_t n = s->shift_n++ % s->shift_many + 1;
    h->shift[0] = (halton(n, 2) - 0.5f) * s->shift_px[0];
    h->shift[1] = (halton(n, 3) - 0.5f) * s->shift_px[1];
}

/* -- what it needs on the GPU ------------------------------------------------------------------------------------------------- */
static VkDescriptorType bind_type(uint32_t b)
{
    return b < 6 ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : b < 8 ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
}

static bool passes(ps5xr_session *s, qsr_state *q)
{
    const vkfns *v = &s->vk;
    if (q->pool)
        return true;
    VkResult r = VK_ERROR_FEATURE_NOT_PRESENT;
    VkSamplerCreateInfo si = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.magFilter = si.minFilter = VK_FILTER_LINEAR;
    si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VkDescriptorSetLayoutBinding bind[BINDS];
    for (uint32_t i = 0; i < BINDS; i++)
        bind[i] = (VkDescriptorSetLayoutBinding){i, bind_type(i), 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL};
    VkDescriptorSetLayoutCreateInfo dl = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, BINDS, bind};
    const VkPushConstantRange push = {VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(stage_push)};
    VkPipelineLayoutCreateInfo pl = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 1, &q->set_layout, 1, &push};
    const VkDescriptorPoolSize sizes[3] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 6 * SETS}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 2 * SETS},
                                           {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 8 * SETS}};
    VkDescriptorPoolCreateInfo dp = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, NULL, 0, SETS, 3, sizes};
    VkShaderModuleCreateInfo mi = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, NULL, 0, sizeof qssr_comp_spv, qssr_comp_spv};
    VkCommandBufferAllocateInfo ca = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, NULL, s->cmd_pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
    VkFenceCreateInfo fi = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VkShaderModule module = VK_NULL_HANDLE;
    if (!v->CreateComputePipelines || !v->CmdDispatch || (r = v->CreateSampler(s->vk_device, &si, NULL, &q->sampler)) != VK_SUCCESS ||
        (r = v->CreateDescriptorSetLayout(s->vk_device, &dl, NULL, &q->set_layout)) != VK_SUCCESS ||
        (r = v->CreatePipelineLayout(s->vk_device, &pl, NULL, &q->layout)) != VK_SUCCESS ||
        (r = v->AllocateCommandBuffers(s->vk_device, &ca, &q->cb)) != VK_SUCCESS ||
        (r = v->CreateFence(s->vk_device, &fi, NULL, &q->fence)) != VK_SUCCESS ||
        (r = v->CreateShaderModule(s->vk_device, &mi, NULL, &module)) != VK_SUCCESS)
        goto out;
    for (int i = 0; i < PASSES && r == VK_SUCCESS; i++) {
        const int32_t which = i;
        const VkSpecializationMapEntry e = {0, 0, 4};
        const VkSpecializationInfo sp = {1, &e, sizeof which, &which};
        VkComputePipelineCreateInfo cp = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        cp.stage = (VkPipelineShaderStageCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_COMPUTE_BIT, module, "main", &sp};
        cp.layout = q->layout;
        r = v->CreateComputePipelines(s->vk_device, VK_NULL_HANDLE, 1, &cp, NULL, &q->pipe[i]);
    }
    v->DestroyShaderModule(s->vk_device, module, NULL);
    if (r != VK_SUCCESS || (r = v->CreateDescriptorPool(s->vk_device, &dp, NULL, &q->pool)) != VK_SUCCESS)
        goto out;
    const VkDescriptorSetLayout all[SETS] = {q->set_layout, q->set_layout, q->set_layout, q->set_layout};
    const VkDescriptorSetAllocateInfo ai = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, NULL, q->pool, SETS, all};
    r = v->AllocateDescriptorSets(s->vk_device, &ai, q->sets);
out:
    if (r != VK_SUCCESS)
        XRLOG("qssr: no passes for it here (Vulkan %d): off", r);
    return r == VK_SUCCESS;
}

static void unbuild(ps5xr_session *s, qsr_state *q)
{
    const vkfns *v = &s->vk;
    if (q->built)
        v->DeviceWaitIdle(s->vk_device);
    for (int e = 0; e < 2; e++)
        if (q->handle[e]) {
            qssr_ask a = {.handle = q->handle[e]};
            ask(&a, QSSR_FREE);
            q->handle[e] = 0;
        }
    made_end(s, q->find);
    q->find = NULL;
    for (int i = 0; i < BUFFERS; i++) {
        if (q->buf[i])
            v->DestroyBuffer(s->vk_device, q->buf[i], NULL);
        q->buf[i] = VK_NULL_HANDLE;
    }
    if (q->dense_view)
        v->DestroyImageView(s->vk_device, q->dense_view, NULL);
    if (q->done.views[0])
        v->DestroyImageView(s->vk_device, q->done.views[0], NULL);
    if (q->dense)
        v->DestroyImage(s->vk_device, q->dense, NULL);
    if (q->done.images[0])
        v->DestroyImage(s->vk_device, q->done.images[0], NULL);
    if (q->dense_mem)
        v->FreeMemory(s->vk_device, q->dense_mem, NULL);
    if (q->done.memory[0])
        v->FreeMemory(s->vk_device, q->done.memory[0], NULL);
    if (q->mem)
        v->FreeMemory(s->vk_device, q->mem, NULL);
    q->dense_view = VK_NULL_HANDLE, q->dense = VK_NULL_HANDLE, q->dense_mem = VK_NULL_HANDLE;
    memset(&q->done, 0, sizeof q->done);
    q->mem = VK_NULL_HANDLE, q->ptr = NULL;
    q->built = q->history = q->shown = q->layouts = false;
}

void qsr_free(ps5xr_session *s)
{
    qsr_state *const q = s->qsr;
    const vkfns *v = &s->vk;
    if (!q)
        return;
    unbuild(s, q);
    for (int i = 0; i < PASSES; i++)
        if (q->pipe[i])
            v->DestroyPipeline(s->vk_device, q->pipe[i], NULL);
    if (q->pool)
        v->DestroyDescriptorPool(s->vk_device, q->pool, NULL);
    if (q->layout)
        v->DestroyPipelineLayout(s->vk_device, q->layout, NULL);
    if (q->set_layout)
        v->DestroyDescriptorSetLayout(s->vk_device, q->set_layout, NULL);
    if (q->sampler)
        v->DestroySampler(s->vk_device, q->sampler, NULL);
    if (q->fence)
        v->DestroyFence(s->vk_device, q->fence, NULL);
    free(q); /* (the command buffer goes with its pool) */
    s->qsr = NULL;
    s->shift_px[0] = s->shift_px[1] = 0;
}

static VkResult picture(ps5xr_session *s, VkFormat f, uint32_t w, uint32_t h, VkImageUsageFlags more, VkImage *img, VkDeviceMemory *mem)
{
    const vkfns *v = &s->vk;
    VkImageCreateInfo ii = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = f;
    ii.extent = (VkExtent3D){w, h, 1};
    ii.mipLevels = 1;
    ii.arrayLayers = 2;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | more;
    VkMemoryRequirements mr;
    VkResult r = v->CreateImage(s->vk_device, &ii, NULL, img);
    if (r != VK_SUCCESS)
        return r;
    v->GetImageMemoryRequirements(s->vk_device, *img, &mr);
    const int32_t type = vk_memory_type(s, mr.memoryTypeBits, 0, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    const VkMemoryAllocateInfo ma = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, mr.size, (uint32_t)type};
    if (type < 0)
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    if ((r = v->AllocateMemory(s->vk_device, &ma, NULL, mem)) != VK_SUCCESS)
        return r;
    return v->BindImageMemory(s->vk_device, *img, *mem, 0);
}

static bool build(ps5xr_session *s, qsr_state *q, const shape *want)
{
    const vkfns *v = &s->vk;
    const uint32_t w = want->in[0], h = want->in[1], ow = want->out[0], oh = want->out[1];
    const uint32_t cells = ((w + 15) / 16 + 7) / 8 * (((h + 15) / 16 + 7) / 8 + 1);
    const uint64_t size[BUFFERS] = {
        [B_COLOR] = 2ull * qssr_row(QSSR_RGBA16F, w) * h, [B_DONE] = 2ull * qssr_row(QSSR_RGBA16F, ow) * oh, [B_SEEN] = 8ull * w * h,
        [B_MOTION] = 2ull * qssr_row(QSSR_RG16F, w) * h, [B_LOST] = 2ull * qssr_row(QSSR_R8, w) * h,
        [B_DEPTH] = (uint64_t)qssr_row(QSSR_R32F, w) * h, [B_SUMS] = 2ull * cells * TERMS * 4, [B_MODEL] = MODEL * 4,
        [B_DEEP] = 8ull * ((w + 15) / 16) * ((h + 15) / 16) * 14};
    uint64_t bytes = 0;
    for (int i = 0; i < BUFFERS; i++)
        q->at[i] = bytes, bytes += (size[i] + 0xFFFF) & ~0xFFFFull;
    const uint64_t shared = bytes;
    /* the finished pictures again as an image, the search's small ones (4 bytes a pixel in all, seven times) */
    bytes += 2ull * ow * oh * (want->light ? 8 : 4) + 2ull * w * h * 7;
    unbuild(s, q);
    char why[200] = "";
    uint64_t used = 0, budget = 0;
    const int known = vk_device_local_budget(&used, &budget);
    uint32_t work = (uint32_t)want->work;
    for (;; work = qssr_lighter(work)) { /* as much of the network as there is memory for */
        qssr_ask a = {.out = {ow, oh}, .in = {w, h}, .work = work};
        if (!ask(&a, QSSR_NEED)) {
            XRLOG("qssr: %s: off", a.say);
            return false;
        }
        if (output_room(bytes + 2 * a.bytes, psvr2_direct_largest_free(), known, used, budget, why, sizeof why)) {
            bytes += 2 * a.bytes;
            break;
        }
        if (!qssr_lighter(work)) {
            XRLOG("qssr: no memory for it: %s: off", why);
            return false;
        }
    }
    VkResult r = VK_SUCCESS;
    uint32_t types = ~0u;
    for (int i = 0; i < BUFFERS && r == VK_SUCCESS; i++) {
        const VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, NULL, 0, size[i], VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_SHARING_MODE_EXCLUSIVE, 0, NULL};
        VkMemoryRequirements mr = {0};
        if ((r = v->CreateBuffer(s->vk_device, &bi, NULL, &q->buf[i])) == VK_SUCCESS)
            v->GetBufferMemoryRequirements(s->vk_device, q->buf[i], &mr), types &= mr.memoryTypeBits;
    }
    /* its place is the same to the processor and to the GPU: QSSR gets it as a plain address (PS5_Mesa) */
    const int32_t type = vk_memory_type(s, types, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    const VkMemoryAllocateInfo ma = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, shared, (uint32_t)type};
    if (r == VK_SUCCESS && type < 0)
        r = VK_ERROR_OUT_OF_DEVICE_MEMORY;
    if (r == VK_SUCCESS && (r = v->AllocateMemory(s->vk_device, &ma, NULL, &q->mem)) == VK_SUCCESS)
        r = v->MapMemory(s->vk_device, q->mem, 0, VK_WHOLE_SIZE, 0, (void **)&q->ptr);
    for (int i = 0; i < BUFFERS && r == VK_SUCCESS; i++)
        r = v->BindBufferMemory(s->vk_device, q->buf[i], q->mem, q->at[i]);
    if (r == VK_SUCCESS)
        r = picture(s, VK_FORMAT_R16G16B16A16_SFLOAT, (w + 1) / 2, (h + 1) / 2, 0, &q->dense, &q->dense_mem);
    ps5xr_swapchain *const d = &q->done;
    d->magic = MAGIC_SWAPCHAIN, d->session = s, d->format = want->light ? VK_FORMAT_R16G16B16A16_SFLOAT : VK_FORMAT_R8G8B8A8_UNORM;
    d->width = ow, d->height = oh, d->layers = 2, d->faces = d->mips = d->samples = d->count = 1;
    if (r == VK_SUCCESS)
        r = picture(s, d->format, ow, oh, VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, &d->images[0], &d->memory[0]);
    if (r == VK_SUCCESS) {
        VkImageViewCreateInfo vi = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = q->dense, vi.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY, vi.format = VK_FORMAT_R16G16B16A16_SFLOAT;
        vi.subresourceRange = (VkImageSubresourceRange){VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 2};
        r = v->CreateImageView(s->vk_device, &vi, NULL, &q->dense_view);
    }
    q->built = true;
    if (r != VK_SUCCESS || !vk_sc_view(s, d, 0) || !(q->find = made_new(s, w, h))) {
        XRLOG("qssr: its pictures can't be made (Vulkan %d): off", r);
        return false;
    }
    char said[sizeof((qssr_ask *)0)->say] = "";
    for (int e = 0; e < 2; e++) {
        qssr_ask m = {.out = {ow, oh}, .in = {w, h}, .work = work};
        if (!ask(&m, QSSR_MAKE)) {
            XRLOG("qssr: %s: off", m.say);
            return false;
        }
        q->handle[e] = m.handle;
        memcpy(said, m.say, sizeof said);
    }
    float *const depth = (float *)(void *)(q->ptr + q->at[B_DEPTH]);
    for (uint64_t i = 0; i < size[B_DEPTH] / 4; i++)
        depth[i] = DEPTH;
    memset(q->ptr + q->at[B_MODEL], 0, size[B_MODEL]);
    q->now = *want;
    XRLOG("qssr: %s, up to %ux%u of the game's to %ux%u, %llu MB in all%s: %s", q->part ? "the sharp part" : "an eye", w, h, ow, oh,
          (unsigned long long)(bytes >> 20), work == (uint32_t)want->work ? "" : ", less of it than picked, as memory is short", said);
    return true;
}

/* -- a frame -------------------------------------------------------------------------------------------------------------------- */
static void bind_set(ps5xr_session *s, qsr_state *q, int set, const VkImageView in[6], VkImageLayout game, VkImageView outf,
                     VkImageView outh, VkBuffer colors, VkBuffer turn)
{
    const VkBuffer buf[8] = {colors, q->buf[B_SEEN], q->buf[B_MOTION], q->buf[B_LOST], turn, q->buf[B_SUMS], q->buf[B_MODEL], q->buf[B_DEEP]};
    VkDescriptorImageInfo ii[8];
    VkDescriptorBufferInfo bi[8];
    VkWriteDescriptorSet w[BINDS];
    memset(w, 0, sizeof w);
    for (uint32_t i = 0; i < BINDS; i++) {
        w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[i].dstSet = q->sets[set];
        w[i].dstBinding = i;
        w[i].descriptorCount = 1;
        w[i].descriptorType = bind_type(i);
        if (i < 8) {
            ii[i] = (VkDescriptorImageInfo){i < 6 ? q->sampler : VK_NULL_HANDLE, i < 6 ? in[i] : i == 6 ? outf : outh, i ? VK_IMAGE_LAYOUT_GENERAL : game};
            w[i].pImageInfo = &ii[i];
        } else {
            bi[i - 8] = (VkDescriptorBufferInfo){buf[i - 8], 0, VK_WHOLE_SIZE};
            w[i].pBufferInfo = &bi[i - 8];
        }
    }
    s->vk.UpdateDescriptorSets(s->vk_device, BINDS, w, 0, NULL);
}
static void pass(ps5xr_session *s, qsr_state *q, VkCommandBuffer cb, int what, int set, const stage_push *pc, uint32_t x, uint32_t y, uint32_t z)
{
    const vkfns *v = &s->vk;
    v->CmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, q->pipe[what]);
    v->CmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, q->layout, 0, 1, &q->sets[set], 0, NULL);
    v->CmdPushConstants(cb, q->layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof *pc, pc);
    v->CmdDispatch(cb, x, y, z);
}
static void step(ps5xr_session *s, VkCommandBuffer cb, VkPipelineStageFlags from, VkAccessFlags wrote, VkPipelineStageFlags to, VkAccessFlags reads)
{
    const VkMemoryBarrier b = {VK_STRUCTURE_TYPE_MEMORY_BARRIER, NULL, wrote, reads};
    s->vk.CmdPipelineBarrier(cb, from, to, 0, 1, &b, 0, NULL, 0, NULL);
}
#define COMPUTE VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT
#define WROTE VK_ACCESS_SHADER_WRITE_BIT
#define READS (VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT)

/* The game's own pictures after all, and what comes next starts anew. */
static bool leave(ps5xr_session *s, qsr_state *q, int which, const char *why)
{
    s->shift_px[0] = s->shift_px[1] = 0;
    q->history = q->shown = false;
    if (why && !q->said[which]) {
        q->said[which] = true;
        XRLOG("qssr: %s: the game's own picture", why);
    }
    return false;
}

typedef struct { /* one frame's numbers, both eyes */
    const XrCompositionLayerProjectionView *v;
    ps5xr_swapchain *src[2];
    int32_t rect[2][4];    /* the part it draws, in the game's pixels, from the top left corner */
    uint32_t in[2];        /* its width and height */
    float meant[2][4], drawn[2][4]; /* its frustum: as meant, as drawn */
    float shift[2];        /* the difference, in the search's pixels */
    xpose eye[2];
} frame_now;

typedef float grids[2][TURN_GRID][TURN_GRID][2];
static bool record(ps5xr_session *s, qsr_state *q, const frame_now *f, const grids *turn, bool timed)
{
    const vkfns *v = &s->vk;
    const uint32_t w = q->now.in[0], h = q->now.in[1];
    const VkCommandBuffer cb = q->cb;
    const VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, NULL, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, NULL};
    v->ResetCommandBuffer(cb, 0);
    if (v->BeginCommandBuffer(cb, &bi) != VK_SUCCESS)
        return false;
    if (timed)
        v->CmdWriteTimestamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, s->ts_pool, s->ts_slot * 3 + 1);
    const VkImage img[2] = {f->src[0]->images[f->src[0]->last_released], f->src[1]->images[f->src[1]->last_released]};
    const uint32_t layer[2] = {f->v[0].subImage.imageArrayIndex * f->src[0]->faces, f->v[1].subImage.imageArrayIndex * f->src[1]->faces};
    const int many = img[0] == img[1] && layer[0] == layer[1] ? 1 : 2;
    for (int e = 0; e < many; e++)
        vk_image_barriers(s, cb, img[e], layer[e], 1, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                          VK_ACCESS_MEMORY_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                          VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, COMPUTE);
    if (!q->layouts)
        vk_image_barriers(s, cb, q->dense, 0, 2, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, 0, WROTE, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, COMPUTE);
    q->layouts = true;
    stage_push pc = {.size = {(int32_t)f->in[0], (int32_t)f->in[1], (int32_t)q->now.out[0], (int32_t)q->now.out[1]},
                     .row = {(int32_t)qssr_row(QSSR_RGBA16F, w) / 4, (int32_t)qssr_row(QSSR_RG16F, w) / 4, (int32_t)qssr_row(QSSR_R8, w) / 4,
                             (int32_t)qssr_row(QSSR_RGBA16F, q->now.out[0]) / 4},
                     .k = {0, (float)w, (float)h, (float)h}};
    for (int e = 0; e < 2; e++) {
        const XrRect2Di *const r = &f->v[e].subImage.imageRect;
        const bool over = r->extent.height < 0; /* its rows go up from its offset (base_upright) */
        pc.rect[0] = r->offset.x + f->rect[e][0], pc.rect[1] = r->offset.y + (over ? -f->rect[e][1] : f->rect[e][1]);
        pc.rect[2] = f->rect[e][2], pc.rect[3] = over ? -f->rect[e][3] : f->rect[e][3];
        pc.mode[0] = e, pc.mode[1] = (int32_t)layer[e], pc.mode[2] = vk_decode_flag(f->src[e]->format) != 0;
        pass(s, q, cb, TAKE, e, &pc, (w + 7) / 8, (h + 7) / 8, 1);
    }
    step(s, cb, COMPUTE, WROTE, COMPUTE, READS);
    for (int e = 0; e < many; e++)
        vk_image_barriers(s, cb, img[e], layer[e], 1, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                          VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, COMPUTE, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);

    if (!q->history)
        made_lose(q->find);
    const made_job job = {.older = q->buf[B_SEEN], .newer = q->buf[B_SEEN], .older_id = q->history ? q->id : q->id + 1, .newer_id = q->id + 1, .turn = *turn, .m = 1};
    made_motion m;
    made_find(s, q->find, cb, &job, &m);
    const VkImageView in[6] = {m.older, m.half_a, m.half_b, m.slopes, m.field, q->dense_view};
    bind_set(s, q, 2, in, VK_IMAGE_LAYOUT_GENERAL, q->dense_view, m.spare, q->buf[B_COLOR], m.turn);
    bind_set(s, q, 3, in, VK_IMAGE_LAYOUT_GENERAL, q->now.light ? q->done.views[0] : q->dense_view, q->now.light ? m.spare : q->done.views[0], q->buf[B_DONE], m.turn);
    const uint32_t wide = ((((w + 1) / 2 + 1) / 2 + 3) / 4 + 7) / 8, high = ((((h + 1) / 2 + 1) / 2 + 3) / 4 + 7) / 8;
    q->id++;
    pc.rect[0] = 0, pc.rect[1] = (int32_t)(q->id & 1), pc.rect[2] = q->history;
    pass(s, q, cb, HALF, 2, &pc, ((w + 1) / 2 + 7) / 8, ((h + 1) / 2 + 7) / 8, 2);
    step(s, cb, COMPUTE, WROTE, COMPUTE, READS);
    pass(s, q, cb, DEEP, 2, &pc, wide, high, 2);
    step(s, cb, COMPUTE, WROTE, COMPUTE, READS);
    for (int i = 0; i < 5; i++) { /* (an odd number of times: qssr.comp reads the second set) */
        pc.mode[0] = 1 << i, pc.mode[1] = i & 1;
        pass(s, q, cb, FILL, 2, &pc, wide, high, 2);
        step(s, cb, COMPUTE, WROTE, COMPUTE, READS);
    }
    pc.mode[0] = (int32_t)(wide * high), pc.mode[1] = (int32_t)wide;
    int refined = 0;
    for (size_t i = 0; i < sizeof k_round / sizeof *k_round; i++) {
        pc.k[0] = fabsf(k_round[i]), pc.mode[2] = k_round[i] >= 0 ? 0 : i + 1 < sizeof k_round / sizeof *k_round ? 1 : 2;
        pass(s, q, cb, SUM, 2, &pc, wide, high, 2);
        step(s, cb, COMPUTE, WROTE, COMPUTE, READS);
        pass(s, q, cb, SOLVE, 2, &pc, 1, 1, 2);
        step(s, cb, COMPUTE, WROTE, COMPUTE, READS);
        if (pc.mode[2]) { /* the camera's move: the depth by it, and with that the move again */
            pc.rect[0] = refined++ ? 2 : 1;
            pass(s, q, cb, REFINE, 2, &pc, wide, high, 2);
            step(s, cb, COMPUTE, WROTE, COMPUTE, READS);
        }
    }
    pass(s, q, cb, STIR, 2, &pc, wide, high, 2);
    step(s, cb, COMPUTE, WROTE, COMPUTE, READS);
    pass(s, q, cb, PICK, 2, &pc, ((w + 1) / 2 + 7) / 8, ((h + 1) / 2 + 7) / 8, 2);
    step(s, cb, COMPUTE, WROTE, COMPUTE, READS);
    pc.shift[0] = pc.shift[2] = q->history ? q->used[0] - f->shift[0] : 0;
    pc.shift[1] = pc.shift[3] = q->history ? q->used[1] - f->shift[1] : 0;
    pass(s, q, cb, MOVE, 2, &pc, (f->in[0] + 7) / 8, (f->in[1] + 7) / 8, 2);
    step(s, cb, COMPUTE, WROTE, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_HOST_READ_BIT);
    return v->EndCommandBuffer(cb) == VK_SUCCESS;
}

/* Ours first, then QSSR's: what the driver has sent off by itself is before it on the queue; what it still holds isn't. */
static bool send(ps5xr_session *s, qsr_state *q)
{
    const vkfns *v = &s->vk;
    const uint64_t t0 = psvr2_now_us();
    const VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO, NULL, 0, NULL, NULL, 1, &q->cb, 0, NULL};
    v->ResetFences(s->vk_device, 1, &q->fence);
    gpustart_watch();
    const VkResult r = v->QueueSubmit(s->queue, 1, &si, q->fence);
    const bool gone = gpustart_watched();
    cost_add(FC_HAND, psvr2_now_us() - t0);
    if (r != VK_SUCCESS) {
        XRLOG("qssr: submit -> %d", r);
        return false;
    }
    q->sent = true;
    if (gone)
        return true;
    gpustart_now();
    return v->WaitForFences(s->vk_device, 1, &q->fence, VK_TRUE, 500000000ull) == VK_SUCCESS;
}

static bool upscaled(qsr_state *q, const frame_now *f, float sharpness)
{
    const uint32_t w = q->now.in[0], h = q->now.in[1], *const out = q->now.out;
    bool good = true;
    for (int e = 0; e < 2 && good; e++) {
        const uint64_t base = (uint64_t)(uintptr_t)q->ptr;
        qssr_ask a = {.handle = q->handle[e], .out = {out[0], out[1]}, .in = {f->in[0], f->in[1]}, .pre_exposure = 1, .mv_scale = {1, 1},
                      .near_z = NEAR, .far_z = FAR, .reset = !q->history};
        qssr_texture(a.t[QSSR_T_OUT], base + q->at[B_DONE] + (uint64_t)e * qssr_row(QSSR_RGBA16F, out[0]) * out[1], QSSR_RGBA16F, out[0], out[1]);
        qssr_texture(a.t[QSSR_T_COLOR], base + q->at[B_COLOR] + (uint64_t)e * qssr_row(QSSR_RGBA16F, w) * h, QSSR_RGBA16F, w, h);
        qssr_texture(a.t[QSSR_T_MOTION], base + q->at[B_MOTION] + (uint64_t)e * qssr_row(QSSR_RG16F, w) * h, QSSR_RG16F, w, h);
        qssr_texture(a.t[QSSR_T_DEPTH], base + q->at[B_DEPTH], QSSR_R32F, w, h);
        if (q->history)
            qssr_texture(a.t[QSSR_T_LOST], base + q->at[B_LOST] + (uint64_t)e * qssr_row(QSSR_R8, w) * h, QSSR_R8, w, h);
        /* where in its pixel each sample was, the other way round, in the game's own pixels */
        a.jitter[0] = -f->shift[0] * (float)f->in[0] / (float)w, a.jitter[1] = -f->shift[1] * (float)f->in[1] / (float)h;
        if (sharpness > 0)
            a.flags = QSSR_F_SHARPEN, a.sharpness = sharpness;
        if (!(good = ask(&a, QSSR_DRAW)) && q->trouble < 4)
            XRLOG("qssr: %s", a.say);
    }
    qssr_ask a = {0};
    if (!ask(&a, QSSR_SEND)) { /* (always: one eye's commands don't stay behind) */
        if (q->trouble < 4)
            XRLOG("qssr: %s", a.say);
        return false;
    }
    return good;
}

/* Where the sharp part of an eye's picture goes: after the gaze, but not with every flick of it. */
static void part_at(const ps5xr_session *s, qsr_state *q, int e, const float look[2], const float tan[4], const int32_t px[2], float share, int32_t rect[4])
{
    (void)s;
    for (int k = 0; k < 2; k++) {
        const int32_t side = (int32_t)((float)px[k] * share + 4) & ~7, most = px[k] - side;
        const float mid = k ? (tan[2] - look[1]) / (tan[2] + tan[3]) : (tan[0] + look[0]) / (tan[0] + tan[1]);
        const int32_t want = (int32_t)(mid * (float)px[k]) - side / 2;
        int32_t at = (int32_t)((int64_t)q->corner[e][k] * px[k] / 65536);
        if (!q->history || abs(want - at) > side / 8)
            at = want;
        at = at < 0 ? 0 : at > most ? most : at;
        q->corner[e][k] = (int32_t)(((int64_t)at * 65536 + px[k] - 1) / px[k]);
        rect[k] = at, rect[k + 2] = side;
    }
}

static float farthest(const float a[4], const float b[4])
{
    float m = 0;
    for (int i = 0; i < 4; i++)
        m = fmaxf(m, fabsf(a[i] - b[i]));
    return m;
}
static void moved(float out[4], const float tan[4], const float shift[2], float way)
{
    out[0] = tan[0] - way * shift[0], out[1] = tan[1] + way * shift[0];
    out[2] = tan[2] + way * shift[1], out[3] = tan[3] - way * shift[1];
}

bool qsr_stage(ps5xr_session *s, const XrFrameEndInfo *info, const XrCompositionLayerProjection *proj, bool quad, qsr_frame *out)
{
    static const VkFormat deep[2] = {VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_A2B10G10R10_UNORM_PACK32};
    const int how = (int)set_value(VRSET_QSSR);
    qsr_state *q = s->qsr;
    if (!how || (q && q->off)) {
        if (q && q->built) {
            leave(s, q, 0, NULL);
            unbuild(s, q);
        }
        return false;
    }
    if (!q && !(q = s->qsr = calloc(1, sizeof *q)))
        return false;
    if (!q->wait)
        q->wait = 8;
    const uint64_t t = psvr2_now_us();
    memset(out, 0, sizeof *out);
    if (sess_upscaler())
        return leave(s, q, 0, "the game has an upscaler of its own, which has ours in it");
    if (s->turns.mode != ET_BOTH || q->turns > 8)
        return leave(s, q, 1, "the game draws one eye after the other");
    if (!library()) {
        q->off = true;
        return leave(s, q, 2, "Sony's library isn't there");
    }
    if (q->sent && s->vk.WaitForFences(s->vk_device, 1, &q->fence, VK_TRUE, 500000000ull) != VK_SUCCESS)
        return leave(s, q, 3, "the GPU isn't through with the last picture");
    q->sent = false;

    /* the game's pictures */
    frame_now f = {.v = proj->views + (quad ? 2 : 0)};
    for (int e = 0; e < 2; e++)
        if (XR_FAILED(vk_sub_image(&f.v[e].subImage, &f.src[e])) || f.src[e]->samples != 1 ||
            !vk_sc_view(s, f.src[e], (uint32_t)f.src[e]->last_released))
            return leave(s, q, 4, "the game's picture can't be read");
    const int32_t px[2] = {f.v[0].subImage.imageRect.extent.width, abs(f.v[0].subImage.imageRect.extent.height)};
    if (px[0] != f.v[1].subImage.imageRect.extent.width || px[1] != abs(f.v[1].subImage.imageRect.extent.height) || px[0] < 64 || px[1] < 64)
        return leave(s, q, 5, "its two pictures aren't of one size");
    bool same[2];
    for (int e = 0; e < 2; e++) {
        same[e] = f.src[e] == q->src[e] && f.src[e]->releases == q->releases[e];
        q->src[e] = f.src[e], q->releases[e] = f.src[e]->releases;
    }
    q->turns = same[0] != same[1] ? q->turns + 1 : 0;
    const bool again = same[0] && same[1] && q->shown; /* the last picture once more (a game that is loading) */

    /* its frustums */
    xpose space;
    if (!sess_locate_handle(s, proj->space, info->displayTime, &space))
        return leave(s, q, 0, NULL);
    const head_sample *const h = sess_head(s, info->displayTime);
    const float shift[2] = {h->shift[0], h->shift[1]};
    if (!again) {
        memmove(q->follow.given + 1, q->follow.given, sizeof q->follow.given - sizeof *q->follow.given);
        memcpy(q->follow.given[0], shift, sizeof shift);
    }
    float whole[2][4];
    for (int e = 0; e < 2; e++) {
        float named[4], back[4], *const meant = whole[e];
        const xpose at = xp_from_xr(&f.v[e].pose);
        f.eye[e] = xp_mul(space, at);
        vk_tangents(&f.v[e].fov, named);
        if (quad)
            sess_quad_drawn(s, info->displayTime, e, f.eye[e], named); /* (with the shift, if it was given one) */
        if (!(named[0] + named[1] > 1e-3f) || !(named[2] + named[3] > 1e-3f))
            return leave(s, q, 0, NULL);
        moved(back, named, shift, -1);
        float base[4];
        if (quad)
            sess_quad_part(s, h, e, base);
        else
            memcpy(base, q->based ? q->base[e] : named, sizeof base);
        memcpy(meant, farthest(back, base) < farthest(named, base) ? back : named, sizeof base);
        const float half = 0.5f * (named[0] + named[1]) / (float)px[0];
        if (!quad && q->based && farthest(meant, q->base[e]) < half)
            memcpy(meant, q->base[e], sizeof base); /* the same as ever, to the last bit */
        memcpy(q->base[e], meant, sizeof base);
    }
    q->based = !quad;

    /* what of it, and how big it is to become: as fine as the middle of the output is */
    const int where = quad ? UP_WHOLE : (int)set_value(VRSET_UPWHERE);
    const float share = where == UP_WHOLE ? 1.0f : up_share(where, (int)set_value(VRSET_UPPART));
    if (q->part != (where != UP_WHOLE))
        q->part = where != UP_WHOLE, q->history = false;
    float look[2] = {0, 0};
    if (where == UP_EYES) {
        const gaze_state g = sess_gaze(s);
        const float on = g.follow * g.follow * (3.0f - 2.0f * g.follow);
        look[0] = g.at[0] * on, look[1] = g.at[1] * on;
    }
    /* the biggest it may still get: a game that changes its size fills its own images at its best */
    const bool beside = f.src[0] == f.src[1] && f.v[0].subImage.imageArrayIndex == f.v[1].subImage.imageArrayIndex;
    const float room[2] = {(float)f.src[0]->width / (beside ? 2.0f : 1.0f) / (float)px[0], (float)f.src[0]->height / (float)px[1]};
    float all[4];
    vk_tangents(&proj->views[0].fov, all);
    shape want = {.light = f.src[0]->format == deep[0] || f.src[0]->format == deep[1], .work = (int)qssr_work(set_value(VRSET_UPWORK))};
    float fine[2];
    for (int e = 0; e < 2; e++) {
        if (q->part)
            part_at(s, q, e, look, whole[e], px, share, f.rect[e]);
        else
            f.rect[e][2] = px[0], f.rect[e][3] = px[1];
        qsr_window(f.meant[e], whole[e], (const float[2]){(float)px[0], (float)px[1]}, f.rect[e]);
    }
    for (int k = 0; k < 2; k++) {
        const warp_axis *const w = &s->warp[0][k];
        const float gain = w->strength > 0.0f ? (float)warp_centre_gain(w) : 1.0f;
        f.in[k] = (uint32_t)f.rect[0][k + 2];
        fine[k] = (float)(k ? s->eye_h : s->eye_w) * gain * (f.meant[0][k * 2] + f.meant[0][k * 2 + 1]) / (all[k * 2] + all[k * 2 + 1]);
        /* (a game that changes its size from picture to picture keeps the finished one's) */
        const uint32_t grown = room[k] > 1.0f && room[k] < 1.5f ? (uint32_t)((float)f.in[k] * room[k] + 0.5f) & ~1u : f.in[k], has = q->built ? q->now.in[k] : grown;
        /* (QSSR itself takes no picture below a fifth of the finished one) */
        const uint32_t most = has > f.in[k] && fminf(fine[k], 3.0f * (float)has) + 2 * QSSR_STEP < 5.0f * (float)f.in[k] ? has : f.in[k];
        want.in[k] = grown > most ? grown : most;
        fine[k] = fmaxf(fminf(fine[k], 3.0f * (float)most), (float)f.in[k]);
    }
    finished(fine, want.out);
    if (q->built && abs((int)want.out[0] - (int)q->now.out[0]) <= QSSR_STEP && abs((int)want.out[1] - (int)q->now.out[1]) <= QSSR_STEP)
        memcpy(want.out, q->now.out, sizeof want.out);
    if (f.in[0] > want.out[0] || f.in[1] > want.out[1])
        return leave(s, q, 6, "the game's picture is bigger than QSSR draws");

    /* the memory for that size, once a game stays with it */
    for (int k = 0; k < 2; k++)
        want.in[k] = want.in[k] < want.out[k] ? want.in[k] : want.out[k];
    const bool fits = q->built && f.in[0] <= q->now.in[0] && f.in[1] <= q->now.in[1] && !memcmp(want.out, q->now.out, sizeof want.out) &&
                      want.light == q->now.light && want.work == q->now.work;
    if (!fits) {
        const bool on = !memcmp(want.out, q->wish.out, sizeof want.out) && want.light == q->wish.light && want.work == q->wish.work;
        for (int k = 0; k < 2 && on; k++)
            want.in[k] = q->wish.in[k] > want.in[k] ? q->wish.in[k] : want.in[k];
        q->wished = on ? q->wished + 1 : 1;
        q->wish = want;
        if (q->wished < q->wait)
            return leave(s, q, 0, NULL);
        q->wait = q->wait < 512 ? q->wait * 2 : q->wait;
        q->wished = 0;
        if (!passes(s, q) || !build(s, q, &want)) {
            unbuild(s, q);
            q->off = true;
            return leave(s, q, 0, NULL);
        }
        q->history = false;
    }
    const float find[2] = {(float)q->now.in[0], (float)q->now.in[1]};

    if (!again) {
        /* what the last picture said, now that the GPU is through with it: did things move as the shift says it was drawn? */
        float *const model = (float *)(void *)(q->ptr + q->at[B_MODEL]);
        const turn_found saw = made_saw(q->find);
        if (q->history && saw.seen > saw.cells / 50 && (float)saw.wrong > 0.4f * (float)saw.seen)
            q->history = false; /* another scene, or the player turned with the stick: what it has is worth nothing now */
        const float *const went = model + 9; /* how far aside all of it went, beyond the head's move */
        if (q->history && s->shift_px[0] > 0 && model[8] > 2.0f && fabsf(went[0]) < 6.0f && fabsf(went[1]) < 6.0f) {
            const int was = q->follow.lag;
            if (qsr_follows(&q->follow, went, (const float(*)[2])q->guess, q->step) != was)
                XRLOG("qssr: the game draws with the frustum %s", q->follow.lag == QSR_LAGS - 1 ? "it got at its start: no shifts for it"
                      : q->follow.lag ? "of a frame before" : "of its frame");
        } else {
            q->follow.have = 0;
        }
        if (!q->history || t - q->at_us > 250000)
            q->history = false, q->follow.have = 0;
        /* the frustum it was drawn with; the head's turn since the last one */
        static grids turn;
        const float none[2] = {0, 0}, *const mine = q->follow.lag < QSR_LAGS - 1 ? q->follow.given[q->follow.lag] : none;
        float per[2]; /* the search's pixels for a tangent */
        for (int k = 0; k < 2; k++)
            per[k] = find[k] / (f.meant[0][k * 2] + f.meant[0][k * 2 + 1]);
        f.shift[0] = mine[0] * per[0], f.shift[1] = -mine[1] * per[1];
        /* (in the game's own space, where it has one: that goes along when the view is centred anew) */
        const bool own = q->history && proj->space == q->space && sess_space_stands(s, proj->space);
        for (int e = 0; e < 2 && q->history && q->gone > 0; e++)
            stick_goes(q, model, e, per[0]);
        for (int e = 0; e < 2; e++) {
            moved(f.drawn[e], f.meant[e], mine, 1);
            const xpose is = own ? xp_from_xr(&f.v[e].pose) : f.eye[e], was = !q->history ? is : own ? q->own[e] : q->eye[e];
            float rot[4], at[2][TURN_GRID];
            turn_between(was.q, is.q, rot);
            for (int k = 0; k < 2; k++)
                for (int i = 0; i < TURN_GRID; i++)
                    at[k][i] = (float)i / (TURN_GRID - 1) * (f.drawn[e][k * 2] + f.drawn[e][k * 2 + 1]) - f.drawn[e][k * 2];
            const float *const lut[2] = {NULL, NULL};
            turn_grid(&turn[e][0][0][0], TURN_GRID, at, rot, q->history ? q->window[e] : f.drawn[e], lut, find[0], find[1]);
            turn_between(f.eye[!e].q, f.eye[e].q, rot);
            const xpose aside = xp_mul(xp_inv(f.eye[e]), f.eye[!e]);
            xpose before = xp_mul(xp_inv(is), was);
            /* where the stick will have taken the player, if it goes on */
            const xpose around = xp_inv(xp_from_xr(&f.v[e].pose));
            float on[6] = {0};
            const float dt = (float)(info->displayTime - q->when) * 1e-9f;
            memcpy(q->head[e], before.p, sizeof q->head[e]);
            if (!q->history)
                memset(&q->stick[e], 0, sizeof q->stick[e]);
            if (q->stick[e].n && dt > 0 && dt < 0.25f) {
                xq_rot(around.q, q->stick[e].by, on);
                for (int k = 0; k < 6; k++)
                    on[k] = (k < 3 ? on[k] : q->stick[e].by[k]) * dt;
            }
            memcpy(model + TOLD + e * 8, on, sizeof on);
            const float known[16] = {f.drawn[e][0], f.drawn[e][2], per[0], per[1], aside.p[0], aside.p[1], aside.p[2], 0, before.p[0], before.p[1], before.p[2], 0,
                                     rot[0], rot[1], rot[2], rot[3]};
            memcpy(model + KNOWN + e * 16, known, sizeof known);
        }
        const VkImageView any = q->dense_view;
        for (int e = 0; e < 2; e++) {
            const VkImageView in[6] = {vk_sc_view(s, f.src[e], (uint32_t)f.src[e]->last_released), any, any, any, any, any};
            bind_set(s, q, e, in, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, any, q->now.light ? any : q->done.views[0], q->buf[B_COLOR], q->buf[B_MODEL]);
        }
        out->timed = s->ts_pool && s->ts_begun;
        if (!record(s, q, &f, (const grids *)&turn, out->timed) || !send(s, q) || !upscaled(q, &f, 0)) {
            if (++q->trouble > 8) {
                q->off = true;
                XRLOG("qssr: it didn't draw %d pictures in a row: off", q->trouble);
            }
            const bool on = out->timed && q->sent;
            leave(s, q, 0, NULL);
            out->timed = on;
            return false;
        }
        q->trouble = 0;
        /* for the next one */
        for (int k = 0; k < 2; k++) {
            const float sign = k ? -per[k] : per[k];
            q->step[k] = q->history ? f.shift[k] - q->used[k] : 0;
            for (int i = 0; i < QSR_LAGS; i++) {
                const float now = i < QSR_LAGS - 1 ? q->follow.given[i][k] * sign : 0, was = i < QSR_LAGS - 1 ? q->follow.given[i + 1][k] * sign : 0;
                q->guess[i][k] = now - was;
            }
            q->used[k] = f.shift[k];
        }
        for (int e = 0; e < 2; e++) {
            q->eye[e] = f.eye[e], q->own[e] = xp_from_xr(&f.v[e].pose);
            memcpy(q->window[e], f.drawn[e], sizeof q->window[e]);
            const float *const w = f.meant[e];
            q->fov[e] = (XrFovf){-atanf(w[0]), atanf(w[1]), atanf(w[2]), -atanf(w[3])};
        }
        q->space = proj->space;
        q->gone = q->history ? (float)(info->displayTime - q->when) * 1e-9f : 0, q->when = info->displayTime;
        q->history = q->shown = true;
        q->at_us = t;
        out->drawn = true;
        /* the next pictures: moved, unless this game's don't follow, or are only finished in part (the rest would tremble) */
        const bool shifts = !q->part && q->follow.lag < QSR_LAGS - 1 && q->id > 30;
        const float more = (float)q->now.out[0] / (float)f.in[0];
        s->shift_many = (uint32_t)(8.0f * more * more + 0.5f);
        s->shift_px[1] = shifts ? (f.meant[0][2] + f.meant[0][3]) / (float)f.in[1] : 0;
        s->shift_px[0] = shifts ? (f.meant[0][0] + f.meant[0][1]) / (float)f.in[0] : 0;
    }

    out->layer = *proj;
    out->layer.views = out->views;
    memcpy(out->views, proj->views, (quad ? 4 : 2) * sizeof *out->views);
    out->part = q->part;
    for (int e = 0; e < 2; e++) {
        XrCompositionLayerProjectionView *const v = &out->views[quad || q->part ? 2 + e : e];
        *v = f.v[e];
        v->fov = q->fov[e];
        v->subImage.swapchain = (XrSwapchain)&q->done;
        v->subImage.imageArrayIndex = (uint32_t)e;
        v->subImage.imageRect = (XrRect2Di){{0, 0}, {(int32_t)q->now.out[0], (int32_t)q->now.out[1]}};
    }
    return true;
}

void qsr_give(ps5xr_session *s, VkCommandBuffer cb)
{
    qsr_state *const q = s->qsr;
    const VkImage img = q->done.images[0];
    const uint32_t *const out = q->now.out;
    const stage_push pc = {.size = {0, 0, (int32_t)out[0], (int32_t)out[1]}, .row = {0, 0, 0, (int32_t)qssr_row(QSSR_RGBA16F, out[0]) / 4},
                           .mode = {0, 0, q->now.light, 0}, .k = {0, 1, 1, 1}};
    step(s, cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_MEMORY_WRITE_BIT, COMPUTE, READS); /* (QSSR's own were waited for in its commands) */
    vk_image_barriers(s, cb, img, 0, 2, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, 0, WROTE, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, COMPUTE);
    pass(s, q, cb, GIVE, 3, &pc, (out[0] + 7) / 8, (out[1] + 7) / 8, 2);
    vk_image_barriers(s, cb, img, 0, 2, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, WROTE, VK_ACCESS_MEMORY_READ_BIT, COMPUTE,
                      VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
}
#else /* a build without the library's half */
void qsr_size(uint32_t *w, uint32_t *h) { (void)w, (void)h; }
void qsr_shift(ps5xr_session *s, head_sample *h) { (void)s, (void)h; }
bool qsr_stage(ps5xr_session *s, const XrFrameEndInfo *info, const XrCompositionLayerProjection *proj, bool quad, qsr_frame *out)
{
    (void)s, (void)info, (void)proj, (void)quad, (void)out;
    return false;
}
void qsr_give(ps5xr_session *s, VkCommandBuffer cb) { (void)s, (void)cb; }
void qsr_free(ps5xr_session *s) { (void)s; }
#endif
