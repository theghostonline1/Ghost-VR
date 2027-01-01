/*
 * PS5XR - Vulkan: XR_KHR_vulkan_enable2 / XR_KHR_vulkan_enable, swapchains and
 * the compositor.
 *
 * The compositor copies the first projection layer's two views into one of three
 * host-visible buffers, side by side, on the app's own queue. Every other layer
 * (quads, cylinders, later projection layers) is blended on top by the layer
 * pass, a compute shader (shaders/layer.comp) that writes only the pixels the
 * layer covers, so the projection picture stays bit-exact around it. RADV on this
 * console maps direct memory at the same address for the CPU and the GPU
 * (PS5_Mesa winsys: bo->va = memory.cpu), so the mapped pointer is the address
 * Hmd2's linear T# points at. After the copy's fence, psvr2_submit hands the
 * buffer to Hmd2's reprojection with the pose it was rendered with.
 */
#include "xr_gpustart.h"
#include "xr_internal.h"
#include "xr_qssr.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "filter_comp.h" /* SPIR-V of shaders/filter.comp */
#include "layer_comp.h" /* SPIR-V of shaders/layer.comp */
#include "comfort.h"
#include "xr_buttons.h"
#include "xr_comfort.h"
#include "xr_feel.h"    /* headset rumble and the triggers */
#include "xr_frames.h"  /* a picture for every refresh */
#include "xr_made.h"
#include "xr_menu.h"    /* the settings menu in the headset */
#include "xr_perf.h"    /* the performance view */
#include "xr_set.h"     /* the game's own VR settings */
#include <stdio.h>
#include <sys/stat.h>

/* RADV, linked into the title. A hosted build (wineopenxr.prx) has no RADV
 * of its own: the host's driver comes through xrSetVulkanLoaderPS5XR. */
#ifndef PS5XR_HOSTED
extern VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vk_icdGetInstanceProcAddr(VkInstance instance, const char *name)
    __attribute__((weak));
#endif

static PFN_vkGetInstanceProcAddr gipa_of(ps5xr_instance *inst)
{
    if (inst && inst->vk_gipa)
        return inst->vk_gipa;
    if (g_host_vk_gipa)
        return g_host_vk_gipa;
#ifdef PS5XR_HOSTED
    return NULL;
#else
    return (PFN_vkGetInstanceProcAddr)vk_icdGetInstanceProcAddr;
#endif
}

/* -- graphics requirements and device creation ------------------------------------ */
static XrResult XRAPI_CALL x_GetVulkanGraphicsRequirementsKHR(XrInstance instance, XrSystemId id,
                                                              XrGraphicsRequirementsVulkanKHR *req)
{
    if (!inst_get(instance))
        return XR_ERROR_HANDLE_INVALID;
    if (id != PS5XR_SYSTEM_ID)
        return XR_ERROR_SYSTEM_INVALID;
    req->minApiVersionSupported = XR_MAKE_VERSION(1, 0, 0);
    req->maxApiVersionSupported = XR_MAKE_VERSION(1, 4, 0);
    return XR_SUCCESS;
}

static XrResult XRAPI_CALL x_CreateVulkanInstanceKHR(XrInstance instance, const XrVulkanInstanceCreateInfoKHR *info,
                                                     VkInstance *out, VkResult *vkr)
{
    ps5xr_instance *inst = inst_get(instance);
    if (!inst)
        return XR_ERROR_HANDLE_INVALID;
    if (info->systemId != PS5XR_SYSTEM_ID)
        return XR_ERROR_SYSTEM_INVALID;
    PFN_vkGetInstanceProcAddr gipa = info->pfnGetInstanceProcAddr ? info->pfnGetInstanceProcAddr : gipa_of(NULL);
    if (!gipa)
        return XR_ERROR_RUNTIME_FAILURE;
    inst->vk_gipa = gipa;
    PFN_vkCreateInstance create = (PFN_vkCreateInstance)gipa(VK_NULL_HANDLE, "vkCreateInstance");
    if (!create)
        return XR_ERROR_RUNTIME_FAILURE;
    *vkr = create(info->vulkanCreateInfo, info->vulkanAllocator, out);
    if (*vkr == VK_SUCCESS)
        inst->vk_inst = *out;
    XRLOG("vulkan: instance -> %d", *vkr);
    return XR_SUCCESS;
}

static VkPhysicalDevice first_device(PFN_vkGetInstanceProcAddr gipa, VkInstance vki)
{
    PFN_vkEnumeratePhysicalDevices en = (PFN_vkEnumeratePhysicalDevices)gipa(vki, "vkEnumeratePhysicalDevices");
    uint32_t n = 1;
    VkPhysicalDevice dev = VK_NULL_HANDLE;
    if (!en || en(vki, &n, &dev) < 0 || !n)
        return VK_NULL_HANDLE;
    return dev;
}

static XrResult XRAPI_CALL x_GetVulkanGraphicsDevice2KHR(XrInstance instance, const XrVulkanGraphicsDeviceGetInfoKHR *info,
                                                         VkPhysicalDevice *dev)
{
    ps5xr_instance *inst = inst_get(instance);
    if (!inst)
        return XR_ERROR_HANDLE_INVALID;
    PFN_vkGetInstanceProcAddr gipa = gipa_of(inst);
    inst->vk_inst = info->vulkanInstance;
    *dev = gipa ? first_device(gipa, info->vulkanInstance) : VK_NULL_HANDLE;
    return *dev ? XR_SUCCESS : XR_ERROR_RUNTIME_FAILURE;
}

static XrResult XRAPI_CALL x_GetVulkanGraphicsDeviceKHR(XrInstance instance, XrSystemId id, VkInstance vki,
                                                        VkPhysicalDevice *dev)
{
    (void)id;
    XrVulkanGraphicsDeviceGetInfoKHR info = {XR_TYPE_VULKAN_GRAPHICS_DEVICE_GET_INFO_KHR};
    info.systemId = PS5XR_SYSTEM_ID;
    info.vulkanInstance = vki;
    return x_GetVulkanGraphicsDevice2KHR(instance, &info, dev);
}

static XrResult XRAPI_CALL x_CreateVulkanDeviceKHR(XrInstance instance, const XrVulkanDeviceCreateInfoKHR *info,
                                                   VkDevice *out, VkResult *vkr)
{
    ps5xr_instance *inst = inst_get(instance);
    if (!inst)
        return XR_ERROR_HANDLE_INVALID;
    PFN_vkGetInstanceProcAddr gipa = info->pfnGetInstanceProcAddr ? info->pfnGetInstanceProcAddr : gipa_of(inst);
    /* vkCreateDevice is an instance-level command: look it up on the instance. */
    PFN_vkCreateDevice create = (PFN_vkCreateDevice)gipa(inst->vk_inst, "vkCreateDevice");
    if (!create)
        return XR_ERROR_RUNTIME_FAILURE;
    *vkr = create(info->vulkanPhysicalDevice, info->vulkanCreateInfo, info->vulkanAllocator, out);
    XRLOG("vulkan: device -> %d", *vkr);
    return XR_SUCCESS;
}

/* XR_KHR_vulkan_enable: the app creates the instance and the device itself and
 * needs nothing extra from them. */
static XrResult empty_string(uint32_t cap, uint32_t *count, char *buffer)
{
    *count = 1;
    if (!cap)
        return XR_SUCCESS;
    buffer[0] = 0;
    return XR_SUCCESS;
}

/* The TV output (xr_tv.c) on the Mac needs a headless surface and a swapchain, which a test
 * app enables from these. On the console nothing is asked for: the host instance prospero-win's
 * winevulkan makes has VK_KHR_display already, and a Windows app can't enable it. */
static XrResult ext_string(uint32_t cap, uint32_t *count, char *buffer, const char *s)
{
    const uint32_t n = (uint32_t)strlen(s) + 1;
    *count = n;
    if (!cap)
        return XR_SUCCESS;
    if (cap < n)
        return XR_ERROR_SIZE_INSUFFICIENT;
    memcpy(buffer, s, n);
    return XR_SUCCESS;
}

static int tv_wanted(void)
{
#if defined(__APPLE__)
    psvr2_info hi;
    psvr2_get_info(&hi);
    return hi.tv_output;
#else
    return 0;
#endif
}

static XrResult XRAPI_CALL x_GetVulkanInstanceExtensionsKHR(XrInstance instance, XrSystemId id, uint32_t cap,
                                                            uint32_t *count, char *buffer)
{
    (void)id;
    if (!inst_get(instance))
        return XR_ERROR_HANDLE_INVALID;
    if (tv_wanted())
        return ext_string(cap, count, buffer, "VK_KHR_surface VK_EXT_headless_surface");
    return empty_string(cap, count, buffer);
}

static XrResult XRAPI_CALL x_GetVulkanDeviceExtensionsKHR(XrInstance instance, XrSystemId id, uint32_t cap,
                                                          uint32_t *count, char *buffer)
{
    (void)id;
    if (!inst_get(instance))
        return XR_ERROR_HANDLE_INVALID;
    if (tv_wanted())
        return ext_string(cap, count, buffer, "VK_KHR_swapchain");
    return empty_string(cap, count, buffer);
}

/* -- frame timing (PLAN B6) ---------------------------------------------------------- */
/* Timestamps on the app's queue: one at xrBeginFrame (vk_frame_begin), one where the
 * compositor's command buffer starts (all the app sent for the frame is done by then) and one
 * where it ends. The first two give the app's GPU time per frame, as SteamVR measures it
 * (work submitted between WaitGetPoses and Submit); the last two the compositor's. */
static void timing_init(ps5xr_session *s)
{
    const vkfns *v = &s->vk;
    if (!v->GetPhysicalDeviceQueueFamilyProperties || !v->GetPhysicalDeviceProperties || !v->CreateQueryPool ||
        !v->DestroyQueryPool || !v->CmdResetQueryPool || !v->CmdWriteTimestamp || !v->GetQueryPoolResults)
        return;
    uint32_t n = 0;
    v->GetPhysicalDeviceQueueFamilyProperties(s->vk_phys, &n, NULL);
    VkQueueFamilyProperties qf[16];
    n = n > 16 ? 16 : n;
    v->GetPhysicalDeviceQueueFamilyProperties(s->vk_phys, &n, qf);
    VkPhysicalDeviceProperties props;
    v->GetPhysicalDeviceProperties(s->vk_phys, &props);
    const uint32_t bits = s->queue_family < n ? qf[s->queue_family].timestampValidBits : 0;
    if (!bits || props.limits.timestampPeriod <= 0) {
        XRLOG("vulkan: no GPU timestamps on this queue: frame times are the CPU's");
        return;
    }
    VkQueryPoolCreateInfo qi = {VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
    qi.queryCount = TS_SLOTS * 3;
    VkCommandBufferAllocateInfo ai = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.commandPool = s->cmd_pool;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = TS_SLOTS;
    if (v->CreateQueryPool(s->vk_device, &qi, NULL, &s->ts_pool) != VK_SUCCESS)
        return;
    if (v->AllocateCommandBuffers(s->vk_device, &ai, s->ts_cmd) != VK_SUCCESS) {
        v->DestroyQueryPool(s->vk_device, s->ts_pool, NULL);
        s->ts_pool = VK_NULL_HANDLE;
        return;
    }
    for (uint32_t i = 0; i < TS_SLOTS; i++) {
        VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        bi.flags = VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT;
        v->BeginCommandBuffer(s->ts_cmd[i], &bi);
        v->CmdResetQueryPool(s->ts_cmd[i], s->ts_pool, i * 3, 3);
        v->CmdWriteTimestamp(s->ts_cmd[i], VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, s->ts_pool, i * 3);
        v->EndCommandBuffer(s->ts_cmd[i]);
    }
    s->ts_ns = props.limits.timestampPeriod;
    s->ts_mask = bits >= 64 ? ~0ull : (1ull << bits) - 1;
    XRLOG("vulkan: GPU timestamps on (%.2f ns a tick, %u bits)", s->ts_ns, bits);
}

/* The game's Vulkan device-local heap against its budget (VK_EXT_memory_budget), for the size learner's memory
 * watch (xr_instance.c probe_watch). DXVK in the same process keeps to that budget: Ghostrunner 461 rendered its
 * menu at 3400x3468 and died at New Game on "DxvkMemoryAllocator: Memory allocation failed" (heap 1: 8243 MiB
 * allocated, budget 8192) while the console's direct memory had room, so the size was never counted. */
static struct {
    PFN_vkGetPhysicalDeviceMemoryProperties2 get;
    VkPhysicalDevice phys;
} vk_budget;

static void vk_budget_init(PFN_vkGetInstanceProcAddr gipa, VkInstance inst, VkPhysicalDevice phys)
{
    vk_budget.get = NULL;
    PFN_vkEnumerateDeviceExtensionProperties list =
        (PFN_vkEnumerateDeviceExtensionProperties)gipa(inst, "vkEnumerateDeviceExtensionProperties");
    PFN_vkGetPhysicalDeviceMemoryProperties2 get =
        (PFN_vkGetPhysicalDeviceMemoryProperties2)gipa(inst, "vkGetPhysicalDeviceMemoryProperties2");
    if (!get)
        get = (PFN_vkGetPhysicalDeviceMemoryProperties2)gipa(inst, "vkGetPhysicalDeviceMemoryProperties2KHR");
    if (!list || !get)
        return;
    uint32_t n = 0;
    if (list(phys, NULL, &n, NULL) != VK_SUCCESS || !n)
        return;
    VkExtensionProperties *e = calloc(n, sizeof *e);
    if (!e)
        return;
    int has = 0;
    if (list(phys, NULL, &n, e) == VK_SUCCESS)
        for (uint32_t i = 0; i < n && !has; i++)
            has = !strcmp(e[i].extensionName, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
    free(e);
    if (!has)
        return;
    vk_budget.phys = phys;
    vk_budget.get = get;
}

/* The fullest device-local heap: its use and budget in bytes. 0 when the device can't say. */
__attribute__((weak)) int vk_device_local_budget(uint64_t *used, uint64_t *budget) /* weak: test_mem_learn.c has its own */
{
    if (!vk_budget.get)
        return 0;
    VkPhysicalDeviceMemoryBudgetPropertiesEXT b = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
    VkPhysicalDeviceMemoryProperties2 p = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2};
    p.pNext = &b;
    vk_budget.get(vk_budget.phys, &p);
    int found = 0;
    uint64_t best_room = UINT64_MAX;
    for (uint32_t i = 0; i < p.memoryProperties.memoryHeapCount; i++) {
        if (!(p.memoryProperties.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) || !b.heapBudget[i])
            continue;
        const uint64_t room = b.heapUsage[i] < b.heapBudget[i] ? b.heapBudget[i] - b.heapUsage[i] : 0;
        if (room < best_room) {
            best_room = room;
            *used = b.heapUsage[i];
            *budget = b.heapBudget[i];
            found = 1;
        }
    }
    return found;
}

/* Every heap's use and budget as the driver says them, "0: 118 of 4096 MB, 1: 11472 of 8192 MB (device local)"
 * (the direct memory census, G-Rebels 693); "unknown" without VK_EXT_memory_budget. */
void vk_heaps_text(char *out, size_t cap)
{
    if (!cap)
        return;
    out[0] = 0;
    if (!vk_budget.get) {
        snprintf(out, cap, "unknown");
        return;
    }
    VkPhysicalDeviceMemoryBudgetPropertiesEXT b = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
    VkPhysicalDeviceMemoryProperties2 p = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2};
    p.pNext = &b;
    vk_budget.get(vk_budget.phys, &p);
    size_t at = 0;
    for (uint32_t i = 0; i < p.memoryProperties.memoryHeapCount && at < cap; i++) {
        const int n = snprintf(out + at, cap - at, "%s%u: %llu of %llu MB%s", i ? ", " : "", i,
                               (unsigned long long)(b.heapUsage[i] >> 20), (unsigned long long)(b.heapBudget[i] >> 20),
                               (p.memoryProperties.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) ? " (device local)"
                                                                                                            : "");
        if (n < 0)
            break;
        at += (size_t)n;
    }
}

void vk_frame_begin(ps5xr_session *s)
{
    if (!s->ts_pool || !s->out_started)
        return;
    const uint32_t slot = (s->ts_slot + 1) % TS_SLOTS;
    VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1;
    si.pCommandBuffers = &s->ts_cmd[slot];
    s->ts_begun = s->vk.QueueSubmit(s->queue, 1, &si, VK_NULL_HANDLE) == VK_SUCCESS;
    s->ts_slot = slot;
}

/* After the compositor's fence: the frame's GPU times. */
static void timing_read(ps5xr_session *s, uint32_t slot)
{
    uint64_t t[3];
    if (s->vk.GetQueryPoolResults(s->vk_device, s->ts_pool, slot * 3, 3, sizeof t, t, sizeof t[0],
                                  VK_QUERY_RESULT_64_BIT) != VK_SUCCESS)
        return;
    const double ms = s->ts_ns / 1e6;
    s->perf.app_gpu_ms = (float)(((t[1] - t[0]) & s->ts_mask) * ms);
    s->perf.comp_gpu_ms = (float)(((t[2] - t[1]) & s->ts_mask) * ms);
    psvr2_note_gpu((uint64_t)(s->perf.comp_gpu_ms * 1000.0f));
}

/* -- session ------------------------------------------------------------------------ */
#define LOAD_DEV(name) s->vk.name = (PFN_vk##name)s->vk.GetDeviceProcAddr(s->vk_device, "vk" #name)

XrResult vk_session_init(ps5xr_session *s, const XrGraphicsBindingVulkanKHR *b)
{
    if (!b->instance || !b->physicalDevice || !b->device)
        return XR_ERROR_GRAPHICS_DEVICE_INVALID;
    PFN_vkGetInstanceProcAddr gipa = gipa_of(s->inst);
    if (!gipa)
        return XR_ERROR_RUNTIME_FAILURE;
    s->vk_instance = b->instance;
    s->vk_phys = b->physicalDevice;
    s->vk_device = b->device;
    s->queue_family = b->queueFamilyIndex;
    s->queue_index = b->queueIndex;
    s->vk.GetDeviceProcAddr = (PFN_vkGetDeviceProcAddr)gipa(b->instance, "vkGetDeviceProcAddr");
    s->vk.GetPhysicalDeviceMemoryProperties =
        (PFN_vkGetPhysicalDeviceMemoryProperties)gipa(b->instance, "vkGetPhysicalDeviceMemoryProperties");
    s->vk.GetPhysicalDeviceFormatProperties =
        (PFN_vkGetPhysicalDeviceFormatProperties)gipa(b->instance, "vkGetPhysicalDeviceFormatProperties");
    if (!s->vk.GetDeviceProcAddr || !s->vk.GetPhysicalDeviceMemoryProperties)
        return XR_ERROR_RUNTIME_FAILURE;
    LOAD_DEV(CreateImage); LOAD_DEV(DestroyImage); LOAD_DEV(GetImageMemoryRequirements);
    LOAD_DEV(AllocateMemory); LOAD_DEV(FreeMemory); LOAD_DEV(BindImageMemory);
    LOAD_DEV(CreateBuffer); LOAD_DEV(DestroyBuffer); LOAD_DEV(GetBufferMemoryRequirements);
    LOAD_DEV(BindBufferMemory); LOAD_DEV(MapMemory);
    LOAD_DEV(CreateCommandPool); LOAD_DEV(DestroyCommandPool); LOAD_DEV(AllocateCommandBuffers);
    LOAD_DEV(BeginCommandBuffer); LOAD_DEV(EndCommandBuffer); LOAD_DEV(ResetCommandBuffer);
    LOAD_DEV(CmdPipelineBarrier); LOAD_DEV(CmdCopyImageToBuffer); LOAD_DEV(CmdCopyBufferToImage); LOAD_DEV(CmdBlitImage);
    LOAD_DEV(CmdClearColorImage); LOAD_DEV(CmdFillBuffer);
    LOAD_DEV(CreateFence); LOAD_DEV(DestroyFence); LOAD_DEV(WaitForFences); LOAD_DEV(ResetFences);
    LOAD_DEV(GetFenceStatus); LOAD_DEV(QueueSubmit); LOAD_DEV(GetDeviceQueue); LOAD_DEV(DeviceWaitIdle);
    if (!s->vk.QueueSubmit || !s->vk.CmdCopyImageToBuffer)
        return XR_ERROR_RUNTIME_FAILURE;
    /* The layer pass; without these the frame shows its first projection layer only. */
    s->vk.GetPhysicalDeviceProperties =
        (PFN_vkGetPhysicalDeviceProperties)gipa(b->instance, "vkGetPhysicalDeviceProperties");
    LOAD_DEV(CreateImageView); LOAD_DEV(DestroyImageView); LOAD_DEV(CreateSampler); LOAD_DEV(DestroySampler);
    LOAD_DEV(CreateShaderModule); LOAD_DEV(DestroyShaderModule);
    LOAD_DEV(CreateDescriptorSetLayout); LOAD_DEV(DestroyDescriptorSetLayout);
    LOAD_DEV(CreatePipelineLayout); LOAD_DEV(DestroyPipelineLayout);
    LOAD_DEV(CreateComputePipelines); LOAD_DEV(DestroyPipeline);
    LOAD_DEV(CreateDescriptorPool); LOAD_DEV(DestroyDescriptorPool);
    LOAD_DEV(AllocateDescriptorSets); LOAD_DEV(UpdateDescriptorSets);
    LOAD_DEV(CmdBindPipeline); LOAD_DEV(CmdBindDescriptorSets); LOAD_DEV(CmdPushConstants); LOAD_DEV(CmdDispatch);
    /* Frame timing; without these the frame times are the CPU's only. */
    s->vk.GetPhysicalDeviceQueueFamilyProperties = (PFN_vkGetPhysicalDeviceQueueFamilyProperties)gipa(
        b->instance, "vkGetPhysicalDeviceQueueFamilyProperties");
    LOAD_DEV(CreateQueryPool); LOAD_DEV(DestroyQueryPool); LOAD_DEV(CmdResetQueryPool); LOAD_DEV(CmdWriteTimestamp);
    LOAD_DEV(GetQueryPoolResults);
    s->vk.GetDeviceQueue(s->vk_device, s->queue_family, s->queue_index, &s->queue);
    s->vk.GetPhysicalDeviceMemoryProperties(s->vk_phys, &s->memprops);
    vk_budget_init(gipa, s->vk_instance, s->vk_phys);
    VkCommandPoolCreateInfo pi = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pi.queueFamilyIndex = s->queue_family;
    if (s->vk.CreateCommandPool(s->vk_device, &pi, NULL, &s->cmd_pool) != VK_SUCCESS)
        return XR_ERROR_RUNTIME_FAILURE;
    VkCommandBufferAllocateInfo ai = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.commandPool = s->cmd_pool;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = OUT_MAX;
    if (s->vk.AllocateCommandBuffers(s->vk_device, &ai, s->cmd) != VK_SUCCESS)
        return XR_ERROR_RUNTIME_FAILURE;
    for (int i = 0; i < OUT_MAX; i++) {
        VkFenceCreateInfo fi = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        if (s->vk.CreateFence(s->vk_device, &fi, NULL, &s->fence[i]) != VK_SUCCESS)
            return XR_ERROR_RUNTIME_FAILURE;
    }
    XRLOG("vulkan: session on queue family %u index %u, %u memory types", s->queue_family, s->queue_index,
          s->memprops.memoryTypeCount);
    timing_init(s);
    return XR_SUCCESS;
}

int32_t vk_memory_type(ps5xr_session *s, uint32_t bits, VkMemoryPropertyFlags want, VkMemoryPropertyFlags prefer)
{
    int32_t found = -1;
    for (uint32_t i = 0; i < s->memprops.memoryTypeCount; i++) {
        if (!(bits & (1u << i)))
            continue;
        VkMemoryPropertyFlags f = s->memprops.memoryTypes[i].propertyFlags;
        if ((f & want) != want)
            continue;
        if ((f & prefer) == prefer)
            return (int32_t)i;
        if (found < 0)
            found = (int32_t)i;
    }
    return found;
}

/* A one-off command buffer, waited for. */
static VkResult run_once(ps5xr_session *s, void (*record)(ps5xr_session *, VkCommandBuffer, void *), void *user)
{
    VkCommandBufferAllocateInfo ai = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.commandPool = s->cmd_pool;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;
    VkCommandBuffer cb;
    VkResult r = s->vk.AllocateCommandBuffers(s->vk_device, &ai, &cb);
    if (r != VK_SUCCESS)
        return r;
    VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    s->vk.BeginCommandBuffer(cb, &bi);
    record(s, cb, user);
    s->vk.EndCommandBuffer(cb);
    VkFenceCreateInfo fi = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VkFence fence;
    s->vk.CreateFence(s->vk_device, &fi, NULL, &fence);
    VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cb;
    r = s->vk.QueueSubmit(s->queue, 1, &si, fence);
    if (r == VK_SUCCESS)
        r = s->vk.WaitForFences(s->vk_device, 1, &fence, VK_TRUE, 2000000000ull);
    s->vk.DestroyFence(s->vk_device, fence, NULL);
    return r;
}

static void record_clear_scratch(ps5xr_session *s, VkCommandBuffer cb, void *user)
{
    (void)user;
    VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask = 0;
    b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = s->scratch;
    b.subresourceRange = (VkImageSubresourceRange){VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 2};
    s->vk.CmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0,
                             NULL, 1, &b);
}

static XrResult make_scratch(ps5xr_session *s, VkFormat format)
{
    if (s->scratch && s->scratch_format == format)
        return XR_SUCCESS;
    if (s->scratch) {
        s->vk.DeviceWaitIdle(s->vk_device);
        s->vk.DestroyImage(s->vk_device, s->scratch, NULL);
        s->vk.FreeMemory(s->vk_device, s->scratch_mem, NULL);
        s->scratch = VK_NULL_HANDLE;
    }
    VkImageCreateInfo ii = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = format;
    ii.extent = (VkExtent3D){s->eye_w, s->eye_h, 1};
    ii.mipLevels = 1;
    ii.arrayLayers = 2;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (s->vk.CreateImage(s->vk_device, &ii, NULL, &s->scratch) != VK_SUCCESS)
        return XR_ERROR_RUNTIME_FAILURE;
    VkMemoryRequirements mr;
    s->vk.GetImageMemoryRequirements(s->vk_device, s->scratch, &mr);
    VkMemoryAllocateInfo ma = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ma.allocationSize = mr.size;
    ma.memoryTypeIndex = (uint32_t)vk_memory_type(s, mr.memoryTypeBits, 0, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (s->vk.AllocateMemory(s->vk_device, &ma, NULL, &s->scratch_mem) != VK_SUCCESS ||
        s->vk.BindImageMemory(s->vk_device, s->scratch, s->scratch_mem, 0) != VK_SUCCESS)
        return XR_ERROR_RUNTIME_FAILURE;
    s->scratch_format = format;
    run_once(s, record_clear_scratch, NULL);
    XRLOG("vulkan: scratch image %ux%u x2 format %d", s->eye_w, s->eye_h, format);
    return XR_SUCCESS;
}

static bool make_layer_pass(ps5xr_session *s);
static void layer_pass_free(ps5xr_session *s);
static bool make_look(ps5xr_session *s);
static void menu_free(ps5xr_session *s);

/* One output buffer more. A TV output's are whole 64 KiB pages: the TV's own device imports them (xr_tv.c,
 * VK_EXT_external_memory_host takes whole pages: 16 KiB on the PS5 and on MoltenVK). */
static char out_refused[96]; /* the step that refused the last output buffer, and what it said */

static bool output_buffer(ps5xr_session *s, VkDeviceSize size)
{
    const int i = s->out_count;
    VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = size;
    bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    const char *step = "vkCreateBuffer";
    VkResult r = s->vk.CreateBuffer(s->vk_device, &bi, NULL, &s->out_buf[i]);
    int32_t type = -1;
    VkMemoryRequirements mr = {0};
    if (r == VK_SUCCESS) {
        s->vk.GetBufferMemoryRequirements(s->vk_device, s->out_buf[i], &mr);
        type = vk_memory_type(s, mr.memoryTypeBits,
                           VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                           VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        VkMemoryAllocateInfo ma = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ma.allocationSize = mr.size;
        ma.memoryTypeIndex = (uint32_t)type;
        if (type < 0)
            step = "no host-visible memory type", r = VK_ERROR_OUT_OF_DEVICE_MEMORY;
        else if ((r = s->vk.AllocateMemory(s->vk_device, &ma, NULL, &s->out_mem[i])) != VK_SUCCESS)
            step = "vkAllocateMemory";
        else if ((r = s->vk.BindBufferMemory(s->vk_device, s->out_buf[i], s->out_mem[i], 0)) != VK_SUCCESS)
            step = "vkBindBufferMemory";
        else if ((r = s->vk.MapMemory(s->vk_device, s->out_mem[i], 0, VK_WHOLE_SIZE, 0, &s->out_ptr[i])) != VK_SUCCESS)
            step = "vkMapMemory";
    }
    bool ok = r == VK_SUCCESS;
    if (!ok)
        snprintf(out_refused, sizeof out_refused, "%s -> %d", step, (int)r);
    if (ok && ((uintptr_t)s->out_ptr[i] & 0xff)) {
        XRLOG("vulkan: output buffer %d at %p is not 256-byte aligned", i, s->out_ptr[i]);
        snprintf(out_refused, sizeof out_refused, "not 256-byte aligned");
        ok = false;
    }
    s->out_count++;
    if (!ok)
        return false;
    memset(s->out_ptr[i], 0, (size_t)size);
    XRLOG("vulkan: output buffer %d: %ux%u at %p (memory type %d, %lu bytes)", i, s->eye_w * 2, s->eye_h,
          s->out_ptr[i], type, (unsigned long)mr.size);
    return true;
}

static void output_buffers_free(ps5xr_session *s, int keep)
{
    for (int k = keep; k < s->out_count; k++) {
        if (s->out_mem[k])
            s->vk.FreeMemory(s->vk_device, s->out_mem[k], NULL);
        if (s->out_buf[k])
            s->vk.DestroyBuffer(s->vk_device, s->out_buf[k], NULL);
        s->out_mem[k] = VK_NULL_HANDLE;
        s->out_buf[k] = VK_NULL_HANDLE;
        s->out_ptr[k] = NULL;
    }
    s->out_count = keep;
}

/* The output buffers at one size; on any failure the ones made are freed again. */
static bool output_buffers(ps5xr_session *s, bool tv)
{
    const VkDeviceSize picture = (VkDeviceSize)s->eye_w * 2 * s->eye_h * 4;
    s->out_bytes = tv ? (picture + 0xffff) & ~(VkDeviceSize)0xffff : picture;
    while (s->out_count < OUT_BUFFERS)
        if (!output_buffer(s, s->out_bytes)) {
            XRLOG("vulkan: no memory for output buffer %d at %ux%u", s->out_count - 1, s->eye_w * 2, s->eye_h);
            output_buffers_free(s, 0);
            return false;
        }
    return true;
}

/* Whether one more output buffer of `bytes` leaves the game 512 MB in both memories it takes from: direct memory's largest
 * free block, and the GPU's fullest device-local heap as Vulkan's budget says it (`known`: the driver says one; DXVK and
 * vkd3d allocate within it, and fail there first: Ghostrunner 461). Else false, and why with the numbers. Report 707
 * (RE2, Frame generation 2x) logged only "made pictures: memory for 4 output buffers of 5" and ran without them, its
 * direct memory's largest free block 3556 MB at the session's start: the line didn't say which memory was short. */
bool output_room(uint64_t bytes, uint64_t largest, int known, uint64_t used, uint64_t budget, char *why, size_t cap)
{
    const uint64_t leave = bytes + (512ull << 20);
    if (largest < leave) {
        snprintf(why, cap, "direct memory's largest free block is %llu MB, one more takes %llu MB (the buffer and 512 MB "
                 "left for the game)", (unsigned long long)(largest >> 20), (unsigned long long)(leave >> 20));
        return false;
    }
    if (known && budget < used + leave) {
        snprintf(why, cap, "the GPU's memory has %llu of its %llu MB in use, one more takes %llu MB (the buffer and 512 MB "
                 "left for the game)", (unsigned long long)(used >> 20), (unsigned long long)(budget >> 20),
                 (unsigned long long)(leave >> 20));
        return false;
    }
    return true;
}

/* The ones made pictures need on top (xr_frames.h), as far as the game is left enough: both memories it takes from.
 * Fewer than five: none, and `why` says what stopped them. */
static void output_buffers_more(ps5xr_session *s, int want, char *why, size_t cap)
{
    why[0] = 0;
    while (s->out_count < want && s->out_count < OUT_MAX) {
        uint64_t used = 0, budget = 0;
        const int known = vk_device_local_budget(&used, &budget);
        if (!output_room(s->out_bytes, psvr2_direct_largest_free(), known, used, budget, why, cap) ||
            !output_buffer(s, s->out_bytes)) {
            if (!why[0])
                snprintf(why, cap, "Vulkan refused it (%s)", out_refused);
            if (s->out_count > OUT_BUFFERS && !s->out_ptr[s->out_count - 1])
                output_buffers_free(s, s->out_count - 1);
            char heaps[160];
            vk_heaps_text(heaps, sizeof heaps);
            XRLOG("made pictures: memory for %d output buffers of %d: %s; heaps %s", s->out_count, want, why, heaps);
            break;
        }
    }
    if (s->out_count < OUT_BUFFERS + 2) /* one made picture between two needs five */
        output_buffers_free(s, OUT_BUFFERS);
}

/* What asks for the buffers on top, for the line that says it is off: back true for made pictures, false for turbo alone */
static bool made_asked(char *out, size_t cap)
{
    const int frames = (int)set_value(VRSET_FRAMES);
    if (frames == 1)
        snprintf(out, cap, "Frame generation auto");
    else if (frames > 1)
        snprintf(out, cap, "Frame generation %dx", frames);
    else if (set_value(VRSET_EYES) != 0.0f)
        snprintf(out, cap, "Eyes drawn in turns");
    else
        snprintf(out, cap, "Turbo");
    return frames > 0 || set_value(VRSET_EYES) != 0.0f;
}

XrResult vk_output_start(ps5xr_session *s)
{
    if (s->out_started)
        return XR_SUCCESS;
    set_start();
    menu_start();
    feel_start();
    comfort_start();
    buttons_start(s->inst->app_name);
    perf_start();
    psvr2_info hi;
    psvr2_get_info(&hi);
    if (hi.tv_output) {
        /* a capture encoder's stream is the TV picture: the backend sizes it by the TV's mode */
        uint32_t tw = 0, th = 0;
        if (tv_mode(s, gipa_of(s->inst), &tw, &th) == 0) {
            psvr2_tv_mode(tw, th);
            psvr2_get_info(&hi);
        }
    }
    if (!s->out_buf[0] && hi.output_w && hi.output_h) {
        /* the backend takes a fixed size (a remote headset's stream) */
        s->eye_w = hi.output_w;
        s->eye_h = hi.output_h;
        if (!output_buffers(s, hi.tv_output != 0))
            return XR_ERROR_RUNTIME_FAILURE;
        s->out_scale = (float)hi.output_w / 2000.0f;
    }
    if (!s->out_buf[0]) {
        /* this game's output scale (output_scale_for), stepping down to 1.3 and 1.0 when the game
         * leaves too little memory */
        const float want = output_scale_for(s->inst->app_name), steps[3] = {want, 1.3f, 1.0f};
        bool made = false;
        for (int k = 0; k < 3 && !made; k++) {
            if (k && steps[k] >= want)
                continue;
            eye_size_at(steps[k], &s->eye_w, &s->eye_h);
            made = output_buffers(s, hi.tv_output != 0);
            if (made)
                s->out_scale = steps[k];
        }
        if (!made)
            return XR_ERROR_RUNTIME_FAILURE;
    }
    /* A picture for every refresh (xr_frames.h): a PS VR2's only, a remote headset's stream is a buffer of its own */
    const int more = frames_buffers(s);
    if (more > OUT_BUFFERS && s->out_count == OUT_BUFFERS) {
        char why[240] = "", asked[40];
        if (hi.tv_output || hi.output_w)
            snprintf(why, sizeof why, "%s", hi.tv_output ? "the picture goes to the TV's capture, which takes none"
                                                         : "a remote headset's stream takes none");
        else {
            layer_pass_free(s); /* a session begun again: its descriptors are for the buffers there were */
            output_buffers_more(s, more, why, sizeof why);
        }
        /* nobody was told they were off (707: "fg 2x doing nothing"): the log says why, the performance view "off" */
        if (s->out_count == OUT_BUFFERS) {
            const bool made = made_asked(asked, sizeof asked);
            XRLOG("%s off: %s asks for %d output buffers of %ux%u (%llu MB each), %s; the game plays without them",
                  made ? "made pictures" : "turbo", asked, more, s->eye_w * 2, s->eye_h,
                  (unsigned long long)(s->out_bytes >> 20), why[0] ? why : "none made");
            if (made)
                perf_made_off(hi.tv_output || hi.output_w ? "off" : "off: memory");
        }
    }
    /* The output warp (warp.h): Hmd2 gets its tables with the buffers, and every frame is
     * then drawn by the layer pass, so the pass has to exist before the warp is promised. */
    psvr2_info info;
    psvr2_get_info(&info);
    const int bands = info.fovea_n[0][0] > 1 || info.fovea_n[0][1] > 1; /* one band each = rectilinear */
    const float strength = bands ? 1.0f : warp_strength();
    for (int e = 0; e < 2; e++) {
        warp_eye(info.fov, e, strength, s->warp[e]);
        for (int axis = 0; bands && axis < 2; axis++) {
            warp_axis *a = &s->warp[e][axis];
            a->nband = info.fovea_n[e][axis] <= WARP_BANDS ? info.fovea_n[e][axis] : 0;
            memcpy(a->band, info.fovea[e][axis], sizeof a->band);
        }
    }
    s->grid_deg = cfg_float("pattern", 0.0f) != 0.0f ? -1 : (int)cfg_float("grid", 0.0f);
    if (strength > 0.0f && !(info.fov[0] > 0.0f && make_layer_pass(s))) {
        XRLOG("compositor: output warp off (%s)", info.fov[0] > 0.0f ? "no layer pass" : "no headset field of view");
        memset(s->warp, 0, sizeof s->warp);
    }
    if (bands && s->warp[0][0].strength > 0.0f)
        XRLOG("compositor: foveated output (the headset's bands), %.2fx detail in the middle across, %.2fx down",
              warp_centre_gain(&s->warp[0][0]), warp_centre_gain(&s->warp[0][1]));
    else if (psvr2_set_warp(s->warp, s->eye_w, s->eye_h) != 0)
        memset(s->warp, 0, sizeof s->warp);
    /* 10 bits a channel, when the player asked for it: the layer pass writes every frame then (a plain copy
     * would put the game's 8-bit words there). A remote headset's stream and the TV's picture take RGBA8. */
    s->tenbit = set_value(VRSET_TENBIT) != 0.0f && !hi.tv_output && !(hi.output_w && hi.output_h) &&
                make_layer_pass(s) && make_look(s);
    if (s->out_count > OUT_BUFFERS && s->mode == PSVR2_MODE_120_HALF)
        s->mode = PSVR2_MODE_120; /* every refresh gets a picture of its own now */
    const int ten = s->tenbit ? PSVR2_OUT_10BIT : 0;
    if (psvr2_output_start(s->eye_w, s->eye_h, s->out_ptr, s->out_count, s->mode | ten) != 0) {
        if (s->out_count == OUT_BUFFERS)
            return XR_ERROR_RUNTIME_FAILURE;
        XRLOG("made pictures: the headset didn't take %d buffers: off", s->out_count);
        perf_made_off("off");
        output_buffers_free(s, OUT_BUFFERS);
        if (psvr2_output_start(s->eye_w, s->eye_h, s->out_ptr, s->out_count, s->mode | ten) != 0)
            return XR_ERROR_RUNTIME_FAILURE;
    }
    if (hi.tv_output)
        tv_start(s, gipa_of(s->inst)); /* logs and stays off on failure */
    s->out_started = true;
    s->out_index = 0;
    s->in_flight = -1;
    if (s->out_count > OUT_BUFFERS)
        frames_start(s);
    return XR_SUCCESS;
}

static void filter_free(ps5xr_session *s);

void vk_session_destroy(ps5xr_session *s)
{
    vk_budget.get = NULL; /* the size watch stops asking this device */
    if (!s->vk_device || !s->vk.DeviceWaitIdle)
        return;
    frames_stop();
    s->vk.DeviceWaitIdle(s->vk_device);
    tv_stop(s);
    made_free(s);
    qsr_free(s);
    vk_swapchain_destroy_all(s);
    layer_pass_free(s);
    filter_free(s);
    menu_free(s);
    set_stop();
    feel_stop();
    perf_stop();
    for (int i = 0; i < OUT_MAX; i++) {
        if (s->out_buf[i])
            s->vk.DestroyBuffer(s->vk_device, s->out_buf[i], NULL);
        if (s->out_mem[i])
            s->vk.FreeMemory(s->vk_device, s->out_mem[i], NULL);
        if (s->fence[i])
            s->vk.DestroyFence(s->vk_device, s->fence[i], NULL);
    }
    if (s->scratch) {
        s->vk.DestroyImage(s->vk_device, s->scratch, NULL);
        s->vk.FreeMemory(s->vk_device, s->scratch_mem, NULL);
    }
    if (s->pic_buf)
        s->vk.DestroyBuffer(s->vk_device, s->pic_buf, NULL);
    if (s->pic_mem)
        s->vk.FreeMemory(s->vk_device, s->pic_mem, NULL);
    if (s->ts_pool)
        s->vk.DestroyQueryPool(s->vk_device, s->ts_pool, NULL);
    if (s->cmd_pool)
        s->vk.DestroyCommandPool(s->vk_device, s->cmd_pool, NULL);
}

/* -- swapchains ------------------------------------------------------------------ */
#include "xr_formats.h"

static bool is_depth(VkFormat f)
{
    for (size_t i = 0; i < sizeof kDepthFormats / sizeof *kDepthFormats; i++)
        if (kDepthFormats[i] == f)
            return true;
    return false;
}

static bool format_ok(ps5xr_session *s, VkFormat f)
{
    VkFormatProperties p;
    memset(&p, 0, sizeof p);
    if (s->vk.GetPhysicalDeviceFormatProperties)
        s->vk.GetPhysicalDeviceFormatProperties(s->vk_phys, f, &p);
    else
        return true;
    return is_depth(f) ? (p.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) != 0
                       : (p.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT) != 0;
}

static XrResult XRAPI_CALL x_EnumerateSwapchainFormats(XrSession session, uint32_t cap, uint32_t *count, int64_t *formats)
{
    ps5xr_session *s = sess_get(session);
    if (!s)
        return XR_ERROR_HANDLE_INVALID;
    int64_t all[16];
    uint32_t n = 0;
    for (size_t i = 0; i < sizeof kColorFormats / sizeof *kColorFormats; i++)
        if (format_ok(s, (VkFormat)kColorFormats[i]))
            all[n++] = kColorFormats[i];
    for (size_t i = 0; i < sizeof kDepthFormats / sizeof *kDepthFormats; i++)
        if (format_ok(s, (VkFormat)kDepthFormats[i]))
            all[n++] = kDepthFormats[i];
    *count = n;
    if (!cap)
        return XR_SUCCESS;
    if (cap < n)
        return XR_ERROR_SIZE_INSUFFICIENT;
    memcpy(formats, all, n * sizeof *formats);
    return XR_SUCCESS;
}

typedef struct { ps5xr_swapchain *sc; } init_layouts_t;

static void record_init_layouts(ps5xr_session *s, VkCommandBuffer cb, void *user)
{
    ps5xr_swapchain *sc = ((init_layouts_t *)user)->sc;
    const bool depth = is_depth(sc->format);
    VkImageMemoryBarrier b[MAX_SWAPCHAIN_IMAGES];
    for (uint32_t i = 0; i < sc->count; i++) {
        VkImageMemoryBarrier *x = &b[i];
        memset(x, 0, sizeof *x);
        x->sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        x->dstAccessMask = depth ? VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT : VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        x->oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        x->newLayout = depth ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        x->srcQueueFamilyIndex = x->dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        x->image = sc->images[i];
        VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT;
        if (depth) {
            aspect = VK_IMAGE_ASPECT_DEPTH_BIT;
            if (sc->format == VK_FORMAT_D24_UNORM_S8_UINT || sc->format == VK_FORMAT_D32_SFLOAT_S8_UINT)
                aspect |= VK_IMAGE_ASPECT_STENCIL_BIT;
        }
        x->subresourceRange = (VkImageSubresourceRange){aspect, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS};
    }
    s->vk.CmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0,
                             NULL, sc->count, b);
}

static XrResult XRAPI_CALL x_CreateSwapchain(XrSession session, const XrSwapchainCreateInfo *info, XrSwapchain *out)
{
    ps5xr_session *s = sess_get(session);
    if (!s)
        return XR_ERROR_HANDLE_INVALID;
    const VkFormat format = (VkFormat)info->format;
    bool known = false;
    for (size_t i = 0; i < sizeof kColorFormats / sizeof *kColorFormats; i++)
        known |= kColorFormats[i] == format;
    known |= is_depth(format);
    if (!known)
        return XR_ERROR_SWAPCHAIN_FORMAT_UNSUPPORTED;
    if (info->sampleCount > 1)
        return XR_ERROR_FEATURE_UNSUPPORTED;
    /* The GPU takes 2D images up to 16384. A game that renders both eyes side by side asks for more than one eye's
     * size across (Half-Life: Alyx through OpenComposite: 4884x2521; Batman: Arkham VR 423: 8258x4129, refused here
     * with XR_ERROR_VALIDATION_FAILURE while the limit was the 8192 apps are told). */
    if (!info->width || !info->height || info->width > PS5XR_MAX_IMAGE_SIZE ||
        info->height > PS5XR_MAX_IMAGE_SIZE || !info->arraySize ||
        (info->faceCount != 1 && info->faceCount != 6))
        return XR_ERROR_VALIDATION_FAILURE;
    ps5xr_swapchain *sc = calloc(1, sizeof *sc);
    if (!sc)
        return XR_ERROR_OUT_OF_MEMORY;
    sc->magic = MAGIC_SWAPCHAIN;
    sc->session = s;
    sc->format = format;
    sc->width = info->width;
    sc->height = info->height;
    sc->layers = info->arraySize;
    sc->faces = info->faceCount;
    sc->mips = info->mipCount ? info->mipCount : 1;
    sc->samples = info->sampleCount ? info->sampleCount : 1;
    sc->usage = info->usageFlags;
    sc->is_static = (info->createFlags & XR_SWAPCHAIN_CREATE_STATIC_IMAGE_BIT) != 0;
    sc->count = sc->is_static ? 1 : MAX_SWAPCHAIN_IMAGES;
    sc->waited = -1;
    sc->last_released = -1;
    const bool depth = is_depth(format);
    VkImageUsageFlags usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    if (info->usageFlags & XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT) usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    if (info->usageFlags & XR_SWAPCHAIN_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT) usage |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    if (info->usageFlags & XR_SWAPCHAIN_USAGE_UNORDERED_ACCESS_BIT) usage |= VK_IMAGE_USAGE_STORAGE_BIT;
    if (info->usageFlags & XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT) usage |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (info->usageFlags & XR_SWAPCHAIN_USAGE_INPUT_ATTACHMENT_BIT_KHR) usage |= VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT;
    if (depth)
        usage |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    else
        usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    for (uint32_t i = 0; i < sc->count; i++) {
        VkImageCreateInfo ii = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ii.flags = info->faceCount == 6 ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0;
        if (info->usageFlags & XR_SWAPCHAIN_USAGE_MUTABLE_FORMAT_BIT)
            ii.flags |= VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT;
        ii.imageType = VK_IMAGE_TYPE_2D;
        ii.format = format;
        ii.extent = (VkExtent3D){info->width, info->height, 1};
        ii.mipLevels = sc->mips;
        ii.arrayLayers = info->arraySize * info->faceCount;
        ii.samples = (VkSampleCountFlagBits)sc->samples;
        ii.tiling = VK_IMAGE_TILING_OPTIMAL;
        ii.usage = usage;
        ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        VkResult r = s->vk.CreateImage(s->vk_device, &ii, NULL, &sc->images[i]);
        if (r != VK_SUCCESS) {
            XRLOG("vulkan: swapchain image -> %d", r);
            goto fail;
        }
        VkMemoryRequirements mr;
        s->vk.GetImageMemoryRequirements(s->vk_device, sc->images[i], &mr);
        VkMemoryAllocateInfo ma = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ma.allocationSize = mr.size;
        int32_t type = vk_memory_type(s, mr.memoryTypeBits, 0, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (type < 0)
            goto fail;
        ma.memoryTypeIndex = (uint32_t)type;
        r = s->vk.AllocateMemory(s->vk_device, &ma, NULL, &sc->memory[i]);
        if (r == VK_SUCCESS)
            r = s->vk.BindImageMemory(s->vk_device, sc->images[i], sc->memory[i], 0);
        if (r != VK_SUCCESS) {
            /* Medal of Honor: Above and Beyond 813: "xrCreateSwapchain 5216x2660 ... -> -2" and nothing of why, while the
             * memory lines around it went from 1810 MB free to 60 */
            XRLOG("vulkan: no memory for swapchain image %u of %u (%ux%u, %llu MB) -> %d; largest free direct memory %llu MB",
                  i + 1, sc->count, info->width, info->height, (unsigned long long)(mr.size >> 20), r,
                  (unsigned long long)(psvr2_direct_largest_free() >> 20));
            goto fail;
        }
    }
    init_layouts_t u = {sc};
    run_once(s, record_init_layouts, &u);
    sc->next = s->swapchains;
    s->swapchains = sc;
    *out = (XrSwapchain)sc;
    XRLOG("swapchain %ux%u x%u layers, format %d, %u samples, %u images", sc->width, sc->height, sc->layers,
          sc->format, sc->samples, sc->count);
    return XR_SUCCESS;
fail:
    for (uint32_t i = 0; i < sc->count; i++) {
        if (sc->images[i])
            s->vk.DestroyImage(s->vk_device, sc->images[i], NULL);
        if (sc->memory[i])
            s->vk.FreeMemory(s->vk_device, sc->memory[i], NULL);
    }
    free(sc);
    return XR_ERROR_RUNTIME_FAILURE;
}

static ps5xr_swapchain *sc_get(XrSwapchain h)
{
    ps5xr_swapchain *sc = (ps5xr_swapchain *)h;
    return sc && sc->magic == MAGIC_SWAPCHAIN ? sc : NULL;
}

static void sc_free(ps5xr_session *s, ps5xr_swapchain *sc)
{
    for (uint32_t i = 0; i < sc->count; i++) {
        if (sc->views[i])
            s->vk.DestroyImageView(s->vk_device, sc->views[i], NULL);
        s->vk.DestroyImage(s->vk_device, sc->images[i], NULL);
        s->vk.FreeMemory(s->vk_device, sc->memory[i], NULL);
    }
    sc->magic = 0;
    free(sc);
}

void vk_swapchain_destroy_all(ps5xr_session *s)
{
    for (ps5xr_swapchain *sc = s->swapchains, *n; sc; sc = n) {
        n = sc->next;
        sc_free(s, sc);
    }
    s->swapchains = NULL;
}

static XrResult XRAPI_CALL x_DestroySwapchain(XrSwapchain h)
{
    ps5xr_swapchain *sc = sc_get(h);
    if (!sc)
        return XR_ERROR_HANDLE_INVALID;
    ps5xr_session *s = sc->session;
    s->vk.DeviceWaitIdle(s->vk_device);
    for (ps5xr_swapchain **p = &s->swapchains; *p; p = &(*p)->next)
        if (*p == sc) {
            *p = sc->next;
            break;
        }
    sc_free(s, sc);
    return XR_SUCCESS;
}

static XrResult XRAPI_CALL x_EnumerateSwapchainImages(XrSwapchain h, uint32_t cap, uint32_t *count,
                                                      XrSwapchainImageBaseHeader *images)
{
    ps5xr_swapchain *sc = sc_get(h);
    if (!sc)
        return XR_ERROR_HANDLE_INVALID;
    *count = sc->count;
    if (!cap)
        return XR_SUCCESS;
    if (cap < sc->count)
        return XR_ERROR_SIZE_INSUFFICIENT;
    XrSwapchainImageVulkanKHR *v = (XrSwapchainImageVulkanKHR *)images;
    for (uint32_t i = 0; i < sc->count; i++) {
        if (v[i].type != XR_TYPE_SWAPCHAIN_IMAGE_VULKAN_KHR)
            return XR_ERROR_VALIDATION_FAILURE;
        v[i].image = sc->images[i];
    }
    return XR_SUCCESS;
}

static XrResult x_AcquireSwapchainImage_body(XrSwapchain h, const XrSwapchainImageAcquireInfo *info, uint32_t *index)
{
    (void)info;
    ps5xr_swapchain *sc = sc_get(h);
    if (!sc)
        return XR_ERROR_HANDLE_INVALID;
    if (sc->acquired_count >= sc->count)
        return XR_ERROR_CALL_ORDER_INVALID;
    if (sc->is_static && sc->released_once)
        return XR_ERROR_CALL_ORDER_INVALID;
    *index = sc->next_acquire;
    sc->acquired[(sc->next_acquire) % MAX_SWAPCHAIN_IMAGES] = *index;
    sc->acquired_count++;
    sc->next_acquire = (sc->next_acquire + 1) % sc->count;
    return XR_SUCCESS;
}

static XrResult XRAPI_CALL x_AcquireSwapchainImage(XrSwapchain h, const XrSwapchainImageAcquireInfo *info, uint32_t *index)
{
    render_probe_call(PROBE_CALL_ACQUIRE, 0, 0);
    const XrResult rc = x_AcquireSwapchainImage_body(h, info, index);
    render_probe_call(PROBE_CALL_ACQUIRE, 1, rc);
    return rc;
}

static XrResult x_WaitSwapchainImage_body(XrSwapchain h, const XrSwapchainImageWaitInfo *info)
{
    (void)info;
    ps5xr_swapchain *sc = sc_get(h);
    if (!sc)
        return XR_ERROR_HANDLE_INVALID;
    if (!sc->acquired_count || sc->waited >= 0)
        return XR_ERROR_CALL_ORDER_INVALID;
    /* The oldest acquired image; its previous contents were copied out at the
     * xrEndFrame that showed it, which waited for the copy. */
    sc->waited = (int32_t)((sc->next_acquire + sc->count - sc->acquired_count) % sc->count);
    return XR_SUCCESS;
}

static XrResult XRAPI_CALL x_WaitSwapchainImage(XrSwapchain h, const XrSwapchainImageWaitInfo *info)
{
    render_probe_call(PROBE_CALL_WAIT_IMAGE, 0, 0);
    const XrResult rc = x_WaitSwapchainImage_body(h, info);
    render_probe_call(PROBE_CALL_WAIT_IMAGE, 1, rc);
    return rc;
}

static XrResult x_ReleaseSwapchainImage_body(XrSwapchain h, const XrSwapchainImageReleaseInfo *info)
{
    (void)info;
    ps5xr_swapchain *sc = sc_get(h);
    if (!sc)
        return XR_ERROR_HANDLE_INVALID;
    if (sc->waited < 0)
        return XR_ERROR_CALL_ORDER_INVALID;
    sc->last_released = sc->waited;
    sc->releases++;
    sc->released_us = psvr2_now_us();
    sc->waited = -1;
    sc->acquired_count--;
    sc->released_once = true;
    return XR_SUCCESS;
}

static XrResult XRAPI_CALL x_ReleaseSwapchainImage(XrSwapchain h, const XrSwapchainImageReleaseInfo *info)
{
    render_probe_call(PROBE_CALL_RELEASE, 0, 0);
    const XrResult rc = x_ReleaseSwapchainImage_body(h, info);
    render_probe_call(PROBE_CALL_RELEASE, 1, rc);
    return rc;
}

/* -- compositor ----------------------------------------------------------------- */
void vk_tangents(const XrFovf *f, float t[4])
{
    t[0] = tanf(-f->angleLeft);
    t[1] = tanf(f->angleRight);
    t[2] = tanf(f->angleUp);
    t[3] = tanf(-f->angleDown);
}

void vk_image_barriers(ps5xr_session *s, VkCommandBuffer cb, VkImage img, uint32_t layer, uint32_t layers,
                           VkImageLayout from, VkImageLayout to, VkAccessFlags src_access, VkAccessFlags dst_access,
                           VkPipelineStageFlags src_stage, VkPipelineStageFlags dst_stage)
{
    VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask = src_access;
    b.dstAccessMask = dst_access;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = img;
    b.subresourceRange = (VkImageSubresourceRange){VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, layer, layers};
    s->vk.CmdPipelineBarrier(cb, src_stage, dst_stage, 0, 0, NULL, 0, NULL, 1, &b);
}

static void image_barrier(ps5xr_session *s, VkCommandBuffer cb, VkImage img, uint32_t layer, VkImageLayout from,
                          VkImageLayout to, VkAccessFlags src_access, VkAccessFlags dst_access,
                          VkPipelineStageFlags src_stage, VkPipelineStageFlags dst_stage)
{
    vk_image_barriers(s, cb, img, layer, 1, from, to, src_access, dst_access, src_stage, dst_stage);
}

static bool rgba_order(VkFormat f)
{
    return f == VK_FORMAT_R8G8B8A8_SRGB || f == VK_FORMAT_R8G8B8A8_UNORM;
}

/* A layer's sub-image: its swapchain, checked as xrEndFrame must. A negative height is an image upside
 * down, as SteamVR's runtime takes it: OpenComposite passes a Unity game's flipped bounds (vMin 1, vMax 0)
 * on that way, and BONEWORKS had every frame refused. The copy and the layer pass both read it turned over. */
XrResult vk_sub_image(const XrSwapchainSubImage *si, ps5xr_swapchain **out)
{
    ps5xr_swapchain *sc = sc_get(si->swapchain);
    if (!sc)
        return XR_ERROR_HANDLE_INVALID;
    if (sc->last_released < 0 || is_depth(sc->format))
        return XR_ERROR_LAYER_INVALID;
    if (si->imageArrayIndex >= sc->layers)
        return XR_ERROR_VALIDATION_FAILURE;
    const XrRect2Di *r = &si->imageRect;
    const int32_t top = r->extent.height < 0 ? r->offset.y + r->extent.height : r->offset.y;
    if (r->offset.x < 0 || top < 0 || r->offset.x + r->extent.width > (int32_t)sc->width ||
        top + abs(r->extent.height) > (int32_t)sc->height || r->extent.width <= 0 || r->extent.height == 0)
        return XR_ERROR_SWAPCHAIN_RECT_INVALID;
    *out = sc;
    return XR_SUCCESS;
}

/* -- layer pass ------------------------------------------------------------------- */
/* Push constants of shaders/layer.comp (std430). */
typedef struct {
    uint32_t out_dim[4]; /* eye width, eye height, the eye's first texel, row pitch in texels */
    uint32_t rect[4];    /* pixels covered: x0, y0, x1, y1 */
    float tan[4];        /* output eye tangents: left, right, up, down */
    float row[3][4];     /* output eye view space -> layer space */
    float shape[4];
    float uv[4];         /* sub-image: offset, size (0..1) */
    float scale[4], bias[4];
    int32_t mode[4];     /* type, flags, array layer, grid spacing in degrees */
    float warp_x[4];     /* output warp across: atan(lo), atan(hi), lo, hi (edge tangents) */
    float warp_y[4];     /* and down */
    float warp_k[4];     /* strength, on */
} layer_pass;
_Static_assert(sizeof(layer_pass) == 224, "layer.comp push constants");

/* A pose that moves nothing (within float error of a pose times its inverse). */
static bool xp_is_identity(xpose a)
{
    return fabsf(a.q[0]) < 1e-5f && fabsf(a.q[1]) < 1e-5f && fabsf(a.q[2]) < 1e-5f && fabsf(a.p[0]) < 1e-5f &&
           fabsf(a.p[1]) < 1e-5f && fabsf(a.p[2]) < 1e-5f;
}

/* The output warp of eye e into a pass (warp.h; all zero = off). */
static void set_warp(const ps5xr_session *s, int e, layer_pass *pc)
{
    const warp_axis *a = s->warp[e];
    if (a[0].strength <= 0.0f)
        return;
    if (a[0].nband) {
        /* bands (a remote headset's foveation): seven 16-bit counts per axis, two to a word,
         * in warp_x / warp_y; warp_k.y = 2 */
        for (int axis = 0; axis < 2; axis++) {
            uint32_t *w = (uint32_t *)(axis ? pc->warp_y : pc->warp_x);
            for (int i = 0; i < 4; i++) {
                const uint32_t lo = 2 * i < a[axis].nband ? a[axis].band[2 * i] : 0,
                               hi = 2 * i + 1 < a[axis].nband ? a[axis].band[2 * i + 1] : 0;
                w[i] = lo | hi << 16;
            }
        }
        pc->warp_k[0] = 1.0f;
        pc->warp_k[1] = 2.0f;
        pc->warp_k[2] = (float)a[0].nband;
        pc->warp_k[3] = (float)a[1].nband;
        return;
    }
    for (int axis = 0; axis < 2; axis++) {
        float *w = axis ? pc->warp_y : pc->warp_x;
        w[0] = atanf(a[axis].lo);
        w[1] = atanf(a[axis].hi);
        w[2] = a[axis].lo;
        w[3] = a[axis].hi;
    }
    pc->warp_k[0] = a[0].strength;
    pc->warp_k[1] = 1.0f;
}

enum { LP_PROJECTION, LP_QUAD, LP_CYLINDER, LP_SHRINK };
enum { LP_BLEND = 1, LP_UNPREMUL = 2, LP_INVERT = 4, LP_DECODE = 8, LP_ALIGNED = 16, LP_PLAIN = 32 };

/* One layer for one eye. */
typedef struct {
    ps5xr_swapchain *sc;
    layer_pass pc;
    bool filtered; /* reads the filter pass's picture (fl_img, layer pc.mode[2]), not the swapchain's */
    bool blind;    /* the blinders over what is there (lp_blind); its swapchain is only bound, never read */
    bool inset;    /* a quad view's sharp part over its wide picture (inset_pipeline) */
} pass_job;

/* Push constants of shaders/filter.comp. */
typedef struct {
    int32_t rect[4];
    int32_t mode[4]; /* display values, texture layer read, layer written, FXAA's quality form */
    float k[4];      /* CAS, FXAA, highlight knee, compare split (pixels) */
    float area[4];   /* the sharp area's cone (gaze.h gaze_cone) */
    float view[4];   /* tangents: x at the left edge, y (up) at the first row, and a pixel's step of each */
} filter_pass;
typedef struct {
    ps5xr_swapchain *sc;
    filter_pass pc;
} filter_job;

/* layer.comp's `Look` block. */
typedef struct {
    float gain[4], tone[4], more[4];
    int32_t pick[4];
    float split[4];
    float area[4];
} look_block;
_Static_assert(sizeof(look_block) == 96, "layer.comp Look");
#define LOOK_STRIDE 256 /* minStorageBufferOffsetAlignment is at most this */
#define KNEE_SOFT 0.75f /* `highlights` soft: linear light above this is rolled off towards 1 */

static void layer_pass_free(ps5xr_session *s)
{
    if (s->lp_pipeline)
        s->vk.DestroyPipeline(s->vk_device, s->lp_pipeline, NULL);
    for (int i = 0; i < LOOKS; i++) {
        if (s->lp_look[i])
            s->vk.DestroyPipeline(s->vk_device, s->lp_look[i], NULL);
        s->lp_look[i] = VK_NULL_HANDLE;
        if (s->lp_inset[i])
            s->vk.DestroyPipeline(s->vk_device, s->lp_inset[i], NULL);
        s->lp_inset[i] = VK_NULL_HANDLE;
    }
    if (s->look_buf)
        s->vk.DestroyBuffer(s->vk_device, s->look_buf, NULL);
    if (s->look_mem)
        s->vk.FreeMemory(s->vk_device, s->look_mem, NULL);
    s->look_buf = VK_NULL_HANDLE;
    s->look_mem = VK_NULL_HANDLE;
    s->look_ptr = NULL;
    s->look_state = 0;
    if (s->lp_layout)
        s->vk.DestroyPipelineLayout(s->vk_device, s->lp_layout, NULL);
    if (s->lp_pool)
        s->vk.DestroyDescriptorPool(s->vk_device, s->lp_pool, NULL);
    if (s->lp_set_layout)
        s->vk.DestroyDescriptorSetLayout(s->vk_device, s->lp_set_layout, NULL);
    if (s->lp_sampler)
        s->vk.DestroySampler(s->vk_device, s->lp_sampler, NULL);
    if (s->lp_blind)
        s->vk.DestroyPipeline(s->vk_device, s->lp_blind, NULL);
    s->lp_blind = VK_NULL_HANDLE;
    s->lp_pipeline = VK_NULL_HANDLE;
    s->lp_layout = VK_NULL_HANDLE;
    s->lp_pool = VK_NULL_HANDLE;
    s->lp_set_layout = VK_NULL_HANDLE;
    s->lp_sampler = VK_NULL_HANDLE;
}

/* layer.comp compiled with LOOK = 0 (the plain compositor), 1 to 4 (the player's picture settings) or 5 (blinders);
 * inset: for a quad view's sharp part */
static VkResult layer_pipeline(ps5xr_session *s, int32_t look, int32_t inset, VkPipeline *out)
{
    VkShaderModuleCreateInfo mi = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    mi.codeSize = sizeof layer_comp_spv;
    mi.pCode = layer_comp_spv;
    VkShaderModule module = VK_NULL_HANDLE;
    VkResult r = s->vk.CreateShaderModule(s->vk_device, &mi, NULL, &module);
    if (r != VK_SUCCESS)
        return r;
    const int32_t value[2] = {look, inset};
    const VkSpecializationMapEntry entry[2] = {{0, 0, sizeof look}, {1, sizeof look, sizeof inset}};
    const VkSpecializationInfo spec = {2, entry, sizeof value, value};
    VkComputePipelineCreateInfo cp = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    cp.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    cp.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    cp.stage.module = module;
    cp.stage.pName = "main";
    cp.stage.pSpecializationInfo = &spec;
    cp.layout = s->lp_layout;
    r = s->vk.CreateComputePipelines(s->vk_device, VK_NULL_HANDLE, 1, &cp, NULL, out);
    s->vk.DestroyShaderModule(s->vk_device, module, NULL);
    return r;
}

/* Made at the first frame that has a layer for it (the output buffers exist by then). */
static bool make_layer_pass(ps5xr_session *s)
{
    if (s->lp_state)
        return s->lp_state > 0;
    s->lp_state = -1;
    const vkfns *v = &s->vk;
    if (!v->GetPhysicalDeviceProperties || !v->CreateImageView || !v->DestroyImageView || !v->CreateSampler ||
        !v->DestroySampler || !v->CreateShaderModule || !v->DestroyShaderModule || !v->CreateDescriptorSetLayout ||
        !v->DestroyDescriptorSetLayout || !v->CreatePipelineLayout || !v->DestroyPipelineLayout ||
        !v->CreateComputePipelines || !v->DestroyPipeline || !v->CreateDescriptorPool || !v->DestroyDescriptorPool ||
        !v->AllocateDescriptorSets || !v->UpdateDescriptorSets || !v->CmdBindPipeline || !v->CmdBindDescriptorSets ||
        !v->CmdPushConstants || !v->CmdDispatch) {
        XRLOG("compositor: no layer pass (Vulkan functions missing): only the first projection layer is shown");
        return false;
    }
    VkPhysicalDeviceProperties props;
    v->GetPhysicalDeviceProperties(s->vk_phys, &props);
    if (props.limits.maxPushConstantsSize < sizeof(layer_pass)) {
        XRLOG("compositor: no layer pass (%u push constant bytes, %u needed)", props.limits.maxPushConstantsSize,
              (unsigned)sizeof(layer_pass));
        return false;
    }
    VkSamplerCreateInfo si = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.magFilter = si.minFilter = VK_FILTER_LINEAR;
    si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VkDescriptorSetLayoutBinding bind[3] = {
        {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, &s->lp_sampler},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
        {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL}, /* Look: LOOK = 1 only */
    };
    VkDescriptorSetLayoutCreateInfo dl = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dl.bindingCount = 3;
    dl.pBindings = bind;
    VkPushConstantRange push = {VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(layer_pass)};
    VkPipelineLayoutCreateInfo pl = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.setLayoutCount = 1;
    pl.pSetLayouts = &s->lp_set_layout;
    pl.pushConstantRangeCount = 1;
    pl.pPushConstantRanges = &push;
    VkDescriptorPoolSize sizes[2] = {
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, OUT_MAX * MAX_LAYER_PASSES},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2 * OUT_MAX * MAX_LAYER_PASSES},
    };
    VkDescriptorPoolCreateInfo dp = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dp.maxSets = OUT_MAX * MAX_LAYER_PASSES;
    dp.poolSizeCount = 2;
    dp.pPoolSizes = sizes;
    VkResult r;
    if ((r = v->CreateSampler(s->vk_device, &si, NULL, &s->lp_sampler)) != VK_SUCCESS ||
        (r = v->CreateDescriptorSetLayout(s->vk_device, &dl, NULL, &s->lp_set_layout)) != VK_SUCCESS ||
        (r = v->CreatePipelineLayout(s->vk_device, &pl, NULL, &s->lp_layout)) != VK_SUCCESS)
        goto fail;
    if ((r = layer_pipeline(s, 0, 0, &s->lp_pipeline)) != VK_SUCCESS || (r = v->CreateDescriptorPool(s->vk_device, &dp, NULL, &s->lp_pool)) != VK_SUCCESS)
        goto fail;
    VkDescriptorSetLayout layouts[MAX_LAYER_PASSES];
    for (int i = 0; i < MAX_LAYER_PASSES; i++)
        layouts[i] = s->lp_set_layout;
    for (int b = 0; b < s->out_count; b++) {
        VkDescriptorSetAllocateInfo ai = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = s->lp_pool;
        ai.descriptorSetCount = MAX_LAYER_PASSES;
        ai.pSetLayouts = layouts;
        if ((r = v->AllocateDescriptorSets(s->vk_device, &ai, s->lp_sets[b])) != VK_SUCCESS)
            goto fail;
        VkDescriptorBufferInfo out = {s->out_buf[b], 0, VK_WHOLE_SIZE};
        /* binding 2 (Look) holds the output too until make_look: LOOK = 0 never reads it, but it must be valid */
        VkWriteDescriptorSet w[2 * MAX_LAYER_PASSES];
        for (int i = 0; i < 2 * MAX_LAYER_PASSES; i++) {
            memset(&w[i], 0, sizeof w[i]);
            w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w[i].dstSet = s->lp_sets[b][i / 2];
            w[i].dstBinding = 1 + (uint32_t)(i & 1);
            w[i].descriptorCount = 1;
            w[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            w[i].pBufferInfo = &out;
        }
        v->UpdateDescriptorSets(s->vk_device, 2 * MAX_LAYER_PASSES, w, 0, NULL);
    }
    s->lp_state = 1;
    XRLOG("compositor: layer pass ready (quad, cylinder and projection layers, up to %d a frame)", MAX_LAYERS);
    return true;
fail:
    XRLOG("compositor: no layer pass (Vulkan %d): only the first projection layer is shown", r);
    layer_pass_free(s);
    return false;
}

/* layer.comp's second pipeline and its values' buffer, at the first frame a picture setting is on. */
static bool make_look(ps5xr_session *s)
{
    if (s->look_state)
        return s->look_state > 0;
    s->look_state = -1;
    VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = OUT_MAX * LOOK_STRIDE;
    bi.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VkMemoryRequirements mr;
    VkResult r = s->vk.CreateBuffer(s->vk_device, &bi, NULL, &s->look_buf);
    if (r == VK_SUCCESS) {
        s->vk.GetBufferMemoryRequirements(s->vk_device, s->look_buf, &mr);
        const int32_t type = vk_memory_type(s, mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                         VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, 0);
        VkMemoryAllocateInfo ma = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ma.allocationSize = mr.size;
        ma.memoryTypeIndex = (uint32_t)type;
        if (type < 0)
            r = VK_ERROR_FEATURE_NOT_PRESENT;
        else if ((r = s->vk.AllocateMemory(s->vk_device, &ma, NULL, &s->look_mem)) == VK_SUCCESS &&
                 (r = s->vk.BindBufferMemory(s->vk_device, s->look_buf, s->look_mem, 0)) == VK_SUCCESS)
            r = s->vk.MapMemory(s->vk_device, s->look_mem, 0, VK_WHOLE_SIZE, 0, &s->look_ptr);
    }
    if (r == VK_SUCCESS)
        r = layer_pipeline(s, 1, 0, &s->lp_look[1]);
    if (r != VK_SUCCESS) {
        XRLOG("compositor: no picture settings (Vulkan %d)", r);
        return false;
    }
    for (int b = 0; b < s->out_count; b++) {
        const VkDescriptorBufferInfo at = {s->look_buf, (VkDeviceSize)b * LOOK_STRIDE, sizeof(look_block)};
        VkWriteDescriptorSet w[MAX_LAYER_PASSES];
        for (int i = 0; i < MAX_LAYER_PASSES; i++) {
            memset(&w[i], 0, sizeof w[i]);
            w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w[i].dstSet = s->lp_sets[b][i];
            w[i].dstBinding = 2;
            w[i].descriptorCount = 1;
            w[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            w[i].pBufferInfo = &at;
        }
        s->vk.UpdateDescriptorSets(s->vk_device, MAX_LAYER_PASSES, w, 0, NULL);
    }
    s->look_state = 1;
    return true;
}

/* The pipeline for `upscale` (VRSET_UPSCALE), made the first time it is picked; the plain one when it can't be. */
static VkPipeline look_pipeline(ps5xr_session *s, float upscale)
{
    const int i = upscale >= 2.0f && upscale < (float)LOOKS ? (int)upscale : 1;
    if (!s->lp_look[i] && !s->look_bad[i]) {
        const VkResult r = layer_pipeline(s, i, 0, &s->lp_look[i]);
        if (r != VK_SUCCESS) {
            XRLOG("compositor: no upscaler %d (Vulkan %d): bilinear", i, r);
            s->look_bad[i] = true;
            s->lp_look[i] = VK_NULL_HANDLE;
        }
    }
    return s->lp_look[i] ? s->lp_look[i] : s->lp_look[1];
}

/* The same for a quad view's sharp part; none = only the wide picture shows. */
static VkPipeline inset_pipeline(ps5xr_session *s, bool look, float upscale)
{
    const int i = !look ? 0 : upscale >= 2.0f && upscale < (float)LOOKS ? (int)upscale : 1;
    if (!s->lp_inset[i] && !s->inset_bad[i]) {
        const VkResult r = layer_pipeline(s, i, 1, &s->lp_inset[i]);
        if (r != VK_SUCCESS) {
            XRLOG("compositor: no pass %d for a quad view's sharp part (Vulkan %d)", i, r);
            s->inset_bad[i] = true;
            s->lp_inset[i] = VK_NULL_HANDLE;
        }
    }
    return s->lp_inset[i];
}

/* The player's values for output buffer `buf` (its last frame is done: vk_compose waits for each). ahead: where
 * across each eye's field of view straight ahead is (0..1); the compare view changes sides there. */
static void look_fill(ps5xr_session *s, int buf, const float *v, const float ahead[2], const float area[4])
{
    look_block b;
    vrset_look k;
    memset(&b, 0, sizeof b);
    b.gain[3] = vrset_look_of(v, &k) ? 1.0f : 0.0f;
    memcpy(b.gain, k.gain, sizeof k.gain);
    b.tone[0] = k.contrast, b.tone[1] = k.inv_gamma, b.tone[2] = k.lift, b.tone[3] = k.black;
    b.more[0] = k.saturation;
    b.more[1] = v[VRSET_DITHER];
    b.more[2] = v[VRSET_HIGHLIGHTS] != 0.0f ? KNEE_SOFT : 1.0f;
    for (int e = 0; e < 2 && v[VRSET_COMPARE] != 0.0f; e++)
        b.split[e] = (float)s->eye_w * (s->warp[e][0].strength > 0.0f ? (float)warp_w_of_u(&s->warp[e][0], (double)ahead[e])
                                                                       : ahead[e]);
    b.pick[0] = s->tenbit;
    memcpy(b.area, area, sizeof b.area);
    memcpy((uint8_t *)s->look_ptr + (size_t)buf * LOOK_STRIDE, &b, sizeof b);
}

/* Whether layer.comp needs its second pipeline for these settings. */
static bool look_wanted(const float *v)
{
    vrset_look k;
    return vrset_look_of(v, &k) || v[VRSET_DITHER] != 0.0f || v[VRSET_HIGHLIGHTS] != 0.0f || v[VRSET_UPSCALE] >= 2.0f;
}

/* -- the filter pass (shaders/filter.comp) --------------------------------------------- */
static void filter_free(ps5xr_session *s)
{
    if (s->fl_view)
        s->vk.DestroyImageView(s->vk_device, s->fl_view, NULL);
    if (s->fl_img)
        s->vk.DestroyImage(s->vk_device, s->fl_img, NULL);
    if (s->fl_mem)
        s->vk.FreeMemory(s->vk_device, s->fl_mem, NULL);
    if (s->fl_pipeline)
        s->vk.DestroyPipeline(s->vk_device, s->fl_pipeline, NULL);
    if (s->fl_layout)
        s->vk.DestroyPipelineLayout(s->vk_device, s->fl_layout, NULL);
    if (s->fl_pool)
        s->vk.DestroyDescriptorPool(s->vk_device, s->fl_pool, NULL);
    if (s->fl_set_layout)
        s->vk.DestroyDescriptorSetLayout(s->vk_device, s->fl_set_layout, NULL);
    s->fl_view = VK_NULL_HANDLE, s->fl_img = VK_NULL_HANDLE, s->fl_mem = VK_NULL_HANDLE;
    s->fl_pipeline = VK_NULL_HANDLE, s->fl_layout = VK_NULL_HANDLE, s->fl_pool = VK_NULL_HANDLE;
    s->fl_set_layout = VK_NULL_HANDLE;
    s->fl_w = s->fl_h = 0;
}

/* The filter's pipeline, and its picture at w x h an eye at least (a game with a changing render size keeps the
 * biggest). Needs the layer pass (its sampler). On any failure the filter stays off for the session. */
static bool make_filter(ps5xr_session *s, uint32_t w, uint32_t h)
{
    if (s->fl_state < 0 || !make_layer_pass(s))
        return false;
    const vkfns *v = &s->vk;
    VkResult r = VK_SUCCESS;
    const char *what = "pipeline";
    if (!s->fl_state) {
        VkDescriptorSetLayoutBinding bind[2] = {
            {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, &s->lp_sampler},
            {1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
        };
        VkDescriptorSetLayoutCreateInfo dl = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        dl.bindingCount = 2;
        dl.pBindings = bind;
        const VkPushConstantRange push = {VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(filter_pass)};
        VkPipelineLayoutCreateInfo pl = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pl.setLayoutCount = 1;
        pl.pSetLayouts = &s->fl_set_layout;
        pl.pushConstantRangeCount = 1;
        pl.pPushConstantRanges = &push;
        const VkDescriptorPoolSize sizes[2] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2},
                                               {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 2}};
        VkDescriptorPoolCreateInfo dp = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        dp.maxSets = 2;
        dp.poolSizeCount = 2;
        dp.pPoolSizes = sizes;
        VkShaderModuleCreateInfo mi = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        mi.codeSize = sizeof filter_comp_spv;
        mi.pCode = filter_comp_spv;
        VkShaderModule module = VK_NULL_HANDLE;
        if ((r = v->CreateDescriptorSetLayout(s->vk_device, &dl, NULL, &s->fl_set_layout)) != VK_SUCCESS ||
            (r = v->CreatePipelineLayout(s->vk_device, &pl, NULL, &s->fl_layout)) != VK_SUCCESS ||
            (r = v->CreateDescriptorPool(s->vk_device, &dp, NULL, &s->fl_pool)) != VK_SUCCESS ||
            (r = v->CreateShaderModule(s->vk_device, &mi, NULL, &module)) != VK_SUCCESS)
            goto fail;
        VkComputePipelineCreateInfo cp = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        cp.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        cp.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        cp.stage.module = module;
        cp.stage.pName = "main";
        cp.layout = s->fl_layout;
        r = v->CreateComputePipelines(s->vk_device, VK_NULL_HANDLE, 1, &cp, NULL, &s->fl_pipeline);
        v->DestroyShaderModule(s->vk_device, module, NULL);
        const VkDescriptorSetLayout two[2] = {s->fl_set_layout, s->fl_set_layout};
        VkDescriptorSetAllocateInfo ai = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = s->fl_pool;
        ai.descriptorSetCount = 2;
        ai.pSetLayouts = two;
        if (r != VK_SUCCESS || (r = v->AllocateDescriptorSets(s->vk_device, &ai, s->fl_sets)) != VK_SUCCESS)
            goto fail;
        s->fl_state = 1;
    }
    if (w <= s->fl_w && h <= s->fl_h)
        return true;
    /* every frame's work is waited for (vk_compose), so the old picture is free */
    if (s->fl_view)
        v->DestroyImageView(s->vk_device, s->fl_view, NULL);
    if (s->fl_img)
        v->DestroyImage(s->vk_device, s->fl_img, NULL);
    if (s->fl_mem)
        v->FreeMemory(s->vk_device, s->fl_mem, NULL);
    s->fl_view = VK_NULL_HANDLE, s->fl_img = VK_NULL_HANDLE, s->fl_mem = VK_NULL_HANDLE;
    what = "picture";
    VkImageCreateInfo ii = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = VK_FORMAT_R8G8B8A8_UNORM;
    ii.extent = (VkExtent3D){w > s->fl_w ? w : s->fl_w, h > s->fl_h ? h : s->fl_h, 1};
    ii.mipLevels = 1;
    ii.arrayLayers = 2;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    if ((r = v->CreateImage(s->vk_device, &ii, NULL, &s->fl_img)) != VK_SUCCESS)
        goto fail;
    VkMemoryRequirements mr;
    v->GetImageMemoryRequirements(s->vk_device, s->fl_img, &mr);
    VkMemoryAllocateInfo ma = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ma.allocationSize = mr.size;
    ma.memoryTypeIndex = (uint32_t)vk_memory_type(s, mr.memoryTypeBits, 0, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if ((r = v->AllocateMemory(s->vk_device, &ma, NULL, &s->fl_mem)) != VK_SUCCESS ||
        (r = v->BindImageMemory(s->vk_device, s->fl_img, s->fl_mem, 0)) != VK_SUCCESS)
        goto fail;
    VkImageViewCreateInfo vi = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = s->fl_img;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    vi.format = ii.format;
    vi.subresourceRange = (VkImageSubresourceRange){VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 2};
    if ((r = v->CreateImageView(s->vk_device, &vi, NULL, &s->fl_view)) != VK_SUCCESS)
        goto fail;
    s->fl_w = ii.extent.width;
    s->fl_h = ii.extent.height;
    s->fl_new = true;
    XRLOG("compositor: filter picture %ux%u x2, %lu MB", s->fl_w, s->fl_h, (unsigned long)(mr.size >> 20));
    return true;
fail:
    XRLOG("compositor: no filter %s at %ux%u (Vulkan %d): sharpening and smooth edges off", what, w, h, r);
    filter_free(s);
    s->fl_state = -1;
    return false;
}

/* The base's layer job j (its game picture `si` of `sc`) turned to read the filter's picture, and the filter's own
 * job. split: where across the game's picture the compare view changes sides. */
static void filter_job_of(const ps5xr_session *s, int e, const XrCompositionLayerProjectionView *view, ps5xr_swapchain *sc,
                          const float *v, float split, const float area[4], pass_job *j, filter_job *f)
{
    const XrSwapchainSubImage *const si = &view->subImage;
    const int32_t w = si->imageRect.extent.width, h = si->imageRect.extent.height, ah = abs(h);
    memset(f, 0, sizeof *f);
    f->sc = sc;
    f->pc.rect[0] = si->imageRect.offset.x;
    f->pc.rect[1] = h < 0 ? si->imageRect.offset.y + h : si->imageRect.offset.y;
    f->pc.rect[2] = w;
    f->pc.rect[3] = ah;
    f->pc.mode[0] = vk_decode_flag(sc->format) != 0;
    f->pc.mode[1] = (int32_t)(si->imageArrayIndex * sc->faces);
    f->pc.mode[2] = e;
    f->pc.mode[3] = v[VRSET_SMOOTH] >= 2.0f;
    f->pc.k[0] = v[VRSET_SHARPEN];
    f->pc.k[1] = v[VRSET_SMOOTH] > 1.0f ? 1.0f : v[VRSET_SMOOTH];
    f->pc.k[2] = v[VRSET_HIGHLIGHTS] != 0.0f ? KNEE_SOFT : 1.0f;
    f->pc.k[3] = split * (float)w;
    const float l = tanf(view->fov.angleLeft), r = tanf(view->fov.angleRight), up = tanf(view->fov.angleUp), down = tanf(view->fov.angleDown);
    memcpy(f->pc.area, area, sizeof f->pc.area);
    f->pc.view[0] = l, f->pc.view[2] = (r - l) / (float)w;
    f->pc.view[1] = h < 0 ? down : up; /* an image upside down has its bottom row first */
    f->pc.view[3] = (h < 0 ? up - down : down - up) / (float)ah;
    j->filtered = true;
    j->pc.uv[0] = 0.0f;
    j->pc.uv[1] = h < 0 ? (float)ah / (float)s->fl_h : 0.0f;
    j->pc.uv[2] = (float)w / (float)s->fl_w;
    j->pc.uv[3] = (float)h / (float)s->fl_h;
    j->pc.mode[1] |= LP_DECODE;
    j->pc.mode[2] = e;
}


/* The game's eye pictures through the filter, before the layers read what it made. */
static void record_filter_jobs(ps5xr_session *s, VkCommandBuffer cb, const filter_job *jobs, uint32_t count)
{
    s->vk.CmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, s->fl_pipeline);
    if (s->fl_new) {
        VkImageMemoryBarrier ib = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        ib.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        ib.newLayout = VK_IMAGE_LAYOUT_GENERAL;
        ib.srcQueueFamilyIndex = ib.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        ib.image = s->fl_img;
        ib.subresourceRange = (VkImageSubresourceRange){VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 2};
        s->vk.CmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, NULL, 0,
                                 NULL, 1, &ib);
        s->fl_new = false;
    }
    for (uint32_t i = 0; i < count; i++) {
        const filter_job *f = &jobs[i];
        const VkImage img = f->sc->images[f->sc->last_released];
        const VkDescriptorImageInfo in = {VK_NULL_HANDLE, vk_sc_view(s, f->sc, (uint32_t)f->sc->last_released),
                                          VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkDescriptorImageInfo out = {VK_NULL_HANDLE, s->fl_view, VK_IMAGE_LAYOUT_GENERAL};
        VkWriteDescriptorSet w[2];
        memset(w, 0, sizeof w);
        for (int k = 0; k < 2; k++) {
            w[k].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w[k].dstSet = s->fl_sets[i];
            w[k].dstBinding = (uint32_t)k;
            w[k].descriptorCount = 1;
            w[k].descriptorType = k ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            w[k].pImageInfo = k ? &out : &in;
        }
        s->vk.UpdateDescriptorSets(s->vk_device, 2, w, 0, NULL);
        vk_image_barriers(s, cb, img, 0, f->sc->layers * f->sc->faces, /* (the view has them all) */
                       VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                      VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_MEMORY_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                      VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
        s->vk.CmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, s->fl_layout, 0, 1, &s->fl_sets[i], 0, NULL);
        s->vk.CmdPushConstants(cb, s->fl_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof f->pc, &f->pc);
        s->vk.CmdDispatch(cb, ((uint32_t)f->pc.rect[2] + 7) / 8, ((uint32_t)f->pc.rect[3] + 7) / 8, 1);
        vk_image_barriers(s, cb, img, 0, f->sc->layers * f->sc->faces, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                      VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_ACCESS_SHADER_READ_BIT,
                      VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                      VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
    }
}

VkImageView vk_sc_view(ps5xr_session *s, ps5xr_swapchain *sc, uint32_t index)
{
    if (!sc->views[index]) {
        VkImageViewCreateInfo vi = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = sc->images[index];
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
        vi.format = sc->format;
        vi.subresourceRange = (VkImageSubresourceRange){VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, sc->layers * sc->faces};
        if (s->vk.CreateImageView(s->vk_device, &vi, NULL, &sc->views[index]) != VK_SUCCESS)
            sc->views[index] = VK_NULL_HANDLE;
    }
    return sc->views[index];
}

/* sRGB views decode in the sampler and float images hold linear light; UNORM
 * images hold display values, as they go to Hmd2 unchanged on the copy path. */
int vk_decode_flag(VkFormat f)
{
    return f == VK_FORMAT_R8G8B8A8_UNORM || f == VK_FORMAT_B8G8R8A8_UNORM || f == VK_FORMAT_A2B10G10R10_UNORM_PACK32
               ? LP_DECODE
               : 0;
}

static const XrCompositionLayerColorScaleBiasKHR *scale_bias_of(const XrCompositionLayerBaseHeader *l)
{
    for (const XrBaseInStructure *n = (const XrBaseInStructure *)l->next; n; n = n->next)
        if (n->type == XR_TYPE_COMPOSITION_LAYER_COLOR_SCALE_BIAS_KHR)
            return (const XrCompositionLayerColorScaleBiasKHR *)n;
    return NULL;
}

static bool is_identity(const XrCompositionLayerColorScaleBiasKHR *cb)
{
    return !cb || (cb->colorScale.r == 1 && cb->colorScale.g == 1 && cb->colorScale.b == 1 && cb->colorScale.a == 1 &&
                   cb->colorBias.r == 0 && cb->colorBias.g == 0 && cb->colorBias.b == 0 && cb->colorBias.a == 0);
}

/* The rigid transform m (output eye view space -> layer space) as three rows: rotation, then translation in w. */
static void set_rows(layer_pass *pc, xpose m)
{
    const float x = m.q[0], y = m.q[1], z = m.q[2], w = m.q[3];
    const float r[3][3] = {
        {1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)},
        {2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)},
        {2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)},
    };
    for (int i = 0; i < 3; i++) {
        memcpy(pc->row[i], r[i], sizeof r[i]);
        pc->row[i][3] = m.p[i];
    }
}

/* The pixels of an eye a quad can cover: the box around its projected corners, or the whole
 * eye when a corner is at or behind the eye. false when none. */
static bool quad_rect(xpose to_layer, float w, float h, const float tan[4], uint32_t ew, uint32_t eh,
                      uint32_t rect[4])
{
    const xpose to_eye = xp_inv(to_layer);
    float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
    for (int i = 0; i < 4; i++) {
        const float corner[3] = {(i & 1 ? 0.5f : -0.5f) * w, (i & 2 ? 0.5f : -0.5f) * h, 0};
        float c[3];
        xq_rot(to_eye.q, corner, c);
        for (int k = 0; k < 3; k++)
            c[k] += to_eye.p[k];
        if (c[2] > -1e-3f) {
            x0 = y0 = 0;
            x1 = (float)ew;
            y1 = (float)eh;
            break;
        }
        const float px = (c[0] / -c[2] + tan[0]) / (tan[0] + tan[1]) * (float)ew;
        const float py = (tan[2] - c[1] / -c[2]) / (tan[2] + tan[3]) * (float)eh;
        x0 = fminf(x0, px);
        x1 = fmaxf(x1, px);
        y0 = fminf(y0, py);
        y1 = fmaxf(y1, py);
    }
    x0 = fmaxf(x0 - 1, 0);
    y0 = fmaxf(y0 - 1, 0);
    x1 = fminf(x1 + 1, (float)ew);
    y1 = fminf(y1 + 1, (float)eh);
    if (x0 >= x1 || y0 >= y1)
        return false;
    rect[0] = (uint32_t)x0;
    rect[1] = (uint32_t)y0;
    rect[2] = (uint32_t)ceilf(x1);
    rect[3] = (uint32_t)ceilf(y1);
    return true;
}

/* One layer's job for eye e: its sub-image of sc, placed at `layer` (tracker space). False = this eye can't see it. */
static bool eye_job(ps5xr_session *s, int e, int type, xpose layer, xpose eye, const float shape[4], const float tan[4],
                    const XrSwapchainSubImage *si, ps5xr_swapchain *sc, XrCompositionLayerFlags f,
                    const XrCompositionLayerColorScaleBiasKHR *cb, pass_job *j)
{
    layer_pass *pc = &j->pc;
    memset(j, 0, sizeof *j);
    const xpose to_layer = xp_mul(xp_inv(layer), eye);
    pc->out_dim[0] = s->eye_w;
    pc->out_dim[1] = s->eye_h;
    pc->out_dim[2] = (uint32_t)e * s->eye_w;
    pc->out_dim[3] = 2 * s->eye_w;
    pc->rect[2] = s->eye_w;
    pc->rect[3] = s->eye_h;
    if (type == LP_QUAD && !quad_rect(to_layer, shape[0], shape[1], tan, s->eye_w, s->eye_h, pc->rect))
        return false;
    if (type == LP_QUAD && s->warp[e][0].strength > 0.0f) {
        /* The box in rectilinear pixels -> the stored ones (each axis on its own). */
        const uint32_t dim[2] = {s->eye_w, s->eye_h};
        for (int k = 0; k < 4; k++) {
            const double w = warp_w_of_u(&s->warp[e][k & 1], (double)pc->rect[k] / dim[k & 1]) * dim[k & 1];
            pc->rect[k] = k < 2 ? (uint32_t)floor(w) : (uint32_t)fmin(ceil(w) + 1.0, (double)dim[k & 1]);
        }
    }
    memcpy(pc->tan, tan, sizeof pc->tan);
    set_rows(pc, to_layer);
    memcpy(pc->shape, shape, sizeof pc->shape);
    pc->uv[0] = (float)si->imageRect.offset.x / (float)sc->width;
    pc->uv[1] = (float)si->imageRect.offset.y / (float)sc->height;
    pc->uv[2] = (float)si->imageRect.extent.width / (float)sc->width;
    pc->uv[3] = (float)si->imageRect.extent.height / (float)sc->height;
    for (int k = 0; k < 4; k++)
        pc->scale[k] = 1;
    if (cb) {
        memcpy(pc->scale, &cb->colorScale, sizeof pc->scale);
        memcpy(pc->bias, &cb->colorBias, sizeof pc->bias);
    }
    pc->mode[0] = type;
    pc->mode[1] = (f & XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT ? LP_BLEND : 0) |
                  (f & XR_COMPOSITION_LAYER_UNPREMULTIPLIED_ALPHA_BIT ? LP_UNPREMUL : 0) |
                  (f & XR_COMPOSITION_LAYER_INVERTED_ALPHA_BIT_EXT ? LP_INVERT : 0) | vk_decode_flag(sc->format);
    pc->mode[2] = (int32_t)(si->imageArrayIndex * sc->faces);
    /* An opaque projection layer seen from its own views (the first one, nearly always):
     * the pass reads it one axis at a time. */
    if (type == LP_PROJECTION && !(pc->mode[1] & (LP_BLEND | LP_UNPREMUL | LP_INVERT)) &&
        xp_is_identity(to_layer) && !memcmp(shape, tan, sizeof pc->shape))
        pc->mode[1] |= LP_ALIGNED;
    set_warp(s, e, pc);
    j->sc = sc;
    return true;
}

/* The layer pass jobs for one layer: one per eye it shows in. base: the game's own picture, with nothing under it. Its
 * alpha says nothing then, whatever its flags ask, as SteamVR takes a game's picture and as the plain copy of it
 * (copy_base) always did. Beat Saber asks to be blended by it and keeps its glow there: over black only the glow was
 * left, "only sound and stars" (627). */
static XrResult layer_jobs(ps5xr_session *s, const XrFrameEndInfo *info, const XrCompositionLayerBaseHeader *l, bool base,
                           const xpose eye[2], float *const tan[2], pass_job *jobs, uint32_t *count)
{
    XrCompositionLayerFlags flags = l->layerFlags;
    if (base) {
        flags &= ~(XrCompositionLayerFlags)(XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT |
                                            XR_COMPOSITION_LAYER_INVERTED_ALPHA_BIT_EXT);
        if (is_identity(scale_bias_of(l))) /* a colour scale may fade it by alpha */
            flags &= ~(XrCompositionLayerFlags)XR_COMPOSITION_LAYER_UNPREMULTIPLIED_ALPHA_BIT;
    }
    static bool said[3], said_other;
    const XrSwapchainSubImage *si[2] = {NULL, NULL};
    xpose layer[2];
    float shape[2][4];
    int type, vis = XR_EYE_VISIBILITY_BOTH;
    if (l->type == XR_TYPE_COMPOSITION_LAYER_PROJECTION) {
        const XrCompositionLayerProjection *pr = (const XrCompositionLayerProjection *)l;
        xpose space;
        if (pr->viewCount != 2 && !(s->quad && pr->viewCount == 4)) /* a later layer with quad views: its wide ones */
            return XR_ERROR_VALIDATION_FAILURE;
        if (!sess_locate_handle(s, pr->space, info->displayTime, &space))
            return XR_ERROR_HANDLE_INVALID;
        type = LP_PROJECTION;
        for (int e = 0; e < 2; e++) {
            si[e] = &pr->views[e].subImage;
            layer[e] = xp_mul(space, xp_from_xr(&pr->views[e].pose));
            vk_tangents(&pr->views[e].fov, shape[e]);
        }
    } else if (l->type == XR_TYPE_COMPOSITION_LAYER_QUAD) {
        const XrCompositionLayerQuad *q = (const XrCompositionLayerQuad *)l;
        xpose space;
        if (!sess_locate_handle(s, q->space, info->displayTime, &space))
            return XR_ERROR_HANDLE_INVALID;
        if (!(q->size.width > 0 && q->size.height > 0))
            return XR_SUCCESS;
        type = LP_QUAD;
        vis = q->eyeVisibility;
        for (int e = 0; e < 2; e++) {
            si[e] = &q->subImage;
            layer[e] = xp_mul(space, xp_from_xr(&q->pose));
            shape[e][0] = q->size.width;
            shape[e][1] = q->size.height;
            shape[e][2] = shape[e][3] = 0;
        }
    } else if (l->type == XR_TYPE_COMPOSITION_LAYER_CYLINDER_KHR) {
        const XrCompositionLayerCylinderKHR *c = (const XrCompositionLayerCylinderKHR *)l;
        xpose space;
        if (!sess_locate_handle(s, c->space, info->displayTime, &space))
            return XR_ERROR_HANDLE_INVALID;
        if (!(c->radius >= 0) || !(c->centralAngle >= 0 && c->centralAngle <= 2 * (float)M_PI) ||
            !(c->aspectRatio > 0))
            return XR_ERROR_VALIDATION_FAILURE;
        if (c->centralAngle == 0)
            return XR_SUCCESS;
        type = LP_CYLINDER;
        vis = c->eyeVisibility;
        for (int e = 0; e < 2; e++) {
            si[e] = &c->subImage;
            layer[e] = xp_mul(space, xp_from_xr(&c->pose));
            shape[e][0] = isinf(c->radius) ? 0 : c->radius; /* 0: infinitely far */
            shape[e][1] = c->centralAngle;
            shape[e][2] = c->aspectRatio;
            shape[e][3] = 0;
        }
    } else {
        if (!said_other) {
            said_other = true;
            XRLOG("compositor: layer type %d not composed", l->type);
        }
        return XR_SUCCESS;
    }
    if (vis != XR_EYE_VISIBILITY_BOTH && vis != XR_EYE_VISIBILITY_LEFT && vis != XR_EYE_VISIBILITY_RIGHT)
        return XR_ERROR_VALIDATION_FAILURE;
    const XrCompositionLayerColorScaleBiasKHR *cb = scale_bias_of(l);
    for (int e = 0; e < 2; e++) {
        if ((vis == XR_EYE_VISIBILITY_LEFT && e == 1) || (vis == XR_EYE_VISIBILITY_RIGHT && e == 0))
            continue;
        ps5xr_swapchain *sc;
        XrResult r = vk_sub_image(si[e], &sc);
        if (XR_FAILED(r))
            return r;
        if (*count >= MAX_LAYER_PASSES)
            return XR_ERROR_LAYER_LIMIT_EXCEEDED;
        if (!eye_job(s, e, type, layer[e], eye[e], shape[e], tan[e], si[e], sc, flags, cb, &jobs[*count]))
            continue;
        (*count)++;
        if (!said[type]) {
            said[type] = true;
            static const char *const names[3] = {"projection", "quad", "cylinder"};
            XRLOG("compositor: first %s layer composed (%dx%d of a %ux%u swapchain, format %d, flags %#x)",
                  names[type], si[e]->imageRect.extent.width, si[e]->imageRect.extent.height, sc->width,
                  sc->height, sc->format, (unsigned)l->layerFlags);
        }
    }
    return XR_SUCCESS;
}

/* A quad view's sharp part (quads.h): its picture `si`, drawn for the tangents `part`, over eye e's wide one. */
static void inset_job(ps5xr_session *s, int e, const float part[4], const float tan[4], const XrSwapchainSubImage *si,
                      ps5xr_swapchain *sc, const XrCompositionLayerColorScaleBiasKHR *cb, pass_job *j)
{
    eye_job(s, e, LP_PROJECTION, xp_identity(), xp_identity(), part, tan, si, sc, 0, cb, j);
    j->inset = true;
    j->pc.mode[3] = s->grid_deg > 0 ? s->grid_deg : 0;
    for (int k = 0; k < 4; k++) { /* the pixels it can cover: left, top, right, bottom */
        const int axis = k & 1;
        const uint32_t dim = axis ? s->eye_h : s->eye_w;
        const float lo = tan[axis * 2], all = lo + tan[axis * 2 + 1];
        double u = (double)((k < 2 ? lo - part[axis * 2] : lo + part[axis * 2 + 1]) / all);
        u = u < 0 ? 0 : u > 1 ? 1 : u;
        if (s->warp[e][0].strength > 0.0f)
            u = warp_w_of_u(&s->warp[e][axis], u);
        j->pc.rect[k] = k < 2 ? (uint32_t)floor(u * dim) : (uint32_t)fmin(ceil(u * dim) + 1.0, (double)dim);
    }
}

/* -- the menu in the headset (xr_menu.c) and the performance view (xr_perf.c) ------- */
/* One picture for both: the view's numbers are a line on the menu while that is open. */
enum { PANEL_NONE, PANEL_MENU, PANEL_PERF, PANEL_WINDOW };
static void menu_free(ps5xr_session *s)
{
    if (s->mn_sc.views[0])
        s->vk.DestroyImageView(s->vk_device, s->mn_sc.views[0], NULL);
    if (s->mn_sc.images[0])
        s->vk.DestroyImage(s->vk_device, s->mn_sc.images[0], NULL);
    if (s->mn_sc.memory[0])
        s->vk.FreeMemory(s->vk_device, s->mn_sc.memory[0], NULL);
    if (s->mn_buf)
        s->vk.DestroyBuffer(s->vk_device, s->mn_buf, NULL);
    if (s->mn_mem)
        s->vk.FreeMemory(s->vk_device, s->mn_mem, NULL);
    free(s->mn_px);
    memset(&s->mn_sc, 0, sizeof s->mn_sc);
    s->mn_buf = VK_NULL_HANDLE, s->mn_mem = VK_NULL_HANDLE, s->mn_ptr = NULL, s->mn_px = NULL;
    s->mn_state = 0, s->mn_what = PANEL_NONE;
}

static bool make_menu(ps5xr_session *s)
{
    if (s->mn_state || !s->vk.CmdCopyBufferToImage)
        return s->mn_state > 0;
    const vkfns *v = &s->vk;
    ps5xr_swapchain *sc = &s->mn_sc;
    VkImageCreateInfo ii = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = VK_FORMAT_R8G8B8A8_SRGB;
    ii.extent = (VkExtent3D){VRM_W, VRM_H, 1};
    ii.mipLevels = ii.arrayLayers = 1;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = VRM_W * VRM_H * 4;
    bi.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    VkMemoryRequirements mr;
    VkMemoryAllocateInfo ma = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    VkResult r = v->CreateImage(s->vk_device, &ii, NULL, &sc->images[0]);
    if (r == VK_SUCCESS) {
        v->GetImageMemoryRequirements(s->vk_device, sc->images[0], &mr);
        ma.allocationSize = mr.size;
        ma.memoryTypeIndex = (uint32_t)vk_memory_type(s, mr.memoryTypeBits, 0, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if ((r = v->AllocateMemory(s->vk_device, &ma, NULL, &sc->memory[0])) == VK_SUCCESS)
            r = v->BindImageMemory(s->vk_device, sc->images[0], sc->memory[0], 0);
    }
    if (r == VK_SUCCESS && (r = v->CreateBuffer(s->vk_device, &bi, NULL, &s->mn_buf)) == VK_SUCCESS) {
        v->GetBufferMemoryRequirements(s->vk_device, s->mn_buf, &mr);
        const int32_t type = vk_memory_type(s, mr.memoryTypeBits,
                                         VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, 0);
        ma.allocationSize = mr.size;
        ma.memoryTypeIndex = (uint32_t)type;
        r = type < 0 ? VK_ERROR_OUT_OF_HOST_MEMORY : v->AllocateMemory(s->vk_device, &ma, NULL, &s->mn_mem);
        if (r == VK_SUCCESS && (r = v->BindBufferMemory(s->vk_device, s->mn_buf, s->mn_mem, 0)) == VK_SUCCESS)
            r = v->MapMemory(s->vk_device, s->mn_mem, 0, VK_WHOLE_SIZE, 0, &s->mn_ptr);
    }
    sc->session = s;
    sc->format = ii.format;
    sc->width = VRM_W, sc->height = VRM_H;
    sc->layers = sc->faces = sc->mips = sc->samples = sc->count = 1;
    s->mn_px = malloc(VRM_W * VRM_H * 4);
    if (r == VK_SUCCESS && s->mn_px && vk_sc_view(s, sc, 0)) {
        s->mn_state = 1;
        return true;
    }
    XRLOG("menu: no picture for it (Vulkan %d): the menu in the headset and the performance view are off", r);
    menu_free(s);
    s->mn_state = -1;
    return false;
}

/* The picture drawn again, on its way to the GPU with this frame's work. */
static void panel_upload(ps5xr_session *s, VkCommandBuffer cb, int what)
{
    const VkImage img = s->mn_sc.images[0];
    uint32_t rows = VRM_H;
    if (what == PANEL_MENU)
        menu_draw(s->mn_px, VRM_W);
    else if (what == PANEL_WINDOW)
        window_draw(s->mn_px, VRM_W);
    else
        rows = (uint32_t)perf_draw(s->mn_px, VRM_W);
    s->mn_state = 2, s->mn_what = what;
    memcpy(s->mn_ptr, s->mn_px, VRM_W * 4 * rows);
    image_barrier(s, cb, img, 0, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
                  VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    VkBufferImageCopy copy;
    memset(&copy, 0, sizeof copy);
    copy.imageSubresource = (VkImageSubresourceLayers){VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.imageExtent = (VkExtent3D){VRM_W, rows, 1};
    s->vk.CmdCopyBufferToImage(cb, s->mn_buf, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
    image_barrier(s, cb, img, 0, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                  VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                  VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
}

/* This frame for the performance view, with what the one before it took. */
static void perf_note(ps5xr_session *s)
{
    psvr2_stats st;
    psvr2_get_stats(&st);
    const float made = frames_wanted() && s->lock_n > 1 ? (float)(frames_cost_us() / 1e3) : 0.0f;
    perf_frame(&(perf_measured){
        .now_us = psvr2_now_us(), .shown = st.frames > st.repeated ? st.frames - st.repeated : 0, .hz = psvr2_refresh_hz(),
        .game_gpu = s->perf.app_gpu_ms > 0 ? s->perf.app_gpu_ms : -1, .our_gpu = s->perf.comp_gpu_ms > 0 ? s->perf.comp_gpu_ms + made : -1,
        .game_cpu = s->perf.app_cpu_ms > 0 ? s->perf.app_cpu_ms : -1, .game_w = (int)s->app_w, .game_h = (int)s->app_h,
        .out_w = (int)s->eye_w, .out_h = (int)s->eye_h});
}

/* Its panel over everything the game sent, without the player's colour controls (it must stay readable): w x h of its
 * pixels, w_m metres wide. */
static void panel_jobs(ps5xr_session *s, xpose at, float w_m, int w, int h, const xpose eye[2], float *const tan[2],
                       pass_job *jobs, uint32_t *count)
{
    const float shape[4] = {w_m, w_m * (float)h / (float)w, 0, 0};
    XrSwapchainSubImage si;
    memset(&si, 0, sizeof si);
    si.imageRect.extent = (XrExtent2Di){w, h};
    for (int e = 0; e < 2 && *count < MAX_LAYER_PASSES; e++)
        if (eye_job(s, e, LP_QUAD, at, eye[e], shape, tan[e], &si, &s->mn_sc,
                    XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT | XR_COMPOSITION_LAYER_UNPREMULTIPLIED_ALPHA_BIT, NULL,
                    &jobs[*count]))
            jobs[(*count)++].pc.mode[1] |= LP_PLAIN;
}

/* The blinders (core/comfort.h) over both eyes' finished pictures, the same directions dark in each. sc: any of the
 * frame's swapchains, for the descriptor. */
static void blind_jobs(ps5xr_session *s, float blind, float *const tan[2], ps5xr_swapchain *sc, pass_job *jobs, uint32_t *count)
{
    float cone[2];
    cmf_cone(set_value(VRSET_BLINDERS), blind, cone);
    if (cone[1] <= 0.0f || s->blind_bad || *count + 2 > MAX_LAYER_PASSES)
        return;
    if (!s->lp_blind) {
        const VkResult r = layer_pipeline(s, 5, 0, &s->lp_blind);
        if (r != VK_SUCCESS) {
            XRLOG("compositor: no blinders (Vulkan %d)", r);
            s->blind_bad = true;
            s->lp_blind = VK_NULL_HANDLE;
            return;
        }
    }
    for (int e = 0; e < 2; e++) {
        pass_job *j = &jobs[(*count)++];
        memset(j, 0, sizeof *j);
        j->sc = sc;
        j->blind = true;
        j->pc.out_dim[0] = j->pc.rect[2] = s->eye_w;
        j->pc.out_dim[1] = j->pc.rect[3] = s->eye_h;
        j->pc.out_dim[2] = (uint32_t)e * s->eye_w;
        j->pc.out_dim[3] = 2 * s->eye_w;
        memcpy(j->pc.tan, tan[e], sizeof j->pc.tan);
        j->pc.shape[0] = cone[0], j->pc.shape[1] = cone[1];
        j->pc.mode[2] = s->tenbit;
        set_warp(s, e, &j->pc);
    }
}

/* The eye filled from a sub-image bigger than the output (a game's own supersampling): a linear
 * blit only reads 2 x 2 texels for each output pixel, which drops what the game rendered. */
static bool bigger_than_eye(const ps5xr_session *s, const XrSwapchainSubImage *si)
{
    return (uint32_t)si->imageRect.extent.width > s->eye_w || (uint32_t)abs(si->imageRect.extent.height) > s->eye_h;
}

static void shrink_job(const ps5xr_session *s, int e, const XrSwapchainSubImage *si, ps5xr_swapchain *sc,
                       pass_job *jobs, uint32_t *count)
{
    pass_job *j = &jobs[(*count)++];
    memset(j, 0, sizeof *j);
    layer_pass *pc = &j->pc;
    pc->out_dim[0] = s->eye_w;
    pc->out_dim[1] = s->eye_h;
    pc->out_dim[2] = (uint32_t)e * s->eye_w;
    pc->out_dim[3] = 2 * s->eye_w;
    pc->rect[2] = s->eye_w;
    pc->rect[3] = s->eye_h;
    pc->uv[0] = (float)si->imageRect.offset.x / (float)sc->width;
    pc->uv[1] = (float)si->imageRect.offset.y / (float)sc->height;
    pc->uv[2] = (float)si->imageRect.extent.width / (float)sc->width;
    pc->uv[3] = (float)si->imageRect.extent.height / (float)sc->height;
    pc->mode[0] = LP_SHRINK;
    pc->mode[1] = vk_decode_flag(sc->format);
    pc->mode[2] = (int32_t)(si->imageArrayIndex * sc->faces);
    j->sc = sc;
}

/* Every layer job, recorded after the projection copy into out_buf[buf]. */
/* This pass writes all of eye e, whatever was there. */
static bool covers_eye(ps5xr_session *s, const pass_job *j, uint32_t e)
{
    return j->sc && !j->inset && !j->blind && (j->pc.mode[1] & LP_ALIGNED) && j->pc.out_dim[2] == e * s->eye_w &&
           !j->pc.rect[0] && !j->pc.rect[1] && j->pc.rect[2] == s->eye_w && j->pc.rect[3] == s->eye_h &&
           (j->filtered ? s->fl_view : vk_sc_view(s, j->sc, (uint32_t)j->sc->last_released)) != VK_NULL_HANDLE;
}

static void record_layer_jobs(ps5xr_session *s, VkCommandBuffer cb, int buf, const pass_job *jobs, uint32_t count,
                              VkPipeline pipeline, VkPipeline inset)
{
    VkPipeline bound = VK_NULL_HANDLE;
    for (uint32_t i = 0; i < count; i++) {
        const pass_job *j = &jobs[i];
        const VkPipeline wanted = j->blind ? s->lp_blind : j->inset ? inset : pipeline;
        if (!wanted)
            continue;
        if (bound != wanted)
            s->vk.CmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, bound = wanted);
        const VkImage img = j->sc->images[j->sc->last_released];
        const VkImageView view = j->filtered ? s->fl_view : vk_sc_view(s, j->sc, (uint32_t)j->sc->last_released);
        if (!view)
            continue;
        VkDescriptorImageInfo ii = {VK_NULL_HANDLE, view,
                                    j->filtered ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet w = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w.dstSet = s->lp_sets[buf][i];
        w.dstBinding = 0;
        w.descriptorCount = 1;
        w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        w.pImageInfo = &ii;
        s->vk.UpdateDescriptorSets(s->vk_device, 1, &w, 0, NULL);
        /* The layer's image from the app's rendering, the output buffer from the copy or the pass before. */
        const VkImageSubresourceRange all = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, j->sc->layers * j->sc->faces};
        VkImageMemoryBarrier ib = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        ib.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        ib.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        ib.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        ib.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        ib.srcQueueFamilyIndex = ib.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        ib.image = img;
        ib.subresourceRange = all;
        VkMemoryBarrier mb = {VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT;
        mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
        s->vk.CmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1,
                                 &mb, 0, NULL, j->filtered ? 0 : 1, &ib);
        s->vk.CmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, s->lp_layout, 0, 1, &s->lp_sets[buf][i], 0,
                                    NULL);
        s->vk.CmdPushConstants(cb, s->lp_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof j->pc, &j->pc);
        s->vk.CmdDispatch(cb, (j->pc.rect[2] - j->pc.rect[0] + 7) / 8, (j->pc.rect[3] - j->pc.rect[1] + 7) / 8, 1);
        if (j->filtered)
            continue;
        ib.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
        ib.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        ib.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        ib.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        s->vk.CmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                 0, 0, NULL, 0, NULL, 1, &ib);
    }
}

static void osd_draw(ps5xr_session *s, int buf);

/* -- the picture check (xr_internal.h picture_check) ------------------------------ */
picture_check g_picture;

uint32_t pic_bytes(VkFormat f)
{
    switch (f) {
    case VK_FORMAT_R8G8B8A8_UNORM: case VK_FORMAT_R8G8B8A8_SRGB: case VK_FORMAT_B8G8R8A8_UNORM:
    case VK_FORMAT_B8G8R8A8_SRGB: case VK_FORMAT_A2B10G10R10_UNORM_PACK32:
        return 4;
    case VK_FORMAT_R16G16B16A16_SFLOAT:
        return 8;
    default:
        return 0;
    }
}

static float half_to_float(uint16_t h)
{
    const uint32_t e = (h >> 10) & 31, m = h & 1023;
    const float v = e == 0 ? ldexpf((float)m, -24) : e == 31 ? 65504.0f : ldexpf((float)(m | 1024), (int)e - 25);
    return h & 0x8000 ? -v : v;
}

static int srgb_byte(float linear)
{
    const float x = linear <= 0.0f ? 0.0f : linear >= 1.0f ? 1.0f : linear;
    const float v = x <= 0.0031308f ? 12.92f * x : 1.055f * powf(x, 1.0f / 2.4f) - 0.055f;
    return (int)(v * 255.0f + 0.5f);
}

int pic_luma(VkFormat f, const uint8_t *px)
{
    int r, g, b;
    switch (f) {
    case VK_FORMAT_R8G8B8A8_UNORM: case VK_FORMAT_R8G8B8A8_SRGB:
        r = px[0], g = px[1], b = px[2];
        break;
    case VK_FORMAT_B8G8R8A8_UNORM: case VK_FORMAT_B8G8R8A8_SRGB:
        r = px[2], g = px[1], b = px[0];
        break;
    case VK_FORMAT_A2B10G10R10_UNORM_PACK32: {
        uint32_t v;
        memcpy(&v, px, 4);
        r = (int)((v & 1023) * 255 / 1023), g = (int)(((v >> 10) & 1023) * 255 / 1023), b = (int)(((v >> 20) & 1023) * 255 / 1023);
        break;
    }
    case VK_FORMAT_R16G16B16A16_SFLOAT: { /* linear light: encoded as the headset gets it */
        uint16_t c[3];
        memcpy(c, px, 6);
        r = srgb_byte(half_to_float(c[0])), g = srgb_byte(half_to_float(c[1])), b = srgb_byte(half_to_float(c[2]));
        break;
    }
    default:
        return -1;
    }
    return (54 * r + 183 * g + 19 * b + 128) >> 8; /* Rec. 709 weights */
}

static bool pic_buffer(ps5xr_session *s)
{
    if (s->pic_ptr)
        return true;
    VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = 2 * PIC_GRID * PIC_GRID * 8;
    bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (s->vk.CreateBuffer(s->vk_device, &bi, NULL, &s->pic_buf) != VK_SUCCESS)
        return false;
    VkMemoryRequirements mr;
    s->vk.GetBufferMemoryRequirements(s->vk_device, s->pic_buf, &mr);
    const int32_t type = vk_memory_type(s, mr.memoryTypeBits,
                                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, 0);
    VkMemoryAllocateInfo ma = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ma.allocationSize = mr.size;
    ma.memoryTypeIndex = (uint32_t)type;
    if (type < 0 || s->vk.AllocateMemory(s->vk_device, &ma, NULL, &s->pic_mem) != VK_SUCCESS ||
        s->vk.BindBufferMemory(s->vk_device, s->pic_buf, s->pic_mem, 0) != VK_SUCCESS ||
        s->vk.MapMemory(s->vk_device, s->pic_mem, 0, VK_WHOLE_SIZE, 0, &s->pic_ptr) != VK_SUCCESS) {
        if (s->pic_mem)
            s->vk.FreeMemory(s->vk_device, s->pic_mem, NULL);
        s->vk.DestroyBuffer(s->vk_device, s->pic_buf, NULL);
        s->pic_buf = VK_NULL_HANDLE, s->pic_mem = VK_NULL_HANDLE, s->pic_ptr = NULL;
        return false;
    }
    return true;
}

/* 256 one-pixel copies per eye from the game's eye image into the check's buffer */
static void pic_record(ps5xr_session *s, VkCommandBuffer cb, ps5xr_swapchain *const src[2],
                       const XrCompositionLayerProjection *proj)
{
    for (int e = 0; e < 2; e++) {
        const XrSwapchainSubImage *si = &proj->views[e].subImage;
        ps5xr_swapchain *sc = src[e];
        VkImage img = sc->images[sc->last_released];
        VkBufferImageCopy regions[PIC_GRID * PIC_GRID];
        /* an upside-down image has a negative height, counted up from its offset: read inside it, top row first */
        const int32_t w = si->imageRect.extent.width, h = si->imageRect.extent.height;
        for (int y = 0; y < PIC_GRID; y++)
            for (int x = 0; x < PIC_GRID; x++) {
                VkBufferImageCopy *r = &regions[y * PIC_GRID + x];
                memset(r, 0, sizeof *r);
                r->bufferOffset = (VkDeviceSize)(e * PIC_GRID * PIC_GRID + y * PIC_GRID + x) * 8;
                r->imageSubresource = (VkImageSubresourceLayers){VK_IMAGE_ASPECT_COLOR_BIT, 0, si->imageArrayIndex, 1};
                r->imageOffset = (VkOffset3D){si->imageRect.offset.x + (int32_t)((2 * x + 1) * w / (2 * PIC_GRID)),
                                              si->imageRect.offset.y + (int32_t)((2 * y + 1) * h / (2 * PIC_GRID)), 0};
                r->imageExtent = (VkExtent3D){1, 1, 1};
            }
        image_barrier(s, cb, img, si->imageArrayIndex, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                      VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_MEMORY_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                      VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        s->vk.CmdCopyImageToBuffer(cb, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, s->pic_buf, PIC_GRID * PIC_GRID, regions);
        image_barrier(s, cb, img, si->imageArrayIndex, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                      VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_ACCESS_TRANSFER_READ_BIT,
                      VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                      VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
    }
}

/* What was sent (the output, RGBA bytes, both eyes side by side) and what the game drew, after the fence. */
static void pic_report(ps5xr_session *s, int buf, ps5xr_swapchain *const src[2], bool read_src, uint32_t layers,
                       bool projection, uint64_t frame)
{
    picture_check p;
    memset(&p, 0, sizeof p);
    p.frame = frame;
    p.src_read = read_src;
    const uint8_t *out = (const uint8_t *)s->out_ptr[buf];
    const size_t row = (size_t)s->eye_w * 2 * 4;
    for (int e = 0; e < 2; e++) {
        unsigned sum = 0, ssum = 0;
        for (int y = 0; y < PIC_GRID; y++)
            for (int x = 0; x < PIC_GRID; x++) {
                const uint32_t px = (uint32_t)e * s->eye_w + (2u * x + 1) * s->eye_w / (2 * PIC_GRID);
                const uint32_t py = (2u * y + 1) * s->eye_h / (2 * PIC_GRID);
                const int l = pic_luma(s->tenbit ? VK_FORMAT_A2B10G10R10_UNORM_PACK32 : VK_FORMAT_R8G8B8A8_UNORM,
                                       out + py * row + px * 4);
                sum += (unsigned)l;
                if (l > p.out_max[e])
                    p.out_max[e] = (uint8_t)l;
                if (read_src) {
                    const uint8_t *in = (const uint8_t *)s->pic_ptr + (size_t)(e * PIC_GRID * PIC_GRID + y * PIC_GRID + x) * 8;
                    const int m = pic_luma(src[e]->format, in);
                    ssum += (unsigned)(m < 0 ? 0 : m);
                    if (m > p.src_max[e])
                        p.src_max[e] = (uint8_t)m;
                }
            }
        p.out_mean[e] = (float)sum / (PIC_GRID * PIC_GRID);
        p.src_mean[e] = (float)ssum / (PIC_GRID * PIC_GRID);
    }
    g_picture = p;
    char game[96];
    if (!projection)
        snprintf(game, sizeof game, "no projection layer (%u layers)", layers);
    else if (!read_src)
        snprintf(game, sizeof game, "game's image not read (format %d, %u samples)", (int)src[0]->format, src[0]->samples);
    else
        snprintf(game, sizeof game, "game drew %.0f/%u and %.0f/%u", (double)p.src_mean[0], p.src_max[0],
                 (double)p.src_mean[1], p.src_max[1]);
    XRLOG("picture: frame %lu, sent %.0f/%u and %.0f/%u (mean/brightest of 255, left and right), %s, %u layers",
          (unsigned long)frame, (double)p.out_mean[0], p.out_max[0], (double)p.out_mean[1], p.out_max[1], game, layers);
}

/* The GPU is done with a composed picture: waits for it, and reads what it took. */
static uint64_t g_composed; /* pictures composed since the start, for the log */
static VkResult compose_done(ps5xr_session *s, int buf, uint32_t slot, bool timed, uint32_t njobs, uint64_t sent)
{
    const uint64_t t0 = psvr2_now_us();
    const VkResult r = s->vk.WaitForFences(s->vk_device, 1, &s->fence[buf], VK_TRUE, 500000000ull);
    const uint64_t waited = psvr2_now_us() - t0;
    static uint64_t worst;
    if (waited > worst)
        worst = waited;
    cost_add(FC_GPU, waited);
    if (r == VK_SUCCESS && timed)
        timing_read(s, slot);
    /* sent: when the picture was handed over, if that was just now. What it took longer than its own work, the GPU was
     * still at the game's: a game whose GPU isn't done by then is held up by it, one near 0 by its threads. */
    if (r == VK_SUCCESS && timed && sent)
        cost_behind((float)(t0 + waited - sent) / 1000.0f - s->perf.comp_gpu_ms);
    if (++g_composed % 900 == 1)
        XRLOG("compositor: frame %lu, GPU wait %.2f ms (worst %.2f), %u layer passes; GPU app %.2f ms, ours %.2f ms",
              (unsigned long)g_composed, waited / 1000.0, worst / 1000.0, njobs, (double)s->perf.app_gpu_ms,
              (double)s->perf.comp_gpu_ms);
    if (r != VK_SUCCESS)
        XRLOG("compositor: fence -> %d", r);
    return r;
}

/* A field of view whose down is above its up is a picture drawn upside down ("the content of the view must be flipped
 * vertically", XrFovf). The base's tangents are the frustum Hmd2 gets and its rows go out as they are, so it is turned
 * back here: the same view with its angles in order, its image read from the bottom. */
static const XrCompositionLayerProjection *base_upright(const XrCompositionLayerProjection *p,
                                                        XrCompositionLayerProjection *copy, XrCompositionLayerProjectionView v[4])
{
    bool over = false;
    for (uint32_t i = 0; i < p->viewCount && i < 4; i++)
        over |= p->views[i].fov.angleUp < p->views[i].fov.angleDown;
    if (!over || p->viewCount > 4)
        return p;
    memcpy(v, p->views, p->viewCount * sizeof *v);
    for (uint32_t i = 0; i < p->viewCount; i++) {
        if (!(v[i].fov.angleUp < v[i].fov.angleDown))
            continue;
        const float up = v[i].fov.angleUp;
        v[i].fov.angleUp = v[i].fov.angleDown, v[i].fov.angleDown = up;
        XrRect2Di *const r = &v[i].subImage.imageRect;
        r->offset.y += r->extent.height, r->extent.height = -r->extent.height;
    }
    *copy = *p;
    copy->views = v;
    return copy;
}

/* How the game's picture is turned, beside the headset (Into the Radius 2 765 "upside down": nothing in the log said
 * whether the game drew it so): the way its left view looks and its top points, at the time it was drawn for, its field
 * of view and image as the game gave them. Once, and when it turns over or back. */
static void views_turned(ps5xr_session *s, const XrFrameEndInfo *info, const XrCompositionLayerProjection *given, xpose view)
{
    static int was = -1;
    static unsigned said;
    float tan[4], q[3], look[3], top[3];
    xpose head;
    sess_eye_view(s, info->displayTime, 0, &head, tan);
    const xpose rel = xp_mul(xp_inv(head), view);
    xq_rot(rel.q, (const float[3]){0, 0, -1}, look);
    xq_rot(rel.q, (const float[3]){0, 1, 0}, top);
    xq_rot(head.q, (const float[3]){0, 1, 0}, q);
    const XrFovf *const f = &given->views[0].fov;
    const XrRect2Di *const r = &given->views[0].subImage.imageRect;
    const bool fov_over = f->angleUp < f->angleDown, image_over = r->extent.height < 0;
    const int now = (top[1] < 0.0f) | fov_over << 1 | image_over << 2 | (q[1] < 0.0f) << 3;
    if (now == was || said >= 16)
        return;
    was = now;
    said++;
    const float ahead = fminf(fmaxf(-look[2], -1.0f), 1.0f);
    XRLOG("compositor: the game's picture: drawn %.1f degrees from where the headset looks, its top %.0f degrees from the "
          "headset's%s; field of view up %.1f down %.1f degrees%s; image %dx%d at %d,%d%s; the headset itself is %s",
          (double)(acosf(ahead) * 57.29578f), (double)fabsf(atan2f(-top[0], top[1]) * 57.29578f), top[1] < 0.0f ? " (UPSIDE DOWN)" : "",
          (double)(f->angleUp * 57.29578f), (double)(f->angleDown * 57.29578f), fov_over ? " (flipped)" : "", r->extent.width,
          r->extent.height, r->offset.x, r->offset.y, image_over ? " (flipped)" : "",
          q[1] < 0.0f ? "UPSIDE DOWN" : q[1] < 0.5f ? "on its side" : "upright");
}

XrResult vk_compose(ps5xr_session *s, const XrFrameEndInfo *info, int *buf_out, float tan_l[4], float tan_r[4],
                    xpose view_pose[2], XrSpace *view_space)
{
    *buf_out = -1;
    *view_space = XR_NULL_HANDLE;
    if (!s->out_started)
        return XR_SUCCESS;
    if (s->in_flight >= 0) { /* turbo: the frame before has had this one's time to finish; never two at once */
        const VkResult r = compose_done(s, s->in_flight, s->in_flight_slot, s->in_flight_timed, 0, 0);
        s->in_flight = -1;
        if (r == VK_ERROR_DEVICE_LOST)
            return XR_ERROR_SESSION_LOST;
    }
    /* The first projection layer is the base: its views are the frustum Hmd2 gets, and its
     * pictures are copied as they are. A frame without one (a loading screen of quads) gets the
     * headset's own views over black. Layers before the base are under an opaque picture. */
    const XrCompositionLayerProjection *proj = NULL, *given = NULL;
    XrCompositionLayerProjection turned;
    XrCompositionLayerProjectionView turned_views[4];
    uint32_t first = 0;
    for (uint32_t i = 0; i < info->layerCount && !proj; i++)
        if (info->layers[i]->type == XR_TYPE_COMPOSITION_LAYER_PROJECTION) {
            given = (const XrCompositionLayerProjection *)info->layers[i];
            proj = base_upright(given, &turned, turned_views);
            first = i;
        }
    /* QSSR for a game that has no upscaler (xr_qssr.h): from here on the finished pictures are the game's */
    const XrCompositionLayerProjection *const own = proj;
    ps5xr_swapchain *own_sc[2] = {NULL, NULL};
    qsr_frame staged = {.drawn = false};
    if (proj && (proj->viewCount == 2 || (s->quad && proj->viewCount == 4))) {
        for (int e = 0; e < 2; e++) {
            const XrResult r = vk_sub_image(&proj->views[e].subImage, &own_sc[e]);
            if (XR_FAILED(r))
                return r;
        }
        if (qsr_stage(s, info, proj, proj->viewCount == 4, &staged))
            proj = &staged.layer;
    }
    float *const tan[2] = {tan_l, tan_r};
    xpose eye[2]; /* the output eyes, tracker space */
    ps5xr_swapchain *src[2] = {NULL, NULL};
    /* quad views: the sharp parts' pictures and tangents; the player's filters are for them, where the detail is */
    const bool four = proj && s->quad && proj->viewCount == 4, quad = four || (proj == &staged.layer && staged.part);
    ps5xr_swapchain *sharp[2] = {NULL, NULL};
    float part[2][4];
    if (proj) {
        if (proj->viewCount != 2 && !quad)
            return XR_ERROR_VALIDATION_FAILURE;
        xpose space;
        if (!sess_locate_handle(s, proj->space, info->displayTime, &space))
            return XR_ERROR_HANDLE_INVALID;
        for (int e = 0; e < 2; e++) {
            XrResult r = vk_sub_image(&proj->views[e].subImage, &src[e]);
            if (XR_FAILED(r))
                return r;
            vk_tangents(&proj->views[e].fov, tan[e]);
            view_pose[e] = xp_from_xr(&proj->views[e].pose);
            eye[e] = xp_mul(space, view_pose[e]);
            if (!quad)
                continue;
            const XrCompositionLayerProjectionView *const v = &proj->views[2 + e];
            if (XR_FAILED(r = vk_sub_image(&v->subImage, &sharp[e])))
                return r;
            vk_tangents(&v->fov, part[e]);
            if (proj == own)
                sess_quad_drawn(s, info->displayTime, e, xp_mul(space, xp_from_xr(&v->pose)), part[e]);
            if (!(part[e][0] + part[e][1] > 1e-3f) || !(part[e][2] + part[e][3] > 1e-3f))
                return XR_ERROR_VALIDATION_FAILURE;
        }
        *view_space = proj->space;
        views_turned(s, info, given, eye[0]);
        static bool said_under;
        if (first && !said_under) {
            said_under = true;
            XRLOG("compositor: %u layer(s) under the projection layer not composed", first);
        }
    } else {
        for (int e = 0; e < 2; e++) {
            sess_eye_view(s, info->displayTime, e, &eye[e], tan[e]);
            view_pose[e] = eye[e];
        }
    }
    /* A base with a colour scale or bias (a fade) goes through the layer pass too, over black. */
    const bool base_scaled = proj && !is_identity(scale_bias_of((const XrCompositionLayerBaseHeader *)proj));
    pass_job jobs[MAX_LAYER_PASSES];
    uint32_t njobs = 0;
    filter_job fjobs[2];
    uint32_t nfjobs = 0;
    /* What the game really renders: a game's own quality scaling draws into part of a bigger texture
     * (The Lab: a 5552x2866 allocation) and moves that window, so the swapchain's size says little. */
    if (proj) {
        const XrExtent2Di extent = own->views[0].subImage.imageRect.extent;
        s->app_w = (uint32_t)extent.width;
        s->app_h = (uint32_t)abs(extent.height);
        if (four) { /* a whole picture as fine as the sharp part is */
            const XrExtent2Di fine = own->views[2].subImage.imageRect.extent;
            s->app_w = (uint32_t)((float)fine.width * (tan[0][0] + tan[0][1]) / (part[0][0] + part[0][1]));
            s->app_h = (uint32_t)((float)abs(fine.height) * (tan[0][2] + tan[0][3]) / (part[0][2] + part[0][3]));
        }
        static XrExtent2Di said;
        static unsigned changes;
        if ((extent.width != said.width || extent.height != said.height) && changes < 256) {
            said = extent;
            changes++;
            XRLOG("compositor: eye image %dx%d of a %ux%u swapchain, output %ux%u", extent.width, extent.height,
                  own_sc[0]->width, own_sc[0]->height, s->eye_w, s->eye_h);
            if (four)
                XRLOG("compositor: quad views, the sharp part %dx%d, as fine as a whole picture of %ux%u",
                      own->views[2].subImage.imageRect.extent.width, own->views[2].subImage.imageRect.extent.height,
                      s->app_w, s->app_h);
        }
    }
    /* The player's picture settings (xr_set.h, live): sharpening and smooth edges on the game's own picture,
     * then layer.comp's second pipeline for the rest. */
    psvr2_pose panel;
    bool redraw = false, recentre = false, aimed[2];
    float rays[2][6];
    for (int hand = 0; hand < 2; hand++)
        aimed[hand] = sess_aim_ray(s, hand, rays[hand]);
    menu_aims(rays, aimed); /* the game's window (core/winview.h): the hand is its mouse */
    const bool menu = menu_frame(psvr2_now_us(), &sess_head(s, info->displayTime)->device, &panel, &redraw, &recentre) &&
                      make_layer_pass(s) && make_menu(s);
    feel_frame(psvr2_now_us());
    if ((menu_open() || menu_window_shown()) && !menu)
        menu_start(); /* no picture: closed again, the game keeps its controllers */
    if (recentre)
        sess_recenter(s, true);
    if (set_poll(psvr2_now_us()) && s->tenbit != (set_value(VRSET_TENBIT) != 0.0f))
        XRLOG("settings: 8 or 10 bits a channel changes at the next start");
    if (info->layerCount)
        perf_note(s);
    const bool view = !menu && perf_level() && info->layerCount && make_layer_pass(s) && make_menu(s);
    const int what = menu ? (menu_window_shown() ? PANEL_WINDOW : PANEL_MENU) : view ? PANEL_PERF : PANEL_NONE;
    if (what && (s->mn_what != what || (view && perf_new())))
        redraw = true;
    const float *const set = set_values();
    const bool look = (s->tenbit || look_wanted(set)) && make_layer_pass(s) && make_look(s);
    ps5xr_swapchain *const *const fine = quad ? sharp : src;
    const XrCompositionLayerProjectionView *const fine_view = !proj ? NULL : quad ? proj->views + 2 : proj->views;
    bool filter = proj && (set[VRSET_SHARPEN] > 0.0f || set[VRSET_SMOOTH] > 0.0f) && fine[0]->samples == 1 &&
                  fine[1]->samples == 1;
    if (filter) {
        const XrExtent2Di a = fine_view[0].subImage.imageRect.extent, b = fine_view[1].subImage.imageRect.extent;
        filter = make_filter(s, (uint32_t)(a.width > b.width ? a.width : b.width),
                             (uint32_t)(abs(a.height) > abs(b.height) ? abs(a.height) : abs(b.height))) &&
                 vk_sc_view(s, fine[0], (uint32_t)fine[0]->last_released) && vk_sc_view(s, fine[1], (uint32_t)fine[1]->last_released);
    }
    /* Where those two are whole: all of the picture, around the gaze or in the middle (gaze.h). */
    float area[4];
    const bool narrow = set[VRSET_AREA] >= 1.0f && (set[VRSET_SHARPEN] > 0.0f || set[VRSET_UPSCALE] >= 2.0f);
    gaze_state gaze = {0};
    if (narrow && set[VRSET_AREA] < 2.0f)
        gaze = sess_gaze(s);
    gaze_cone(area, narrow ? set[VRSET_AREA] : 0.0f, set[VRSET_AREASIZE], &gaze, 0);
    /* The blinders, over a game's own views only: a frame without any is a flat screen or a loading picture. */
    const float blind = comfort_blind(psvr2_now_us());
    const bool blinds = blind > 0.0f && proj && src[0]->samples == 1;
    /* A warped output (and the debug grid) is drawn pixel by pixel, the first projection layer included. */
    const bool route_base = proj && (s->warp[0][0].strength > 0.0f || s->grid_deg != 0 || look || filter);
    bool shrink[2] = {false, false};
    if (proj && !base_scaled && !route_base)
        for (int e = 0; e < 2; e++)
            shrink[e] = bigger_than_eye(s, &proj->views[e].subImage);
    const bool want = shrink[0] || shrink[1] || route_base ||
                      (proj ? info->layerCount > first + 1 || base_scaled : info->layerCount > 0) || what || blinds || quad;
    const bool passes = want && make_layer_pass(s);
    const bool copy_base = proj && !(passes && (base_scaled || route_base));
    if (!passes)
        shrink[0] = shrink[1] = false;
    for (int e = 0; e < 2; e++)
        if (shrink[e]) {
            shrink_job(s, e, &proj->views[e].subImage, src[e], jobs, &njobs);
            static bool said_shrink;
            if (!said_shrink) {
                said_shrink = true;
                XRLOG("compositor: first projection layer %dx%d filtered down to %ux%u", proj->views[e].subImage.imageRect.extent.width,
                      proj->views[e].subImage.imageRect.extent.height, s->eye_w, s->eye_h);
            }
        }
    if (passes)
        for (uint32_t i = proj ? first : 0; i < info->layerCount; i++) {
            const bool base = proj && i == first;
            uint32_t before = njobs;
            const XrCompositionLayerBaseHeader *const l = base ? (const XrCompositionLayerBaseHeader *)proj : info->layers[i];
            XrResult r = base && copy_base ? XR_SUCCESS : layer_jobs(s, info, l, base, eye, tan, jobs, &njobs);
            if (XR_FAILED(r))
                return r;
            if (!base)
                continue;
            for (uint32_t k = before; k < njobs; k++)
                jobs[k].pc.mode[3] = s->grid_deg;
            if (quad) {
                before = njobs;
                for (int e = 0; e < 2; e++)
                    inset_job(s, e, part[e], tan[e], &proj->views[2 + e].subImage, sharp[e],
                              scale_bias_of(info->layers[i]), &jobs[njobs++]);
            }
            if (filter && njobs == before + 2)
                for (int e = 0; e < 2; e++) {
                    /* the compare view changes sides straight ahead, the same direction in both eyes */
                    const float *const t = quad ? part[e] : tan[e];
                    const float split = set[VRSET_COMPARE] != 0.0f ? t[0] / (t[0] + t[1]) : 0.0f;
                    filter_job_of(s, e, &fine_view[e], fine[e], set, split, area, &jobs[before + (uint32_t)e], &fjobs[nfjobs++]);
                }
        }
    if (blinds && passes)
        blind_jobs(s, blind, tan, src[0], jobs, &njobs);
    if (menu && passes) {
        const xpose at = {{panel.quat[0], panel.quat[1], panel.quat[2], panel.quat[3]}, {panel.pos[0], panel.pos[1], panel.pos[2]}};
        panel_jobs(s, at, VRM_SIZE_M, VRM_W, VRM_H, eye, tan, jobs, &njobs);
    }
    if (view && passes) { /* in front of the head the game drew for, so it stands still in the picture */
        const int rows = perf_rows();
        const float down = PRF_LOW_M + 0.5f * (float)rows * PRF_M_PER_PX;
        xpose at = eye[0];
        for (int i = 0; i < 3; i++)
            at.p[i] = 0.5f * (eye[0].p[i] + eye[1].p[i]);
        at = xp_mul(at, (xpose){{0, 0, 0, 1}, {0, -down, -PRF_AWAY_M}});
        panel_jobs(s, at, PRF_W * PRF_M_PER_PX, PRF_W, rows, eye, tan, jobs, &njobs);
    }
    if (!proj && !njobs)
        return XR_SUCCESS;

    memcpy(s->out_eye, eye, sizeof eye);
    s->turns_now = ET_BOTH;
    if (proj && !four && frames_on() && set[VRSET_EYES] != 0.0f) {
        const int was = s->turns.mode;
        s->turns_now = et_frame(&s->turns, (const uint32_t[2]){own_sc[0]->releases, own_sc[1]->releases},
                                (const uint64_t[2]){own_sc[0]->released_us, own_sc[1]->released_us}, own_sc[0] == own_sc[1], psvr2_now_us());
        if (s->turns.mode != was)
            XRLOG("eyes: the game draws %s", s->turns.mode == ET_PAIR ? "one eye after the other, a frame for both: filled in"
                  : s->turns.mode == ET_EACH ? "one eye a frame: filled in" : "both at once");
    }
    const int buf = frames_on() ? frames_take() : s->out_index;
    s->out_index = (buf + 1) % s->out_count;
    VkCommandBuffer cb = s->cmd[buf];
    s->vk.ResetCommandBuffer(cb, 0);
    VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    s->vk.BeginCommandBuffer(cb, &bi);
    const bool timed = s->ts_pool && s->ts_begun;
    if (timed && !staged.timed)
        s->vk.CmdWriteTimestamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, s->ts_pool, s->ts_slot * 3 + 1);
    if (staged.drawn)
        qsr_give(s, cb);
    const VkPipelineStageFlags prior = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    const VkAccessFlags prior_access = VK_ACCESS_MEMORY_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    for (int e = 0; e < 2 && copy_base; e++) {
        if (shrink[e])
            continue;
        const XrSwapchainSubImage *si = &proj->views[e].subImage;
        ps5xr_swapchain *sc = src[e];
        VkImage img = sc->images[sc->last_released];
        const uint32_t layer = si->imageArrayIndex;
        const bool direct = rgba_order(sc->format) && sc->samples == 1 &&
                            (uint32_t)si->imageRect.extent.width == s->eye_w &&
                            (uint32_t)si->imageRect.extent.height == s->eye_h;
        image_barrier(s, cb, img, layer, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                      prior_access, VK_ACCESS_TRANSFER_READ_BIT, prior, VK_PIPELINE_STAGE_TRANSFER_BIT);
        VkBufferImageCopy copy;
        memset(&copy, 0, sizeof copy);
        copy.bufferOffset = (VkDeviceSize)e * s->eye_w * 4;
        copy.bufferRowLength = s->eye_w * 2;
        copy.bufferImageHeight = s->eye_h;
        copy.imageExtent = (VkExtent3D){s->eye_w, s->eye_h, 1};
        if (direct) {
            copy.imageSubresource = (VkImageSubresourceLayers){VK_IMAGE_ASPECT_COLOR_BIT, 0, layer, 1};
            copy.imageOffset = (VkOffset3D){si->imageRect.offset.x, si->imageRect.offset.y, 0};
            s->vk.CmdCopyImageToBuffer(cb, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, s->out_buf[buf], 1, &copy);
        } else {
            /* Scale and swizzle through the scratch image (same sRGB-ness, so
             * the stored values stay as the app wrote them). */
            /* Float images hold linear light, so they are encoded to sRGB on the
             * way into the scratch image. */
            const bool srgb = sc->format == VK_FORMAT_R8G8B8A8_SRGB || sc->format == VK_FORMAT_B8G8R8A8_SRGB ||
                              sc->format == VK_FORMAT_R16G16B16A16_SFLOAT;
            if (XR_FAILED(make_scratch(s, srgb ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM))) {
                s->vk.EndCommandBuffer(cb);
                return XR_ERROR_RUNTIME_FAILURE;
            }
            image_barrier(s, cb, s->scratch, (uint32_t)e, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                          VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                          VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
            VkImageBlit blit;
            memset(&blit, 0, sizeof blit);
            blit.srcSubresource = (VkImageSubresourceLayers){VK_IMAGE_ASPECT_COLOR_BIT, 0, layer, 1};
            blit.srcOffsets[0] = (VkOffset3D){si->imageRect.offset.x, si->imageRect.offset.y, 0};
            blit.srcOffsets[1] = (VkOffset3D){si->imageRect.offset.x + si->imageRect.extent.width,
                                              si->imageRect.offset.y + si->imageRect.extent.height, 1};
            blit.dstSubresource = (VkImageSubresourceLayers){VK_IMAGE_ASPECT_COLOR_BIT, 0, (uint32_t)e, 1};
            blit.dstOffsets[1] = (VkOffset3D){(int32_t)s->eye_w, (int32_t)s->eye_h, 1};
            s->vk.CmdBlitImage(cb, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, s->scratch,
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
            image_barrier(s, cb, s->scratch, (uint32_t)e, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                          VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                          VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
            copy.imageSubresource = (VkImageSubresourceLayers){VK_IMAGE_ASPECT_COLOR_BIT, 0, (uint32_t)e, 1};
            s->vk.CmdCopyImageToBuffer(cb, s->scratch, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, s->out_buf[buf], 1, &copy);
        }
        image_barrier(s, cb, img, layer, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                      VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                      VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
    }
    /* An aligned first layer writes every pixel of both eyes itself (layer.comp): nothing to clear under it, and 94 MB of
     * zeroes a frame cost the GPU as much as a good part of the pass. */
    const bool whole = njobs >= 2 && covers_eye(s, &jobs[0], 0) && covers_eye(s, &jobs[1], 1);
    if (!copy_base && !whole)
        s->vk.CmdFillBuffer(cb, s->out_buf[buf], 0, VK_WHOLE_SIZE, 0);
    /* the picture check (xr_internal.h): due every picture_check seconds */
    const uint64_t pic_now = psvr2_now_us();
    const float pic_every = cfg_float("picture_check", 10.0f);
    const bool pic_due = pic_every >= 0.0f && (!s->pic_at_us || pic_now - s->pic_at_us >= (uint64_t)(pic_every * 1e6f));
    const bool pic_src = pic_due && proj && own_sc[0]->samples == 1 && own_sc[1]->samples == 1 && pic_bytes(own_sc[0]->format) &&
                         pic_bytes(own_sc[1]->format) && pic_buffer(s);
    if (pic_src)
        pic_record(s, cb, own_sc, own);
    if (nfjobs)
        record_filter_jobs(s, cb, fjobs, nfjobs);
    if (what && (redraw || s->mn_state == 1))
        panel_upload(s, cb, what);
    if (njobs) {
        if (look) {
            const float ahead[2] = {tan[0][0] / (tan[0][0] + tan[0][1]), tan[1][0] / (tan[1][0] + tan[1][1])};
            look_fill(s, buf, set, ahead, area);
        }
        record_layer_jobs(s, cb, buf, jobs, njobs, look ? look_pipeline(s, quad ? 1.0f : set[VRSET_UPSCALE]) : s->lp_pipeline,
                          quad ? inset_pipeline(s, look, set[VRSET_UPSCALE]) : VK_NULL_HANDLE);
    }
    VkBufferMemoryBarrier bb = {VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
    bb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    bb.dstAccessMask = VK_ACCESS_HOST_READ_BIT | VK_ACCESS_MEMORY_READ_BIT;
    bb.srcQueueFamilyIndex = bb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    bb.buffer = s->out_buf[buf];
    bb.size = VK_WHOLE_SIZE;
    VkBufferMemoryBarrier bbs[2] = {bb, bb};
    bbs[1].buffer = s->pic_buf;
    s->vk.CmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                             VK_PIPELINE_STAGE_HOST_BIT | VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, pic_src ? 2 : 1,
                             bbs, 0, NULL);
    if (timed)
        s->vk.CmdWriteTimestamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, s->ts_pool, s->ts_slot * 3 + 2);
    s->vk.EndCommandBuffer(cb);
    s->vk.ResetFences(s->vk_device, 1, &s->fence[buf]);
    VkSubmitInfo sub = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
    sub.commandBufferCount = 1;
    sub.pCommandBuffers = &cb;
    const uint64_t sent = psvr2_now_us();
    VkResult r = s->vk.QueueSubmit(s->queue, 1, &sub, s->fence[buf]);
    cost_add(FC_HAND, psvr2_now_us() - sent);
    if (r != VK_SUCCESS) {
        XRLOG("compositor: submit -> %d", r);
        return r == VK_ERROR_DEVICE_LOST ? XR_ERROR_SESSION_LOST : XR_ERROR_RUNTIME_FAILURE;
    }
    gpustart_frame();
    s->ts_begun = false;
    if (set[VRSET_TURBO] != 0.0f && frames_on() && !pic_due) {
        /* the game goes on with its next frame while the GPU finishes this one; its picture is shown when it has
         * (xr_frames.c). Swapchain images the game draws into next are behind this on the same queue. */
        s->in_flight = buf;
        s->in_flight_slot = s->ts_slot;
        s->in_flight_timed = timed;
        *buf_out = buf;
        return XR_SUCCESS;
    }
    /* The app's frame and the copy finish before Hmd2 is told about it. */
    r = compose_done(s, buf, s->ts_slot, timed, njobs, sent);
    if (r != VK_SUCCESS)
        return r == VK_ERROR_DEVICE_LOST ? XR_ERROR_SESSION_LOST : XR_SUCCESS;
    if (pic_due) {
        s->pic_at_us = pic_now;
        pic_report(s, buf, own_sc, pic_src, info->layerCount, proj != NULL, g_composed);
    }
    osd_draw(s, buf);
    *buf_out = buf;
    return XR_SUCCESS;
}

/* debug port "osdbar <y>": a full-width white bar at y (a fraction of the eye's height) in both eyes,
 * to find which rows the TV mirror shows; < 0 = none */
float g_osd_bar = -1.0f;

static void osd_draw(ps5xr_session *s, int buf)
{
    if (g_osd_bar >= 0.0f && g_osd_bar < 1.0f && s->out_ptr[buf] && s->eye_w) {
        uint32_t *pix = (uint32_t *)s->out_ptr[buf];
        const uint32_t y0 = (uint32_t)(g_osd_bar * (float)s->eye_h);
        for (uint32_t y = y0; y < y0 + 8 && y < s->eye_h; y++)
            for (uint32_t x = 0; x < 2 * s->eye_w; x++)
                pix[(uint64_t)y * 2 * s->eye_w + x] = 0xffffffffu;
    }
}

/* -- exports ----------------------------------------------------------------------- */
PFN_xrGetVulkanGraphicsRequirements2KHR ps5xr_xrGetVulkanGraphicsRequirements2KHR =
    (PFN_xrGetVulkanGraphicsRequirements2KHR)x_GetVulkanGraphicsRequirementsKHR;
PFN_xrGetVulkanGraphicsRequirementsKHR ps5xr_xrGetVulkanGraphicsRequirementsKHR = x_GetVulkanGraphicsRequirementsKHR;
PFN_xrCreateVulkanInstanceKHR ps5xr_xrCreateVulkanInstanceKHR = x_CreateVulkanInstanceKHR;
PFN_xrCreateVulkanDeviceKHR ps5xr_xrCreateVulkanDeviceKHR = x_CreateVulkanDeviceKHR;
PFN_xrGetVulkanGraphicsDevice2KHR ps5xr_xrGetVulkanGraphicsDevice2KHR = x_GetVulkanGraphicsDevice2KHR;
PFN_xrGetVulkanGraphicsDeviceKHR ps5xr_xrGetVulkanGraphicsDeviceKHR = x_GetVulkanGraphicsDeviceKHR;
PFN_xrGetVulkanInstanceExtensionsKHR ps5xr_xrGetVulkanInstanceExtensionsKHR = x_GetVulkanInstanceExtensionsKHR;
PFN_xrGetVulkanDeviceExtensionsKHR ps5xr_xrGetVulkanDeviceExtensionsKHR = x_GetVulkanDeviceExtensionsKHR;
PFN_xrEnumerateSwapchainFormats ps5xr_xrEnumerateSwapchainFormats = x_EnumerateSwapchainFormats;
PFN_xrCreateSwapchain ps5xr_xrCreateSwapchain = x_CreateSwapchain;
PFN_xrDestroySwapchain ps5xr_xrDestroySwapchain = x_DestroySwapchain;
PFN_xrEnumerateSwapchainImages ps5xr_xrEnumerateSwapchainImages = x_EnumerateSwapchainImages;
PFN_xrAcquireSwapchainImage ps5xr_xrAcquireSwapchainImage = x_AcquireSwapchainImage;
PFN_xrWaitSwapchainImage ps5xr_xrWaitSwapchainImage = x_WaitSwapchainImage;
PFN_xrReleaseSwapchainImage ps5xr_xrReleaseSwapchainImage = x_ReleaseSwapchainImage;
