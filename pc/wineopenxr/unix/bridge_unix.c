/*
 * wineopenxr.prx: the Unix side of wineopenxr.dll on prospero-win.
 *
 * Wine loads it as the builtin's Unix library (lib/wine/x86_64-unix/
 * wineopenxr.prx, through pw_wine_dl) and dlsyms __wine_unix_call_funcs from
 * its PRXDESC1 descriptor. It hosts PS5XR, the OpenXR runtime for PS VR2,
 * linked in whole. PE and Unix code share one address space and the x86-64
 * OpenXR ABI, so the PE side passes its own structures straight through and
 * only the calling convention changes here.
 *
 * Vulkan: DXVK and vkd3d-proton hand the PE side winevulkan's client handles.
 * In Wine 11 a dispatchable client object is {loader_magic, unix_handle} and
 * the Unix object starts with the host handle, so unwrapping is two loads.
 * Non-dispatchable handles PS5XR makes (VkImage) are not wrapped by
 * winevulkan, so they go back to the PE side as they are.
 */
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <sys/resource.h>
#include <sys/sysctl.h>
#include <unistd.h>

#define XR_USE_GRAPHICS_API_VULKAN
#include <vulkan/vulkan.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#include "ps5xr_host.h"
#include "pw_wine_prx.h"
#include "bridge_abi.h"
#include "../../../remote/backend/gv_runtime_pin.h"

typedef int32_t NTSTATUS;
typedef NTSTATUS (*unixlib_entry_t)(void *args);

PFN_xrVoidFunction ps5xr_proc(const char *name);
XrTime xr_now(void);

int sceKernelGetModuleList(int32_t *handles, size_t num, size_t *actual);
int sceKernelGetModuleInfo(int32_t handle, void *info);

static void logf_(const char *format, ...)
{
    char line[512];
    int n = snprintf(line, sizeof line, "[wineopenxr] ");
    va_list args;
    va_start(args, format);
    vsnprintf(line + n, sizeof line - (size_t)n - 2, format, args);
    va_end(args);
    size_t len = strlen(line);
    line[len++] = '\n';
    line[len] = 0;
    fputs(line, stderr);
    fflush(stderr);
}

/* A module's PRXDESC1 export by module name prefix ("libvulkan"). */
static const void *module_export(const char *module, const char *name)
{
    int32_t handles[256];
    size_t count = 0;
    if (sceKernelGetModuleList(handles, 256, &count) != 0)
        return NULL;
    for (size_t i = 0; i < count; i++) {
        uint8_t info[PW_PRX_MODULE_INFO_BYTES];
        char mod_name[PW_PRX_MAX_NAME];
        PwPrxSegment segments[PW_PRX_MAX_SEGMENTS];
        uint32_t segment_count = 0;
        const PwPrxDescriptor *descriptor;
        memset(info, 0, sizeof info);
        *(uint64_t *)info = sizeof info;
        if (sceKernelGetModuleInfo(handles[i], info) != 0 ||
            pw_prx_parse_module_info(info, mod_name, segments, &segment_count) != PW_PRX_OK)
            continue;
        if (strncmp(mod_name, module, strlen(module)))
            continue;
        if (pw_prx_find_descriptor(segments, segment_count, &descriptor) != PW_PRX_OK)
            continue;
        const void *address = pw_prx_lookup(descriptor, name);
        if (address)
            return address;
    }
    return NULL;
}

static int host_set;
static int loads; /* PE side inits: 2 and up mean the game freed the runtime and loaded it again (it stayed
                   * loaded: gv_runtime_pin at the first init) */
int gv_runtime_pin(char *msg, size_t size);

/* Half-Life: Alyx keeps the archives it has read from open (458 files), and
 * Wine's in-process server holds a descriptor for each beside the client's.
 * Log how much of the title's descriptor limit is used, and raise the soft
 * limit to the hard one. */
static void raise_fd_limit(void)
{
    struct rlimit rl;
    if (getrlimit(RLIMIT_NOFILE, &rl) != 0) {
        logf_("fds: no limit reading");
        return;
    }
    const unsigned long cur = (unsigned long)rl.rlim_cur, max = (unsigned long)rl.rlim_max;
    int open = 0;
    for (int fd = 0; fd < (int)(cur < 65536 ? cur : 65536); fd++)
        if (fcntl(fd, F_GETFD) != -1)
            open++;
    /* a map's archives on top of the menu's descriptors run past the title's
     * default: ask for more than the hard limit first, then settle for it */
    static const rlim_t want[] = {16384, 8192, 4096, 2048};
    int rc = -1;
    for (unsigned i = 0; rc != 0 && i < sizeof(want) / sizeof(want[0]); i++) {
        if (want[i] <= rl.rlim_cur)
            break;
        struct rlimit up = {want[i], want[i]};
        rc = setrlimit(RLIMIT_NOFILE, &up);
    }
    if (rc != 0 && rl.rlim_cur < rl.rlim_max) {
        rl.rlim_cur = rl.rlim_max;
        rc = setrlimit(RLIMIT_NOFILE, &rl);
    }
    getrlimit(RLIMIT_NOFILE, &rl);
    int perproc = -1, total = -1;
    size_t len = sizeof(perproc);
    sysctlbyname("kern.maxfilesperproc", &perproc, &len, NULL, 0);
    len = sizeof(total);
    sysctlbyname("kern.maxfiles", &total, &len, NULL, 0);
    logf_("fds: %d open, limit %lu (hard %lu), now %lu (hard %lu), table %d, maxfilesperproc %d, maxfiles %d", open,
          cur, max, (unsigned long)rl.rlim_cur, (unsigned long)rl.rlim_max, getdtablesize(), perproc, total);
}

static NTSTATUS u_init(void *args)
{
    struct wxr_init *p = args;
    if (p->abi != WXR_ABI) {
        logf_("PE side ABI %u, Unix side %u", p->abi, WXR_ABI);
        p->ok = 0;
        return 0;
    }
    if (!host_set) {
        ps5xr_host_config cfg = {0};
        cfg.config_path = "/data/prospero-win/ps5xr.ini";
        cfg.host_owns_dualsense = 1; /* prospero-win's pad layer owns it */
        cfg.host_owns_tv = 1;        /* the game's window stays on the TV */
        cfg.shutdown_on_destroy = 1;
        /* the title's own presenter holds VideoOut until a Vulkan surface asks for it (patch
         * 0460); PS5XR's TV output (Stream to headset) asks first, as win32u does */
        cfg.release_display = (int (*)(void))(uintptr_t)module_export("ntdll", "pw_wine_release_display");
        logf_("init: title display release %s", cfg.release_display ? "found" : "not found (older prospero-win)");
        ps5xr_set_host(&cfg);
        raise_fd_limit();
        /* Kept loaded on every path, not only while Stream to headset runs: Unity games and
         * OpenComposite free the runtime after a probe instance (32 of 59 reports in round 222 show
         * the unload), and an unloaded image left PS5XR's own threads in unmapped code and its Hmd2
         * buffers allocated, which the next image then allocated again (research/10 4.1). */
        char msg[400];
        gv_runtime_pin(msg, sizeof msg);
        logf_("init: %s", msg);
        host_set = 1;
    }
    p->ok = 1;
    loads++;
    logf_("init: PS5XR hosted, ABI %u%s", WXR_ABI, loads > 1 ? " (the game loaded the runtime again)" : "");
    return 0;
}

static NTSTATUS u_get_proc(void *args)
{
    struct wxr_get_proc *p = args;
    p->fn = (uint64_t)(uintptr_t)ps5xr_proc(p->name);
    return 0;
}

typedef uint64_t (*fn8_t)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);

static NTSTATUS u_call(void *args)
{
    struct wxr_call *p = args;
    fn8_t fn = (fn8_t)(uintptr_t)p->fn;
    p->ret = fn(p->a[0], p->a[1], p->a[2], p->a[3], p->a[4], p->a[5], p->a[6], p->a[7]);
    return 0;
}

static NTSTATUS u_call_hf(void *args)
{
    struct wxr_call_hf *p = args;
    p->ret = ((uint64_t(*)(uint64_t, float))(uintptr_t)p->fn)(p->handle, p->f);
    return 0;
}

static NTSTATUS u_unwrap(void *args)
{
    struct wxr_unwrap *p = args;
    for (uint32_t i = 0; i < p->count && i < WXR_UNWRAP_MAX; i++) {
        uint64_t client = p->handle[i];
        uint64_t object = client ? *(const uint64_t *)(uintptr_t)(client + 8) : 0;
        p->native[i] = object ? *(const uint64_t *)(uintptr_t)object : 0;
    }
    return 0;
}

static NTSTATUS u_vk_loader(void *args)
{
    struct wxr_vk_loader *p = args;
    PFN_vkGetInstanceProcAddr gipa = (PFN_vkGetInstanceProcAddr)module_export("libvulkan", "vkGetInstanceProcAddr");
    PFN_xrSetVulkanLoaderPS5XR set = (PFN_xrSetVulkanLoaderPS5XR)ps5xr_proc(PS5XR_SET_VULKAN_LOADER_NAME);
    p->ok = 0;
    if (!gipa || !set) {
        logf_("vk_loader: libvulkan gipa %p, setter %p", (void *)gipa, (void *)set);
        return 0;
    }
    p->ok = set((XrInstance)(uintptr_t)p->instance, gipa) == XR_SUCCESS;
    logf_("vk_loader: RADV entry %p ok %d", (void *)gipa, p->ok);
    return 0;
}

static NTSTATUS u_now(void *args)
{
    struct wxr_now *p = args;
    p->time = xr_now();
    return 0;
}

static NTSTATUS u_log(void *args)
{
    struct wxr_log *p = args;
    logf_("%s", p->text);
    return 0;
}

static NTSTATUS u_shutdown(void *args)
{
    (void)args;
    ps5xr_host_shutdown();
    return 0;
}

const unixlib_entry_t __wine_unix_call_funcs[] = {
    u_init, u_get_proc, u_call, u_unwrap, u_vk_loader, u_now, u_log, u_shutdown, u_call_hf,
};
_Static_assert(sizeof(__wine_unix_call_funcs) / sizeof(__wine_unix_call_funcs[0]) == WXR_CALL_COUNT, "unix calls");

/* A 32-bit game's wineopenxr.dll (WoW64, build_pe32.sh) calls the same table with its own layout of the two
 * structures that hold a pointer; the others are all 64-bit integers. The OpenXR structures behind WXR_CALL's
 * arguments are already the x86-64 ones (its conversion, pe/xr32.gen.c), at 32-bit addresses. */
struct wxr_get_proc32 { uint32_t name, pad; uint64_t fn; };
struct wxr_log32 { uint32_t text; };
_Static_assert(sizeof(struct wxr_get_proc32) == 16 && sizeof(struct wxr_log32) == 4, "32-bit bridge layout");

static NTSTATUS u_get_proc32(void *args)
{
    struct wxr_get_proc32 *p = args;
    struct wxr_get_proc q = {(const char *)(uintptr_t)p->name, 0};
    u_get_proc(&q);
    p->fn = q.fn;
    return 0;
}

static NTSTATUS u_log32(void *args)
{
    struct wxr_log32 *p = args;
    logf_("%s", (const char *)(uintptr_t)p->text);
    return 0;
}

const unixlib_entry_t __wine_unix_call_wow64_funcs[] = {
    u_init, u_get_proc32, u_call, u_unwrap, u_vk_loader, u_now, u_log32, u_shutdown, u_call_hf,
};
_Static_assert(sizeof(__wine_unix_call_wow64_funcs) / sizeof(__wine_unix_call_wow64_funcs[0]) == WXR_CALL_COUNT,
               "wow64 unix calls");

/* Keeps this PRX loaded for the process (remote/backend/gv_runtime_pin.h). Pinned once, at the first
 * init (u_init); the remote backend's start asks again and gets the same answer. */
int gv_runtime_pin(char *msg, size_t size)
{
    static int result = -2;
    static char said[400];
    if (result == -2)
        result = gv_runtime_pin_with((gv_pin_dlopen_fn)(uintptr_t)module_export("ntdll", "dlopen"),
                                     (gv_pin_dlsym_fn)(uintptr_t)module_export("ntdll", "dlsym"),
                                     getenv("WINE_PS5_NTDLL_DIR"), __wine_unix_call_funcs, said, sizeof said);
    snprintf(msg, size, "%s", said);
    return result;
}

/* For the title: every exit path takes the headset down (VrTracker2 faults
 * if the process ends with it live). Found through ntdll's dlsym. */
/* The title's DualSense before the game gets it (the shell's patch 0012): PS5XR's menu in the headset takes it while
 * it is open (xr_menu.c). */
int wineopenxr_pad(ps5xr_pad *p);
int wineopenxr_pad(ps5xr_pad *p) { return ps5xr_host_pad(p); }

void wineopenxr_shutdown(void)
{
    ps5xr_host_shutdown();
}
