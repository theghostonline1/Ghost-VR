/*
 * The output on the TV, for backends whose encoder captures the TV (the WiVRn
 * remote backend on the PS5: Avcap2 encodes what the TV shows, so the
 * side-by-side picture has to be there). psvr2_info.tv_output asks for it.
 *
 * A Vulkan swapchain on a device of the TV's own: on the console a
 * VK_KHR_display plane (RADV's VideoOut), on the Mac a headless surface
 * (VK_EXT_headless_surface) so the same copy, blit and present run there.
 *
 * Why not the app's device: Ghost VR's PC tiles set MESA_VK_WSI_HEADLESS_SWAPCHAIN
 * so the game's desktop window never takes VideoOut (it would hold VR at 60), and
 * Mesa reads it once per physical device (wsi_device_init) and then makes every
 * swapchain on that device headless (wsi_CreateSwapchainKHR), PS5XR's too: its
 * presents succeed and nothing reaches the TV (Google Earth VR, console 11-14). So
 * the TV gets its own VkInstance, whose devices are enumerated with the variable
 * cleared, and its own VkDevice. That device reads PS5XR's output buffers where
 * they are (VK_EXT_external_memory_host: on the PS5 every buffer is direct memory at
 * the same CPU and GPU address, which RADV's buffer_from_ptr takes; MoltenVK too),
 * or, where it can't import them, from a copy the CPU makes. The output buffer's
 * GPU work is done when tv_present runs (vk_compose waits for it).
 *
 * Before the first display query the host gives its own video output up
 * (host_release_display: prospero-win's title presents GDI frames with its own
 * VideoOut handle until a Vulkan surface asks for it, patch 0460).
 *
 * Each frame the output buffer is copied into an R8G8B8A8 image and blitted into
 * the swapchain image (format swizzle, scaled to fit, the rest black), then
 * presented (FIFO). Any failure turns the TV output off with a log line; the frame
 * loop carries on. Without the own instance or device the app's device is used, as
 * before, with a log line when its swapchains are headless.
 */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "xr_internal.h"
#include "xr_log.h"
#include "ps5xr_host.h"

#define TV_MAX_IMAGES 8
#define HEADLESS_ENV "MESA_VK_WSI_HEADLESS_SWAPCHAIN"

static ps5xr_tv_sim_flip_fn sim_flip;

void ps5xr_tv_sim_display(ps5xr_tv_sim_flip_fn flip)
{
    sim_flip = flip;
}

/* Tests: the flip thread that hands the simulated display each picture once the GPU is done, as
 * Mesa's VideoOut WSI flips from a thread of its own (videoout_flip_thread). */
static struct {
    pthread_mutex_t m;
    pthread_cond_t cv;
    bool started, stop, pending;
    pthread_t th;
    uint64_t presented_ns;
} flipper = {PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER};

static void flipper_idle(bool stop);

static uint64_t mono_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static struct {
    bool on;
    /* the TV's own instance (tv_instance_up) and device (device_up); dev/vk/queue are the
     * app's when own_dev is false */
    VkInstance own_inst;
    VkPhysicalDevice own_phys;
    bool own_dev;
    bool headless;       /* the swapchain's device makes headless swapchains (Mesa's rule) */
    VkInstance inst;
    VkPhysicalDevice phys;
    VkDevice dev;
    VkQueue queue;
    uint32_t qf;
    vkfns vk;
    PFN_vkDestroyInstance DestroyInstance;
    PFN_vkDestroyDevice DestroyDevice;
    /* the output buffers on the TV's device: imported, or one buffer the CPU copies into */
    VkBuffer src[OUT_BUFFERS];
    VkDeviceMemory src_mem[OUT_BUFFERS];
    VkBuffer copy;
    VkDeviceMemory copy_mem;
    void *copy_ptr;
    VkSurfaceKHR surface;
    VkSwapchainKHR swapchain;
    VkImage images[TV_MAX_IMAGES];
    uint32_t count, width, height;
    VkFormat format;
    VkImage stage;
    VkDeviceMemory stage_mem;
    VkCommandPool pool;
    VkCommandBuffer cb;
    VkFence fence;
    VkSemaphore acquired, done;
    /* tests: the picture read back for ps5xr_tv_sim_display */
    VkBuffer rb;
    VkDeviceMemory rb_mem;
    void *rb_ptr;
    VkImage rb_img; /* R8G8B8A8, for a B8G8R8A8 swapchain: the blit swizzles */
    VkDeviceMemory rb_img_mem;
    uint64_t presented, skipped;
    /* time in tv_present (ns, since the last stats line): before the submit (fence wait, acquire,
     * recording, a CPU copy), the submit and present, the tests' read-back */
    int64_t t_prep, t_submit, t_readback;
    uint64_t t_n;
    uint64_t skip_fence, skip_acquire; /* skipped: the last present still running, no image free */
    XrTime stats_at;
    PFN_vkDestroySurfaceKHR DestroySurfaceKHR;
    PFN_vkCreateSwapchainKHR CreateSwapchainKHR;
    PFN_vkDestroySwapchainKHR DestroySwapchainKHR;
    PFN_vkGetSwapchainImagesKHR GetSwapchainImagesKHR;
    PFN_vkAcquireNextImageKHR AcquireNextImageKHR;
    PFN_vkQueuePresentKHR QueuePresentKHR;
    PFN_vkCreateSemaphore CreateSemaphore;
    PFN_vkDestroySemaphore DestroySemaphore;
    PFN_vkCmdCopyBufferToImage CmdCopyBufferToImage;
    PFN_vkFreeCommandBuffers FreeCommandBuffers;
} tv;

#define TV_LOG(...) XRLOG("tv: " __VA_ARGS__)

/* case-insensitive equality, ASCII */
static bool same(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) {
        const char x = (*a >= 'A' && *a <= 'Z') ? (char)(*a + 32) : *a, y = (*b >= 'A' && *b <= 'Z') ? (char)(*b + 32) : *b;
        if (x != y)
            return false;
    }
    return *a == *b;
}

/* Mesa's reading of a boolean option (debug_parse_bool_option); NULL or anything else: dfault. */
static bool mesa_bool(const char *v, bool dfault)
{
    if (!v)
        return dfault;
    if (!strcmp(v, "0") || same(v, "n") || same(v, "no") || same(v, "f") || same(v, "false"))
        return false;
    if (!strcmp(v, "1") || same(v, "y") || same(v, "yes") || same(v, "t") || same(v, "true"))
        return true;
    return dfault;
}

static bool has_ext(const VkExtensionProperties *e, uint32_t n, const char *name)
{
    for (uint32_t i = 0; i < n; i++)
        if (!strcmp(e[i].extensionName, name))
            return true;
    return false;
}

/* The TV's own instance and physical device, made once, with MESA_VK_WSI_HEADLESS_SWAPCHAIN
 * cleared while its devices are enumerated (Mesa reads it then, in wsi_device_init). */
static bool tv_instance_up(PFN_vkGetInstanceProcAddr gipa)
{
    if (tv.own_inst)
        return true;
    if (!gipa)
        return false;
    host_release_display(); /* before the driver opens VideoOut (it does at a display query) */
    PFN_vkCreateInstance create = (PFN_vkCreateInstance)gipa(NULL, "vkCreateInstance");
    PFN_vkEnumerateInstanceExtensionProperties exts =
        (PFN_vkEnumerateInstanceExtensionProperties)gipa(NULL, "vkEnumerateInstanceExtensionProperties");
    if (!create || !exts) {
        TV_LOG("own instance: no vkCreateInstance");
        return false;
    }
    VkExtensionProperties e[256];
    uint32_t ne = 256;
    if (exts(NULL, &ne, e) < 0)
        ne = 0;
    const char *want[8];
    uint32_t nw = 0;
    if (!has_ext(e, ne, VK_KHR_SURFACE_EXTENSION_NAME)) {
        TV_LOG("own instance: no VK_KHR_surface");
        return false;
    }
    want[nw++] = VK_KHR_SURFACE_EXTENSION_NAME;
    if (has_ext(e, ne, VK_KHR_DISPLAY_EXTENSION_NAME))
        want[nw++] = VK_KHR_DISPLAY_EXTENSION_NAME;
    if (has_ext(e, ne, VK_EXT_HEADLESS_SURFACE_EXTENSION_NAME))
        want[nw++] = VK_EXT_HEADLESS_SURFACE_EXTENSION_NAME;
    VkInstanceCreateInfo ci = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    if (has_ext(e, ne, VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME)) { /* MoltenVK */
        want[nw++] = VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME;
        ci.flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
    }
    VkApplicationInfo ai = {VK_STRUCTURE_TYPE_APPLICATION_INFO};
    ai.pApplicationName = "PS5XR TV";
    ai.pEngineName = "PS5XR";
    ai.apiVersion = VK_API_VERSION_1_1;
    ci.pApplicationInfo = &ai;
    ci.enabledExtensionCount = nw;
    ci.ppEnabledExtensionNames = want;

    char saved[64] = {0};
    const char *env = getenv(HEADLESS_ENV);
    const bool had = env != NULL;
    if (had) {
        snprintf(saved, sizeof saved, "%s", env);
        unsetenv(HEADLESS_ENV);
    }
    VkInstance inst = VK_NULL_HANDLE;
    VkPhysicalDevice phys = VK_NULL_HANDLE;
    VkResult r = create(&ci, NULL, &inst);
    if (r == VK_SUCCESS) {
        PFN_vkEnumeratePhysicalDevices enum_phys =
            (PFN_vkEnumeratePhysicalDevices)gipa(inst, "vkEnumeratePhysicalDevices");
        uint32_t n = 1;
        VkResult er = enum_phys ? enum_phys(inst, &n, &phys) : VK_ERROR_INITIALIZATION_FAILED;
        if (er < 0 || !n)
            phys = VK_NULL_HANDLE;
    }
    if (had)
        setenv(HEADLESS_ENV, saved, 1);
    if (r != VK_SUCCESS || !phys) {
        TV_LOG("own instance: vkCreateInstance -> %d, %s", r, phys ? "device found" : "no device");
        if (inst) {
            PFN_vkDestroyInstance destroy = (PFN_vkDestroyInstance)gipa(inst, "vkDestroyInstance");
            if (destroy)
                destroy(inst, NULL);
        }
        return false;
    }
    tv.own_inst = inst;
    tv.own_phys = phys;
    tv.DestroyInstance = (PFN_vkDestroyInstance)gipa(inst, "vkDestroyInstance");
    TV_LOG("own instance: %u extensions%s%s, %s %s", nw, has_ext(e, ne, VK_KHR_DISPLAY_EXTENSION_NAME) ? ", display" : "",
           has_ext(e, ne, VK_EXT_HEADLESS_SURFACE_EXTENSION_NAME) ? ", headless surface" : "", HEADLESS_ENV,
           had ? "cleared for it" : "not set");
    return true;
}

static void tv_instance_down(void)
{
    if (tv.own_inst && tv.DestroyInstance)
        tv.DestroyInstance(tv.own_inst, NULL);
    tv.own_inst = VK_NULL_HANDLE;
    tv.own_phys = VK_NULL_HANDLE;
}

/* The mode the TV output uses: the first display's largest ~60 Hz one. */
static int best_mode(const VkDisplayModePropertiesKHR *mp, uint32_t nm)
{
    int best = -1;
    for (uint32_t i = 0; i < nm; i++) {
        const VkDisplayModeParametersKHR *p = &mp[i].parameters;
        const int sixty = p->refreshRate >= 59000 && p->refreshRate <= 61000;
        if (best < 0) {
            best = (int)i;
            continue;
        }
        const VkDisplayModeParametersKHR *b = &mp[best].parameters;
        const int bsixty = b->refreshRate >= 59000 && b->refreshRate <= 61000;
        const uint64_t area = (uint64_t)p->visibleRegion.width * p->visibleRegion.height,
                       barea = (uint64_t)b->visibleRegion.width * b->visibleRegion.height;
        if ((sixty && !bsixty) || (sixty == bsixty && area > barea))
            best = (int)i;
    }
    return best;
}

/* The TV's mode before the output starts, so the backend can size its stream by it. The Mac has
 * no display here: PS5XR_TV_MODE=WxH stands in for the console's TV (tests). */
int tv_mode(ps5xr_session *s, PFN_vkGetInstanceProcAddr gipa, uint32_t *w, uint32_t *h)
{
    const char *sim = getenv("PS5XR_TV_MODE");
    if (sim && sscanf(sim, "%ux%u", w, h) == 2)
        return 0;
    VkInstance inst = s->vk_instance;
    VkPhysicalDevice phys = s->vk_phys;
    if (tv_instance_up(gipa)) {
        inst = tv.own_inst;
        phys = tv.own_phys;
    } else {
        host_release_display();
    }
    PFN_vkGetPhysicalDeviceDisplayPropertiesKHR displays =
        (PFN_vkGetPhysicalDeviceDisplayPropertiesKHR)gipa(inst, "vkGetPhysicalDeviceDisplayPropertiesKHR");
    PFN_vkGetDisplayModePropertiesKHR modes =
        (PFN_vkGetDisplayModePropertiesKHR)gipa(inst, "vkGetDisplayModePropertiesKHR");
    if (!displays || !modes)
        return -1;
    uint32_t n = 1;
    VkDisplayPropertiesKHR dp;
    if (displays(phys, &n, &dp) < 0 || n == 0)
        return -1;
    VkDisplayModePropertiesKHR mp[16];
    uint32_t nm = 16;
    if (modes(phys, dp.display, &nm, mp) < 0 || nm == 0)
        return -1;
    const int best = best_mode(mp, nm);
    *w = mp[best].parameters.visibleRegion.width;
    *h = mp[best].parameters.visibleRegion.height;
    return 0;
}

/* A display plane surface on the first display, at its largest ~60 Hz mode. */
static VkSurfaceKHR display_surface(PFN_vkGetInstanceProcAddr gipa)
{
    PFN_vkGetPhysicalDeviceDisplayPropertiesKHR displays =
        (PFN_vkGetPhysicalDeviceDisplayPropertiesKHR)gipa(tv.inst, "vkGetPhysicalDeviceDisplayPropertiesKHR");
    PFN_vkGetDisplayModePropertiesKHR modes =
        (PFN_vkGetDisplayModePropertiesKHR)gipa(tv.inst, "vkGetDisplayModePropertiesKHR");
    PFN_vkGetPhysicalDeviceDisplayPlanePropertiesKHR planes =
        (PFN_vkGetPhysicalDeviceDisplayPlanePropertiesKHR)gipa(tv.inst,
                                                               "vkGetPhysicalDeviceDisplayPlanePropertiesKHR");
    PFN_vkGetDisplayPlaneSupportedDisplaysKHR plane_displays =
        (PFN_vkGetDisplayPlaneSupportedDisplaysKHR)gipa(tv.inst, "vkGetDisplayPlaneSupportedDisplaysKHR");
    PFN_vkCreateDisplayPlaneSurfaceKHR create =
        (PFN_vkCreateDisplayPlaneSurfaceKHR)gipa(tv.inst, "vkCreateDisplayPlaneSurfaceKHR");
    if (!displays || !modes || !planes || !plane_displays || !create)
        return VK_NULL_HANDLE;
    uint32_t n = 1;
    VkDisplayPropertiesKHR dp;
    if (displays(tv.phys, &n, &dp) < 0 || n == 0) {
        TV_LOG("no display");
        return VK_NULL_HANDLE;
    }
    VkDisplayModePropertiesKHR mp[16];
    uint32_t nm = 16;
    if (modes(tv.phys, dp.display, &nm, mp) < 0 || nm == 0) {
        TV_LOG("display has no modes");
        return VK_NULL_HANDLE;
    }
    const int best = best_mode(mp, nm);
    VkDisplayPlanePropertiesKHR pp[8];
    uint32_t np = 8;
    planes(tv.phys, &np, pp);
    int plane = -1;
    for (uint32_t i = 0; i < np && plane < 0; i++) {
        VkDisplayKHR on[8];
        uint32_t no = 8;
        if (plane_displays(tv.phys, i, &no, on) >= 0)
            for (uint32_t k = 0; k < no; k++)
                if (on[k] == dp.display)
                    plane = (int)i;
    }
    if (plane < 0) {
        TV_LOG("no plane for the display");
        return VK_NULL_HANDLE;
    }
    VkDisplaySurfaceCreateInfoKHR ci = {VK_STRUCTURE_TYPE_DISPLAY_SURFACE_CREATE_INFO_KHR};
    ci.displayMode = mp[best].displayMode;
    ci.planeIndex = (uint32_t)plane;
    ci.transform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    ci.alphaMode = VK_DISPLAY_PLANE_ALPHA_OPAQUE_BIT_KHR;
    ci.globalAlpha = 1.0f;
    ci.imageExtent = mp[best].parameters.visibleRegion;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkResult r = create(tv.inst, &ci, NULL, &surface);
    TV_LOG("display \"%s\": mode %ux%u at %.2f Hz, plane %d of %u -> %d", dp.displayName ? dp.displayName : "?",
           ci.imageExtent.width, ci.imageExtent.height, mp[best].parameters.refreshRate / 1000.0, plane, np, r);
    return r == VK_SUCCESS ? surface : VK_NULL_HANDLE;
}

static uint32_t memory_type(uint32_t bits, VkMemoryPropertyFlags want)
{
    VkPhysicalDeviceMemoryProperties mp;
    tv.vk.GetPhysicalDeviceMemoryProperties(tv.phys, &mp);
    for (uint32_t i = 0; i < mp.memoryTypeCount; i++)
        if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & want) == want)
            return i;
    return UINT32_MAX;
}

/* A buffer of the TV's device with memory of the given properties bound; mapped when ptr. */
static bool tv_buffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags want, VkBuffer *buf,
                      VkDeviceMemory *mem, void **ptr)
{
    VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = size;
    bi.usage = usage;
    bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (tv.vk.CreateBuffer(tv.dev, &bi, NULL, buf) != VK_SUCCESS)
        return false;
    VkMemoryRequirements mr;
    tv.vk.GetBufferMemoryRequirements(tv.dev, *buf, &mr);
    VkMemoryAllocateInfo ma = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ma.allocationSize = mr.size;
    ma.memoryTypeIndex = memory_type(mr.memoryTypeBits, want);
    return ma.memoryTypeIndex != UINT32_MAX && tv.vk.AllocateMemory(tv.dev, &ma, NULL, mem) == VK_SUCCESS &&
           tv.vk.BindBufferMemory(tv.dev, *buf, *mem, 0) == VK_SUCCESS &&
           (!ptr || tv.vk.MapMemory(tv.dev, *mem, 0, VK_WHOLE_SIZE, 0, ptr) == VK_SUCCESS);
}

/* The output buffers on the TV's own device: each imported where it is (whole pages), else one
 * buffer the CPU copies the frame into. */
static bool import_outputs(ps5xr_session *s, PFN_vkGetInstanceProcAddr gipa, bool host_ext)
{
    const char *why = NULL;
    PFN_vkGetMemoryHostPointerPropertiesEXT props_fn =
        host_ext ? (PFN_vkGetMemoryHostPointerPropertiesEXT)tv.vk.GetDeviceProcAddr(
                       tv.dev, "vkGetMemoryHostPointerPropertiesEXT")
                 : NULL;
    PFN_vkGetPhysicalDeviceProperties2 props2 =
        (PFN_vkGetPhysicalDeviceProperties2)gipa(tv.inst, "vkGetPhysicalDeviceProperties2");
    VkPhysicalDeviceExternalMemoryHostPropertiesEXT hp = {
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_MEMORY_HOST_PROPERTIES_EXT};
    if (!host_ext || !props_fn || !props2) {
        why = "no VK_EXT_external_memory_host";
    } else {
        VkPhysicalDeviceProperties2 p2 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &hp};
        props2(tv.phys, &p2);
        const VkDeviceSize align = hp.minImportedHostPointerAlignment ? hp.minImportedHostPointerAlignment : 4096;
        for (int i = 0; i < OUT_BUFFERS && !why; i++) {
            if (!s->out_buf[i])
                continue;
            if (((uintptr_t)s->out_ptr[i] % align) || (s->out_bytes % align)) {
                why = "not whole pages";
                break;
            }
            VkMemoryHostPointerPropertiesEXT mp = {VK_STRUCTURE_TYPE_MEMORY_HOST_POINTER_PROPERTIES_EXT};
            if (props_fn(tv.dev, VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT, s->out_ptr[i], &mp) !=
                    VK_SUCCESS ||
                !mp.memoryTypeBits) {
                why = "the driver refused the pointer";
                break;
            }
            VkExternalMemoryBufferCreateInfo eb = {VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO};
            eb.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT;
            VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, &eb};
            bi.size = s->out_bytes;
            bi.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
            bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            VkImportMemoryHostPointerInfoEXT imp = {VK_STRUCTURE_TYPE_IMPORT_MEMORY_HOST_POINTER_INFO_EXT};
            imp.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT;
            imp.pHostPointer = s->out_ptr[i];
            VkMemoryAllocateInfo ma = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &imp};
            ma.allocationSize = s->out_bytes;
            ma.memoryTypeIndex = UINT32_MAX;
            for (uint32_t t = 0; t < 32 && ma.memoryTypeIndex == UINT32_MAX; t++)
                if (mp.memoryTypeBits & (1u << t))
                    ma.memoryTypeIndex = t;
            if (tv.vk.CreateBuffer(tv.dev, &bi, NULL, &tv.src[i]) != VK_SUCCESS ||
                tv.vk.AllocateMemory(tv.dev, &ma, NULL, &tv.src_mem[i]) != VK_SUCCESS ||
                tv.vk.BindBufferMemory(tv.dev, tv.src[i], tv.src_mem[i], 0) != VK_SUCCESS)
                why = "the import failed";
        }
    }
    if (!why) {
        TV_LOG("output buffers imported (%lu bytes each, pages of %lu)", (unsigned long)s->out_bytes,
               (unsigned long)hp.minImportedHostPointerAlignment);
        return true;
    }
    for (int i = 0; i < OUT_BUFFERS; i++) {
        if (tv.src[i])
            tv.vk.DestroyBuffer(tv.dev, tv.src[i], NULL);
        if (tv.src_mem[i])
            tv.vk.FreeMemory(tv.dev, tv.src_mem[i], NULL);
        tv.src[i] = VK_NULL_HANDLE;
        tv.src_mem[i] = VK_NULL_HANDLE;
    }
    if (!tv_buffer(s->out_bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &tv.copy, &tv.copy_mem,
                   &tv.copy_ptr)) {
        TV_LOG("output buffers not imported (%s) and no buffer to copy them into", why);
        return false;
    }
    TV_LOG("output buffers copied by the CPU each frame (not imported: %s)", why);
    return true;
}

#define TV_OWN_DEV(name) tv.vk.name = (PFN_vk##name)tv.vk.GetDeviceProcAddr(tv.dev, "vk" #name)

/* The TV's own device, with a graphics queue, VK_KHR_swapchain and the output buffers on it. */
static bool device_up(ps5xr_session *s, PFN_vkGetInstanceProcAddr gipa)
{
    if (!tv_instance_up(gipa))
        return false;
    tv.inst = tv.own_inst;
    tv.phys = tv.own_phys;
    PFN_vkGetPhysicalDeviceQueueFamilyProperties qprops =
        (PFN_vkGetPhysicalDeviceQueueFamilyProperties)gipa(tv.inst, "vkGetPhysicalDeviceQueueFamilyProperties");
    PFN_vkEnumerateDeviceExtensionProperties dexts =
        (PFN_vkEnumerateDeviceExtensionProperties)gipa(tv.inst, "vkEnumerateDeviceExtensionProperties");
    PFN_vkCreateDevice create = (PFN_vkCreateDevice)gipa(tv.inst, "vkCreateDevice");
    tv.vk.GetDeviceProcAddr = (PFN_vkGetDeviceProcAddr)gipa(tv.inst, "vkGetDeviceProcAddr");
    tv.vk.GetPhysicalDeviceMemoryProperties =
        (PFN_vkGetPhysicalDeviceMemoryProperties)gipa(tv.inst, "vkGetPhysicalDeviceMemoryProperties");
    if (!qprops || !dexts || !create || !tv.vk.GetDeviceProcAddr || !tv.vk.GetPhysicalDeviceMemoryProperties) {
        TV_LOG("own device: entry points missing");
        return false;
    }
    VkQueueFamilyProperties qf[16];
    uint32_t nq = 16;
    qprops(tv.phys, &nq, qf);
    tv.qf = UINT32_MAX;
    for (uint32_t i = 0; i < nq && tv.qf == UINT32_MAX; i++)
        if (qf[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)
            tv.qf = i;
    VkExtensionProperties e[256];
    uint32_t ne = 256;
    if (dexts(tv.phys, NULL, &ne, e) < 0)
        ne = 0;
    if (tv.qf == UINT32_MAX || !has_ext(e, ne, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) {
        TV_LOG("own device: %s", tv.qf == UINT32_MAX ? "no graphics queue" : "no VK_KHR_swapchain");
        return false;
    }
    const char *want[4];
    uint32_t nw = 0;
    want[nw++] = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
    const bool host_ext = has_ext(e, ne, VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME);
    if (host_ext)
        want[nw++] = VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME;
    if (has_ext(e, ne, "VK_KHR_portability_subset")) /* MoltenVK: required where offered */
        want[nw++] = "VK_KHR_portability_subset";
    const float prio = 1.0f;
    VkDeviceQueueCreateInfo qi = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qi.queueFamilyIndex = tv.qf;
    qi.queueCount = 1;
    qi.pQueuePriorities = &prio;
    VkDeviceCreateInfo di = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    di.queueCreateInfoCount = 1;
    di.pQueueCreateInfos = &qi;
    di.enabledExtensionCount = nw;
    di.ppEnabledExtensionNames = want;
    VkResult r = create(tv.phys, &di, NULL, &tv.dev);
    if (r != VK_SUCCESS) {
        TV_LOG("own device: vkCreateDevice -> %d", r);
        tv.dev = VK_NULL_HANDLE;
        return false;
    }
    tv.own_dev = true;
    tv.DestroyDevice = (PFN_vkDestroyDevice)tv.vk.GetDeviceProcAddr(tv.dev, "vkDestroyDevice");
    TV_OWN_DEV(CreateImage); TV_OWN_DEV(DestroyImage); TV_OWN_DEV(GetImageMemoryRequirements);
    TV_OWN_DEV(AllocateMemory); TV_OWN_DEV(FreeMemory); TV_OWN_DEV(BindImageMemory);
    TV_OWN_DEV(CreateBuffer); TV_OWN_DEV(DestroyBuffer); TV_OWN_DEV(GetBufferMemoryRequirements);
    TV_OWN_DEV(BindBufferMemory); TV_OWN_DEV(MapMemory);
    TV_OWN_DEV(CreateCommandPool); TV_OWN_DEV(DestroyCommandPool); TV_OWN_DEV(AllocateCommandBuffers);
    TV_OWN_DEV(BeginCommandBuffer); TV_OWN_DEV(EndCommandBuffer); TV_OWN_DEV(ResetCommandBuffer);
    TV_OWN_DEV(CmdPipelineBarrier); TV_OWN_DEV(CmdCopyImageToBuffer); TV_OWN_DEV(CmdBlitImage);
    TV_OWN_DEV(CmdClearColorImage);
    TV_OWN_DEV(CreateFence); TV_OWN_DEV(DestroyFence); TV_OWN_DEV(WaitForFences); TV_OWN_DEV(ResetFences);
    TV_OWN_DEV(QueueSubmit); TV_OWN_DEV(GetDeviceQueue); TV_OWN_DEV(DeviceWaitIdle);
    if (!tv.DestroyDevice || !tv.vk.QueueSubmit || !tv.vk.CmdBlitImage || !tv.vk.GetDeviceQueue) {
        TV_LOG("own device: device entry points missing");
        return false;
    }
    tv.vk.GetDeviceQueue(tv.dev, tv.qf, 0, &tv.queue);
    if (!import_outputs(s, gipa, host_ext))
        return false;
    TV_LOG("own device: queue family %u%s", tv.qf, host_ext ? ", VK_EXT_external_memory_host" : "");
    return true;
}

static void device_down(void)
{
    if (!tv.own_dev || !tv.dev)
        return;
    if (tv.vk.DeviceWaitIdle)
        tv.vk.DeviceWaitIdle(tv.dev);
    for (int i = 0; i < OUT_BUFFERS; i++) {
        if (tv.src[i])
            tv.vk.DestroyBuffer(tv.dev, tv.src[i], NULL);
        if (tv.src_mem[i])
            tv.vk.FreeMemory(tv.dev, tv.src_mem[i], NULL);
    }
    if (tv.copy)
        tv.vk.DestroyBuffer(tv.dev, tv.copy, NULL);
    if (tv.copy_mem)
        tv.vk.FreeMemory(tv.dev, tv.copy_mem, NULL);
    tv.DestroyDevice(tv.dev, NULL);
}

void tv_stop(ps5xr_session *s)
{
    if (!tv.dev) {
        tv_instance_down();
        memset(&tv, 0, sizeof tv);
        return;
    }
    flipper_idle(true);
    if (tv.fence)
        tv.vk.WaitForFences(tv.dev, 1, &tv.fence, VK_TRUE, 200000000ull);
    if (tv.swapchain && tv.DestroySwapchainKHR)
        tv.DestroySwapchainKHR(tv.dev, tv.swapchain, NULL);
    if (tv.surface && tv.DestroySurfaceKHR)
        tv.DestroySurfaceKHR(tv.inst, tv.surface, NULL);
    if (tv.stage)
        tv.vk.DestroyImage(tv.dev, tv.stage, NULL);
    if (tv.stage_mem)
        tv.vk.FreeMemory(tv.dev, tv.stage_mem, NULL);
    if (tv.rb)
        tv.vk.DestroyBuffer(tv.dev, tv.rb, NULL);
    if (tv.rb_mem)
        tv.vk.FreeMemory(tv.dev, tv.rb_mem, NULL);
    if (tv.rb_img)
        tv.vk.DestroyImage(tv.dev, tv.rb_img, NULL);
    if (tv.rb_img_mem)
        tv.vk.FreeMemory(tv.dev, tv.rb_img_mem, NULL);
    if (tv.fence)
        tv.vk.DestroyFence(tv.dev, tv.fence, NULL);
    if (tv.acquired && tv.DestroySemaphore)
        tv.DestroySemaphore(tv.dev, tv.acquired, NULL);
    if (tv.done && tv.DestroySemaphore)
        tv.DestroySemaphore(tv.dev, tv.done, NULL);
    if (tv.pool)
        tv.vk.DestroyCommandPool(tv.dev, tv.pool, NULL);
    device_down();
    tv_instance_down();
    if (tv.on || tv.presented)
        TV_LOG("off after %lu frames (%lu skipped)", (unsigned long)tv.presented, (unsigned long)tv.skipped);
    (void)s;
    memset(&tv, 0, sizeof tv);
}

/* The app's device for the TV, as before the own device: its swapchains are headless where
 * the tile asks Mesa for that. */
static void app_device(ps5xr_session *s)
{
    tv.own_dev = false;
    tv.inst = s->vk_instance;
    tv.phys = s->vk_phys;
    tv.dev = s->vk_device;
    tv.queue = s->queue;
    tv.qf = s->queue_family;
    tv.vk = s->vk;
    for (int i = 0; i < OUT_BUFFERS; i++)
        tv.src[i] = s->out_buf[i];
    tv.headless = mesa_bool(getenv(HEADLESS_ENV), false);
    if (tv.headless)
        TV_LOG("on the game's device, whose swapchains are headless (" HEADLESS_ENV "): nothing will reach the TV");
}

int tv_start(ps5xr_session *s, PFN_vkGetInstanceProcAddr gipa)
{
    if (tv.on)
        return 0;
    /* PS5XR_TV_OWN_DEVICE=0 (tests): the app's device, as before 11-14 */
    const bool own = mesa_bool(getenv("PS5XR_TV_OWN_DEVICE"), true);
    if (!own)
        TV_LOG("own device off (PS5XR_TV_OWN_DEVICE)");
    if (!own || !device_up(s, gipa)) {
        device_down();
        const VkInstance keep = tv.own_inst;
        const VkPhysicalDevice keep_phys = tv.own_phys;
        const PFN_vkDestroyInstance destroy = tv.DestroyInstance;
        memset(&tv, 0, sizeof tv);
        tv.own_inst = keep;
        tv.own_phys = keep_phys;
        tv.DestroyInstance = destroy;
        tv_instance_down();
        app_device(s);
    }
    PFN_vkGetDeviceProcAddr gdpa = tv.vk.GetDeviceProcAddr;
#define TV_DEV(name) tv.name = (PFN_vk##name)gdpa(tv.dev, "vk" #name)
    TV_DEV(CreateSwapchainKHR);
    TV_DEV(DestroySwapchainKHR);
    TV_DEV(GetSwapchainImagesKHR);
    TV_DEV(AcquireNextImageKHR);
    TV_DEV(QueuePresentKHR);
    TV_DEV(CreateSemaphore);
    TV_DEV(DestroySemaphore);
    TV_DEV(CmdCopyBufferToImage);
    TV_DEV(FreeCommandBuffers);
#undef TV_DEV
    tv.DestroySurfaceKHR = (PFN_vkDestroySurfaceKHR)gipa(tv.inst, "vkDestroySurfaceKHR");
    PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR caps_fn =
        (PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR)gipa(tv.inst, "vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
    PFN_vkGetPhysicalDeviceSurfaceFormatsKHR formats_fn =
        (PFN_vkGetPhysicalDeviceSurfaceFormatsKHR)gipa(tv.inst, "vkGetPhysicalDeviceSurfaceFormatsKHR");
    if (!tv.CreateSwapchainKHR || !tv.AcquireNextImageKHR || !tv.QueuePresentKHR || !caps_fn || !formats_fn ||
        !tv.CmdCopyBufferToImage || !tv.CreateSemaphore) {
        TV_LOG("off: the instance or device has no swapchain support (VK_KHR_surface, VK_KHR_swapchain)");
        tv_stop(s);
        return -1;
    }
    tv.surface = display_surface(gipa);
    if (!tv.surface) {
        PFN_vkCreateHeadlessSurfaceEXT headless =
            (PFN_vkCreateHeadlessSurfaceEXT)gipa(tv.inst, "vkCreateHeadlessSurfaceEXT");
        VkHeadlessSurfaceCreateInfoEXT hi = {VK_STRUCTURE_TYPE_HEADLESS_SURFACE_CREATE_INFO_EXT};
        if (headless && headless(tv.inst, &hi, NULL, &tv.surface) == VK_SUCCESS)
            TV_LOG("headless surface (no display here)");
    }
    if (!tv.surface) {
        TV_LOG("off: neither VK_KHR_display nor VK_EXT_headless_surface on the instance");
        tv_stop(s);
        return -1;
    }
    VkSurfaceCapabilitiesKHR caps;
    if (caps_fn(tv.phys, tv.surface, &caps) != VK_SUCCESS) {
        TV_LOG("off: surface capabilities");
        tv_stop(s);
        return -1;
    }
    tv.width = caps.currentExtent.width != UINT32_MAX ? caps.currentExtent.width : s->eye_w * 2;
    tv.height = caps.currentExtent.height != UINT32_MAX ? caps.currentExtent.height : s->eye_h;
    VkSurfaceFormatKHR sf[32];
    uint32_t nf = 32;
    formats_fn(tv.phys, tv.surface, &nf, sf);
    tv.format = VK_FORMAT_UNDEFINED;
    VkColorSpaceKHR cs = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    for (uint32_t i = 0; i < nf && tv.format == VK_FORMAT_UNDEFINED; i++)
        if (sf[i].format == VK_FORMAT_B8G8R8A8_UNORM || sf[i].format == VK_FORMAT_R8G8B8A8_UNORM) {
            tv.format = sf[i].format; /* UNORM: the picture is display-encoded already */
            cs = sf[i].colorSpace;
        }
    /* tests read the picture back from the swapchain image */
    const bool readback = sim_flip && !tv.headless;
    const VkImageUsageFlags usage =
        VK_IMAGE_USAGE_TRANSFER_DST_BIT | (readback ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0);
    if (tv.format == VK_FORMAT_UNDEFINED || (caps.supportedUsageFlags & usage) != usage) {
        TV_LOG("off: no 8-bit UNORM format or no transfer target (%u formats, usage %#x)", nf,
               caps.supportedUsageFlags);
        tv_stop(s);
        return -1;
    }
    VkSwapchainCreateInfoKHR sci = {VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    sci.surface = tv.surface;
    /* two more than the least: one on screen, one waiting for its flip, one to draw into */
    sci.minImageCount = caps.minImageCount + 2;
    if (caps.maxImageCount && sci.minImageCount > caps.maxImageCount)
        sci.minImageCount = caps.maxImageCount;
    if (sci.minImageCount > TV_MAX_IMAGES)
        sci.minImageCount = TV_MAX_IMAGES;
    sci.imageFormat = tv.format;
    sci.imageColorSpace = cs;
    sci.imageExtent = (VkExtent2D){tv.width, tv.height};
    sci.imageArrayLayers = 1;
    sci.imageUsage = usage;
    sci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    sci.preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    sci.compositeAlpha = (caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR)
                             ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR
                             : (VkCompositeAlphaFlagBitsKHR)caps.supportedCompositeAlpha;
    sci.presentMode = VK_PRESENT_MODE_FIFO_KHR;
    sci.clipped = VK_TRUE;
    VkResult r = tv.CreateSwapchainKHR(tv.dev, &sci, NULL, &tv.swapchain);
    if (r != VK_SUCCESS) {
        TV_LOG("off: swapchain %ux%u -> %d", tv.width, tv.height, r);
        tv_stop(s);
        return -1;
    }
    tv.count = TV_MAX_IMAGES;
    tv.GetSwapchainImagesKHR(tv.dev, tv.swapchain, &tv.count, tv.images);

    /* the copy target the blit reads: R8G8B8A8, the output buffer's own size */
    VkImageCreateInfo ii = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = VK_FORMAT_R8G8B8A8_UNORM;
    ii.extent = (VkExtent3D){s->eye_w * 2, s->eye_h, 1};
    ii.mipLevels = ii.arrayLayers = 1;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    if (tv.vk.CreateImage(tv.dev, &ii, NULL, &tv.stage) != VK_SUCCESS) {
        TV_LOG("off: stage image");
        tv_stop(s);
        return -1;
    }
    VkMemoryRequirements mr;
    tv.vk.GetImageMemoryRequirements(tv.dev, tv.stage, &mr);
    VkMemoryAllocateInfo ma = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ma.allocationSize = mr.size;
    ma.memoryTypeIndex = memory_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (ma.memoryTypeIndex == UINT32_MAX)
        ma.memoryTypeIndex = memory_type(mr.memoryTypeBits, 0);
    if (tv.vk.AllocateMemory(tv.dev, &ma, NULL, &tv.stage_mem) != VK_SUCCESS ||
        tv.vk.BindImageMemory(tv.dev, tv.stage, tv.stage_mem, 0) != VK_SUCCESS) {
        TV_LOG("off: stage memory");
        tv_stop(s);
        return -1;
    }
    if (readback) {
        bool ok = tv_buffer((VkDeviceSize)tv.width * tv.height * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &tv.rb,
                            &tv.rb_mem, &tv.rb_ptr);
        if (ok && tv.format == VK_FORMAT_B8G8R8A8_UNORM) {
            VkImageCreateInfo ri = ii;
            ri.extent = (VkExtent3D){tv.width, tv.height, 1};
            ok = tv.vk.CreateImage(tv.dev, &ri, NULL, &tv.rb_img) == VK_SUCCESS;
            if (ok) {
                VkMemoryRequirements rr;
                tv.vk.GetImageMemoryRequirements(tv.dev, tv.rb_img, &rr);
                VkMemoryAllocateInfo ra = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
                ra.allocationSize = rr.size;
                ra.memoryTypeIndex = memory_type(rr.memoryTypeBits, 0);
                ok = tv.vk.AllocateMemory(tv.dev, &ra, NULL, &tv.rb_img_mem) == VK_SUCCESS &&
                     tv.vk.BindImageMemory(tv.dev, tv.rb_img, tv.rb_img_mem, 0) == VK_SUCCESS;
            }
        }
        if (!ok) {
            TV_LOG("off: read-back buffer (tests)");
            tv_stop(s);
            return -1;
        }
    }
    VkCommandPoolCreateInfo pi = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pi.queueFamilyIndex = tv.qf;
    VkCommandBufferAllocateInfo ai = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;
    VkFenceCreateInfo fi = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    fi.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    VkSemaphoreCreateInfo si = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    if (tv.vk.CreateCommandPool(tv.dev, &pi, NULL, &tv.pool) != VK_SUCCESS ||
        (ai.commandPool = tv.pool, tv.vk.AllocateCommandBuffers(tv.dev, &ai, &tv.cb)) != VK_SUCCESS ||
        tv.vk.CreateFence(tv.dev, &fi, NULL, &tv.fence) != VK_SUCCESS ||
        tv.CreateSemaphore(tv.dev, &si, NULL, &tv.acquired) != VK_SUCCESS ||
        tv.CreateSemaphore(tv.dev, &si, NULL, &tv.done) != VK_SUCCESS) {
        TV_LOG("off: command pool / sync objects");
        tv_stop(s);
        return -1;
    }
    tv.on = true;
    TV_LOG("on: %ux%u %s, %u images, picture %ux%u fitted, %s device%s", tv.width, tv.height,
           tv.format == VK_FORMAT_B8G8R8A8_UNORM ? "B8G8R8A8" : "R8G8B8A8", tv.count, s->eye_w * 2, s->eye_h,
           tv.own_dev ? "own" : "the game's", tv.headless ? ", headless swapchain" : "");
    return 0;
}

static void barrier(VkImage img, VkImageLayout from, VkImageLayout to, VkAccessFlags src, VkAccessFlags dst)
{
    VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask = src;
    b.dstAccessMask = dst;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = img;
    b.subresourceRange = (VkImageSubresourceRange){VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    tv.vk.CmdPipelineBarrier(tv.cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL,
                             0, NULL, 1, &b);
}

static void *flip_thread(void *arg)
{
    (void)arg;
    pthread_mutex_lock(&flipper.m);
    for (;;) {
        while (!flipper.pending && !flipper.stop)
            pthread_cond_wait(&flipper.cv, &flipper.m);
        if (flipper.stop)
            break;
        const uint64_t at = flipper.presented_ns;
        pthread_mutex_unlock(&flipper.m);
        const XrTime t0 = xr_now();
        if (tv.vk.WaitForFences(tv.dev, 1, &tv.fence, VK_TRUE, 100000000ull) == VK_SUCCESS)
            sim_flip(tv.rb_ptr, (size_t)tv.width * 4, tv.width, tv.height, at);
        pthread_mutex_lock(&flipper.m);
        tv.t_readback += xr_now() - t0;
        flipper.pending = false;
        pthread_cond_broadcast(&flipper.cv);
    }
    flipper.started = false;
    pthread_mutex_unlock(&flipper.m);
    return NULL;
}

/* Waits until the flip thread is done with the read-back (before its buffer and the fence are
 * used again); with stop, ends the thread. */
static void flipper_idle(bool stop)
{
    pthread_mutex_lock(&flipper.m);
    while (flipper.pending)
        pthread_cond_wait(&flipper.cv, &flipper.m);
    const bool join = stop && flipper.started;
    if (join) {
        flipper.stop = true;
        pthread_cond_broadcast(&flipper.cv);
    }
    pthread_mutex_unlock(&flipper.m);
    if (join) {
        pthread_join(flipper.th, NULL);
        flipper.stop = false;
    }
}

/* every 5 s while on: whether frames reach the TV (a skip is silent otherwise, and a
 * killed title never logs its "off" line) */
static void tv_stats(void)
{
    const XrTime now = xr_now();
    if (!tv.stats_at)
        tv.stats_at = now;
    if (now - tv.stats_at < 5000000000)
        return;
    tv.stats_at = now;
    const double n = tv.t_n ? (double)tv.t_n : 1.0;
    TV_LOG("%lu presented, %lu skipped (last present still running %lu, no image free %lu); per frame %.2f ms "
           "before the submit, %.2f submit + present%s",
           (unsigned long)tv.presented, (unsigned long)tv.skipped, (unsigned long)tv.skip_fence,
           (unsigned long)tv.skip_acquire, tv.t_prep / n / 1e6, tv.t_submit / n / 1e6, tv.rb ? "" : "");
    if (tv.rb)
        TV_LOG("tests: %.2f ms a frame reading the TV back", tv.t_readback / n / 1e6);
    tv.t_prep = tv.t_submit = tv.t_readback = 0;
    tv.t_n = 0;
}

/* Shows output buffer `buf` (its GPU work is done) on the TV. 0 presented or no TV output, -1
 * skipped (the TV keeps showing the last frame). */
int tv_present(ps5xr_session *s, int buf)
{
    if (!tv.on)
        return 0;
    tv_stats();
    const XrTime t0 = xr_now();
    if (tv.rb)
        flipper_idle(false); /* tests: the read-back buffer is free again */
    /* the previous present's commands are done before the command buffer is reused */
    if (tv.vk.WaitForFences(tv.dev, 1, &tv.fence, VK_TRUE, 100000000ull) != VK_SUCCESS) {
        tv.skipped++;
        tv.skip_fence++;
        return -1;
    }
    uint32_t idx;
    VkResult r = tv.AcquireNextImageKHR(tv.dev, tv.swapchain, 0, tv.acquired, VK_NULL_HANDLE, &idx);
    if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) {
        if (r != VK_NOT_READY && r != VK_TIMEOUT) {
            TV_LOG("acquire -> %d, TV output off", r);
            tv.on = false;
        }
        tv.skipped++;
        tv.skip_acquire++;
        return -1;
    }
    VkBuffer src = tv.src[buf];
    if (tv.copy_ptr) {
        memcpy(tv.copy_ptr, s->out_ptr[buf], (size_t)s->out_bytes);
        src = tv.copy;
    }
    tv.vk.ResetFences(tv.dev, 1, &tv.fence);
    tv.vk.ResetCommandBuffer(tv.cb, 0);
    VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    tv.vk.BeginCommandBuffer(tv.cb, &bi);
    const uint32_t pw = s->eye_w * 2, ph = s->eye_h;
    barrier(tv.stage, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT);
    VkBufferImageCopy c = {0};
    c.imageSubresource = (VkImageSubresourceLayers){VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    c.imageExtent = (VkExtent3D){pw, ph, 1};
    tv.CmdCopyBufferToImage(tv.cb, src, tv.stage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
    barrier(tv.stage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    VkImage dst = tv.images[idx];
    /* fit, keeping the aspect: the capture is scaled back to the stream's size */
    uint32_t w = tv.width, h = (uint32_t)((uint64_t)tv.width * ph / pw);
    if (h > tv.height) {
        h = tv.height;
        w = (uint32_t)((uint64_t)tv.height * pw / ph);
    }
    const int32_t x0 = (int32_t)(tv.width - w) / 2, y0 = (int32_t)(tv.height - h) / 2;
    const bool whole = w == tv.width && h == tv.height; /* the stream's size follows the TV: no bars */
    const bool one_to_one = whole && pw == tv.width && ph == tv.height;
    barrier(dst, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT);
    if (!whole) { /* the bars */
        const VkClearColorValue black = {{0, 0, 0, 1}};
        const VkImageSubresourceRange all = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        tv.vk.CmdClearColorImage(tv.cb, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &all);
        barrier(dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
    }
    VkImageBlit blit = {0};
    blit.srcSubresource = c.imageSubresource;
    blit.srcOffsets[1] = (VkOffset3D){(int32_t)pw, (int32_t)ph, 1};
    blit.dstSubresource = c.imageSubresource;
    blit.dstOffsets[0] = (VkOffset3D){x0, y0, 0};
    blit.dstOffsets[1] = (VkOffset3D){x0 + (int32_t)w, y0 + (int32_t)h, 1};
    tv.vk.CmdBlitImage(tv.cb, tv.stage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                       1, &blit, VK_FILTER_LINEAR);
    if (tv.rb) {
        /* tests: what the display scans out, read back */
        barrier(dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
        VkBufferImageCopy rc = {0};
        rc.imageSubresource = c.imageSubresource;
        rc.imageExtent = (VkExtent3D){tv.width, tv.height, 1};
        if (one_to_one) {
            /* 1:1 (the blit only swizzles): the stage holds the same pixels, in R8G8B8A8 */
            tv.vk.CmdCopyImageToBuffer(tv.cb, tv.stage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, tv.rb, 1, &rc);
        } else if (tv.rb_img) { /* B8G8R8A8 -> R8G8B8A8 by a 1:1 blit */
            barrier(tv.rb_img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0,
                    VK_ACCESS_TRANSFER_WRITE_BIT);
            VkImageBlit rbl = {0};
            rbl.srcSubresource = rbl.dstSubresource = c.imageSubresource;
            rbl.srcOffsets[1] = rbl.dstOffsets[1] = (VkOffset3D){(int32_t)tv.width, (int32_t)tv.height, 1};
            tv.vk.CmdBlitImage(tv.cb, dst, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, tv.rb_img,
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &rbl, VK_FILTER_NEAREST);
            barrier(tv.rb_img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                    VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
            tv.vk.CmdCopyImageToBuffer(tv.cb, tv.rb_img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, tv.rb, 1, &rc);
        } else {
            tv.vk.CmdCopyImageToBuffer(tv.cb, dst, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, tv.rb, 1, &rc);
        }
        barrier(dst, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_ACCESS_TRANSFER_READ_BIT,
                0);
    } else {
        barrier(dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                VK_ACCESS_TRANSFER_WRITE_BIT, 0);
    }
    tv.vk.EndCommandBuffer(tv.cb);
    const XrTime t1 = xr_now();
    const VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    VkSubmitInfo sub = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
    sub.waitSemaphoreCount = 1;
    sub.pWaitSemaphores = &tv.acquired;
    sub.pWaitDstStageMask = &wait_stage;
    sub.commandBufferCount = 1;
    sub.pCommandBuffers = &tv.cb;
    sub.signalSemaphoreCount = 1;
    sub.pSignalSemaphores = &tv.done;
    if (tv.vk.QueueSubmit(tv.queue, 1, &sub, tv.fence) != VK_SUCCESS) {
        TV_LOG("submit failed, TV output off");
        tv.on = false;
        return -1;
    }
    VkPresentInfoKHR pi = {VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &tv.done;
    pi.swapchainCount = 1;
    pi.pSwapchains = &tv.swapchain;
    pi.pImageIndices = &idx;
    r = tv.QueuePresentKHR(tv.queue, &pi);
    if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) {
        TV_LOG("present -> %d, TV output off", r);
        tv.on = false;
        return -1;
    }
    tv.presented++;
    const XrTime t2 = xr_now();
    tv.t_prep += t1 - t0;
    tv.t_submit += t2 - t1;
    tv.t_n++;
    if (tv.rb && sim_flip) {
        /* tests: the flip is queued now, its picture follows once the GPU is done */
        const uint64_t at = mono_ns();
        if (sim_flip(NULL, 0, 0, 0, at) < 0) {
            tv.skipped++;
            tv.skip_acquire++;
            return -1;
        }
        pthread_mutex_lock(&flipper.m);
        if (!flipper.started && pthread_create(&flipper.th, NULL, flip_thread, NULL) == 0)
            flipper.started = true;
        flipper.presented_ns = at;
        flipper.pending = flipper.started;
        pthread_cond_broadcast(&flipper.cv);
        pthread_mutex_unlock(&flipper.m);
    }
    return 0;
}
