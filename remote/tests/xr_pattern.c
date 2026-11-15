/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * A Ghost VR game stand-in for the remote backend on the Mac: an OpenXR app
 * linked with PS5XR (hosted, XR_KHR_vulkan_enable, MoltenVK) and the WiVRn
 * remote backend (remote/backend), as a PC game runs on the PS5 in remote
 * mode. It waits for a headset (the Quest 3 stand-in), then renders a
 * projection layer every frame for GV_PATTERN_SECS seconds (default 20):
 *   - each eye tinted (left red, right blue) with a grid every 64 px,
 *   - five colour patches across the top (black, white, red, green, blue:
 *     values an sRGB curve leaves alone, so what the headset shows can be
 *     checked against them exactly),
 *   - the frame number as a 16-bit barcode across the middle.
 * Each frame it also reads both controllers from the backend: trigger presses
 * (the stand-in presses both every 2 s) are counted and each answered with a
 * 0.1 s haptic pulse on that hand, which the stand-in logs ("quest3: haptic").
 * Prints frames rendered and the backend's stats at the end. Exit 0 when the
 * session ran, at least 90% of the expected frames were submitted, and each
 * hand was tracked (left of the right one, at hand height) and pressed.
 *   GV_PATTERN_EYE=WxH  swapchain size per eye (default 1280x1440)
 */
#define XR_USE_GRAPHICS_API_VULKAN
#include <vulkan/vulkan.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "ps5xr_host.h"
#include "ps5xr_remote.h"
#include "psvr2.h"
int gv_avcap_sim_play(const int16_t *pcm, uint32_t frames); /* tests/gv_avcap_mac.cpp: the TV's speaker */
#ifdef GV_PATTERN_DYLIB
#include <unistd.h>
#include "xr_pattern_dylib.h" /* the runtime as its own image the game loads and frees (xr_pattern_unload) */
#endif

#define XR(call)                                                                                                     \
    do {                                                                                                             \
        XrResult r_ = (call);                                                                                        \
        if (XR_FAILED(r_)) {                                                                                         \
            printf("pattern: FAIL %s:%d: %s -> %d\n", __FILE__, __LINE__, #call, r_);                                \
            exit(1);                                                                                                 \
        }                                                                                                            \
    } while (0)
#define VK(call)                                                                                                     \
    do {                                                                                                             \
        VkResult r_ = (call);                                                                                        \
        if (r_ != VK_SUCCESS) {                                                                                      \
            printf("pattern: FAIL %s:%d: %s -> %d\n", __FILE__, __LINE__, #call, r_);                                \
            exit(1);                                                                                                 \
        }                                                                                                            \
    } while (0)

static VkInstance vki;
static VkPhysicalDevice vkp;
static VkDevice vkd;
static VkQueue vkq;
static uint32_t qfam;
static VkCommandPool pool;

/* "a b c" -> names[] (pointers into a copy of the string), after `have` already in names */
static uint32_t split_exts(char *s, const char **names, uint32_t have, uint32_t cap)
{
    for (char *t = strtok(s, " "); t && have < cap; t = strtok(NULL, " "))
        names[have++] = t;
    return have;
}

static void vk_init(char *extra)
{
    const char *iext[8] = {"VK_KHR_portability_enumeration", "VK_KHR_get_physical_device_properties2"};
    const uint32_t ni = split_exts(extra, iext, 2, 8);
    VkApplicationInfo app = {VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.apiVersion = VK_API_VERSION_1_1;
    VkInstanceCreateInfo ici = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.flags = VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
    ici.pApplicationInfo = &app;
    ici.enabledExtensionCount = ni;
    ici.ppEnabledExtensionNames = iext;
    VK(vkCreateInstance(&ici, NULL, &vki));
}

static void vk_device(VkPhysicalDevice phys, char *extra)
{
    vkp = phys;
    uint32_t n = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(vkp, &n, NULL);
    VkQueueFamilyProperties qf[16];
    n = n > 16 ? 16 : n;
    vkGetPhysicalDeviceQueueFamilyProperties(vkp, &n, qf);
    qfam = UINT32_MAX;
    for (uint32_t i = 0; i < n && qfam == UINT32_MAX; i++)
        if ((qf[i].queueFlags & (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) ==
            (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT))
            qfam = i;
    float prio = 1;
    VkDeviceQueueCreateInfo qi = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qi.queueFamilyIndex = qfam;
    qi.queueCount = 1;
    qi.pQueuePriorities = &prio;
    const char *dext[8] = {"VK_KHR_portability_subset"};
    const uint32_t nd = split_exts(extra, dext, 1, 8);
    VkDeviceCreateInfo dci = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qi;
    dci.enabledExtensionCount = nd;
    dci.ppEnabledExtensionNames = dext;
    VK(vkCreateDevice(vkp, &dci, NULL, &vkd));
    vkGetDeviceQueue(vkd, qfam, 0, &vkq);
    VkCommandPoolCreateInfo pi = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pi.queueFamilyIndex = qfam;
    VK(vkCreateCommandPool(vkd, &pi, NULL, &pool));
}

static uint32_t mem_type(uint32_t bits, VkMemoryPropertyFlags want)
{
    VkPhysicalDeviceMemoryProperties mp;
    vkGetPhysicalDeviceMemoryProperties(vkp, &mp);
    for (uint32_t i = 0; i < mp.memoryTypeCount; i++)
        if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & want) == want)
            return i;
    printf("pattern: FAIL no memory type\n");
    exit(1);
}

/* -- the picture -------------------------------------------------------------------- */
static uint32_t W = 1280, H = 1440;
static uint8_t *staging;        /* both eyes, one after the other (RGBA8) */
static VkBuffer stage_buf;
static VkCommandBuffer cb;
static VkFence fence;

static const uint8_t patches[5][3] = {{0, 0, 0}, {255, 255, 255}, {255, 0, 0}, {0, 255, 0}, {0, 0, 255}};
#define PATCH 160 /* px, from y = PATCH_Y */
#define PATCH_Y 128
#define BAR_Y0 (H / 2 - 40)
#define BAR_BLOCK 40

static void put(uint8_t *eye, uint32_t x, uint32_t y, uint8_t r, uint8_t g, uint8_t b)
{
    uint8_t *p = eye + ((size_t)y * W + x) * 4;
    p[0] = r;
    p[1] = g;
    p[2] = b;
    p[3] = 255;
}

static void draw_static(int e)
{
    uint8_t *eye = staging + (size_t)e * W * H * 4;
    for (uint32_t y = 0; y < H; y++)
        for (uint32_t x = 0; x < W; x++) {
            const uint8_t v = (uint8_t)(40 + 160 * x / W);
            if (x % 64 == 0 || y % 64 == 0)
                put(eye, x, y, 220, 220, 220);
            else if (e == 0)
                put(eye, x, y, v, v / 3, v / 4);
            else
                put(eye, x, y, v / 4, v / 3, v);
        }
    /* the patches, centred across the eye */
    const uint32_t x0 = (W - 5 * PATCH) / 2;
    for (int k = 0; k < 5; k++)
        for (uint32_t y = PATCH_Y; y < PATCH_Y + PATCH; y++)
            for (uint32_t x = x0 + k * PATCH; x < x0 + (k + 1) * PATCH; x++)
                put(eye, x, y, patches[k][0], patches[k][1], patches[k][2]);
}

static void draw_barcode(int e, uint32_t n)
{
    uint8_t *eye = staging + (size_t)e * W * H * 4;
    const uint32_t x0 = (W - 16 * BAR_BLOCK) / 2;
    for (int bit = 0; bit < 16; bit++) {
        const uint8_t v = (n >> (15 - bit)) & 1 ? 255 : 0;
        for (uint32_t y = BAR_Y0; y < BAR_Y0 + 80; y++)
            for (uint32_t x = x0 + bit * BAR_BLOCK; x < x0 + (bit + 1) * BAR_BLOCK; x++)
                put(eye, x, y, v, v, v);
    }
}

static void staging_init(void)
{
    const VkDeviceSize size = (VkDeviceSize)W * H * 4 * 2;
    VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = size;
    bi.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    VK(vkCreateBuffer(vkd, &bi, NULL, &stage_buf));
    VkMemoryRequirements mr;
    vkGetBufferMemoryRequirements(vkd, stage_buf, &mr);
    VkMemoryAllocateInfo ma = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ma.allocationSize = mr.size;
    ma.memoryTypeIndex =
        mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VkDeviceMemory mem;
    VK(vkAllocateMemory(vkd, &ma, NULL, &mem));
    VK(vkBindBufferMemory(vkd, stage_buf, mem, 0));
    VK(vkMapMemory(vkd, mem, 0, size, 0, (void **)&staging));
    draw_static(0);
    draw_static(1);
    VkCommandBufferAllocateInfo ai = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.commandPool = pool;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;
    VK(vkAllocateCommandBuffers(vkd, &ai, &cb));
    VkFenceCreateInfo fi = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VK(vkCreateFence(vkd, &fi, NULL, &fence));
}

/* Both layers of the swapchain image from the staging buffer (the image rests in
 * COLOR_ATTACHMENT_OPTIMAL, as PS5XR keeps them). */
static void upload(VkImage img)
{
    VK(vkResetCommandBuffer(cb, 0));
    VkCommandBufferBeginInfo cbi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    vkBeginCommandBuffer(cb, &cbi);
    VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    b.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = img;
    b.subresourceRange = (VkImageSubresourceRange){VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 2};
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL,
                         1, &b);
    VkBufferImageCopy c[2] = {{0}, {0}};
    for (int e = 0; e < 2; e++) {
        c[e].bufferOffset = (VkDeviceSize)e * W * H * 4;
        c[e].imageSubresource = (VkImageSubresourceLayers){VK_IMAGE_ASPECT_COLOR_BIT, 0, (uint32_t)e, 1};
        c[e].imageExtent = (VkExtent3D){W, H, 1};
    }
    vkCmdCopyBufferToImage(cb, stage_buf, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 2, c);
    b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL,
                         1, &b);
    vkEndCommandBuffer(cb);
    VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cb;
    VK(vkQueueSubmit(vkq, 1, &si, fence));
    VK(vkWaitForFences(vkd, 1, &fence, VK_TRUE, UINT64_MAX));
    VK(vkResetFences(vkd, 1, &fence));
}

/* -- OpenXR -------------------------------------------------------------------------- */
static XrInstance xi;
static XrSystemId sys;
static XrSession ss;
static XrSpace stage;
static XrSwapchain sc;
static VkImage sc_img[4];
static uint32_t sc_n;

static double now_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

/* The title's own presenter giving VideoOut up (prospero-win's pw_wine_release_display): it
 * must come before PS5XR's first display query, or the driver opens VideoOut beside the title's
 * (console 11-14). */
static int release_display(void)
{
    printf("[pattern] title: video output handed to the Vulkan driver\n");
    return 0;
}

int main(void)
{
    const char *e = getenv("GV_PATTERN_EYE");
    if (e)
        sscanf(e, "%ux%u", &W, &H);
    const double secs = getenv("GV_PATTERN_SECS") ? atof(getenv("GV_PATTERN_SECS")) : 20.0;
    setvbuf(stdout, NULL, _IOLBF, 0);
#ifdef GV_PATTERN_DYLIB
    gv_rt_load();
#endif

    /* GV_PATTERN_PROBE=1: hosted like a PC tile (xrDestroyInstance takes the headset down,
     * wineopenxr's bridge), and first Google Earth VR's probe (11-14): an instance that waits
     * for the headset, then goes away, then the real one. The headset must stay connected. */
    if (getenv("GV_PATTERN_PROBE")) {
        ps5xr_host_config hc = {0};
        hc.shutdown_on_destroy = 1;
        hc.release_display = release_display; /* prospero-win's title hands its VideoOut over */
        ps5xr_set_host(&hc);
        const char *pext[] = {XR_KHR_VULKAN_ENABLE_EXTENSION_NAME};
        XrInstanceCreateInfo pci = {XR_TYPE_INSTANCE_CREATE_INFO};
        strcpy(pci.applicationInfo.applicationName, "ghostvr remote pattern probe");
        pci.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 1, 0);
        pci.enabledExtensionCount = 1;
        pci.enabledExtensionNames = pext;
        XrInstance pi;
        XR(xrCreateInstance(&pci, &pi));
        XrSystemGetInfo pgi = {XR_TYPE_SYSTEM_GET_INFO};
        pgi.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
        XrSystemId psys;
        printf("pattern: probe instance waiting for a headset\n");
        XR(xrGetSystem(pi, &pgi, &psys));
        XR(xrDestroyInstance(pi));
#ifdef GV_PATTERN_DYLIB
        /* GV_PATTERN_PROBE=unload: and the game's OpenXR loader frees the runtime with its last
         * instance (Unity games, OpenComposite; Quest RC1 11-14: Beat Saber and Angry Birds VR died
         * 1-3 s after the headset connected), then loads it again for the real instance. */
        if (!strcmp(getenv("GV_PATTERN_PROBE"), "unload")) {
            gv_rt_free();
            printf("pattern: the game freed the runtime\n");
            sleep(3); /* the stream server's threads run on meanwhile */
            gv_rt_load();
            printf("pattern: the game loaded the runtime again\n");
        }
#endif
        printf("pattern: probe instance gone, the real one starts\n");
    }

    const char *ext[] = {XR_KHR_VULKAN_ENABLE_EXTENSION_NAME};
    XrInstanceCreateInfo ci = {XR_TYPE_INSTANCE_CREATE_INFO};
    strcpy(ci.applicationInfo.applicationName, "ghostvr remote pattern");
    ci.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 1, 0);
    ci.enabledExtensionCount = 1;
    ci.enabledExtensionNames = ext;
    XR(xrCreateInstance(&ci, &xi));
    PFN_xrGetVulkanGraphicsDeviceKHR get_device;
    PFN_xrGetVulkanGraphicsRequirementsKHR get_req;
    PFN_xrSetVulkanLoaderPS5XR set_loader;
    PFN_xrGetVulkanInstanceExtensionsKHR get_iext;
    PFN_xrGetVulkanDeviceExtensionsKHR get_dext;
    XR(xrGetInstanceProcAddr(xi, "xrGetVulkanInstanceExtensionsKHR", (PFN_xrVoidFunction *)&get_iext));
    XR(xrGetInstanceProcAddr(xi, "xrGetVulkanDeviceExtensionsKHR", (PFN_xrVoidFunction *)&get_dext));
    XR(xrGetInstanceProcAddr(xi, "xrGetVulkanGraphicsDeviceKHR", (PFN_xrVoidFunction *)&get_device));
    XR(xrGetInstanceProcAddr(xi, "xrGetVulkanGraphicsRequirementsKHR", (PFN_xrVoidFunction *)&get_req));
    XR(xrGetInstanceProcAddr(xi, PS5XR_SET_VULKAN_LOADER_NAME, (PFN_xrVoidFunction *)&set_loader));
    XR(set_loader(xi, vkGetInstanceProcAddr));
    printf("pattern: waiting for a headset\n");
    XrSystemGetInfo gi = {XR_TYPE_SYSTEM_GET_INFO};
    gi.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    XR(xrGetSystem(xi, &gi, &sys));
    XrSystemProperties sp = {XR_TYPE_SYSTEM_PROPERTIES};
    XR(xrGetSystemProperties(xi, sys, &sp));
    printf("pattern: system \"%s\" (vendor 0x%x)\n", sp.systemName, sp.vendorId);
    XrGraphicsRequirementsVulkanKHR req = {XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN_KHR};
    XR(get_req(xi, sys, &req));
    /* what the runtime needs enabled (the TV output's surface and swapchain, when it has one) */
    char iext_s[512] = "", dext_s[512] = "";
    uint32_t len = 0;
    XR(get_iext(xi, sys, sizeof iext_s, &len, iext_s));
    XR(get_dext(xi, sys, sizeof dext_s, &len, dext_s));
    printf("pattern: the runtime wants instance [%s] device [%s]\n", iext_s, dext_s);
    vk_init(iext_s);
    VkPhysicalDevice phys;
    XR(get_device(xi, sys, vki, &phys));
    vk_device(phys, dext_s);
    XrGraphicsBindingVulkanKHR gb = {XR_TYPE_GRAPHICS_BINDING_VULKAN_KHR};
    gb.instance = vki;
    gb.physicalDevice = vkp;
    gb.device = vkd;
    gb.queueFamilyIndex = qfam;
    XrSessionCreateInfo sci = {XR_TYPE_SESSION_CREATE_INFO, &gb};
    sci.systemId = sys;
    XR(xrCreateSession(xi, &sci, &ss));
    XrSessionBeginInfo bi = {XR_TYPE_SESSION_BEGIN_INFO};
    bi.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    XR(xrBeginSession(ss, &bi));
    XrReferenceSpaceCreateInfo rs = {XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    rs.poseInReferenceSpace.orientation.w = 1;
    rs.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_STAGE;
    XR(xrCreateReferenceSpace(ss, &rs, &stage));
    XrViewConfigurationView vv[2] = {{XR_TYPE_VIEW_CONFIGURATION_VIEW}, {XR_TYPE_VIEW_CONFIGURATION_VIEW}};
    uint32_t n;
    XR(xrEnumerateViewConfigurationViews(xi, sys, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 2, &n, vv));
    /* drawn 1:1 at the stream's size per eye, so the capture simulation can read the barcode */
    if (getenv("GV_PATTERN_EYE"))
        sscanf(getenv("GV_PATTERN_EYE"), "%ux%u", &W, &H);
    printf("pattern: recommended %ux%u per eye, drawing %ux%u\n", vv[0].recommendedImageRectWidth,
           vv[0].recommendedImageRectHeight, W, H);

    XrSwapchainCreateInfo sci2 = {XR_TYPE_SWAPCHAIN_CREATE_INFO};
    sci2.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
    sci2.format = VK_FORMAT_R8G8B8A8_UNORM;
    sci2.sampleCount = 1;
    sci2.width = W;
    sci2.height = H;
    sci2.faceCount = 1;
    sci2.arraySize = 2;
    sci2.mipCount = 1;
    XR(xrCreateSwapchain(ss, &sci2, &sc));
    XrSwapchainImageVulkanKHR im[4] = {{XR_TYPE_SWAPCHAIN_IMAGE_VULKAN_KHR},
                                       {XR_TYPE_SWAPCHAIN_IMAGE_VULKAN_KHR},
                                       {XR_TYPE_SWAPCHAIN_IMAGE_VULKAN_KHR},
                                       {XR_TYPE_SWAPCHAIN_IMAGE_VULKAN_KHR}};
    XR(xrEnumerateSwapchainImages(sc, 4, &sc_n, (XrSwapchainImageBaseHeader *)im));
    for (uint32_t i = 0; i < sc_n; i++)
        sc_img[i] = im[i].image;
    staging_init();

    uint32_t frames = 0, rendered = 0;
    uint32_t presses[2] = {0, 0}, tracked[2] = {0, 0}, polled = 0, held[2] = {0, 0}, placed = 0;
    /* sound: 440 Hz left, 660 Hz right, 48 kHz stereo, as much as has played since the start */
    uint64_t audio_sent = 0, audio_taken = 0;
    const char *helper_env = getenv("GV_REMOTE_CAPTURE_HELPER");
    const int tv_sound = helper_env && atoi(helper_env) != 0;
    double audio_t0 = 0;
    int16_t pcm[2 * 4800];
    const double t0 = now_s();
    double fps_hz = 0;
    while (now_s() - t0 < secs) {
        XrEventDataBuffer ev = {XR_TYPE_EVENT_DATA_BUFFER};
        while (xrPollEvent(xi, &ev) == XR_SUCCESS)
            ev.type = XR_TYPE_EVENT_DATA_BUFFER;
        XrFrameWaitInfo wi = {XR_TYPE_FRAME_WAIT_INFO};
        XrFrameState st = {XR_TYPE_FRAME_STATE};
        XR(xrWaitFrame(ss, &wi, &st));
        if (!fps_hz && st.predictedDisplayPeriod)
            fps_hz = 1e9 / (double)st.predictedDisplayPeriod;
        if (psvr2_ready()) {
            psvr2_controller c[2];
            polled++;
            for (int k = 0; k < 2; k++) {
                psvr2_get_controller(k, 0, &c[k]);
                tracked[k] += c[k].tracked != 0;
                const uint32_t down = (c[k].buttons & PSVR2_BTN_TRIGGER) != 0;
                if (down && !held[k]) {
                    presses[k]++;
                    psvr2_haptic(k, 0.5f, 0.1f);
                }
                held[k] = down;
            }
            if (c[0].tracked && c[1].tracked && c[0].pose.pos[0] < c[1].pose.pos[0] && c[0].pose.pos[1] > 0.6f &&
                c[0].pose.pos[1] < 1.8f && c[0].source == 4)
                placed++;
        }
        if (psvr2_ready()) {
            if (!audio_t0)
                audio_t0 = now_s();
            uint64_t due = (uint64_t)((now_s() - audio_t0) * 48000.0);
            while (audio_sent < due) {
                uint32_t n = (uint32_t)(due - audio_sent > 4800 ? 4800 : due - audio_sent);
                for (uint32_t i = 0; i < n; i++) {
                    const double t = (double)(audio_sent + i) / 48000.0;
                    pcm[2 * i] = (int16_t)(8000 * sin(2 * M_PI * 440 * t));
                    pcm[2 * i + 1] = (int16_t)(8000 * sin(2 * M_PI * 660 * t));
                }
                /* the console's path (GV_REMOTE_CAPTURE_HELPER=1): the game plays on the TV, the capture takes it from there */
                audio_taken += (uint64_t)(tv_sound ? gv_avcap_sim_play(pcm, n) : ps5xr_remote_audio(pcm, n, 2, 48000));
                audio_sent += n;
            }
        }
        XrFrameBeginInfo fbi = {XR_TYPE_FRAME_BEGIN_INFO};
        XR(xrBeginFrame(ss, &fbi));
        frames++;
        XrViewLocateInfo li = {XR_TYPE_VIEW_LOCATE_INFO};
        li.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
        li.displayTime = st.predictedDisplayTime;
        li.space = stage;
        XrViewState vs = {XR_TYPE_VIEW_STATE};
        XrView views[2] = {{XR_TYPE_VIEW}, {XR_TYPE_VIEW}};
        XR(xrLocateViews(ss, &li, &vs, 2, &n, views));
        XrCompositionLayerProjectionView pv[2] = {{XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW},
                                                  {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW}};
        XrCompositionLayerProjection proj = {XR_TYPE_COMPOSITION_LAYER_PROJECTION};
        const XrCompositionLayerBaseHeader *layers[1] = {(const XrCompositionLayerBaseHeader *)&proj};
        uint32_t nlayers = 0;
        if (st.shouldRender) {
            uint32_t idx;
            XR(xrAcquireSwapchainImage(sc, NULL, &idx));
            XrSwapchainImageWaitInfo swi = {XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
            swi.timeout = XR_INFINITE_DURATION;
            XR(xrWaitSwapchainImage(sc, &swi));
            draw_barcode(0, frames);
            draw_barcode(1, frames);
            upload(sc_img[idx]);
            XrSwapchainImageReleaseInfo ri = {XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
            XR(xrReleaseSwapchainImage(sc, &ri));
            for (int k = 0; k < 2; k++) {
                pv[k].pose = views[k].pose;
                pv[k].fov = views[k].fov;
                pv[k].subImage.swapchain = sc;
                pv[k].subImage.imageRect.extent = (XrExtent2Di){(int32_t)W, (int32_t)H};
                pv[k].subImage.imageArrayIndex = (uint32_t)k;
            }
            proj.space = stage;
            proj.viewCount = 2;
            proj.views = pv;
            nlayers = 1;
            rendered++;
        }
        XrFrameEndInfo ei = {XR_TYPE_FRAME_END_INFO};
        ei.displayTime = st.predictedDisplayTime;
        ei.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
        ei.layerCount = nlayers;
        ei.layers = layers;
        XR(xrEndFrame(ss, &ei));
    }
    const double took = now_s() - t0;
    psvr2_stats s;
    psvr2_get_stats(&s);
    const double expect = fps_hz * took;
    const int inputs_ok = polled && tracked[0] > 0.8 * polled && tracked[1] > 0.8 * polled && placed > 0.8 * polled &&
                          presses[0] >= 3 && presses[1] >= 3;
    printf("pattern: controllers over %u frames with a headset: tracked %u / %u, placed %u, trigger presses %u / %u: %s\n",
           polled, tracked[0], tracked[1], placed, presses[0], presses[1], inputs_ok ? "ok" : "FAILED");
    printf("pattern: sound: %llu frames made, %llu taken by the backend\n", (unsigned long long)audio_sent,
           (unsigned long long)audio_taken);
    const int ok = expect > 0 && rendered >= 0.9 * expect && inputs_ok;
    printf("pattern: %u frames (%u rendered) in %.1f s = %.1f fps at a %.0f fps pace; backend: %llu encoded, %llu "
           "replaced, %llu without a headset: %s\n",
           frames, rendered, took, rendered / took, fps_hz, (unsigned long long)s.frames, (unsigned long long)s.repeated,
           (unsigned long long)s.errors, ok ? "ok" : "FAILED");
    xrEndSession(ss);
    xrDestroySession(ss);
    xrDestroyInstance(xi);
    psvr2_shutdown();
    return ok ? 0 : 1;
}
