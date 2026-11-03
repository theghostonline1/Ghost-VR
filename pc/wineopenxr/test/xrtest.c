/*
 * xrtest.exe: an OpenXR D3D12/D3D11/Vulkan test for wineopenxr on prospero-win.
 * Goes through Khronos' openxr_loader.dll like a game (registry ->
 * wineopenxr64.json -> wineopenxr.dll), runs a session for N seconds and
 * draws, in each eye, a colour (red left, blue right, pulsing) and a white
 * square fixed in the world 2 m ahead of where the session started: if
 * tracking and stereo work, the square stays put and fuses into one.
 * Over that, a head-locked quad layer (PLAN B3): half-transparent green with a
 * white top-left corner, 0.5 x 0.25 m, 1 m ahead and a little low. Every 2 s
 * it logs the runtime's frame times (XR_META_performance_metrics, PLAN B6).
 *
 * Vulkan goes through XR_KHR_vulkan_enable2 the way Venture's ANGLE does (instance and
 * device made by the runtime with the app's loader entry) and draws with a render pass.
 *
 *   xrtest.exe [d3d12|d3d11|vulkan] [seconds] [noquad]
 * Log: stdout and C:\xrtest.log.
 */
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11_1.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define XR_USE_PLATFORM_WIN32
#define XR_USE_GRAPHICS_API_D3D11
#define XR_USE_GRAPHICS_API_D3D12
#define XR_USE_GRAPHICS_API_VULKAN
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

static FILE *logf_;
static void say(const char *format, ...)
{
    char line[512];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof line, format, args);
    va_end(args);
    printf("xrtest: %s\n", line);
    fflush(stdout);
    if (logf_) {
        fprintf(logf_, "%s\n", line);
        fflush(logf_);
    }
}

#define CHECK(x)                                                         \
    do {                                                                 \
        XrResult r_ = (x);                                               \
        if (XR_FAILED(r_)) {                                             \
            say("FAILED %s -> %d (line %d)", #x, (int)r_, __LINE__);     \
            return 1;                                                    \
        }                                                                \
    } while (0)

enum { MAX_IMAGES = 8 };
enum { API_D3D12, API_D3D11, API_VULKAN };
static int api = API_D3D12;
#define use12 (api == API_D3D12)
static XrInstance instance;
static XrSession session;
static XrSpace space;
static XrViewConfigurationView views[2];
static XrSwapchain chains[3];       /* left eye, right eye, the quad layer */
static uint32_t image_count[3];
static int64_t format;

/* D3D12 */
static ID3D12Device *dev12;
static ID3D12CommandQueue *queue12;
static ID3D12CommandAllocator *alloc12;
static ID3D12GraphicsCommandList *list12;
static ID3D12DescriptorHeap *rtv_heap;
static UINT rtv_size;
static ID3D12Fence *fence;
static UINT64 fence_value;
static HANDLE fence_event;
static XrSwapchainImageD3D12KHR images12[3][MAX_IMAGES];
/* D3D11 */
static ID3D11Device *dev11;
static ID3D11DeviceContext *ctx11;
static XrSwapchainImageD3D11KHR images11[3][MAX_IMAGES];
static ID3D11RenderTargetView *rtv11[3][MAX_IMAGES];

static void quat_rotate_inv(XrQuaternionf q, XrVector3f v, XrVector3f *out)
{
    /* conj(q) * v * q */
    float x = -q.x, y = -q.y, z = -q.z, w = q.w;
    float tx = 2 * (y * v.z - z * v.y), ty = 2 * (z * v.x - x * v.z), tz = 2 * (x * v.y - y * v.x);
    out->x = v.x + w * tx + (y * tz - z * ty);
    out->y = v.y + w * ty + (z * tx - x * tz);
    out->z = v.z + w * tz + (x * ty - y * tx);
}

/* Where the world point (0, 0, -2) lands in an eye, in pixels; 0 if behind. */
static int project(const XrView *view, uint32_t w, uint32_t h, LONG *px, LONG *py)
{
    XrVector3f p = {0.0f - view->pose.position.x, 0.0f - view->pose.position.y, -2.0f - view->pose.position.z}, v;
    quat_rotate_inv(view->pose.orientation, p, &v);
    if (v.z >= -0.1f)
        return 0;
    float tx = v.x / -v.z, ty = v.y / -v.z;
    float l = tanf(view->fov.angleLeft), r = tanf(view->fov.angleRight);
    float u = tanf(view->fov.angleUp), d = tanf(view->fov.angleDown);
    *px = (LONG)((tx - l) / (r - l) * (float)w);
    *py = (LONG)((u - ty) / (u - d) * (float)h);
    return 1;
}

static int init_d3d(LUID luid)
{
    IDXGIFactory1 *factory;
    IDXGIAdapter1 *adapter = NULL, *a;
    DXGI_ADAPTER_DESC1 desc;
    CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&factory);
    for (UINT i = 0; IDXGIFactory1_EnumAdapters1(factory, i, &a) == S_OK; i++) {
        IDXGIAdapter1_GetDesc1(a, &desc);
        if (!memcmp(&desc.AdapterLuid, &luid, sizeof luid)) {
            adapter = a;
            break;
        }
        IDXGIAdapter1_Release(a);
    }
    if (!adapter) {
        say("no DXGI adapter with the runtime's LUID; using the first");
        IDXGIFactory1_EnumAdapters1(factory, 0, &adapter);
    }
    IDXGIAdapter1_GetDesc1(adapter, &desc);
    say("adapter: %ls", desc.Description);
    if (use12) {
        D3D12_COMMAND_QUEUE_DESC qd = {D3D12_COMMAND_LIST_TYPE_DIRECT};
        D3D12_DESCRIPTOR_HEAP_DESC hd = {D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 3 * MAX_IMAGES};
        HRESULT hr = D3D12CreateDevice((IUnknown *)adapter, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)&dev12);
        if (FAILED(hr)) {
            say("D3D12CreateDevice failed %#lx", hr);
            return 1;
        }
        ID3D12Device_CreateCommandQueue(dev12, &qd, &IID_ID3D12CommandQueue, (void **)&queue12);
        ID3D12Device_CreateCommandAllocator(dev12, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator,
                                            (void **)&alloc12);
        ID3D12Device_CreateCommandList(dev12, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc12, NULL,
                                       &IID_ID3D12GraphicsCommandList, (void **)&list12);
        ID3D12GraphicsCommandList_Close(list12);
        ID3D12Device_CreateDescriptorHeap(dev12, &hd, &IID_ID3D12DescriptorHeap, (void **)&rtv_heap);
        rtv_size = ID3D12Device_GetDescriptorHandleIncrementSize(dev12, D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        ID3D12Device_CreateFence(dev12, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&fence);
        fence_event = CreateEventW(NULL, FALSE, FALSE, NULL);
    } else {
        D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;
        HRESULT hr = D3D11CreateDevice((IDXGIAdapter *)adapter, D3D_DRIVER_TYPE_UNKNOWN, NULL, 0, &fl, 1,
                                       D3D11_SDK_VERSION, &dev11, NULL, &ctx11);
        if (FAILED(hr)) {
            say("D3D11CreateDevice failed %#lx", hr);
            return 1;
        }
    }
    IDXGIAdapter1_Release(adapter);
    IDXGIFactory1_Release(factory);
    return 0;
}

static D3D12_CPU_DESCRIPTOR_HANDLE rtv12(int eye, uint32_t i)
{
    D3D12_CPU_DESCRIPTOR_HANDLE h;
    h = ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(rtv_heap);
    h.ptr += (SIZE_T)(eye * MAX_IMAGES + i) * rtv_size;
    return h;
}

/* Vulkan */
static PFN_vkGetInstanceProcAddr vk_gipa;
static VkInstance vk_instance;
static VkPhysicalDevice vk_physical;
static VkDevice vk_device;
static VkQueue vk_queue;
static uint32_t vk_family;
static VkCommandPool vk_pool;
static VkCommandBuffer vk_cmd;
static VkFence vk_fence;
static VkRenderPass vk_pass;
static XrSwapchainImageVulkanKHR images_vk[3][MAX_IMAGES];
static VkImageView vk_views[3][MAX_IMAGES];
static VkFramebuffer vk_fbs[3][MAX_IMAGES];
static uint32_t vk_w[3], vk_h[3];
#define VKF(name) static PFN_vk##name vk##name
VKF(EnumeratePhysicalDevices); VKF(GetPhysicalDeviceQueueFamilyProperties); VKF(GetDeviceProcAddr);
VKF(GetDeviceQueue); VKF(CreateCommandPool); VKF(AllocateCommandBuffers); VKF(CreateFence); VKF(WaitForFences);
VKF(ResetFences); VKF(BeginCommandBuffer); VKF(EndCommandBuffer); VKF(QueueSubmit); VKF(CreateRenderPass);
VKF(CreateImageView); VKF(CreateFramebuffer); VKF(CmdBeginRenderPass); VKF(CmdEndRenderPass);
VKF(CmdClearAttachments); VKF(ResetCommandBuffer);

static int init_vulkan(XrInstance inst, XrSystemId system)
{
    PFN_xrGetVulkanGraphicsRequirements2KHR req_fn;
    PFN_xrCreateVulkanInstanceKHR create_instance;
    PFN_xrGetVulkanGraphicsDevice2KHR get_device;
    PFN_xrCreateVulkanDeviceKHR create_device;
    XrGraphicsRequirementsVulkan2KHR req = {XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN2_KHR};
    VkApplicationInfo app = {VK_STRUCTURE_TYPE_APPLICATION_INFO};
    VkInstanceCreateInfo ici = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    XrVulkanInstanceCreateInfoKHR xici = {XR_TYPE_VULKAN_INSTANCE_CREATE_INFO_KHR};
    XrVulkanGraphicsDeviceGetInfoKHR gdi = {XR_TYPE_VULKAN_GRAPHICS_DEVICE_GET_INFO_KHR};
    float priority = 1.0f;
    VkDeviceQueueCreateInfo qci = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    VkDeviceCreateInfo dci = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    XrVulkanDeviceCreateInfoKHR xdci = {XR_TYPE_VULKAN_DEVICE_CREATE_INFO_KHR};
    VkQueueFamilyProperties families[16];
    uint32_t nf = 16;
    VkResult vr;
    HMODULE vulkan = LoadLibraryA("vulkan-1.dll");
    vk_gipa = vulkan ? (PFN_vkGetInstanceProcAddr)GetProcAddress(vulkan, "vkGetInstanceProcAddr") : NULL;
    if (!vk_gipa) {
        say("no vulkan-1.dll");
        return 1;
    }
    CHECK(xrGetInstanceProcAddr(inst, "xrGetVulkanGraphicsRequirements2KHR", (PFN_xrVoidFunction *)&req_fn));
    CHECK(xrGetInstanceProcAddr(inst, "xrCreateVulkanInstanceKHR", (PFN_xrVoidFunction *)&create_instance));
    CHECK(xrGetInstanceProcAddr(inst, "xrGetVulkanGraphicsDevice2KHR", (PFN_xrVoidFunction *)&get_device));
    CHECK(xrGetInstanceProcAddr(inst, "xrCreateVulkanDeviceKHR", (PFN_xrVoidFunction *)&create_device));
    CHECK(req_fn(inst, system, &req));
    say("vulkan: API %u.%u..%u.%u", XR_VERSION_MAJOR(req.minApiVersionSupported), XR_VERSION_MINOR(req.minApiVersionSupported),
        XR_VERSION_MAJOR(req.maxApiVersionSupported), XR_VERSION_MINOR(req.maxApiVersionSupported));
    app.pApplicationName = "xrtest";
    app.apiVersion = VK_API_VERSION_1_1;
    ici.pApplicationInfo = &app;
    xici.systemId = system;
    xici.pfnGetInstanceProcAddr = vk_gipa;
    xici.vulkanCreateInfo = &ici;
    CHECK(create_instance(inst, &xici, &vk_instance, &vr));
    if (vr != VK_SUCCESS) {
        say("xrCreateVulkanInstanceKHR: vkCreateInstance -> %d", (int)vr);
        return 1;
    }
#define LI(name) vk##name = (PFN_vk##name)vk_gipa(vk_instance, "vk" #name)
    LI(EnumeratePhysicalDevices); LI(GetPhysicalDeviceQueueFamilyProperties); LI(GetDeviceProcAddr);
#undef LI
    gdi.systemId = system;
    gdi.vulkanInstance = vk_instance;
    CHECK(get_device(inst, &gdi, &vk_physical));
    vkGetPhysicalDeviceQueueFamilyProperties(vk_physical, &nf, families);
    for (vk_family = 0; vk_family < nf && !(families[vk_family].queueFlags & VK_QUEUE_GRAPHICS_BIT); vk_family++);
    if (vk_family == nf) {
        say("vulkan: no graphics queue family");
        return 1;
    }
    qci.queueFamilyIndex = vk_family;
    qci.queueCount = 1;
    qci.pQueuePriorities = &priority;
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    xdci.systemId = system;
    xdci.pfnGetInstanceProcAddr = vk_gipa;
    xdci.vulkanPhysicalDevice = vk_physical;
    xdci.vulkanCreateInfo = &dci;
    CHECK(create_device(inst, &xdci, &vk_device, &vr));
    if (vr != VK_SUCCESS) {
        say("xrCreateVulkanDeviceKHR: vkCreateDevice -> %d", (int)vr);
        return 1;
    }
#define LD(name) vk##name = (PFN_vk##name)vkGetDeviceProcAddr(vk_device, "vk" #name)
    LD(GetDeviceQueue); LD(CreateCommandPool); LD(AllocateCommandBuffers); LD(CreateFence); LD(WaitForFences);
    LD(ResetFences); LD(BeginCommandBuffer); LD(EndCommandBuffer); LD(QueueSubmit); LD(CreateRenderPass);
    LD(CreateImageView); LD(CreateFramebuffer); LD(CmdBeginRenderPass); LD(CmdEndRenderPass);
    LD(CmdClearAttachments); LD(ResetCommandBuffer);
#undef LD
    vkGetDeviceQueue(vk_device, vk_family, 0, &vk_queue);
    {
        VkCommandPoolCreateInfo pci = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        VkCommandBufferAllocateInfo ai = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        VkFenceCreateInfo fci = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        pci.queueFamilyIndex = vk_family;
        if (vkCreateCommandPool(vk_device, &pci, NULL, &vk_pool)) return 1;
        ai.commandPool = vk_pool;
        ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ai.commandBufferCount = 1;
        if (vkAllocateCommandBuffers(vk_device, &ai, &vk_cmd) || vkCreateFence(vk_device, &fci, NULL, &vk_fence))
            return 1;
    }
    say("vulkan: instance %p physical %p device %p queue family %u", (void *)vk_instance, (void *)vk_physical,
        (void *)vk_device, vk_family);
    return 0;
}

/* One render pass for every swapchain: cleared on load, left in the layout OpenXR hands back. */
static int vk_prepare(int chain, int64_t fmt)
{
    if (!vk_pass) {
        VkAttachmentDescription a = {0};
        VkAttachmentReference ref = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription sub = {0};
        VkRenderPassCreateInfo rp = {VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        a.format = (VkFormat)fmt;
        a.samples = VK_SAMPLE_COUNT_1_BIT;
        a.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        a.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        a.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        a.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        a.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        sub.colorAttachmentCount = 1;
        sub.pColorAttachments = &ref;
        rp.attachmentCount = 1;
        rp.pAttachments = &a;
        rp.subpassCount = 1;
        rp.pSubpasses = &sub;
        if (vkCreateRenderPass(vk_device, &rp, NULL, &vk_pass)) return 1;
    }
    for (uint32_t i = 0; i < image_count[chain]; i++) {
        VkImageViewCreateInfo vi = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        VkFramebufferCreateInfo fi = {VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        vi.image = images_vk[chain][i].image;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = (VkFormat)fmt;
        vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        vi.subresourceRange.levelCount = vi.subresourceRange.layerCount = 1;
        if (vkCreateImageView(vk_device, &vi, NULL, &vk_views[chain][i])) return 1;
        fi.renderPass = vk_pass;
        fi.attachmentCount = 1;
        fi.pAttachments = &vk_views[chain][i];
        fi.width = vk_w[chain];
        fi.height = vk_h[chain];
        fi.layers = 1;
        if (vkCreateFramebuffer(vk_device, &fi, NULL, &vk_fbs[chain][i])) return 1;
    }
    return 0;
}

/* The whole image in one colour, then an optional white rectangle; waits for the GPU. */
static void vk_fill(int chain, uint32_t index, const float color[4], const float rect_color[4], LONG l, LONG t,
                    LONG r, LONG b)
{
    VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    VkRenderPassBeginInfo rb = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    VkClearValue clear;
    VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
    memcpy(clear.color.float32, color, sizeof clear.color.float32);
    vkResetCommandBuffer(vk_cmd, 0);
    vkBeginCommandBuffer(vk_cmd, &bi);
    rb.renderPass = vk_pass;
    rb.framebuffer = vk_fbs[chain][index];
    rb.renderArea.extent.width = vk_w[chain];
    rb.renderArea.extent.height = vk_h[chain];
    rb.clearValueCount = 1;
    rb.pClearValues = &clear;
    vkCmdBeginRenderPass(vk_cmd, &rb, VK_SUBPASS_CONTENTS_INLINE);
    if (rect_color) {
        VkClearAttachment ca = {VK_IMAGE_ASPECT_COLOR_BIT, 0};
        VkClearRect cr = {{{l < 0 ? 0 : l, t < 0 ? 0 : t}, {0, 0}}, 0, 1};
        LONG rr = r > (LONG)vk_w[chain] ? (LONG)vk_w[chain] : r, bb = b > (LONG)vk_h[chain] ? (LONG)vk_h[chain] : b;
        memcpy(ca.clearValue.color.float32, rect_color, sizeof ca.clearValue.color.float32);
        if (rr > cr.rect.offset.x && bb > cr.rect.offset.y) {
            cr.rect.extent.width = (uint32_t)(rr - cr.rect.offset.x);
            cr.rect.extent.height = (uint32_t)(bb - cr.rect.offset.y);
            vkCmdClearAttachments(vk_cmd, 1, &ca, 1, &cr);
        }
    }
    vkCmdEndRenderPass(vk_cmd);
    vkEndCommandBuffer(vk_cmd);
    si.commandBufferCount = 1;
    si.pCommandBuffers = &vk_cmd;
    vkResetFences(vk_device, 1, &vk_fence);
    vkQueueSubmit(vk_queue, 1, &si, vk_fence);
    vkWaitForFences(vk_device, 1, &vk_fence, VK_TRUE, 1000000000ull);
}

static void draw(int eye, uint32_t index, const XrView *view, float t)
{
    const uint32_t w = views[eye].recommendedImageRectWidth, h = views[eye].recommendedImageRectHeight;
    float pulse = 0.35f + 0.25f * sinf(t * 3.0f);
    float color[4] = {eye ? 0.05f : pulse, 0.05f, eye ? pulse : 0.05f, 1.0f};
    float white[4] = {1, 1, 1, 1};
    LONG x = 0, y = 0;
    D3D12_RECT rect;
    int visible = project(view, w, h, &x, &y);
    LONG half = (LONG)(w / 24);
    rect.left = x - half;
    rect.right = x + half;
    rect.top = y - half;
    rect.bottom = y + half;
    if (api == API_VULKAN) {
        vk_fill(eye, index, color, visible ? white : NULL, rect.left, rect.top, rect.right, rect.bottom);
    } else if (use12) {
        D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtv12(eye, index);
        ID3D12CommandAllocator_Reset(alloc12);
        ID3D12GraphicsCommandList_Reset(list12, alloc12, NULL);
        ID3D12GraphicsCommandList_ClearRenderTargetView(list12, rtv, color, 0, NULL);
        if (visible)
            ID3D12GraphicsCommandList_ClearRenderTargetView(list12, rtv, white, 1, &rect);
        ID3D12GraphicsCommandList_Close(list12);
        ID3D12CommandQueue_ExecuteCommandLists(queue12, 1, (ID3D12CommandList **)&list12);
        ID3D12CommandQueue_Signal(queue12, fence, ++fence_value);
        ID3D12Fence_SetEventOnCompletion(fence, fence_value, fence_event);
        WaitForSingleObject(fence_event, 1000);
    } else {
        ID3D11DeviceContext_ClearRenderTargetView(ctx11, rtv11[eye][index], color);
        if (visible) {
            ID3D11DeviceContext1 *ctx1;
            if (SUCCEEDED(ID3D11DeviceContext_QueryInterface(ctx11, &IID_ID3D11DeviceContext1, (void **)&ctx1))) {
                ID3D11DeviceContext1_ClearView(ctx1, (ID3D11View *)rtv11[eye][index], white, (D3D11_RECT *)&rect, 1);
                ID3D11DeviceContext1_Release(ctx1);
            }
        }
    }
}

enum { QUAD_W = 256, QUAD_H = 128 };

/* The quad layer's picture: premultiplied green at half alpha, an opaque white top-left corner. */
static void draw_quad(uint32_t index)
{
    float green[4] = {0, 0.5f, 0, 0.5f}, white[4] = {1, 1, 1, 1};
    D3D12_RECT corner = {0, 0, QUAD_W / 4, QUAD_H / 4};
    if (api == API_VULKAN) {
        vk_fill(2, index, green, white, corner.left, corner.top, corner.right, corner.bottom);
    } else if (use12) {
        D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtv12(2, index);
        ID3D12CommandAllocator_Reset(alloc12);
        ID3D12GraphicsCommandList_Reset(list12, alloc12, NULL);
        ID3D12GraphicsCommandList_ClearRenderTargetView(list12, rtv, green, 0, NULL);
        ID3D12GraphicsCommandList_ClearRenderTargetView(list12, rtv, white, 1, &corner);
        ID3D12GraphicsCommandList_Close(list12);
        ID3D12CommandQueue_ExecuteCommandLists(queue12, 1, (ID3D12CommandList **)&list12);
        ID3D12CommandQueue_Signal(queue12, fence, ++fence_value);
        ID3D12Fence_SetEventOnCompletion(fence, fence_value, fence_event);
        WaitForSingleObject(fence_event, 1000);
    } else {
        ID3D11DeviceContext1 *ctx1;
        ID3D11DeviceContext_ClearRenderTargetView(ctx11, rtv11[2][index], green);
        if (SUCCEEDED(ID3D11DeviceContext_QueryInterface(ctx11, &IID_ID3D11DeviceContext1, (void **)&ctx1))) {
            ID3D11DeviceContext1_ClearView(ctx1, (ID3D11View *)rtv11[2][index], white, (D3D11_RECT *)&corner, 1);
            ID3D11DeviceContext1_Release(ctx1);
        }
    }
}

/* The runtime's frame times, when it offers XR_META_performance_metrics. */
static PFN_xrQueryPerformanceMetricsCounterMETA perf_query;
static XrPath perf_paths[5];

static void say_frame_times(void)
{
    static const char *const names[5] = {"app CPU", "app GPU", "compositor CPU", "compositor GPU", "dropped"};
    char line[256];
    int n = snprintf(line, sizeof line, "frame times:");
    if (!perf_query)
        return;
    for (int i = 0; i < 5; i++) {
        XrPerformanceMetricsCounterMETA c = {XR_TYPE_PERFORMANCE_METRICS_COUNTER_META};
        if (XR_FAILED(perf_query(session, perf_paths[i], &c)))
            n += snprintf(line + n, sizeof line - n, " %s ?", names[i]);
        else if (c.counterFlags & XR_PERFORMANCE_METRICS_COUNTER_FLOAT_VALUE_VALID_BIT_META)
            n += snprintf(line + n, sizeof line - n, " %s %.2f ms", names[i], c.floatValue);
        else if (c.counterFlags & XR_PERFORMANCE_METRICS_COUNTER_UINT_VALUE_VALID_BIT_META)
            n += snprintf(line + n, sizeof line - n, " %s %u", names[i], c.uintValue);
        else
            n += snprintf(line + n, sizeof line - n, " %s -", names[i]);
    }
    say("%s", line);
}

int main(int argc, char **argv)
{
    const char *exts[3] = {NULL, XR_KHR_WIN32_CONVERT_PERFORMANCE_COUNTER_TIME_EXTENSION_NAME,
                           XR_META_PERFORMANCE_METRICS_EXTENSION_NAME};
    XrExtensionProperties ext_props[64];
    XrSpace view_space = XR_NULL_HANDLE;
    int quad = 1, perf = 0;
    XrInstanceCreateInfo ici = {XR_TYPE_INSTANCE_CREATE_INFO};
    XrSystemGetInfo sgi = {XR_TYPE_SYSTEM_GET_INFO};
    XrSystemId system;
    XrSystemProperties props = {XR_TYPE_SYSTEM_PROPERTIES};
    XrSessionCreateInfo sci = {XR_TYPE_SESSION_CREATE_INFO};
    XrGraphicsBindingD3D12KHR b12 = {XR_TYPE_GRAPHICS_BINDING_D3D12_KHR};
    XrGraphicsBindingD3D11KHR b11 = {XR_TYPE_GRAPHICS_BINDING_D3D11_KHR};
    XrGraphicsBindingVulkan2KHR bvk = {XR_TYPE_GRAPHICS_BINDING_VULKAN2_KHR};
    XrReferenceSpaceCreateInfo rsci = {XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    uint32_t n;
    int64_t fmts[64];
    int seconds = 60, running = 0, quit = 0;
    unsigned frames = 0, rendered = 0;
    LARGE_INTEGER freq, start, now, last;
    PFN_xrConvertWin32PerformanceCounterToTimeKHR to_time = NULL;
    XrSessionState state = XR_SESSION_STATE_UNKNOWN;

    if (argc > 1 && !strcmp(argv[1], "d3d11")) api = API_D3D11;
    if (argc > 1 && !strcmp(argv[1], "vulkan")) api = API_VULKAN;
    if (argc > 2) seconds = atoi(argv[2]);
    if (argc > 3 && !strcmp(argv[3], "noquad")) quad = 0;
    logf_ = fopen("C:\\xrtest.log", "w");
    say("start: %s, %d s", api == API_VULKAN ? "Vulkan" : use12 ? "D3D12" : "D3D11", seconds);

    exts[0] = api == API_VULKAN ? XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME
              : use12           ? XR_KHR_D3D12_ENABLE_EXTENSION_NAME
                                : XR_KHR_D3D11_ENABLE_EXTENSION_NAME;
    ici.enabledExtensionCount = 2;
    ici.enabledExtensionNames = exts;
    strcpy(ici.applicationInfo.applicationName, "xrtest");
    ici.applicationInfo.apiVersion = XR_API_VERSION_1_0;
    CHECK(xrEnumerateInstanceExtensionProperties(NULL, 0, &n, NULL));
    say("runtime has %u extensions", n);
    for (uint32_t i = 0; i < n && i < 64; i++)
        ext_props[i] = (XrExtensionProperties){XR_TYPE_EXTENSION_PROPERTIES};
    if (n <= 64 && XR_SUCCEEDED(xrEnumerateInstanceExtensionProperties(NULL, n, &n, ext_props)))
        for (uint32_t i = 0; i < n; i++)
            perf |= !strcmp(ext_props[i].extensionName, XR_META_PERFORMANCE_METRICS_EXTENSION_NAME);
    if (perf)
        ici.enabledExtensionCount = 3;
    CHECK(xrCreateInstance(&ici, &instance));
    {
        XrInstanceProperties ip = {XR_TYPE_INSTANCE_PROPERTIES};
        xrGetInstanceProperties(instance, &ip);
        say("runtime: %s %u.%u.%u", ip.runtimeName, XR_VERSION_MAJOR(ip.runtimeVersion),
            XR_VERSION_MINOR(ip.runtimeVersion), XR_VERSION_PATCH(ip.runtimeVersion));
    }
    sgi.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    CHECK(xrGetSystem(instance, &sgi, &system));
    CHECK(xrGetSystemProperties(instance, system, &props));
    say("system: %s, max %ux%u, %u layers", props.systemName, props.graphicsProperties.maxSwapchainImageWidth,
        props.graphicsProperties.maxSwapchainImageHeight, props.graphicsProperties.maxLayerCount);
    xrGetInstanceProcAddr(instance, "xrConvertWin32PerformanceCounterToTimeKHR", (PFN_xrVoidFunction *)&to_time);

    if (api == API_VULKAN) {
        if (init_vulkan(instance, system)) return 1;
        bvk.instance = vk_instance;
        bvk.physicalDevice = vk_physical;
        bvk.device = vk_device;
        bvk.queueFamilyIndex = vk_family;
        bvk.queueIndex = 0;
        sci.next = &bvk;
    } else if (use12) {
        PFN_xrGetD3D12GraphicsRequirementsKHR req_fn;
        XrGraphicsRequirementsD3D12KHR req = {XR_TYPE_GRAPHICS_REQUIREMENTS_D3D12_KHR};
        CHECK(xrGetInstanceProcAddr(instance, "xrGetD3D12GraphicsRequirementsKHR", (PFN_xrVoidFunction *)&req_fn));
        CHECK(req_fn(instance, system, &req));
        if (init_d3d(req.adapterLuid)) return 1;
        b12.device = dev12;
        b12.queue = queue12;
        sci.next = &b12;
    } else {
        PFN_xrGetD3D11GraphicsRequirementsKHR req_fn;
        XrGraphicsRequirementsD3D11KHR req = {XR_TYPE_GRAPHICS_REQUIREMENTS_D3D11_KHR};
        CHECK(xrGetInstanceProcAddr(instance, "xrGetD3D11GraphicsRequirementsKHR", (PFN_xrVoidFunction *)&req_fn));
        CHECK(req_fn(instance, system, &req));
        if (init_d3d(req.adapterLuid)) return 1;
        b11.device = dev11;
        sci.next = &b11;
    }
    sci.systemId = system;
    CHECK(xrCreateSession(instance, &sci, &session));
    say("session created");
    rsci.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
    rsci.poseInReferenceSpace.orientation.w = 1.0f;
    CHECK(xrCreateReferenceSpace(session, &rsci, &space));
    rsci.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
    CHECK(xrCreateReferenceSpace(session, &rsci, &view_space));
    if (perf) {
        static const char *const counters[5] = {
            "/perfmetrics_meta/app/cpu_frametime", "/perfmetrics_meta/app/gpu_frametime",
            "/perfmetrics_meta/compositor/cpu_frametime", "/perfmetrics_meta/compositor/gpu_frametime",
            "/perfmetrics_meta/compositor/dropped_frame_count"};
        PFN_xrSetPerformanceMetricsStateMETA set_state;
        XrPerformanceMetricsStateMETA ps = {XR_TYPE_PERFORMANCE_METRICS_STATE_META, NULL, XR_TRUE};
        CHECK(xrGetInstanceProcAddr(instance, "xrSetPerformanceMetricsStateMETA", (PFN_xrVoidFunction *)&set_state));
        CHECK(xrGetInstanceProcAddr(instance, "xrQueryPerformanceMetricsCounterMETA", (PFN_xrVoidFunction *)&perf_query));
        CHECK(set_state(session, &ps));
        for (int i = 0; i < 5; i++)
            CHECK(xrStringToPath(instance, counters[i], &perf_paths[i]));
        say("performance metrics on");
    }

    n = 2;
    views[0].type = views[1].type = XR_TYPE_VIEW_CONFIGURATION_VIEW;
    CHECK(xrEnumerateViewConfigurationViews(instance, system, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 2, &n, views));
    CHECK(xrEnumerateSwapchainFormats(session, 64, &n, fmts));
    format = fmts[0];
    for (uint32_t i = 0; i < n; i++)
        if (fmts[i] == (api == API_VULKAN ? VK_FORMAT_R8G8B8A8_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM_SRGB)) format = fmts[i];
    say("eye %ux%u, %u formats, using %lld", views[0].recommendedImageRectWidth,
        views[0].recommendedImageRectHeight, n, (long long)format);
    for (int e = 0; e < 2 + quad; e++) {
        XrSwapchainCreateInfo ci = {XR_TYPE_SWAPCHAIN_CREATE_INFO};
        ci.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
        ci.format = format;
        ci.sampleCount = 1;
        ci.width = e < 2 ? views[e].recommendedImageRectWidth : QUAD_W;
        ci.height = e < 2 ? views[e].recommendedImageRectHeight : QUAD_H;
        ci.createFlags = e < 2 ? 0 : XR_SWAPCHAIN_CREATE_STATIC_IMAGE_BIT;
        ci.faceCount = ci.arraySize = ci.mipCount = 1;
        CHECK(xrCreateSwapchain(session, &ci, &chains[e]));
        CHECK(xrEnumerateSwapchainImages(chains[e], 0, &image_count[e], NULL));
        if (image_count[e] > MAX_IMAGES) return 1;
        for (uint32_t i = 0; i < image_count[e]; i++) {
            images12[e][i].type = XR_TYPE_SWAPCHAIN_IMAGE_D3D12_KHR;
            images11[e][i].type = XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR;
            images_vk[e][i].type = XR_TYPE_SWAPCHAIN_IMAGE_VULKAN_KHR;
        }
        CHECK(xrEnumerateSwapchainImages(chains[e], image_count[e], &image_count[e],
                                         api == API_VULKAN ? (XrSwapchainImageBaseHeader *)images_vk[e]
                                         : use12           ? (XrSwapchainImageBaseHeader *)images12[e]
                                                           : (XrSwapchainImageBaseHeader *)images11[e]));
        vk_w[e] = ci.width;
        vk_h[e] = ci.height;
        if (api == API_VULKAN && vk_prepare(e, format)) {
            say("vulkan: views or framebuffers failed for swapchain %d", e);
            return 1;
        }
        for (uint32_t i = 0; i < image_count[e] && api != API_VULKAN; i++) {
            if (use12) {
                D3D12_RENDER_TARGET_VIEW_DESC rd = {0};
                rd.Format = (DXGI_FORMAT)format;
                rd.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
                ID3D12Device_CreateRenderTargetView(dev12, images12[e][i].texture, &rd, rtv12(e, i));
            } else {
                D3D11_RENDER_TARGET_VIEW_DESC rd = {0};
                rd.Format = (DXGI_FORMAT)format;
                rd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
                if (FAILED(ID3D11Device_CreateRenderTargetView(dev11, (ID3D11Resource *)images11[e][i].texture, &rd,
                                                               &rtv11[e][i]))) {
                    say("CreateRenderTargetView failed");
                    return 1;
                }
            }
        }
        say("swapchain %d: %u images", e, image_count[e]);
    }
    if (quad) {
        /* A static image: drawn once, shown in every frame. */
        uint32_t index;
        XrSwapchainImageWaitInfo wi = {XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
        wi.timeout = XR_INFINITE_DURATION;
        CHECK(xrAcquireSwapchainImage(chains[2], NULL, &index));
        CHECK(xrWaitSwapchainImage(chains[2], &wi));
        draw_quad(index);
        CHECK(xrReleaseSwapchainImage(chains[2], NULL));
        say("quad layer drawn");
    }

    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&start);
    last = start;
    while (!quit) {
        XrEventDataBuffer ev = {XR_TYPE_EVENT_DATA_BUFFER};
        while (xrPollEvent(instance, &ev) == XR_SUCCESS) {
            if (ev.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
                state = ((XrEventDataSessionStateChanged *)&ev)->state;
                say("state %d", (int)state);
                if (state == XR_SESSION_STATE_READY) {
                    XrSessionBeginInfo bi = {XR_TYPE_SESSION_BEGIN_INFO};
                    bi.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
                    CHECK(xrBeginSession(session, &bi));
                    running = 1;
                } else if (state == XR_SESSION_STATE_STOPPING) {
                    xrEndSession(session);
                    running = 0;
                } else if (state == XR_SESSION_STATE_EXITING || state == XR_SESSION_STATE_LOSS_PENDING) {
                    quit = 1;
                }
            } else if (ev.type == XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING) {
                quit = 1;
            }
            ev.type = XR_TYPE_EVENT_DATA_BUFFER;
        }
        QueryPerformanceCounter(&now);
        double t = (double)(now.QuadPart - start.QuadPart) / (double)freq.QuadPart;
        if (t > seconds && running) {
            static int asked;
            if (!asked++) {
                say("requesting exit after %u frames (%u rendered)", frames, rendered);
                xrRequestExitSession(session);
            }
        }
        if (!running) {
            Sleep(10);
            if (t > seconds + 20) break;
            continue;
        }
        XrFrameState fs = {XR_TYPE_FRAME_STATE};
        CHECK(xrWaitFrame(session, NULL, &fs));
        CHECK(xrBeginFrame(session, NULL));
        XrView v[2] = {{XR_TYPE_VIEW}, {XR_TYPE_VIEW}};
        XrViewLocateInfo li = {XR_TYPE_VIEW_LOCATE_INFO};
        XrViewState vs = {XR_TYPE_VIEW_STATE};
        XrCompositionLayerProjectionView pv[2] = {{XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW},
                                                  {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW}};
        XrCompositionLayerProjection layer = {XR_TYPE_COMPOSITION_LAYER_PROJECTION};
        XrCompositionLayerQuad hud = {XR_TYPE_COMPOSITION_LAYER_QUAD};
        const XrCompositionLayerBaseHeader *layers[2] = {(XrCompositionLayerBaseHeader *)&layer,
                                                         (XrCompositionLayerBaseHeader *)&hud};
        XrFrameEndInfo fe = {XR_TYPE_FRAME_END_INFO};
        li.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
        li.displayTime = fs.predictedDisplayTime;
        li.space = space;
        n = 2;
        fe.displayTime = fs.predictedDisplayTime;
        fe.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
        if (fs.shouldRender && XR_SUCCEEDED(xrLocateViews(session, &li, &vs, 2, &n, v))) {
            for (int e = 0; e < 2; e++) {
                uint32_t index;
                XrSwapchainImageWaitInfo wi = {XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
                wi.timeout = XR_INFINITE_DURATION;
                CHECK(xrAcquireSwapchainImage(chains[e], NULL, &index));
                CHECK(xrWaitSwapchainImage(chains[e], &wi));
                draw(e, index, &v[e], (float)t);
                CHECK(xrReleaseSwapchainImage(chains[e], NULL));
                pv[e].pose = v[e].pose;
                pv[e].fov = v[e].fov;
                pv[e].subImage.swapchain = chains[e];
                pv[e].subImage.imageRect.extent.width = (int32_t)views[e].recommendedImageRectWidth;
                pv[e].subImage.imageRect.extent.height = (int32_t)views[e].recommendedImageRectHeight;
            }
            layer.space = space;
            layer.viewCount = 2;
            layer.views = pv;
            hud.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
            hud.space = view_space;
            hud.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
            hud.subImage.swapchain = chains[2];
            hud.subImage.imageRect.extent.width = QUAD_W;
            hud.subImage.imageRect.extent.height = QUAD_H;
            hud.pose.orientation.w = 1;
            hud.pose.position.y = -0.25f;
            hud.pose.position.z = -1;
            hud.size.width = 0.5f;
            hud.size.height = 0.25f;
            fe.layerCount = 1 + quad;
            fe.layers = layers;
            rendered++;
        }
        CHECK(xrEndFrame(session, &fe));
        frames++;
        if ((double)(now.QuadPart - last.QuadPart) / (double)freq.QuadPart >= 2.0) {
            XrTime xt = 0;
            if (to_time) to_time(instance, &now, &xt);
            say("t=%.1f frames %u rendered %u state %d head (%.2f %.2f %.2f) q(%.2f %.2f %.2f %.2f) "
                "predicted %lld qpc->xr %lld",
                t, frames, rendered, (int)state, v[0].pose.position.x, v[0].pose.position.y, v[0].pose.position.z,
                v[0].pose.orientation.x, v[0].pose.orientation.y, v[0].pose.orientation.z, v[0].pose.orientation.w,
                (long long)fs.predictedDisplayTime, (long long)xt);
            say_frame_times();
            last = now;
        }
    }
    say("done: %u frames, %u rendered", frames, rendered);
    for (int e = 0; e < 2 + quad; e++) xrDestroySwapchain(chains[e]);
    xrDestroySpace(view_space);
    xrDestroySpace(space);
    xrDestroySession(session);
    xrDestroyInstance(instance);
    say("destroyed, exiting");
    if (logf_) fclose(logf_);
    return 0;
}
