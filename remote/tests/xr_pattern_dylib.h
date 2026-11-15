/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * xr_pattern as xr_pattern_unload (remote/build_mac.sh): the runtime (PS5XR +
 * the backends, as wineopenxr.prx carries them) is its own image,
 * x86_64-unix/wineopenxr.so under WINE_PS5_NTDLL_DIR, which the game loads and
 * frees through prospero-win's pw_wine_dl rules (tests/pw_dl_sim.c), the way
 * Wine does when a game's OpenXR loader loads and frees wineopenxr.dll. Every
 * runtime call below goes through a pointer taken from that image.
 * Included by xr_pattern.c after its headers. */
#pragma once

void *pw_sim_dlopen(const char *path, int mode);
void *pw_sim_dlsym(void *handle, const char *name);
int pw_sim_dlclose(void *handle);

#define GV_RT_FUNCS(X)                                                                                               \
    X(xrAcquireSwapchainImage)                                                                                       \
    X(xrBeginFrame)                                                                                                  \
    X(xrBeginSession)                                                                                                \
    X(xrCreateInstance)                                                                                              \
    X(xrCreateReferenceSpace)                                                                                        \
    X(xrCreateSession)                                                                                               \
    X(xrCreateSwapchain)                                                                                             \
    X(xrDestroyInstance)                                                                                             \
    X(xrDestroySession)                                                                                              \
    X(xrEndFrame)                                                                                                    \
    X(xrEndSession)                                                                                                  \
    X(xrEnumerateSwapchainImages)                                                                                    \
    X(xrEnumerateViewConfigurationViews)                                                                             \
    X(xrGetInstanceProcAddr)                                                                                         \
    X(xrGetSystem)                                                                                                   \
    X(xrGetSystemProperties)                                                                                         \
    X(xrLocateViews)                                                                                                 \
    X(xrPollEvent)                                                                                                   \
    X(xrReleaseSwapchainImage)                                                                                       \
    X(xrWaitFrame)                                                                                                   \
    X(xrWaitSwapchainImage)                                                                                          \
    X(psvr2_get_controller)                                                                                          \
    X(psvr2_get_stats)                                                                                               \
    X(psvr2_haptic)                                                                                                  \
    X(psvr2_ready)                                                                                                   \
    X(psvr2_shutdown)                                                                                                \
    X(ps5xr_remote_audio)                                                                                            \
    X(ps5xr_set_host)                                                                                                \
    X(gv_avcap_sim_play)

#define GV_RT_DECLARE(f) static __typeof__(&f) p_##f;
GV_RT_FUNCS(GV_RT_DECLARE)

#define xrAcquireSwapchainImage p_xrAcquireSwapchainImage
#define xrBeginFrame p_xrBeginFrame
#define xrBeginSession p_xrBeginSession
#define xrCreateInstance p_xrCreateInstance
#define xrCreateReferenceSpace p_xrCreateReferenceSpace
#define xrCreateSession p_xrCreateSession
#define xrCreateSwapchain p_xrCreateSwapchain
#define xrDestroyInstance p_xrDestroyInstance
#define xrDestroySession p_xrDestroySession
#define xrEndFrame p_xrEndFrame
#define xrEndSession p_xrEndSession
#define xrEnumerateSwapchainImages p_xrEnumerateSwapchainImages
#define xrEnumerateViewConfigurationViews p_xrEnumerateViewConfigurationViews
#define xrGetInstanceProcAddr p_xrGetInstanceProcAddr
#define xrGetSystem p_xrGetSystem
#define xrGetSystemProperties p_xrGetSystemProperties
#define xrLocateViews p_xrLocateViews
#define xrPollEvent p_xrPollEvent
#define xrReleaseSwapchainImage p_xrReleaseSwapchainImage
#define xrWaitFrame p_xrWaitFrame
#define xrWaitSwapchainImage p_xrWaitSwapchainImage
#define psvr2_get_controller p_psvr2_get_controller
#define psvr2_get_stats p_psvr2_get_stats
#define psvr2_haptic p_psvr2_haptic
#define psvr2_ready p_psvr2_ready
#define psvr2_shutdown p_psvr2_shutdown
#define ps5xr_remote_audio p_ps5xr_remote_audio
#define ps5xr_set_host p_ps5xr_set_host
#define gv_avcap_sim_play p_gv_avcap_sim_play

static void *gv_rt;

/* Wine loading wineopenxr.dll's Unix library (a game's loader loading the runtime). */
static void gv_rt_load(void)
{
    const char *dir = getenv("WINE_PS5_NTDLL_DIR");
    char path[1024];
    snprintf(path, sizeof path, "%s/wineopenxr.so", dir ? dir : ".");
    gv_rt = pw_sim_dlopen(path, 2);
    if (!gv_rt) {
        printf("pattern: FAIL can't load the runtime %s\n", path);
        exit(1);
    }
#define GV_RT_RESOLVE(f)                                                                                             \
    if (!(p_##f = (__typeof__(p_##f))pw_sim_dlsym(gv_rt, #f))) {                                                     \
        printf("pattern: FAIL the runtime has no %s\n", #f);                                                         \
        exit(1);                                                                                                     \
    }
    GV_RT_FUNCS(GV_RT_RESOLVE)
#undef GV_RT_RESOLVE
}

/* Wine releasing it when the loader frees the DLL (release_builtin_module -> dlclose). */
static void gv_rt_free(void)
{
    pw_sim_dlclose(gv_rt);
    gv_rt = NULL;
}
