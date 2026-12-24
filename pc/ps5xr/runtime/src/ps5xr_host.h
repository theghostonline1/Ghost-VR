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

#include <stddef.h>
#include <stdint.h>
#include <openxr/openxr.h>
#include <vulkan/vulkan.h>

typedef struct ps5xr_host_config {
    const char *config_path; /* NULL: /app0/ps5xr.ini */
    int host_owns_dualsense; /* do not open the DualSense (no stand-in hands) */
    int host_owns_tv;        /* no Hmd2 TV mirror: the host presents to the TV */
    int shutdown_on_destroy; /* xrDestroyInstance takes the headset down */
    /* The host gives its own video output up to the Vulkan driver's (prospero-win's
     * pw_wine_release_display, patch 0460): called once before PS5XR first opens the TV
     * (a capture backend's output). 0 released, else the host kept it. NULL: nothing to hand over. */
    int (*release_display)(void);
} ps5xr_host_config;

/* Tests on the Mac: the TV the console's display would show. PS5XR hands it each frame its TV
 * swapchain really scans out (none from a swapchain the console's Mesa makes headless,
 * MESA_VK_WSI_HEADLESS_SWAPCHAIN), as VideoOut's flips go: first, on the game's thread right
 * after the present, with rgba NULL and presented_ns (CLOCK_MONOTONIC) to queue the flip (0
 * queued, -1 no room: the console's acquire would have found no free image, the frame is
 * skipped); then, from a flip thread once the GPU is done, the picture in RGBA for it. */
typedef int (*ps5xr_tv_sim_flip_fn)(const uint8_t *rgba, size_t pitch, uint32_t width, uint32_t height,
                                    uint64_t presented_ns);
void ps5xr_tv_sim_display(ps5xr_tv_sim_flip_fn flip);

void ps5xr_set_host(const ps5xr_host_config *cfg);
void ps5xr_host_shutdown(void);

/* The settings menu in the headset (xr_menu.c) sees the DualSense before the game: the host hands each sample here
 * first (bridge_unix.c gives this to prospero-win's title as wineopenxr_pad). In: the sample. Out: what the game gets
 * of it. neutral: the game sees the pad untouched. */
typedef struct {
    uint32_t size;                    /* of this struct, as the caller knows it */
    uint32_t held, pressed, released; /* libScePad's bits; edges since the last sample */
    uint8_t lx, ly, rx, ry, l2, r2;
    uint8_t neutral;
    uint8_t motors;                   /* out: 1 = set the pad's motors to large and small now (xr_feel.c) */
    uint8_t large, small;             /* in: what the game's rumble runs them at, before any strength */
    uint8_t rumble;                   /* out: the game's own rumble strength, percent */
    uint8_t connected;                /* out: 1 = the game has a gamepad here, even with the DualSense off (xr_buttons.c) */
} ps5xr_pad;
int ps5xr_host_pad(ps5xr_pad *p);     /* 1 = something is kept from the game */

/* Given out by xrGetInstanceProcAddr as "xrSetVulkanLoaderPS5XR": the Vulkan
 * entry point the app's VkInstance/VkDevice belong to (XR_KHR_vulkan_enable,
 * where the app creates them itself). */
#define PS5XR_SET_VULKAN_LOADER_NAME "xrSetVulkanLoaderPS5XR"
typedef XrResult(XRAPI_PTR *PFN_xrSetVulkanLoaderPS5XR)(XrInstance instance, PFN_vkGetInstanceProcAddr gipa);

/* Given out by xrGetInstanceProcAddr as "xrTextureLimitPS5XR": the largest side a new texture should have now, 0 for
 * any size (xr_instance.c). It only goes down while a game runs. For the side that sees the textures being made
 * (pc/wineopenxr/pe/texfit.h). */
#define PS5XR_TEXTURE_LIMIT_NAME "xrTextureLimitPS5XR"
typedef uint32_t(XRAPI_PTR *PFN_xrTextureLimitPS5XR)(void);

/* Given out by xrGetInstanceProcAddr as "xrAddressPS5XR": what the console maps at an address, as text (core/dmem_holders.h
 * dh_address_text), for the fault line pc/wineopenxr/pe/faultnote.h writes. kind: 0 read, 1 write, 8 run. Returns the
 * text's length. */
#define PS5XR_ADDRESS_NAME "xrAddressPS5XR"
typedef uint64_t(XRAPI_PTR *PFN_xrAddressPS5XR)(uint64_t addr, uint64_t kind, char *out, uint64_t cap);

#endif
