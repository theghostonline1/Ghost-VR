/*
 * PS5XR hosted inside another title (prospero-win): the host owns the TV and
 * the DualSense, and Vulkan comes from the host's driver module instead of a
 * RADV archive linked into the title.
 *
 * The host calls ps5xr_set_host() once before the first xrCreateInstance, and
 * ps5xr_host_shutdown() on every path that ends or replaces the process
 * (sceSystemServiceLoadExec included): VrTracker2 faults if the process ends
 * with it live.
 */
#ifndef PS5XR_HOST_H
#define PS5XR_HOST_H

#include <openxr/openxr.h>
#include <vulkan/vulkan.h>

typedef struct ps5xr_host_config {
    const char *config_path; /* NULL: /app0/ps5xr.ini */
    int host_owns_dualsense; /* do not open the DualSense (no stand-in hands) */
    int host_owns_tv;        /* no Hmd2 TV mirror: the host presents to the TV */
    int shutdown_on_destroy; /* xrDestroyInstance takes the headset down */
} ps5xr_host_config;

void ps5xr_set_host(const ps5xr_host_config *cfg);
void ps5xr_host_shutdown(void);

/* Given out by xrGetInstanceProcAddr as "xrSetVulkanLoaderPS5XR": the Vulkan
 * entry point the app's VkInstance/VkDevice belong to (XR_KHR_vulkan_enable,
 * where the app creates them itself). */
#define PS5XR_SET_VULKAN_LOADER_NAME "xrSetVulkanLoaderPS5XR"
typedef XrResult(XRAPI_PTR *PFN_xrSetVulkanLoaderPS5XR)(XrInstance instance, PFN_vkGetInstanceProcAddr gipa);

#endif
