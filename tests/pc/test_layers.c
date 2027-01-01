/*
 * PS5XR's compositor on the host GPU (MoltenVK) with the null PS VR2: every
 * layer type the layer pass composes (PLAN B3), checked pixel by pixel against
 * a reference written from the OpenXR definitions in double precision.
 *
 * The runtime runs as it does inside wineopenxr.prx (hosted, XR_KHR_vulkan_enable:
 * the app makes the VkInstance/VkDevice and hands over vkGetInstanceProcAddr).
 * Each frame's output buffer (what Hmd2 would read: RGBA8, both eyes side by
 * side, display-encoded) is compared with the reference wherever the reference
 * is certain; pixels within a pixel of a layer or texture edge are skipped.
 */
#define XR_USE_GRAPHICS_API_VULKAN
#include <vulkan/vulkan.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ps5xr_host.h"
#include "psvr2_null.h"
#include "xr_internal.h" /* the session's warp axes */
#include "xr_perf.h"

void eye_size(uint32_t *w, uint32_t *h); /* xr_instance.c */

static int failures;
/* xr_instance.c: next launch's output scale from this one's costs */
float output_next(float scale, double app_ms, double comp_ms, double frame_ms, double refresh_ms, int *holds,
                  int *could);
#define CHECK(c, ...)                                                                                                \
    do {                                                                                                             \
        if (!(c)) {                                                                                                  \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                              \
            printf(__VA_ARGS__);                                                                                     \
            printf("\n");                                                                                            \
            failures++;                                                                                              \
        }                                                                                                            \
    } while (0)
#define XR(call)                                                                                                     \
    do {                                                                                                             \
        XrResult r_ = (call);                                                                                        \
        if (XR_FAILED(r_)) {                                                                                         \
            printf("FAIL %s:%d: %s -> %d\n", __FILE__, __LINE__, #call, r_);                                         \
            exit(1);                                                                                                 \
        }                                                                                                            \
    } while (0)
#define VK(call)                                                                                                     \
    do {                                                                                                             \
        VkResult r_ = (call);                                                                                        \
        if (r_ != VK_SUCCESS) {                                                                                      \
            printf("FAIL %s:%d: %s -> %d\n", __FILE__, __LINE__, #call, r_);                                         \
            exit(1);                                                                                                 \
        }                                                                                                            \
    } while (0)

/* -- Vulkan -------------------------------------------------------------------------- */
static VkInstance vki;
static VkPhysicalDevice vkp;
static VkDevice vkd;
static VkQueue vkq;
static uint32_t qfam;
static VkCommandPool pool;

static void vk_init(void)
{
    const char *iext[] = {"VK_KHR_portability_enumeration", "VK_KHR_get_physical_device_properties2"};
    VkApplicationInfo app = {VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.apiVersion = VK_API_VERSION_1_1;
    VkInstanceCreateInfo ici = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.flags = VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
    ici.pApplicationInfo = &app;
    ici.enabledExtensionCount = 2;
    ici.ppEnabledExtensionNames = iext;
    const char *layer = "VK_LAYER_KHRONOS_validation";
    if (getenv("GVR_VALIDATION")) {
        ici.enabledLayerCount = 1;
        ici.ppEnabledLayerNames = &layer;
    }
    VK(vkCreateInstance(&ici, NULL, &vki));
}

static void vk_device(VkPhysicalDevice phys)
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
    uint32_t en = 0;
    vkEnumerateDeviceExtensionProperties(vkp, NULL, &en, NULL);
    VkExtensionProperties *ep = calloc(en, sizeof *ep);
    vkEnumerateDeviceExtensionProperties(vkp, NULL, &en, ep);
    const char *dext[1];
    uint32_t dn = 0;
    for (uint32_t i = 0; i < en; i++)
        if (!strcmp(ep[i].extensionName, "VK_KHR_portability_subset"))
            dext[dn++] = "VK_KHR_portability_subset";
    free(ep);
    VkDeviceCreateInfo dci = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qi;
    dci.enabledExtensionCount = dn;
    dci.ppEnabledExtensionNames = dext;
    VK(vkCreateDevice(vkp, &dci, NULL, &vkd));
    vkGetDeviceQueue(vkd, qfam, 0, &vkq);
    VkCommandPoolCreateInfo pi = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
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
    printf("FAIL: no memory type\n");
    exit(1);
}

/* Fills one layer of a swapchain image (resting in COLOR_ATTACHMENT_OPTIMAL, as the runtime keeps
 * them) from w x h texels of 4 bytes, or of 8 bytes (half floats) when half is set. */
static void upload(VkImage img, uint32_t layer, uint32_t w, uint32_t h, const void *texels, size_t texel_size)
{
    const VkDeviceSize size = (VkDeviceSize)w * h * texel_size;
    VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = size;
    bi.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    VkBuffer buf;
    VK(vkCreateBuffer(vkd, &bi, NULL, &buf));
    VkMemoryRequirements mr;
    vkGetBufferMemoryRequirements(vkd, buf, &mr);
    VkMemoryAllocateInfo ma = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ma.allocationSize = mr.size;
    ma.memoryTypeIndex =
        mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VkDeviceMemory mem;
    VK(vkAllocateMemory(vkd, &ma, NULL, &mem));
    VK(vkBindBufferMemory(vkd, buf, mem, 0));
    void *p;
    VK(vkMapMemory(vkd, mem, 0, size, 0, &p));
    memcpy(p, texels, size);
    VkCommandBufferAllocateInfo ai = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.commandPool = pool;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;
    VkCommandBuffer cb;
    VK(vkAllocateCommandBuffers(vkd, &ai, &cb));
    VkCommandBufferBeginInfo cbi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    vkBeginCommandBuffer(cb, &cbi);
    VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    b.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = img;
    b.subresourceRange = (VkImageSubresourceRange){VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, layer, 1};
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL,
                         1, &b);
    VkBufferImageCopy c = {0};
    c.imageSubresource = (VkImageSubresourceLayers){VK_IMAGE_ASPECT_COLOR_BIT, 0, layer, 1};
    c.imageExtent = (VkExtent3D){w, h, 1};
    vkCmdCopyBufferToImage(cb, buf, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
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
    VK(vkQueueSubmit(vkq, 1, &si, VK_NULL_HANDLE));
    VK(vkQueueWaitIdle(vkq));
    vkFreeCommandBuffers(vkd, pool, 1, &cb);
    vkDestroyBuffer(vkd, buf, NULL);
    vkFreeMemory(vkd, mem, NULL);
}

/* -- OpenXR ---------------------------------------------------------------------------- */
static XrInstance xi;
static XrSystemId sys;
static XrSession ss;
static XrSpace view_space, stage_space;
static uint32_t eye_w, eye_h;

#define FN(name) PFN_##name name##_p
#define GET(name) XR(xrGetInstanceProcAddr(xi, #name, (PFN_xrVoidFunction *)&name##_p))
static FN(xrGetVulkanGraphicsDeviceKHR);
static FN(xrGetVulkanGraphicsRequirementsKHR);
static PFN_xrSetVulkanLoaderPS5XR set_loader;

static void xr_init(void)
{
    const char *ext[] = {XR_KHR_VULKAN_ENABLE_EXTENSION_NAME, XR_KHR_COMPOSITION_LAYER_CYLINDER_EXTENSION_NAME,
                         XR_KHR_COMPOSITION_LAYER_COLOR_SCALE_BIAS_EXTENSION_NAME,
                         XR_META_PERFORMANCE_METRICS_EXTENSION_NAME};
    XrInstanceCreateInfo ci = {XR_TYPE_INSTANCE_CREATE_INFO};
    strcpy(ci.applicationInfo.applicationName, "ghostvr layer test");
    ci.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 1, 0);
    ci.enabledExtensionCount = 4;
    ci.enabledExtensionNames = ext;
    XR(xrCreateInstance(&ci, &xi));
    GET(xrGetVulkanGraphicsDeviceKHR);
    GET(xrGetVulkanGraphicsRequirementsKHR);
    XR(xrGetInstanceProcAddr(xi, PS5XR_SET_VULKAN_LOADER_NAME, (PFN_xrVoidFunction *)&set_loader));
    XR(set_loader(xi, vkGetInstanceProcAddr));
    XrSystemGetInfo gi = {XR_TYPE_SYSTEM_GET_INFO};
    gi.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    XR(xrGetSystem(xi, &gi, &sys));
    XrGraphicsRequirementsVulkanKHR req = {XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN_KHR};
    XR(xrGetVulkanGraphicsRequirementsKHR_p(xi, sys, &req));
    VkPhysicalDevice phys;
    XR(xrGetVulkanGraphicsDeviceKHR_p(xi, sys, vki, &phys));
    vk_device(phys);
    XrGraphicsBindingVulkanKHR gb = {XR_TYPE_GRAPHICS_BINDING_VULKAN_KHR};
    gb.instance = vki;
    gb.physicalDevice = vkp;
    gb.device = vkd;
    gb.queueFamilyIndex = qfam;
    XrSessionCreateInfo sci = {XR_TYPE_SESSION_CREATE_INFO, &gb};
    sci.systemId = sys;
    XR(xrCreateSession(xi, &sci, &ss));
    XrEventDataBuffer ev = {XR_TYPE_EVENT_DATA_BUFFER};
    while (xrPollEvent(xi, &ev) == XR_SUCCESS)
        ev.type = XR_TYPE_EVENT_DATA_BUFFER;
    XrSessionBeginInfo bi = {XR_TYPE_SESSION_BEGIN_INFO};
    bi.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    XR(xrBeginSession(ss, &bi));
    XrReferenceSpaceCreateInfo rs = {XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    rs.poseInReferenceSpace.orientation.w = 1;
    rs.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
    XR(xrCreateReferenceSpace(ss, &rs, &view_space));
    rs.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_STAGE;
    XR(xrCreateReferenceSpace(ss, &rs, &stage_space));
    /* core in OpenXR 1.1: no extension enabled here, as Unity's plugin does */
    rs.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL_FLOOR_EXT;
    XrSpace floor_space;
    XR(xrCreateReferenceSpace(ss, &rs, &floor_space));
    uint32_t space_types = 0;
    XR(xrEnumerateReferenceSpaces(ss, 0, &space_types, NULL));
    if (space_types != 4) {
        fprintf(stderr, "xrEnumerateReferenceSpaces: %u types, not 4\n", space_types);
        exit(1);
    }
    XrViewConfigurationView vv[2] = {{XR_TYPE_VIEW_CONFIGURATION_VIEW}, {XR_TYPE_VIEW_CONFIGURATION_VIEW}};
    uint32_t n;
    XR(xrEnumerateViewConfigurationViews(xi, sys, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 2, &n, vv));
    /* Frames are drawn at the output eye's size (the recommended size is the probe's, research/06 7c). */
    eye_size(&eye_w, &eye_h);
    CHECK(vv[0].recommendedImageRectWidth >= 1984 && vv[0].recommendedImageRectHeight >= 2023, "recommended size %ux%u",
          vv[0].recommendedImageRectWidth, vv[0].recommendedImageRectHeight);
}

typedef struct {
    XrSwapchain h;
    VkImage img[3];
    uint32_t n, w, h_, layers;
} swapchain;

static swapchain make_swapchain(VkFormat f, uint32_t w, uint32_t h, uint32_t layers, int is_static)
{
    swapchain s = {0};
    XrSwapchainCreateInfo ci = {XR_TYPE_SWAPCHAIN_CREATE_INFO};
    ci.createFlags = is_static ? XR_SWAPCHAIN_CREATE_STATIC_IMAGE_BIT : 0;
    ci.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT |
                    XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
    ci.format = f;
    ci.sampleCount = 1;
    ci.width = w;
    ci.height = h;
    ci.faceCount = 1;
    ci.arraySize = layers;
    ci.mipCount = 1;
    XR(xrCreateSwapchain(ss, &ci, &s.h));
    XrSwapchainImageVulkanKHR im[3] = {{XR_TYPE_SWAPCHAIN_IMAGE_VULKAN_KHR},
                                       {XR_TYPE_SWAPCHAIN_IMAGE_VULKAN_KHR},
                                       {XR_TYPE_SWAPCHAIN_IMAGE_VULKAN_KHR}};
    XR(xrEnumerateSwapchainImages(s.h, 3, &s.n, (XrSwapchainImageBaseHeader *)im));
    for (uint32_t i = 0; i < s.n; i++)
        s.img[i] = im[i].image;
    s.w = w;
    s.h_ = h;
    s.layers = layers;
    return s;
}

/* The texture a test layer shows: one colour, or four quadrants (top-left, top-right,
 * bottom-left, bottom-right), as 8-bit values; for half-float swapchains, linear values. */
typedef struct {
    double c[4][4];
    int quadrants;
} texture;

static uint16_t half(double v)
{
    /* Positive normal values and zero only. */
    if (v <= 0)
        return 0;
    int e;
    double m = frexp(v, &e); /* v = m * 2^e, m in [0.5, 1) */
    if (e < -13)
        return 0;
    return (uint16_t)(((e + 14) << 10) + (int)lround((m * 2 - 1) * 1024)); /* + : rounding up to the next power carries */
}

/* Acquires the next image of `s`, fills every layer i with tex[i], releases it. */
static void draw(swapchain *s, const texture *tex, VkFormat f)
{
    uint32_t idx;
    XR(xrAcquireSwapchainImage(s->h, NULL, &idx));
    XrSwapchainImageWaitInfo wi = {XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    wi.timeout = XR_INFINITE_DURATION;
    XR(xrWaitSwapchainImage(s->h, &wi));
    const int is_half = f == VK_FORMAT_R16G16B16A16_SFLOAT, bgra = f == VK_FORMAT_B8G8R8A8_UNORM;
    const size_t ts = is_half ? 8 : 4;
    uint8_t *px = malloc((size_t)s->w * s->h_ * ts);
    for (uint32_t l = 0; l < s->layers; l++) {
        for (uint32_t y = 0; y < s->h_; y++)
            for (uint32_t x = 0; x < s->w; x++) {
                const double *c = tex[l].c[tex[l].quadrants ? (y >= s->h_ / 2) * 2 + (x >= s->w / 2) : 0];
                uint8_t *o = px + ((size_t)y * s->w + x) * ts;
                if (is_half)
                    for (int k = 0; k < 4; k++)
                        ((uint16_t *)o)[k] = half(c[k]);
                else
                    for (int k = 0; k < 4; k++)
                        o[k] = (uint8_t)c[bgra && k < 3 ? 2 - k : k];
            }
        upload(s->img[idx], l, s->w, s->h_, px, ts);
    }
    free(px);
    XrSwapchainImageReleaseInfo ri = {XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    XR(xrReleaseSwapchainImage(s->h, &ri));
}

/* -- frames ------------------------------------------------------------------------------ */
static XrTime frame_time;
static XrView views_in[2]; /* the views located for the frame, in the space asked for */

static void begin(XrSpace space)
{
    XrFrameWaitInfo wi = {XR_TYPE_FRAME_WAIT_INFO};
    XrFrameState st = {XR_TYPE_FRAME_STATE};
    XR(xrWaitFrame(ss, &wi, &st));
    XrFrameBeginInfo bi = {XR_TYPE_FRAME_BEGIN_INFO};
    XR(xrBeginFrame(ss, &bi));
    frame_time = st.predictedDisplayTime;
    XrViewLocateInfo li = {XR_TYPE_VIEW_LOCATE_INFO};
    li.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    li.displayTime = frame_time;
    li.space = space;
    XrViewState vs = {XR_TYPE_VIEW_STATE};
    uint32_t n;
    views_in[0].type = views_in[1].type = XR_TYPE_VIEW;
    XR(xrLocateViews(ss, &li, &vs, 2, &n, views_in));
}

/* Ends the frame with `layers` and returns the output buffer the null headset got. */
static const uint8_t *end(const XrCompositionLayerBaseHeader *const *layers, uint32_t count)
{
    const int before = g_null.submits;
    XrFrameEndInfo ei = {XR_TYPE_FRAME_END_INFO};
    ei.displayTime = frame_time;
    ei.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    ei.layerCount = count;
    ei.layers = layers;
    XR(xrEndFrame(ss, &ei));
    CHECK(g_null.submits == before + 1, "frame not submitted");
    return g_null.submits == before + 1 ? g_null.buffers[g_null.last_buf] : NULL;
}

/* -- reference ------------------------------------------------------------------------------ */
typedef struct { double x, y, z; } v3;
static v3 v_add(v3 a, v3 b) { return (v3){a.x + b.x, a.y + b.y, a.z + b.z}; }
static v3 v_sub(v3 a, v3 b) { return (v3){a.x - b.x, a.y - b.y, a.z - b.z}; }
static v3 v_scale(v3 a, double s) { return (v3){a.x * s, a.y * s, a.z * s}; }

/* q (x, y, z, w) applied to v, and its inverse. */
static v3 q_rot(const XrQuaternionf *q, v3 v, int inverse)
{
    const double s = inverse ? -1 : 1;
    const v3 u = {s * q->x, s * q->y, s * q->z};
    const double w = q->w;
    const v3 t = v_scale((v3){u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x}, 2);
    return v_add(v_add(v, v_scale(t, w)), (v3){u.y * t.z - u.z * t.y, u.z * t.x - u.x * t.z, u.x * t.y - u.y * t.x});
}

static v3 v_of(XrVector3f v) { return (v3){v.x, v.y, v.z}; }

enum { R_QUAD, R_CYLINDER, R_PROJECTION };

typedef struct {
    int type;
    XrPosef pose;             /* in the frame's space; projection: per eye in views[] */
    XrView views[2];
    double w, h;              /* quad */
    double radius, angle, aspect; /* cylinder; radius 0 = infinite */
    texture tex;
    double tw, th;            /* texels across the sub-image (for edges inside a quadrant texture) */
    int linear;               /* texture values are linear light (half float); else display bytes */
    XrCompositionLayerFlags flags;
    int vis;                  /* XrEyeVisibility */
    double scale[4], bias[4];
} ref_layer;

static double to_lin(double c) { return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4); }
static double to_enc(double c)
{
    c = c < 0 ? 0 : c > 1 ? 1 : c;
    return c < 0.0031308 ? c * 12.92 : 1.055 * pow(c, 1 / 2.4) - 0.055;
}

/* The texture coordinate the ray o + t d (frame space) hits on layer L for eye e; 0 = miss. */
static int ref_hit(const ref_layer *L, int e, v3 o, v3 d, double st[2])
{
    const XrPosef *P = L->type == R_PROJECTION ? &L->views[e].pose : &L->pose;
    o = q_rot(&P->orientation, v_sub(o, v_of(P->position)), 1);
    d = q_rot(&P->orientation, d, 1);
    if (L->type == R_QUAD) {
        if (d.z >= 0 || o.z <= 0)
            return 0;
        const v3 q = v_add(o, v_scale(d, -o.z / d.z));
        st[0] = q.x / L->w + 0.5;
        st[1] = 0.5 - q.y / L->h;
    } else if (L->type == R_CYLINDER) {
        v3 on;
        double y;
        if (L->radius == 0) {
            on = d;
            y = d.y / sqrt(d.x * d.x + d.z * d.z);
        } else {
            const double a = d.x * d.x + d.z * d.z, b = o.x * d.x + o.z * d.z,
                         c = o.x * o.x + o.z * o.z - L->radius * L->radius, disc = b * b - a * c;
            if (a == 0 || disc < 0)
                return 0;
            const double t = (-b + sqrt(disc)) / a;
            if (t < 0)
                return 0;
            on = v_add(o, v_scale(d, t));
            y = on.y / L->radius;
        }
        st[0] = atan2(on.x, -on.z) / L->angle + 0.5;
        st[1] = 0.5 - y / (L->angle / L->aspect);
    } else {
        if (d.z >= 0)
            return 0;
        const XrFovf *f = &L->views[e].fov;
        const double tx = d.x / -d.z, ty = d.y / -d.z;
        const double l = tan(-f->angleLeft), r = tan(f->angleRight), u = tan(f->angleUp), dn = tan(-f->angleDown);
        st[0] = (tx + l) / (l + r);
        st[1] = (u - ty) / (u + dn);
    }
    return st[0] >= 0 && st[0] <= 1 && st[1] >= 0 && st[1] <= 1;
}

/* The ray of output pixel (x, y) of eye e: the output views and tangents are views[e]. */
static void ref_ray(const XrView *views, int e, double x, double y, v3 *o, v3 *d)
{
    const XrFovf *f = &views[e].fov;
    const double l = tan(-f->angleLeft), r = tan(f->angleRight), u = tan(f->angleUp), dn = tan(-f->angleDown);
    double fx = x / eye_w, fy = y / eye_h;
    if (g_null.warp[e][0].strength > 0) { /* a warped output: the pixel's rectilinear position */
        fx = warp_u_of_w(&g_null.warp[e][0], fx);
        fy = warp_u_of_w(&g_null.warp[e][1], fy);
    }
    v3 v = {-l + fx * (l + r), u - fy * (u + dn), -1};
    v = v_scale(v, 1 / sqrt(v.x * v.x + v.y * v.y + v.z * v.z));
    *o = v_of(views[e].pose.position);
    *d = q_rot(&views[e].pose.orientation, v, 0);
}

/* Which texel colour layer L shows at pixel (x, y): 1 = certain (*c), 0 = certainly not covered,
 * -1 = near an edge (the pixel and the points a pixel away disagree). */
static int ref_sample(const ref_layer *L, const XrView *views, int e, uint32_t x, uint32_t y, const double **c)
{
    int got = -2, quad = -2;
    static const double off[5][2] = {{0.5, 0.5}, {-0.5, 0.5}, {1.5, 0.5}, {0.5, -0.5}, {0.5, 1.5}};
    for (int k = 0; k < 5; k++) {
        v3 o, d;
        double st[2];
        ref_ray(views, e, x + off[k][0], y + off[k][1], &o, &d);
        const int h = ref_hit(L, e, o, d, st);
        const int q = h && L->tex.quadrants ? (st[1] >= 0.5) * 2 + (st[0] >= 0.5) : 0;
        if (got == -2) {
            got = h;
            quad = q;
            /* Bilinear taps reach half a texel across a quadrant edge. */
            if (h && L->tex.quadrants && (fabs(st[0] - 0.5) * L->tw < 1 || fabs(st[1] - 0.5) * L->th < 1))
                return -1;
        } else if (got != h || quad != q) {
            return -1;
        }
    }
    *c = L->tex.c[quad];
    return got;
}

/* Every certain pixel of the output against the base colours and the layers; returns the number
 * of mismatches (more than `tol` per channel), printing the first few. */
static int compare(const char *name, const uint8_t *out, const XrView *views, const double base[2][4],
                   const ref_layer *layers, int count, int tol, long *covered)
{
    int bad = 0;
    long cov = 0, skipped = 0;
    for (int e = 0; e < 2; e++)
        for (uint32_t y = 0; y < eye_h; y++)
            for (uint32_t x = 0; x < eye_w; x++) {
                double rgb[3] = {to_lin(base[e][0] / 255), to_lin(base[e][1] / 255), to_lin(base[e][2] / 255)};
                double a = base[e][3] / 255;
                int sure = 1, hit_any = 0;
                for (int i = 0; i < count && sure; i++) {
                    const ref_layer *L = &layers[i];
                    if ((L->vis == XR_EYE_VISIBILITY_LEFT && e) || (L->vis == XR_EYE_VISIBILITY_RIGHT && !e))
                        continue;
                    const double *t;
                    const int h = ref_sample(L, views, e, x, y, &t);
                    if (h < 0)
                        sure = 0;
                    if (h <= 0)
                        continue;
                    hit_any = 1;
                    double c[4];
                    for (int k = 0; k < 3; k++)
                        c[k] = L->linear ? t[k] : to_lin(t[k] / 255);
                    c[3] = L->linear ? t[3] : t[3] / 255;
                    if (!(L->flags & XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT))
                        c[3] = 1;
                    for (int k = 0; k < 4; k++) {
                        c[k] = c[k] * L->scale[k] + L->bias[k];
                        c[k] = c[k] < 0 ? 0 : c[k] > 1 ? 1 : c[k];
                    }
                    for (int k = 0; k < 3; k++)
                        rgb[k] = (L->flags & XR_COMPOSITION_LAYER_UNPREMULTIPLIED_ALPHA_BIT)
                                     ? rgb[k] + (c[k] - rgb[k]) * c[3]
                                     : c[k] + rgb[k] * (1 - c[3]);
                    a = c[3] + a * (1 - c[3]);
                }
                if (!sure) {
                    skipped++;
                    continue;
                }
                cov += hit_any;
                const uint8_t *p = out + ((size_t)y * eye_w * 2 + (size_t)e * eye_w + x) * 4;
                double want[4] = {to_enc(rgb[0]) * 255, to_enc(rgb[1]) * 255, to_enc(rgb[2]) * 255, a * 255};
                int ok = 1;
                for (int k = 0; k < 4; k++)
                    ok &= fabs(p[k] - want[k]) <= tol + 0.5;
                if (!hit_any)
                    for (int k = 0; k < 4; k++)
                        ok &= p[k] == (uint8_t)lround(want[k]); /* untouched pixels stay bit-exact */
                if (!ok && bad++ < 4)
                    printf("  %s: eye %d (%u, %u) is %u %u %u %u, want %.1f %.1f %.1f %.1f\n", name, e, x, y, p[0],
                           p[1], p[2], p[3], want[0], want[1], want[2], want[3]);
            }
    printf("%-34s %s (%ld layer pixels, %ld edge pixels skipped, %d wrong)\n", name, bad ? "FAIL" : "ok", cov,
           skipped, bad);
    if (covered)
        *covered = cov;
    failures += bad != 0;
    return bad;
}

/* The output pixel of rectilinear position u (0..1) on an axis of eye e: through the warp when on. */
static uint32_t out_px(int e, int axis, double u)
{
    const warp_axis *a = &g_null.warp[e][axis];
    return (uint32_t)((a->strength > 0 ? warp_w_of_u(a, u) : u) * (axis ? eye_h : eye_w));
}

static const uint8_t *pixel(const uint8_t *out, int e, uint32_t x, uint32_t y)
{
    return out + ((size_t)y * eye_w * 2 + (size_t)e * eye_w + x) * 4;
}

/* -- tests --------------------------------------------------------------------------------- */
static swapchain proj, proj2, red, quads, srgb, bgra, flt;
static XrCompositionLayerProjectionView pv[2], pv2[2];
static XrCompositionLayerProjection layer_proj, layer_proj2;
static const double base_rgba[2][4] = {{40, 80, 120, 255}, {200, 100, 50, 255}};
static const double black[2][4] = {{0, 0, 0, 0}, {0, 0, 0, 0}};

static XrSwapchainSubImage whole(const swapchain *s, uint32_t layer)
{
    XrSwapchainSubImage si = {s->h, {{0, 0}, {(int32_t)s->w, (int32_t)s->h_}}, layer};
    return si;
}

/* Begins a frame in `space` with the projection layer drawn and its views located there. */
static void frame_with_projection(XrSpace space)
{
    begin(space);
    texture t[2] = {{{{40, 80, 120, 255}}}, {{{200, 100, 50, 255}}}};
    draw(&proj, t, VK_FORMAT_R8G8B8A8_UNORM);
    layer_proj = (XrCompositionLayerProjection){XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    layer_proj.space = space;
    layer_proj.viewCount = 2;
    layer_proj.views = pv;
    for (int e = 0; e < 2; e++) {
        pv[e] = (XrCompositionLayerProjectionView){XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW};
        pv[e].pose = views_in[e].pose;
        pv[e].fov = views_in[e].fov;
        pv[e].subImage = whole(&proj, (uint32_t)e);
    }
}

/* Fills every layer of `s` with vertical stripes one texel wide, white on even columns. */
static void draw_stripes(swapchain *s)
{
    uint32_t idx;
    XR(xrAcquireSwapchainImage(s->h, NULL, &idx));
    XrSwapchainImageWaitInfo wi = {XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    wi.timeout = XR_INFINITE_DURATION;
    XR(xrWaitSwapchainImage(s->h, &wi));
    uint8_t *px = malloc((size_t)s->w * s->h_ * 4);
    for (uint32_t y = 0; y < s->h_; y++)
        for (uint32_t x = 0; x < s->w; x++)
            memset(px + ((size_t)y * s->w + x) * 4, x & 1 ? 0 : 255, 4);
    for (uint32_t l = 0; l < s->layers; l++)
        upload(s->img[idx], l, s->w, s->h_, px, 4);
    free(px);
    XrSwapchainImageReleaseInfo ri = {XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    XR(xrReleaseSwapchainImage(s->h, &ri));
}

/* The stripes as a bilinear sampler reads them at u texels across a texture w texels wide. */
static double stripe_at(double u, uint32_t w)
{
    u = u < 0.5 ? 0.5 : u > w - 0.5 ? w - 0.5 : u;
    const double t = u - 0.5, f = t - floor(t);
    const long i = (long)floor(t);
    const double a = i & 1 ? 0 : 1, b = (i + 1) & 1 ? 0 : 1;
    return a * (1 - f) + b * f;
}

static ref_layer ref_quad(XrPosef pose, double w, double h, const texture *t, XrCompositionLayerFlags flags)
{
    ref_layer r = {R_QUAD};
    r.pose = pose;
    r.w = w;
    r.h = h;
    r.tex = *t;
    r.tw = r.th = 64;
    r.flags = flags;
    for (int k = 0; k < 4; k++)
        r.scale[k] = 1;
    return r;
}

static XrCompositionLayerQuad xr_quad(XrSpace space, const ref_layer *r, XrSwapchainSubImage si)
{
    XrCompositionLayerQuad q = {XR_TYPE_COMPOSITION_LAYER_QUAD};
    q.layerFlags = r->flags;
    q.space = space;
    q.eyeVisibility = (XrEyeVisibility)r->vis;
    q.subImage = si;
    q.pose = r->pose;
    q.size = (XrExtent2Df){(float)r->w, (float)r->h};
    return q;
}

static XrPosef pose_at(double x, double y, double z, double yaw_deg, double pitch_deg)
{
    const double h = yaw_deg * M_PI / 360, p = pitch_deg * M_PI / 360;
    /* yaw about Y, then pitch about X */
    const double qy[4] = {0, sin(h), 0, cos(h)}, qx[4] = {sin(p), 0, 0, cos(p)};
    XrPosef r;
    r.orientation.x = (float)(qy[3] * qx[0] + qy[0] * qx[3] + qy[1] * qx[2] - qy[2] * qx[1]);
    r.orientation.y = (float)(qy[3] * qx[1] - qy[0] * qx[2] + qy[1] * qx[3] + qy[2] * qx[0]);
    r.orientation.z = (float)(qy[3] * qx[2] + qy[0] * qx[1] - qy[1] * qx[0] + qy[2] * qx[3]);
    r.orientation.w = (float)(qy[3] * qx[3] - qy[0] * qx[0] - qy[1] * qx[1] - qy[2] * qx[2]);
    r.position = (XrVector3f){(float)x, (float)y, (float)z};
    return r;
}

static VKAPI_ATTR VkResult VKAPI_CALL no_memory(VkDevice d, const VkMemoryAllocateInfo *i, const VkAllocationCallbacks *c,
                                                VkDeviceMemory *m)
{
    (void)d, (void)i, (void)c, (void)m;
    return VK_ERROR_OUT_OF_DEVICE_MEMORY;
}

int main(void)
{
    setenv("PW_PS5XR_PICTURE_CHECK", "0", 1); /* the picture check on every frame */
    vk_init();
    xr_init();
    printf("eye %ux%u, output buffers at %p\n", eye_w, eye_h, g_null.buffers[0]);
    proj = make_swapchain(VK_FORMAT_R8G8B8A8_UNORM, eye_w, eye_h, 2, 0);
    red = make_swapchain(VK_FORMAT_R8G8B8A8_UNORM, 64, 32, 3, 1);
    quads = make_swapchain(VK_FORMAT_R8G8B8A8_UNORM, 128, 64, 1, 1);
    srgb = make_swapchain(VK_FORMAT_R8G8B8A8_SRGB, 32, 32, 1, 1);
    bgra = make_swapchain(VK_FORMAT_B8G8R8A8_UNORM, 32, 32, 1, 1);
    flt = make_swapchain(VK_FORMAT_R16G16B16A16_SFLOAT, 32, 32, 1, 1);
    proj2 = make_swapchain(VK_FORMAT_R8G8B8A8_UNORM, eye_w / 2, eye_h / 2, 2, 0);
    /* Static swapchains: drawn once, shown in every frame after. Layer 0 opaque red, layer 1
     * premultiplied half red, layer 2 unpremultiplied half red. */
    const texture reds[3] = {{{{255, 0, 0, 255}}}, {{{128, 0, 0, 128}}}, {{{255, 0, 0, 128}}}};
    draw(&red, reds, VK_FORMAT_R8G8B8A8_UNORM);
    const texture quad4 = {{{255, 0, 0, 255}, {0, 255, 0, 255}, {0, 0, 255, 255}, {255, 255, 255, 255}}, 1};
    draw(&quads, &quad4, VK_FORMAT_R8G8B8A8_UNORM);
    /* sRGB stores the encoding of linear 0.5 (188); the float image holds linear values. */
    const texture t_srgb = {{{188, 188, 188, 255}}}, t_bgra = {{{255, 0, 0, 255}}},
                  t_flt = {{{0.25, 0.5, 1.0, 1.0}}};
    draw(&srgb, &t_srgb, VK_FORMAT_R8G8B8A8_SRGB);
    draw(&bgra, &t_bgra, VK_FORMAT_B8G8R8A8_UNORM);
    draw(&flt, &t_flt, VK_FORMAT_R16G16B16A16_SFLOAT);

    const XrCompositionLayerBaseHeader *L[4];
    const uint8_t *out;

    /* 1. The projection layer alone: copied, bit-exact; Hmd2 gets its tangents. */
    frame_with_projection(stage_space);
    L[0] = (void *)&layer_proj;
    out = end(L, 1);
    compare("projection only", out, views_in, base_rgba, NULL, 0, 0, NULL);
    CHECK(fabsf(g_null.last_tan[0][0] - tanf(-views_in[0].fov.angleLeft)) < 1e-5f, "left tangent");

    /* 2. An opaque quad 1 m ahead in view space: where the hand calculation puts it. */
    frame_with_projection(view_space);
    ref_layer r = ref_quad(pose_at(0, 0, -1, 0, 0), 0.4, 0.2, &reds[0], 0);
    XrCompositionLayerQuad q = xr_quad(view_space, &r, whole(&red, 0));
    L[0] = (void *)&layer_proj;
    L[1] = (void *)&q;
    out = end(L, 2);
    compare("opaque quad (view space)", out, views_in, base_rgba, &r, 1, 0, NULL);
    {
        /* Left eye: tangents out 1.8418 (left), in 0.9472 (right), 1.329 up and down, or the game's share of that width
         * (view_width); the quad's centre is 0.0315 m right of the eye, so its pixel is (0.0315 + 1.8418) / 2.789 of it. */
        const double lt = tan(-views_in[0].fov.angleLeft), all = lt + tan(views_in[0].fov.angleRight);
        const uint32_t cx = out_px(0, 0, (0.0315 + lt) / all), cy = eye_h / 2;
        const uint32_t left = out_px(0, 0, (0.0315 - 0.2 + lt) / all), top = out_px(0, 1, (1.329 - 0.1) / 2.658);
        CHECK(!memcmp(pixel(out, 0, cx, cy), (uint8_t[]){255, 0, 0, 255}, 4), "quad centre");
        CHECK(!memcmp(pixel(out, 0, left + 3, cy), (uint8_t[]){255, 0, 0, 255}, 4), "quad left edge inside");
        CHECK(!memcmp(pixel(out, 0, left - 3, cy), (uint8_t[]){40, 80, 120, 255}, 4), "quad left edge outside");
        CHECK(!memcmp(pixel(out, 0, cx, top + 3), (uint8_t[]){255, 0, 0, 255}, 4), "quad top inside");
        CHECK(!memcmp(pixel(out, 0, cx, top - 3), (uint8_t[]){40, 80, 120, 255}, 4), "quad top outside");
    }

    /* 3. The quadrant texture, turned and tilted in stage space, premultiplied blend: which way
     * up and which way round the texture lands. */
    frame_with_projection(stage_space);
    r = ref_quad(pose_at(0.1, 1.5, -1.2, 20, 10), 0.6, 0.4, &quad4, XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT);
    r.tw = 128;
    q = xr_quad(stage_space, &r, whole(&quads, 0));
    L[1] = (void *)&q;
    out = end(L, 2);
    compare("quadrant quad (stage, turned)", out, views_in, base_rgba, &r, 1, 0, NULL);

    /* 4. Premultiplied half red in the left eye only; unpremultiplied half red in both. */
    frame_with_projection(view_space);
    ref_layer r2[2];
    r2[0] = ref_quad(pose_at(-0.15, 0, -1, 0, 0), 0.25, 0.25, &reds[1], XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT);
    r2[0].vis = XR_EYE_VISIBILITY_LEFT;
    r2[1] = ref_quad(pose_at(-0.05, 0.05, -1, 0, 0), 0.25, 0.25, &reds[2],
                     XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT | XR_COMPOSITION_LAYER_UNPREMULTIPLIED_ALPHA_BIT);
    XrCompositionLayerQuad q2[2] = {xr_quad(view_space, &r2[0], whole(&red, 1)), xr_quad(view_space, &r2[1], whole(&red, 2))};
    L[1] = (void *)&q2[0];
    L[2] = (void *)&q2[1];
    out = end(L, 3);
    compare("blends + eye visibility", out, views_in, base_rgba, r2, 2, 1, NULL);

    /* 5. Colour scale and bias. */
    frame_with_projection(view_space);
    r = ref_quad(pose_at(0, -0.1, -0.8, 0, 0), 0.3, 0.2, &reds[0], 0);
    const double sc[4] = {0.5, 0.5, 0.5, 1}, bi[4] = {0, 0, 0.25, 0};
    memcpy(r.scale, sc, sizeof sc);
    memcpy(r.bias, bi, sizeof bi);
    q = xr_quad(view_space, &r, whole(&red, 0));
    XrCompositionLayerColorScaleBiasKHR csb = {XR_TYPE_COMPOSITION_LAYER_COLOR_SCALE_BIAS_KHR};
    csb.colorScale = (XrColor4f){0.5f, 0.5f, 0.5f, 1};
    csb.colorBias = (XrColor4f){0, 0, 0.25f, 0};
    q.next = &csb;
    L[1] = (void *)&q;
    out = end(L, 2);
    compare("colour scale and bias", out, views_in, base_rgba, &r, 1, 1, NULL);

    /* 6. Cylinders: radius 1 m around the head, and one infinitely far. */
    for (int inf = 0; inf < 2; inf++) {
        frame_with_projection(view_space);
        r = (ref_layer){R_CYLINDER};
        r.pose = pose_at(0, 0, 0, inf ? 25 : 0, 0);
        r.radius = inf ? 0 : 1;
        r.angle = inf ? 0.8 : 1.2;
        r.aspect = inf ? 1.5 : 2;
        r.tex = quad4;
        r.tw = 128;
        r.th = 64;
        for (int k = 0; k < 4; k++)
            r.scale[k] = 1;
        XrCompositionLayerCylinderKHR cy = {XR_TYPE_COMPOSITION_LAYER_CYLINDER_KHR};
        cy.space = view_space;
        cy.subImage = whole(&quads, 0);
        cy.pose = r.pose;
        cy.radius = inf ? INFINITY : 1.0f;
        cy.centralAngle = (float)r.angle;
        cy.aspectRatio = (float)r.aspect;
        L[1] = (void *)&cy;
        out = end(L, 2);
        compare(inf ? "cylinder (infinite radius)" : "cylinder (1 m)", out, views_in, base_rgba, &r, 1, 0, NULL);
    }

    /* 7. A second projection layer, half the size, unpremultiplied blue at half alpha. */
    frame_with_projection(view_space);
    const texture blue_half[2] = {{{{0, 0, 255, 128}}}, {{{0, 0, 255, 128}}}};
    draw(&proj2, blue_half, VK_FORMAT_R8G8B8A8_UNORM);
    layer_proj2 = (XrCompositionLayerProjection){XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    layer_proj2.layerFlags =
        XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT | XR_COMPOSITION_LAYER_UNPREMULTIPLIED_ALPHA_BIT;
    layer_proj2.space = view_space;
    layer_proj2.viewCount = 2;
    layer_proj2.views = pv2;
    r = (ref_layer){R_PROJECTION};
    r.tex = blue_half[0];
    r.flags = layer_proj2.layerFlags;
    for (int k = 0; k < 4; k++)
        r.scale[k] = 1;
    for (int e = 0; e < 2; e++) {
        /* A narrower view turned 10 degrees left of the eye's. */
        pv2[e] = (XrCompositionLayerProjectionView){XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW};
        pv2[e].pose = views_in[e].pose;
        const XrPosef turn = pose_at(0, 0, 0, 10, 0);
        pv2[e].pose.orientation = turn.orientation;
        pv2[e].fov = (XrFovf){-0.5f, 0.5f, 0.4f, -0.4f};
        pv2[e].subImage = whole(&proj2, (uint32_t)e);
        r.views[e].pose = pv2[e].pose;
        r.views[e].fov = pv2[e].fov;
    }
    L[1] = (void *)&layer_proj2;
    out = end(L, 2);
    compare("second projection layer", out, views_in, base_rgba, &r, 1, 1, NULL);

    /* 7b. The game's own picture with flags that ask to blend it by its alpha and next to none in it (Beat Saber 627,
     * which keeps its glow there): it has nothing under it, so it is shown whole, alone and under a quad. */
    frame_with_projection(view_space);
    layer_proj.layerFlags =
        XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT | XR_COMPOSITION_LAYER_UNPREMULTIPLIED_ALPHA_BIT;
    const texture faint[2] = {{{{40, 80, 120, 3}}}, {{{200, 100, 50, 0}}}};
    /* With the warp off the picture is copied as it is, its alpha too, which nothing after it reads. */
    const double as_is[2][4] = {{40, 80, 120, 3}, {200, 100, 50, 0}};
    const double (*whole_picture)[4] = g_null.warp[0][0].strength > 0 ? base_rgba : as_is;
    draw(&proj, faint, VK_FORMAT_R8G8B8A8_UNORM);
    out = end(L, 1);
    compare("a game's picture without alpha", out, views_in, whole_picture, NULL, 0, 0, NULL);
    frame_with_projection(view_space);
    layer_proj.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
    draw(&proj, faint, VK_FORMAT_R8G8B8A8_UNORM);
    r = ref_quad(pose_at(0, 0, -1, 0, 0), 0.4, 0.2, &quad4, 0);
    r.tw = 128;
    XrCompositionLayerQuad over = xr_quad(view_space, &r, whole(&quads, 0));
    L[1] = (void *)&over;
    out = end(L, 2);
    compare("  ...with a quad over it", out, views_in, whole_picture, &r, 1, 0, NULL);

    /* 8. Only a quad (a loading screen): black around it, the headset's own views. */
    begin(view_space);
    r = ref_quad(pose_at(0, 0, -2, 0, 0), 1.0, 0.5, &quad4, 0);
    r.tw = 128;
    q = xr_quad(view_space, &r, whole(&quads, 0));
    L[0] = (void *)&q;
    out = end(L, 1);
    XrView own[2] = {views_in[0], views_in[1]}; /* the whole width, whatever share of it the game draws (view_width) */
    for (int e = 0; e < 2; e++) {
        own[e].fov.angleLeft = -atanf(g_null.fov[e]);
        own[e].fov.angleRight = atanf(g_null.fov[!e]);
    }
    compare("quad without projection", out, own, black, &r, 1, 0, NULL);
    CHECK(fabsf(g_null.last_tan[0][0] - 1.8418f) < 1e-4f && fabsf(g_null.last_tan[0][2] - 1.329f) < 1e-4f,
          "headset tangents for a frame without projection");

    /* 9. Formats: sRGB (decoded by the view), BGRA (swizzled by the view), half float (linear). */
    frame_with_projection(view_space);
    L[0] = (void *)&layer_proj;
    ref_layer rf[3] = {ref_quad(pose_at(-0.3, 0, -1, 0, 0), 0.2, 0.2, &t_srgb, 0),
                       ref_quad(pose_at(0, 0, -1, 0, 0), 0.2, 0.2, &t_bgra, 0),
                       ref_quad(pose_at(0.3, 0, -1, 0, 0), 0.2, 0.2, &t_flt, 0)};
    rf[2].linear = 1;
    XrCompositionLayerQuad qf[3] = {xr_quad(view_space, &rf[0], whole(&srgb, 0)),
                                    xr_quad(view_space, &rf[1], whole(&bgra, 0)),
                                    xr_quad(view_space, &rf[2], whole(&flt, 0))};
    L[1] = (void *)&qf[0];
    L[2] = (void *)&qf[1];
    L[3] = (void *)&qf[2];
    out = end(L, 4);
    compare("sRGB / BGRA / half-float quads", out, views_in, base_rgba, rf, 3, 1, NULL);

    /* 10. A quad behind the head and one facing away: nothing drawn. */
    frame_with_projection(view_space);
    ref_layer rb[2] = {ref_quad(pose_at(0, 0, 1, 0, 0), 0.5, 0.5, &reds[0], 0),
                       ref_quad(pose_at(0, 0, -1, 180, 0), 0.5, 0.5, &reds[0], 0)};
    XrCompositionLayerQuad qb[2] = {xr_quad(view_space, &rb[0], whole(&red, 0)), xr_quad(view_space, &rb[1], whole(&red, 0))};
    L[1] = (void *)&qb[0];
    L[2] = (void *)&qb[1];
    out = end(L, 3);
    long cov = -1;
    compare("quads behind and facing away", out, views_in, base_rgba, rb, 2, 0, &cov);
    CHECK(cov == 0, "nothing should be covered (%ld)", cov);

    /* 11. A sub-image: the right half of the quadrant texture (green over white). */
    frame_with_projection(view_space);
    const texture right_half = {{{0, 255, 0, 255}, {0, 255, 0, 255}, {255, 255, 255, 255}, {255, 255, 255, 255}}, 1};
    r = ref_quad(pose_at(0, 0, -1, 0, 0), 0.3, 0.3, &right_half, 0);
    XrSwapchainSubImage half_si = {quads.h, {{64, 0}, {64, 64}}, 0};
    q = xr_quad(view_space, &r, half_si);
    L[1] = (void *)&q;
    out = end(L, 2);
    compare("sub-image (right half)", out, views_in, base_rgba, &r, 1, 0, NULL);

    /* 12. Frame times (XR_META_performance_metrics, PLAN B6): GPU timestamps around the app's frame. */
    {
        PFN_xrEnumeratePerformanceMetricsCounterPathsMETA paths_of;
        PFN_xrSetPerformanceMetricsStateMETA set_state;
        PFN_xrQueryPerformanceMetricsCounterMETA query;
        XR(xrGetInstanceProcAddr(xi, "xrEnumeratePerformanceMetricsCounterPathsMETA", (PFN_xrVoidFunction *)&paths_of));
        XR(xrGetInstanceProcAddr(xi, "xrSetPerformanceMetricsStateMETA", (PFN_xrVoidFunction *)&set_state));
        XR(xrGetInstanceProcAddr(xi, "xrQueryPerformanceMetricsCounterMETA", (PFN_xrVoidFunction *)&query));
        XrPath paths[8];
        uint32_t n = 0;
        XR(paths_of(xi, 8, &n, paths));
        CHECK(n == 5, "%u counters", n);
        XrPerformanceMetricsCounterMETA c = {XR_TYPE_PERFORMANCE_METRICS_COUNTER_META};
        CHECK(query(ss, paths[1], &c) == XR_ERROR_VALIDATION_FAILURE, "a query before enabling");
        XrPerformanceMetricsStateMETA st = {XR_TYPE_PERFORMANCE_METRICS_STATE_META, NULL, XR_TRUE};
        XR(set_state(ss, &st));
        g_null.late = 5;
        frame_with_projection(view_space);
        L[0] = (void *)&layer_proj;
        end(L, 1);
        g_null.late = 7;
        frame_with_projection(view_space);
        end(L, 1);
        float v[4];
        for (int i = 0; i < 4; i++) {
            c = (XrPerformanceMetricsCounterMETA){XR_TYPE_PERFORMANCE_METRICS_COUNTER_META};
            XR(query(ss, paths[i], &c));
            CHECK((c.counterFlags & XR_PERFORMANCE_METRICS_COUNTER_FLOAT_VALUE_VALID_BIT_META) &&
                      c.counterUnit == XR_PERFORMANCE_METRICS_COUNTER_UNIT_MILLISECONDS_META,
                  "counter %d flags %#llx", i, (unsigned long long)c.counterFlags);
            v[i] = c.floatValue;
        }
        c = (XrPerformanceMetricsCounterMETA){XR_TYPE_PERFORMANCE_METRICS_COUNTER_META};
        XR(query(ss, paths[4], &c));
        printf("frame times: app CPU %.2f ms GPU %.3f ms, compositor CPU %.2f ms GPU %.3f ms, dropped %u\n", v[0],
               v[1], v[2], v[3], c.uintValue);
        CHECK(v[0] > 0 && v[1] > 0 && v[2] > 0 && v[3] > 0, "every frame time measured");
        CHECK(c.uintValue == 2, "dropped %u, want 2", c.uintValue);
        CHECK(g_null.gpu_us > 0, "stats line GPU time");
        XrPath other;
        XR(xrStringToPath(xi, "/perfmetrics_meta/device/gpu_utilization", &other));
        CHECK(query(ss, other, &c) == XR_ERROR_PATH_UNSUPPORTED, "an unsupported counter");
    }

    /* 13. A base bigger than the eye (a game's own supersampling, as The Lab's 1.4x): filtered down.
     * Every texel counts, so stripes one texel wide stay close to their mean, where a blit beats. */
    {
        swapchain big = make_swapchain(VK_FORMAT_R8G8B8A8_UNORM, eye_w * 7 / 5, eye_h * 7 / 5, 2, 0);
        begin(stage_space);
        draw_stripes(&big);
        layer_proj = (XrCompositionLayerProjection){XR_TYPE_COMPOSITION_LAYER_PROJECTION};
        layer_proj.space = stage_space;
        layer_proj.viewCount = 2;
        layer_proj.views = pv;
        for (int e = 0; e < 2; e++) {
            pv[e] = (XrCompositionLayerProjectionView){XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW};
            pv[e].pose = views_in[e].pose;
            pv[e].fov = views_in[e].fov;
            pv[e].subImage = whole(&big, (uint32_t)e);
        }
        L[0] = (void *)&layer_proj;
        out = end(L, 1);
        const double ratio = (double)big.w / eye_w;
        int worst = 0, lo = 255, hi = 0, worst_x = 0, worst_e = 0;
        for (int e = 0; e < 2; e++)
            for (uint32_t x = 0; x < eye_w; x++) {
                const double centre = (x + 0.5) * ratio, reach = 0.25 * ratio;
                double mean = (to_lin(stripe_at(centre - reach, big.w)) + to_lin(stripe_at(centre + reach, big.w))) / 2;
                const warp_axis *a = &g_null.warp[e][0];
                if (a->strength > 0) { /* layer.comp's footprint taps at the pixel's rectilinear positions */
                    const double span = warp_du_dw(a, (x + 0.5) / eye_w) / eye_w * big.w;
                    const int n = span <= 1 ? 1 : span <= 2 ? 2 : 3;
                    mean = 0;
                    for (int k = 0; k < n; k++)
                        mean += to_lin(stripe_at(warp_u_of_w(a, (x + (k + 0.5) / n) / eye_w) * big.w, big.w)) / n;
                }
                const int want = (int)lround(to_enc(mean) * 255), got = pixel(out, e, x, eye_h / 2)[0];
                if (abs(want - got) > worst)
                    worst_x = (int)x, worst_e = e;
                worst = abs(want - got) > worst ? abs(want - got) : worst;
                lo = got < lo ? got : lo;
                hi = got > hi ? got : hi;
            }
        printf("filtered down 1.4x: stripes read %d..%d, worst %d from the reference (eye %d x %d)\n", lo, hi, worst,
               worst_e, worst_x);
        CHECK(worst <= 2, "filtered base off the reference by %d", worst);
        CHECK(pixel(out, 0, eye_w / 2, eye_h / 2)[3] == 255, "filtered base opaque");
    }

    /* 14. A base flipped by a negative height, as OpenComposite passes on a Unity game's bounds (vMin 1,
     * vMax 0; BONEWORKS): SteamVR's runtime takes it as upside down, so the headset shows it turned over. */
    {
        frame_with_projection(stage_space);
        draw(&proj, (texture[2]){quad4, quad4}, VK_FORMAT_R8G8B8A8_UNORM);
        for (int e = 0; e < 2; e++)
            pv[e].subImage.imageRect = (XrRect2Di){{0, (int32_t)eye_h}, {(int32_t)eye_w, -(int32_t)eye_h}};
        L[0] = (void *)&layer_proj;
        out = end(L, 1);
        for (int e = 0; out && e < 2; e++) {
            CHECK(!memcmp(pixel(out, e, eye_w / 4, eye_h / 4), (uint8_t[]){0, 0, 255, 255}, 4), "flipped base top-left");
            CHECK(!memcmp(pixel(out, e, eye_w * 3 / 4, eye_h / 4), (uint8_t[]){255, 255, 255, 255}, 4), "flipped base top-right");
            CHECK(!memcmp(pixel(out, e, eye_w / 4, eye_h * 3 / 4), (uint8_t[]){255, 0, 0, 255}, 4), "flipped base bottom-left");
        }
        /* the picture check reads inside the image (it read past its bottom): the mean of quad4's red, green, blue, white */
        CHECK(g_picture.src_read && fabsf(g_picture.src_mean[0] - 127.5f) < 0.1f && fabsf(g_picture.src_mean[1] - 127.5f) < 0.1f,
              "picture check of a flipped image: %.1f and %.1f, not 127.5", (double)g_picture.src_mean[0], (double)g_picture.src_mean[1]);
        /* 14a. The same picture flipped by its field of view, down above up: "the content of the view must be flipped
         * vertically" (XrFovf). Hmd2 still gets a frustum with its up above its down. */
        frame_with_projection(stage_space);
        draw(&proj, (texture[2]){quad4, quad4}, VK_FORMAT_R8G8B8A8_UNORM);
        for (int e = 0; e < 2; e++) {
            pv[e].fov.angleUp = views_in[e].fov.angleDown;
            pv[e].fov.angleDown = views_in[e].fov.angleUp;
        }
        out = end(L, 1);
        for (int e = 0; out && e < 2; e++) {
            CHECK(!memcmp(pixel(out, e, eye_w / 4, eye_h / 4), (uint8_t[]){0, 0, 255, 255}, 4), "flipped view top-left");
            CHECK(!memcmp(pixel(out, e, eye_w * 3 / 4, eye_h / 4), (uint8_t[]){255, 255, 255, 255}, 4), "flipped view top-right");
            CHECK(!memcmp(pixel(out, e, eye_w / 4, eye_h * 3 / 4), (uint8_t[]){255, 0, 0, 255}, 4), "flipped view bottom-left");
            CHECK(g_null.last_tan[e][2] > 0.0f && g_null.last_tan[e][3] > 0.0f, "flipped view: Hmd2 gets %.2f up, %.2f down",
                  (double)g_null.last_tan[e][2], (double)g_null.last_tan[e][3]);
        }
    }

    /* 14b. Both eyes side by side in one swapchain wider than 8192, as OpenComposite makes it at the game's own
     * texture size: Batman: Arkham VR 423 submitted 8258x4129 (`Texture desc format: 90`, B8G8R8A8_TYPELESS, made
     * as B8G8R8A8), and PS5XR's create refused it with XR_ERROR_VALIDATION_FAILURE (`Cannot create DX texture
     * swap chain: err -1`, then OpenComposite's Abort and no second frame). The GPU's 2D images go to 16384. */
    {
        const uint32_t ww = 8258, wh = 4129;
        XrSwapchainCreateInfo probe = {XR_TYPE_SWAPCHAIN_CREATE_INFO};
        probe.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
        probe.format = VK_FORMAT_B8G8R8A8_UNORM, probe.sampleCount = 1, probe.width = 16385, probe.height = 64;
        probe.faceCount = 1, probe.arraySize = 1, probe.mipCount = 1;
        XrSwapchain too_wide = XR_NULL_HANDLE;
        CHECK(xrCreateSwapchain(ss, &probe, &too_wide) == XR_ERROR_VALIDATION_FAILURE, "16385 across still refused");
        /* the memory gone as a game's first picture comes (Medal of Honor: Above and Beyond 813, 5216x2660): an error for
         * the game, a line with the cause (tests/run.sh looks for it), and the next one is made as ever */
        ps5xr_session *full = sess_get(ss);
        const PFN_vkAllocateMemory alloc = full->vk.AllocateMemory;
        full->vk.AllocateMemory = no_memory;
        probe.width = 5216;
        probe.height = 2660;
        CHECK(xrCreateSwapchain(ss, &probe, &too_wide) == XR_ERROR_RUNTIME_FAILURE, "no memory for the swapchain's images");
        full->vk.AllocateMemory = alloc;
        swapchain wide = make_swapchain(VK_FORMAT_B8G8R8A8_UNORM, ww, wh, 1, 0);
        CHECK(wide.h != XR_NULL_HANDLE, "Batman's 8258x4129 swapchain made");
        if (wide.h != XR_NULL_HANDLE) {
            begin(stage_space);
            const texture halves = {{{40, 80, 120, 255}, {200, 100, 50, 255}, {40, 80, 120, 255}, {200, 100, 50, 255}}, 1};
            draw(&wide, &halves, VK_FORMAT_B8G8R8A8_UNORM);
            layer_proj = (XrCompositionLayerProjection){XR_TYPE_COMPOSITION_LAYER_PROJECTION};
            layer_proj.space = stage_space;
            layer_proj.viewCount = 2;
            layer_proj.views = pv;
            for (int e = 0; e < 2; e++) {
                pv[e] = (XrCompositionLayerProjectionView){XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW};
                pv[e].pose = views_in[e].pose;
                pv[e].fov = views_in[e].fov;
                pv[e].subImage = (XrSwapchainSubImage){wide.h, {{e ? (int32_t)(ww / 2) : 0, 0}, {(int32_t)(ww / 2), (int32_t)wh}}, 0};
            }
            L[0] = (void *)&layer_proj;
            out = end(L, 1);
            CHECK(out && !memcmp(pixel(out, 0, eye_w / 2, eye_h / 2), (uint8_t[]){40, 80, 120, 255}, 4),
                  "8258 wide: left eye from the left half");
            CHECK(out && !memcmp(pixel(out, 1, eye_w / 2, eye_h / 2), (uint8_t[]){200, 100, 50, 255}, 4),
                  "8258 wide: right eye from the right half");
            /* the picture check (every frame here): what the game drew in each eye and what was sent, 0-255 luma of
             * (40, 80, 120) = 75 and (200, 100, 50) = 117, read from a B8G8R8A8 swapchain */
            CHECK(g_picture.src_read && g_picture.src_max[0] == 75 && g_picture.src_max[1] == 117 &&
                      fabsf(g_picture.src_mean[0] - 75.0f) < 0.01f && fabsf(g_picture.src_mean[1] - 117.0f) < 0.01f,
                  "picture check, game: %.1f/%u %.1f/%u", (double)g_picture.src_mean[0], g_picture.src_max[0],
                  (double)g_picture.src_mean[1], g_picture.src_max[1]);
            CHECK(g_picture.out_max[0] == 75 && g_picture.out_max[1] == 117 && g_picture.out_mean[0] > 30.0f,
                  "picture check, sent: %.1f/%u %.1f/%u", (double)g_picture.out_mean[0], g_picture.out_max[0],
                  (double)g_picture.out_mean[1], g_picture.out_max[1]);
            CHECK(pic_luma(VK_FORMAT_R16G16B16A16_SFLOAT, (const uint8_t *)(const uint16_t[]){0x3c00, 0x3c00, 0x3c00, 0x3c00}) == 255 &&
                      pic_luma(VK_FORMAT_R16G16B16A16_SFLOAT, (const uint8_t *)(const uint16_t[]){0, 0, 0, 0x3c00}) == 0 &&
                      pic_luma(VK_FORMAT_A2B10G10R10_UNORM_PACK32, (const uint8_t *)(const uint32_t[]){0x3fffffff}) == 255 &&
                      pic_luma(VK_FORMAT_R32_SFLOAT, (const uint8_t *)(const uint32_t[]){0}) == -1,
                  "picture check decodes: float 1.0 white, 0 black, 10-bit white, an unread format said");
            printf("8258x4129 side by side: %s\n", out ? "shown" : "no frame");
            XR(xrDestroySwapchain(wide.h));
        }
    }

    /* 16. The performance view (xr_perf.c; PW_PS5XR_OSD here as the app's switch for every game): its box in front of
     * both eyes, through each eye's own warp, so the two pictures of it fuse; the game's picture beside it as it was.
     * The row looked at is above its letters. test_picture.c holds every pixel of it. */
    {
        const double ty = (PRF_LOW_M + 7 * PRF_M_PER_PX) / PRF_AWAY_M, half = 0.5 * PRF_W * PRF_M_PER_PX;
        const ps5xr_session *ps = sess_get(ss);
        uint8_t *const was[2] = {malloc((size_t)eye_w * 4), malloc((size_t)eye_w * 4)}; /* the row without it */
        long in = 0, beside = 0, wrong = 0;
        for (int shown = 0; shown < 2; shown++) {
            if (shown)
                setenv("PW_PS5XR_OSD", "1", 1);
            g_null.ahead_us += 2100000; /* the switch is looked at every 2 s */
            for (int k = 0; k < 2; k++) {
                frame_with_projection(view_space);
                draw(&proj, (texture[2]){quad4, quad4}, VK_FORMAT_R8G8B8A8_UNORM);
                L[0] = (void *)&layer_proj;
                out = end(L, 1);
            }
            for (int e = 0; out && ps && e < 2; e++) {
                warp_axis ax[2] = {ps->warp[e][0], ps->warp[e][1]};
                if (!(ax[0].lo + ax[0].hi > 0.0f)) {
                    psvr2_info info;
                    psvr2_get_info(&info);
                    memset(ax, 0, sizeof ax);
                    warp_eye(info.fov, e, 0.0f, ax);
                }
                const uint32_t y = (uint32_t)(warp_w_of_u(&ax[1], (ax[1].lo + ty) / (ax[1].lo + ax[1].hi)) * eye_h);
                for (uint32_t x = 0; x < eye_w; x++) {
                    const uint8_t *p = pixel(out, e, x, y);
                    if (!shown) {
                        memcpy(was[e] + x * 4, p, 4);
                        continue;
                    }
                    const double lt = tan(-views_in[e].fov.angleLeft), rt = tan(views_in[e].fov.angleRight);
                    const double tx = warp_u_of_w(&ax[0], (x + 0.5) / eye_w) * (lt + rt) - lt;
                    const double at = fabs(views_in[e].pose.position.x + PRF_AWAY_M * tx);
                    if (fabs(at - half) < 20 * PRF_M_PER_PX) /* its round corners */
                        continue;
                    const uint8_t *b = was[e] + x * 4;
                    in += at < half, beside += at > half;
                    wrong += at > half ? memcmp(p, b, 4) != 0 : (p[0] + p[1] + p[2]) * 2 > b[0] + b[1] + b[2] + 60;
                }
            }
        }
        free(was[0]), free(was[1]);
        const int rows = perf_rows();
        CHECK(perf_level() == PRF_ALL && rows > 126 && rows <= PRF_H, "performance view: %d rows", rows);
        CHECK(in > 200 && beside > 200 && !wrong, "performance view: %ld pixels of its box, %ld beside it, %ld wrong", in, beside, wrong);
        printf("%-34s %s (%ld pixels of it, %ld beside it)\n", "performance view, both eyes", wrong ? "FAIL" : "ok", in, beside);
        unsetenv("PW_PS5XR_OSD");
        g_null.ahead_us += 2100000;
        frame_with_projection(view_space);
        draw(&proj, (texture[2]){quad4, quad4}, VK_FORMAT_R8G8B8A8_UNORM);
        L[0] = (void *)&layer_proj;
        end(L, 1);
        CHECK(perf_level() == PRF_OFF, "performance view: off again");
    }

    /* 15. A flipped quad (OpenComposite's skybox override) through the layer pass, and one whose flip
     * leaves the image: still refused. */
    {
        frame_with_projection(view_space);
        const texture flipped = {{{0, 0, 255, 255}, {255, 255, 255, 255}, {255, 0, 0, 255}, {0, 255, 0, 255}}, 1};
        r = ref_quad(pose_at(0, 0, -1, 0, 0), 0.4, 0.2, &flipped, 0);
        r.tw = 128;
        q = xr_quad(view_space, &r, (XrSwapchainSubImage){quads.h, {{0, 64}, {128, -64}}, 0});
        L[0] = (void *)&layer_proj;
        L[1] = (void *)&q;
        out = end(L, 2);
        compare("flipped quad", out, views_in, base_rgba, &r, 1, 0, NULL);

        frame_with_projection(view_space);
        q = xr_quad(view_space, &r, (XrSwapchainSubImage){quads.h, {{0, 32}, {128, -64}}, 0});
        XrFrameEndInfo ei = {XR_TYPE_FRAME_END_INFO};
        ei.displayTime = frame_time;
        ei.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
        ei.layerCount = 2;
        ei.layers = L;
        CHECK(xrEndFrame(ss, &ei) == XR_ERROR_SWAPCHAIN_RECT_INVALID, "a flip past the image's top");
    }

    /* 16. A frame on a space the app destroyed a moment before (Unity swaps its floor space at a recentre while its
     * render thread still has a frame that names the old one: 217, 583, 624, 627). It was refused and lost: it is shown where the space was, without reading the freed space (address sanitizer). The projection and a quad. */
    {
        XrReferenceSpaceCreateInfo rs = {XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
        rs.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
        rs.poseInReferenceSpace.orientation.w = 1;
        XrSpace gone, later[4];
        XR(xrCreateReferenceSpace(ss, &rs, &gone));
        frame_with_projection(gone);
        XR(xrDestroySpace(gone));
        for (int i = 0; i < 4; i++) { /* the new ones a recentre makes, of another kind and place */
            rs.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
            rs.poseInReferenceSpace.position.x = 3;
            XR(xrCreateReferenceSpace(ss, &rs, &later[i]));
        }
        r = ref_quad(pose_at(0.1, 0, -1, 0, 0), 0.4, 0.2, &quad4, 0);
        r.tw = 128;
        XrCompositionLayerQuad dq = xr_quad(gone, &r, (XrSwapchainSubImage){quads.h, {{0, 0}, {128, 64}}, 0});
        L[0] = (void *)&layer_proj;
        L[1] = (void *)&dq;
        int reused = 0; /* the allocator may hand the freed address out again: then the handle is a living space's */
        for (int i = 0; i < 4; i++)
            reused |= later[i] == gone;
        if (!reused) {
            out = end(L, 2);
            compare("frame on a destroyed space", out, views_in, base_rgba, &r, 1, 0, NULL);
        } else
            printf("frame on a destroyed space: the address was handed out again, not compared\n");
        for (int i = 0; i < 4; i++)
            XR(xrDestroySpace(later[i]));

        /* a handle that never was a space is still refused, and the next frame goes through */
        frame_with_projection(view_space);
        dq = xr_quad((XrSpace)0x1230, &r, (XrSwapchainSubImage){quads.h, {{0, 0}, {128, 64}}, 0});
        XrFrameEndInfo ei = {XR_TYPE_FRAME_END_INFO};
        ei.displayTime = frame_time;
        ei.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
        ei.layerCount = 2;
        ei.layers = L;
        CHECK(xrEndFrame(ss, &ei) == XR_ERROR_HANDLE_INVALID, "a layer on a handle that was never a space");
        frame_with_projection(view_space);
        L[0] = (void *)&layer_proj;
        CHECK(end(L, 1) != NULL, "the frame after a refused one");
    }

    /* The warp's tables against the compositor's formula (warp.h): Hmd2 looks the
     * rectilinear position up (bilinear, entries at (i + 0.5) / n) and must land on the
     * stored pixel the compositor drew that direction into. */
    for (int e = 0; e < 2 && g_null.warp[0][0].strength > 0; e++)
        for (int axis = 0; axis < 2; axis++) {
            const warp_axis *a = &g_null.warp[e][axis];
            const uint32_t n = axis ? eye_h : eye_w;
            static float table[8192];
            warp_table(a, table, n);
            double worst = 0;
            for (int k = 0; k <= 4000; k++) {
                const double w = k / 4000.0, u = warp_u_of_w(a, w), at = u * n - 0.5;
                const int i = at < 0 ? 0 : at >= n - 1 ? (int)n - 2 : (int)at;
                const double fr = at < 0 ? 0 : at >= n - 1 ? 1 : at - i;
                double got = table[i] + (table[i + 1] - table[i]) * fr;
                if (at < 0 || at > n - 1) /* past the end entries Hmd2 clamps; the edge half-pixel */
                    continue;
                worst = fmax(worst, fabs(got - w) * n);
            }
            char name[64];
            snprintf(name, sizeof name, "warp table eye %d %s", e, axis ? "down" : "across");
            printf("%-34s %s (worst %.3f px, centre gain %.3f)\n", name, worst < 0.05 ? "ok" : "FAIL", worst,
                   warp_centre_gain(a));
            failures += worst >= 0.05;
        }

    /* The output size each game gets next launch (output_next), from launches measured on the console
     * (11-04 and 11-06, 120 Hz): The Lab at 1.7x dropped to 60 with our 1.5 ms on its 7.4 ms; Earth holds
     * its 60 lock with room to spare; RE7 holds 40 with little room. */
    {
        struct { const char *name; float scale; double app, comp, frame; float want_lo, want_hi; int holds, could; } c[] = {
            {"The Lab at 1.7x: steps down", 1.7f, 7.4, 1.5, 16.7, 1.0f, 1.0f, 2, 1},
            {"Earth at 1.7x: steps up", 1.7f, 10.5, 2.0, 16.7, 2.0f, 2.0f, 2, 2},
            {"Earth at 2.5x: trims to keep 20% spare", 2.5f, 11.0, 3.0, 16.7, 2.2f, 2.2f, 2, 2},
            {"RE7 at 1.7x: stays", 1.7f, 18.0, 2.0, 25.0, 1.7f, 1.7f, 3, 3},
            {"60 held near its limit: stays sharp", 1.7f, 13.0, 2.0, 16.7, 1.7f, 1.7f, 2, 2},
            {"after a step down: stays there", 1.2f, 13.0, 1.0, 16.7, 1.2f, 1.2f, 2, 2},
            {"with room again: grows back", 1.2f, 10.0, 1.0, 16.7, 1.5f, 1.5f, 2, 2},
            /* 12-29, 1.7x costs 2.9 ms there */
            {"Fallout 4 VR at 60: 1.0x won't hold it either", 1.7f, 18.0, 2.9, 20.2, 1.7f, 1.7f, 2, 3},
            {"Fallout 4 VR at 40: stays", 1.7f, 18.0, 2.9, 25.0, 1.7f, 1.7f, 3, 3},
            {"40 for our 2.9 ms: steps down to 60", 1.7f, 14.5, 2.9, 25.0, 1.15f, 1.15f, 3, 2},
            {"held up by its CPU: not smaller", 1.7f, 8.0, 2.9, 25.0, 2.1f, 2.15f, 3, 2},
            {"held up by its CPU, little room: stays", 1.7f, 11.0, 2.9, 25.0, 1.7f, 1.7f, 3, 2},
        };
        for (size_t i = 0; i < sizeof c / sizeof c[0]; i++) {
            int holds, could;
            const float next = output_next(c[i].scale, c[i].app, c[i].comp, c[i].frame, 1000.0 / 120.0, &holds, &could);
            const int ok = next >= c[i].want_lo - 1e-4f && next <= c[i].want_hi + 1e-4f && holds == c[i].holds &&
                           could == c[i].could;
            printf("%-34s %s (next %.2fx, holds 1 in %d, could 1 in %d)\n", c[i].name, ok ? "ok" : "FAIL", (double)next,
                   holds, could);
            failures += !ok;
        }
    }

    /* The refreshes a frame gets (cadence_fit), at 120 Hz. */
    {
        const double P = 8342;
        struct { const char *name; double us, spread; int long_ones; double long_us, gpu; int most, want; } c[] = {
            {"RE7's menu: 15 ms, a hitch in 30 behind it: 60", 15000, 900, 4, 60000, 3000, 4, 2},
            {"a steady 15 ms: 60", 15000, 300, 0, 0, 3000, 4, 2},
            {"19 ms: 40", 19000, 900, 0, 0, 3000, 4, 3},
            {"one frame in 8 at 20 ms, made up for in the others: 60", 14000, 500, 16, 20000, 3000, 4, 2},
            {"one frame in 8 at 28 ms, each a refresh late: 40", 14000, 500, 16, 28000, 3000, 4, 3},
            {"RE7's swamp: 15.2 ms, every tenth over: 60", 15100, 700, 13, 17500, 3000, 4, 2},
            {"16.4 ms, nothing to spare: 40", 16400, 100, 0, 0, 3000, 4, 3},
            {"5 ms: every refresh", 5000, 500, 6, 30000, 2000, 4, 1},
            {"15 ms, the GPU 18: 40", 15000, 300, 0, 0, 18000, 4, 3},
            {"40 ms: none fits", 40000, 900, 0, 0, 3000, 4, 4},
        };
        for (size_t i = 0; i < sizeof c / sizeof c[0]; i++) {
            float us[CADENCE_FRAMES];
            for (int k = 0; k < CADENCE_FRAMES; k++)
                us[k] = (float)(c[i].us + c[i].spread * sin(k * 2.4));
            for (int k = 0; k < c[i].long_ones; k++)
                us[k * 7 % CADENCE_FRAMES] = (float)c[i].long_us;
            const int got = cadence_fit(us, 1000, c[i].gpu, P, c[i].most);
            printf("cadence, %s: %s (%d)\n", c[i].name, got == c[i].want ? "ok" : "FAIL", got);
            failures += got != c[i].want;
        }
    }

    /* cadence_late: the ring is read oldest first, a frame may use half a refresh, what it is over is made up for. */
    {
        const double P = 8000;
        float us[CADENCE_FRAMES];
        for (int k = 0; k < CADENCE_FRAMES; k++)
            us[k] = 16000;
        const uint32_t none = cadence_late(us, 1000, P, 2);
        us[10] = 19900;
        const uint32_t spare = cadence_late(us, 1000, P, 2); /* 3.9 ms over, never made up for, never late */
        us[11] = 16200;
        const uint32_t both = cadence_late(us, 1000, P, 2);
        us[10] = 16200, us[11] = 19900; /* the other way round: the same sum, late at the second as well */
        const uint32_t turned = cadence_late(us, 128 + 11, P, 2); /* the ring starts at 11: the 19.9 is the oldest, the 16.2 the newest */
        us[10] = us[11] = 60000;
        const uint32_t hitches = cadence_late(us, 1000, P, 2), few = cadence_late(us, 11, P, 2), empty = cadence_late(us, 0, P, 2);
        const bool ok = none == 0 && spare == 0 && both == 1 && turned == 1 && hitches == 2 && few == 1 && empty == 0;
        /* a lock lives through 50 late frames in a row and one frame in 8, and ends within two seconds or so when half are late */
        double share = 0.0, eighth = 0.0;
        int run = 0, half = 0;
        for (; run < 100 && share <= 0.15; run++)
            share = cadence_miss(share, true, false);
        for (int k = 0; k < 2000; k++)
            eighth = cadence_miss(eighth, k % 8 == 0, false);
        for (share = 0.0; half < 1000 && share <= 0.15; half++)
            share = cadence_miss(share, half & 1, false);
        /* RE7 in a place it draws for the first time: 19 ms a frame for a second and a half is lived through, for good it's 40 within 3 s */
        float heavy[CADENCE_FRAMES];
        for (int k = 0; k < CADENCE_FRAMES; k++)
            heavy[k] = 19000;
        const uint32_t of = cadence_late(heavy, 1000, P + 342, 2); /* of 128 */
        int slow = 0;
        double late_of = 0.0;
        for (share = 0.0; slow < 1000 && share <= 0.15; slow++) {
            late_of += of / 128.0;
            share = cadence_miss(share, late_of >= 1.0, false);
            late_of -= late_of >= 1.0;
        }
        const bool miss = run > 50 && run < 60 && eighth < 0.15 && half < 130 && slow > 80 && slow < 158;
        printf("cadence_miss at 19 ms: %u of 128 late, ends after %d frames\n", of, slow);
        printf("cadence_miss: %s (%d in a row, 1 in 8: %.2f, half of them: %d frames)\n", miss ? "ok" : "FAIL", run, eighth, half);
        failures += !miss;
        /* with made pictures: four late frames in a row end it, and frames that only fit on average don't get the rate */
        int fast = 0;
        for (share = 0.0; fast < 100 && share <= 0.15; fast++)
            share = cadence_miss(share, true, true);
        const bool mades = fast == 4 && cadence_fit_made(17500, 3000, 8342) == 3 && cadence_fit_made(15000, 3000, 8342) == 2 &&
                           cadence_fit_made(1700, 2400, 8333) == 1 && cadence_fit_made(9000, 18000, 8342) == 3;
        printf("cadence with made pictures: %s (%d in a row)\n", mades ? "ok" : "FAIL", fast);
        failures += !mades;
        /* the faster rate is tried again after 4 s, 8, 16 ... 64, and after 4 again once it lasted */
        uint64_t hold = 0, sum = 0;
        for (int k = 0; k < 8; k++)
            hold = cadence_hold(hold, false), sum += hold;
        const bool held = hold == 64000000 && sum == (4 + 8 + 16 + 32 + 64 * 4) * 1000000ull && cadence_hold(hold, true) == 4000000;
        printf("cadence_hold: %s\n", held ? "ok" : "FAIL");
        failures += !held;
        printf("cadence_late: %s (%u %u %u %u %u %u %u)\n", ok ? "ok" : "FAIL", none, spare, both, turned, hitches, few, empty);
        failures += !ok;
    }

    /* The headset runs at 120 Hz whatever a tile, a game or an older Ghost VR asked for (refresh_mode). */
    {
        const struct { const char *asked; int want; } c[] = {{"120", PSVR2_MODE_120}, {"", PSVR2_MODE_120},
            {NULL, PSVR2_MODE_120}, {"60", PSVR2_MODE_120_HALF}, {"120half", PSVR2_MODE_120_HALF},
            {"90", PSVR2_MODE_120_HALF}, {"72", PSVR2_MODE_120_HALF}, {"nonsense", PSVR2_MODE_120_HALF}};
        for (size_t i = 0; i < sizeof c / sizeof c[0]; i++) {
            const int got = refresh_mode(c[i].asked);
            printf("refresh \"%s\": %s\n", c[i].asked ? c[i].asked : "(none)", got == c[i].want ? "ok" : "FAIL");
            failures += got != c[i].want;
        }
    }

    /* 13. Input as Unity's OpenXR plugin asks for it: one action set per controller profile (Synth
     * Riders, report 107). The touch set gets the Sense presses, the Vive set nothing, and the log
     * names what each set has bound and the first presses with their binding. */
    {
        XrPath left, right, touch, vive;
        XR(xrStringToPath(xi, "/user/hand/left", &left));
        XR(xrStringToPath(xi, "/user/hand/right", &right));
        XR(xrStringToPath(xi, "/interaction_profiles/oculus/touch_controller", &touch));
        XR(xrStringToPath(xi, "/interaction_profiles/htc/vive_controller", &vive));
        XrPath hands[2] = {left, right};
        XrActionSet sets[2];
        XrAction primary, trigger, pad;
        XrActionSetCreateInfo sc = {XR_TYPE_ACTION_SET_CREATE_INFO};
        strcpy(sc.actionSetName, "oculustouchcontroller");
        strcpy(sc.localizedActionSetName, "touch");
        XR(xrCreateActionSet(xi, &sc, &sets[0]));
        strcpy(sc.actionSetName, "htcvivecontroller");
        strcpy(sc.localizedActionSetName, "vive");
        XR(xrCreateActionSet(xi, &sc, &sets[1]));
        XrActionCreateInfo ac = {XR_TYPE_ACTION_CREATE_INFO};
        ac.countSubactionPaths = 2;
        ac.subactionPaths = hands;
        ac.actionType = XR_ACTION_TYPE_BOOLEAN_INPUT;
        strcpy(ac.actionName, "primarybutton");
        strcpy(ac.localizedActionName, "primary");
        XR(xrCreateAction(sets[0], &ac, &primary));
        ac.actionType = XR_ACTION_TYPE_FLOAT_INPUT;
        strcpy(ac.actionName, "trigger");
        strcpy(ac.localizedActionName, "trigger");
        XR(xrCreateAction(sets[0], &ac, &trigger));
        ac.actionType = XR_ACTION_TYPE_BOOLEAN_INPUT;
        strcpy(ac.actionName, "trackpadclicked");
        strcpy(ac.localizedActionName, "pad");
        XR(xrCreateAction(sets[1], &ac, &pad));
        XrPath p[3];
        XR(xrStringToPath(xi, "/user/hand/right/input/a/click", &p[0]));
        XR(xrStringToPath(xi, "/user/hand/right/input/trigger/value", &p[1]));
        XR(xrStringToPath(xi, "/user/hand/right/input/trackpad/click", &p[2]));
        XrActionSuggestedBinding tb[2] = {{primary, p[0]}, {trigger, p[1]}}, vb[1] = {{pad, p[2]}};
        XrInteractionProfileSuggestedBinding sb = {XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
        sb.interactionProfile = touch, sb.countSuggestedBindings = 2, sb.suggestedBindings = tb;
        XR(xrSuggestInteractionProfileBindings(xi, &sb));
        sb.interactionProfile = vive, sb.countSuggestedBindings = 1, sb.suggestedBindings = vb;
        XR(xrSuggestInteractionProfileBindings(xi, &sb));
        XrSessionActionSetsAttachInfo at = {XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
        at.countActionSets = 2, at.actionSets = sets;
        XR(xrAttachSessionActionSets(ss, &at));
        XrActiveActionSet act[2] = {{sets[0], XR_NULL_PATH}, {sets[1], XR_NULL_PATH}};
        XrActionsSyncInfo si = {XR_TYPE_ACTIONS_SYNC_INFO};
        si.countActiveActionSets = 2, si.activeActionSets = act;
        g_null.ctl[0].connected = g_null.ctl[1].connected = 1;
        g_null.ctl[0].tracked = g_null.ctl[1].tracked = 1;
        g_null.ctl[0].pose.quat[3] = g_null.ctl[1].pose.quat[3] = 1;
        frame_with_projection(view_space);
        XR(xrSyncActions(ss, &si));
        g_null.ctl[1].buttons = PSVR2_BTN_A | PSVR2_BTN_TRIGGER;
        g_null.ctl[1].trigger = 0.9f;
        XR(xrSyncActions(ss, &si));
        XrActionStateGetInfo gi = {XR_TYPE_ACTION_STATE_GET_INFO};
        XrActionStateBoolean bs = {XR_TYPE_ACTION_STATE_BOOLEAN};
        XrActionStateFloat fs = {XR_TYPE_ACTION_STATE_FLOAT};
        gi.action = primary, gi.subactionPath = right;
        XR(xrGetActionStateBoolean(ss, &gi, &bs));
        const int a_ok = bs.isActive && bs.currentState && bs.changedSinceLastSync;
        gi.action = trigger;
        XR(xrGetActionStateFloat(ss, &gi, &fs));
        const int t_ok = fs.isActive && fs.currentState > 0.85f;
        gi.action = pad;
        XR(xrGetActionStateBoolean(ss, &gi, &bs));
        const int v_ok = !bs.isActive && !bs.currentState;
        printf("%-34s %s (cross %d, trigger %d, Vive set idle %d)\n", "Unity's per-profile action sets", a_ok && t_ok && v_ok ? "ok" : "FAIL",
               a_ok, t_ok, v_ok);
        failures += !(a_ok && t_ok && v_ok);
    }

    /* 14. Unreal's one action set (Moss VR, report 238: "set 'ue4': 14 of 27 actions bound", stuck on its
     * play-area screen): shown as the profile whose suggestions bind the most of its actions. An Unreal
     * game whose Touch map is whole (Subside) and Unity's per-controller sets keep Touch. */
    {
        XrPath touch, index, vive, b[5];
        XR(xrStringToPath(xi, "/interaction_profiles/oculus/touch_controller", &touch));
        XR(xrStringToPath(xi, "/interaction_profiles/valve/index_controller", &index));
        XR(xrStringToPath(xi, "/interaction_profiles/htc/vive_controller", &vive));
        XR(xrStringToPath(xi, "/user/hand/right/input/trigger/click", &b[0]));
        XR(xrStringToPath(xi, "/user/hand/left/input/squeeze/value", &b[1]));
        XR(xrStringToPath(xi, "/user/hand/left/input/thumbstick", &b[2]));
        XR(xrStringToPath(xi, "/user/hand/right/input/b/click", &b[3]));
        XR(xrStringToPath(xi, "/user/hand/left/input/trackpad", &b[4]));
        const char *names[3] = {"ue4", "ue", "oculustouchcontroller2"};
        XrActionSet sets[3];
        XrAction acts[3][4];
        for (int k = 0; k < 3; k++) {
            XrActionSetCreateInfo sc = {XR_TYPE_ACTION_SET_CREATE_INFO};
            snprintf(sc.actionSetName, sizeof sc.actionSetName, "%s", names[k]);
            snprintf(sc.localizedActionSetName, sizeof sc.localizedActionSetName, "%s test", names[k]);
            XR(xrCreateActionSet(xi, &sc, &sets[k]));
            const char *an[4] = {"ui_click", "leftgrab", "heromove", "ui_menu"};
            for (int j = 0; j < 4; j++) {
                XrActionCreateInfo ac = {XR_TYPE_ACTION_CREATE_INFO};
                ac.actionType = j == 1 ? XR_ACTION_TYPE_FLOAT_INPUT : j == 2 ? XR_ACTION_TYPE_VECTOR2F_INPUT : XR_ACTION_TYPE_BOOLEAN_INPUT;
                snprintf(ac.actionName, sizeof ac.actionName, "%s", an[j]);
                snprintf(ac.localizedActionName, sizeof ac.localizedActionName, "%s", an[j]);
                XR(xrCreateAction(sets[k], &ac, &acts[k][j]));
            }
        }
        XrInteractionProfileSuggestedBinding sb = {XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
        XrPath shown[3];
        /* Moss: Touch binds only the stick, Index all four, Vive three */
        XrActionSuggestedBinding mt[1] = {{acts[0][2], b[2]}};
        XrActionSuggestedBinding mi[4] = {{acts[0][0], b[0]}, {acts[0][1], b[1]}, {acts[0][2], b[2]}, {acts[0][3], b[3]}};
        XrActionSuggestedBinding mv[3] = {{acts[0][0], b[0]}, {acts[0][1], b[1]}, {acts[0][2], b[4]}};
        sb.interactionProfile = touch, sb.countSuggestedBindings = 1, sb.suggestedBindings = mt;
        XR(xrSuggestInteractionProfileBindings(xi, &sb));
        sb.interactionProfile = index, sb.countSuggestedBindings = 4, sb.suggestedBindings = mi;
        XR(xrSuggestInteractionProfileBindings(xi, &sb));
        sb.interactionProfile = vive, sb.countSuggestedBindings = 3, sb.suggestedBindings = mv;
        XR(xrSuggestInteractionProfileBindings(xi, &sb));
        ps5xr_actionset *one = (ps5xr_actionset *)sets[0];
        shown[0] = input_choose_profile(inst_get(xi), &one, 1);
        /* Subside: Touch and Index both whole */
        XrActionSuggestedBinding st[4] = {{acts[1][0], b[0]}, {acts[1][1], b[1]}, {acts[1][2], b[2]}, {acts[1][3], b[3]}};
        sb.interactionProfile = touch, sb.countSuggestedBindings = 4, sb.suggestedBindings = st;
        XR(xrSuggestInteractionProfileBindings(xi, &sb));
        sb.interactionProfile = index, sb.countSuggestedBindings = 4, sb.suggestedBindings = st;
        XR(xrSuggestInteractionProfileBindings(xi, &sb));
        one = (ps5xr_actionset *)sets[1];
        shown[1] = input_choose_profile(inst_get(xi), &one, 1);
        /* Unity's touch set, partly bound on Touch and whole on Index: Touch as before */
        XrActionSuggestedBinding ut[1] = {{acts[2][0], b[0]}};
        XrActionSuggestedBinding ui[4] = {{acts[2][0], b[0]}, {acts[2][1], b[1]}, {acts[2][2], b[2]}, {acts[2][3], b[3]}};
        sb.interactionProfile = touch, sb.countSuggestedBindings = 1, sb.suggestedBindings = ut;
        XR(xrSuggestInteractionProfileBindings(xi, &sb));
        sb.interactionProfile = index, sb.countSuggestedBindings = 4, sb.suggestedBindings = ui;
        XR(xrSuggestInteractionProfileBindings(xi, &sb));
        one = (ps5xr_actionset *)sets[2];
        shown[2] = input_choose_profile(inst_get(xi), &one, 1);
        const int ok = shown[0] == index && shown[1] == touch && shown[2] == touch;
        printf("%-34s %s (Moss-like %s, Subside-like %s, Unity set %s)\n", "Unreal's set: its most complete map", ok ? "ok" : "FAIL",
               shown[0] == index ? "index" : "other", shown[1] == touch ? "touch" : "other", shown[2] == touch ? "touch" : "other");
        failures += !ok;
        for (int k = 0; k < 3; k++)
            xrDestroyActionSet(sets[k]);
    }

    XR(xrRequestExitSession(ss));
    printf("%s: %d failure(s)\n", failures ? "FAIL" : "ok", failures);
    return failures != 0;
}
