/*
 * PS5XR - the loader's entry points, the instance, the system, paths, events,
 * time and the function table.
 */
#include "xr_clock.h"
#include "xr_gpustart.h"
#include "xr_internal.h"
#include "xr_qssr.h"
#include "xr_frames.h"
#include "xr_set.h"
#include "ps5xr_host.h"
#include "dmem_holders.h" /* core/: what holds the direct memory, for the log */

#include <openxr/openxr_reflection.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int sceKernelUsleep(unsigned usec);

/* -- math -------------------------------------------------------------------- */
void xq_mul(const float a[4], const float b[4], float o[4])
{
    float r[4] = {
        a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1],
        a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
        a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3],
        a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2],
    };
    memcpy(o, r, sizeof r);
}

void xq_rot(const float q[4], const float v[3], float o[3])
{
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    const float tx = 2 * (y * v[2] - z * v[1]), ty = 2 * (z * v[0] - x * v[2]), tz = 2 * (x * v[1] - y * v[0]);
    float r[3] = {v[0] + w * tx + (y * tz - z * ty), v[1] + w * ty + (z * tx - x * tz),
                  v[2] + w * tz + (x * ty - y * tx)};
    memcpy(o, r, sizeof r);
}

void xq_norm(float q[4])
{
    float n = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (n < 1e-6f) {
        q[0] = q[1] = q[2] = 0;
        q[3] = 1;
        return;
    }
    for (int i = 0; i < 4; i++)
        q[i] /= n;
}

xpose xp_identity(void)
{
    xpose a = {{0, 0, 0, 1}, {0, 0, 0}};
    return a;
}

xpose xp_mul(xpose a, xpose b)
{
    xpose r;
    xq_mul(a.q, b.q, r.q);
    xq_norm(r.q);
    float t[3];
    xq_rot(a.q, b.p, t);
    for (int i = 0; i < 3; i++)
        r.p[i] = a.p[i] + t[i];
    return r;
}

xpose xp_inv(xpose a)
{
    xpose r;
    r.q[0] = -a.q[0];
    r.q[1] = -a.q[1];
    r.q[2] = -a.q[2];
    r.q[3] = a.q[3];
    float t[3];
    xq_rot(r.q, a.p, t);
    for (int i = 0; i < 3; i++)
        r.p[i] = -t[i];
    return r;
}

xpose xp_from_xr(const XrPosef *p)
{
    xpose r = {{p->orientation.x, p->orientation.y, p->orientation.z, p->orientation.w},
               {p->position.x, p->position.y, p->position.z}};
    xq_norm(r.q);
    return r;
}

void xp_to_xr(xpose a, XrPosef *out)
{
    out->orientation.x = a.q[0];
    out->orientation.y = a.q[1];
    out->orientation.z = a.q[2];
    out->orientation.w = a.q[3];
    out->position.x = a.p[0];
    out->position.y = a.p[1];
    out->position.z = a.p[2];
}

/* The yaw part of a pose: forward (-z) projected on the floor. */
xpose xp_yaw_only(xpose a)
{
    const float *q = a.q;
    const float fx = -2 * (q[0] * q[2] + q[1] * q[3]);
    const float fz = -(1 - 2 * (q[0] * q[0] + q[1] * q[1]));
    const float yaw = atan2f(-fx, -fz);
    xpose r = {{0, sinf(yaw * 0.5f), 0, cosf(yaw * 0.5f)}, {a.p[0], a.p[1], a.p[2]}};
    return r;
}

/* -- time -------------------------------------------------------------------- */
XrTime xr_now(void)
{
    return us_to_xr(psvr2_now_us());
}

/* CLOCK_MONOTONIC minus process time, measured once. */
static int64_t mono_offset_ns(void)
{
    static int64_t offset;
    static int done;
    if (!done) {
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        const int64_t mono = (int64_t)ts.tv_sec * 1000000000 + ts.tv_nsec;
        offset = mono - xr_now();
        done = 1;
    }
    return offset;
}

/* -- hosted mode --------------------------------------------------------------- */
PFN_vkGetInstanceProcAddr g_host_vk_gipa;
static ps5xr_host_config host;
static char host_config_path[256] = "/app0/ps5xr.ini";

void ps5xr_set_host(const ps5xr_host_config *cfg)
{
    host = *cfg;
    if (cfg->config_path)
        snprintf(host_config_path, sizeof host_config_path, "%s", cfg->config_path);
    host.config_path = host_config_path;
    psvr2_set_dualsense(!cfg->host_owns_dualsense);
    if (cfg->host_owns_tv)
        psvr2_set_mirror(0);
    /* defer_output = 1: the tracker and reprojection start with the session
     * (after the host's GPU driver); 0: with xrGetSystem, as a native title. */
    psvr2_set_defer_output(cfg_float("defer_output", 1.0f) != 0.0f);
    psvr2_set_clean_init_thread(cfg_float("init_thread", 1.0f) != 0.0f);
    XRLOG("host: config %s dualsense %s tv %s", host_config_path, cfg->host_owns_dualsense ? "host" : "ps5xr",
          cfg->host_owns_tv ? "host" : "mirror");
}

int host_release_display(void)
{
    static int done, status;
    if (done || !host.release_display)
        return status;
    status = host.release_display();
    done = !status;
    XRLOG("host: video output %s", status ? "kept by the host" : "handed to the Vulkan driver");
    return status;
}

void ps5xr_host_shutdown(void)
{
    frames_halt();
    psvr2_shutdown();
}

bool host_shutdown_on_destroy(void)
{
    return host.shutdown_on_destroy != 0;
}

static XrResult XRAPI_CALL x_SetVulkanLoaderPS5XR(XrInstance instance, PFN_vkGetInstanceProcAddr gipa)
{
    (void)instance;
    if (!gipa)
        return XR_ERROR_VALIDATION_FAILURE;
    g_host_vk_gipa = gipa;
    XRLOG("host: Vulkan entry point set");
    return XR_SUCCESS;
}

/* -- config ------------------------------------------------------------------ */
static struct { char key[48]; char val[80]; } cfg[64];
static int cfg_count = -1;

static void cfg_load(void)
{
    if (cfg_count >= 0)
        return;
    cfg_count = 0;
    FILE *f = fopen(host_config_path, "r");
    if (!f)
        return;
    char line[256];
    while (fgets(line, sizeof line, f) && cfg_count < 64) {
        char *e = strchr(line, '=');
        if (!e || line[0] == '#' || line[0] == ';')
            continue;
        *e = 0;
        char *k = line, *v = e + 1;
        while (*k == ' ' || *k == '\t') k++;
        for (char *p = k + strlen(k); p > k && (p[-1] == ' ' || p[-1] == '\t'); p--) p[-1] = 0;
        while (*v == ' ' || *v == '\t') v++;
        for (char *p = v + strlen(v); p > v && (p[-1] == '\n' || p[-1] == '\r' || p[-1] == ' '); p--) p[-1] = 0;
        snprintf(cfg[cfg_count].key, sizeof cfg[0].key, "%s", k);
        snprintf(cfg[cfg_count].val, sizeof cfg[0].val, "%s", v);
        cfg_count++;
    }
    fclose(f);
    XRLOG("config: %d settings from %s", cfg_count, host_config_path);
}

const char *cfg_str(const char *key, const char *def)
{
    /* PW_PS5XR_<KEY> in the environment wins over ps5xr.ini, which every
     * PS5XR title shares: a game's profile sets it ([debug] env), so one
     * title's refresh rate does not become another's. */
    char name[64] = "PW_PS5XR_";
    size_t n = strlen(name);
    for (const char *k = key; *k && n + 1 < sizeof name; k++)
        name[n++] = (char)(*k >= 'a' && *k <= 'z' ? *k - 32 : *k);
    name[n] = 0;
    const char *env = getenv(name);
    if (env && *env)
        return env;
    cfg_load();
    for (int i = 0; i < cfg_count; i++)
        if (!strcmp(cfg[i].key, key))
            return cfg[i].val;
    return def;
}

float cfg_float(const char *key, float def)
{
    const char *v = cfg_str(key, NULL);
    return v ? (float)atof(v) : def;
}

/* -- handles ----------------------------------------------------------------- */
static ps5xr_instance *g_instance;

ps5xr_instance *inst_get(XrInstance h)
{
    ps5xr_instance *i = (ps5xr_instance *)h;
    return (i && i == g_instance && i->magic == MAGIC_INSTANCE) ? i : NULL;
}

ps5xr_session *sess_get(XrSession h)
{
    ps5xr_session *s = (ps5xr_session *)h;
    return (s && g_instance && s == g_instance->session && s->magic == MAGIC_SESSION) ? s : NULL;
}

/* -- events ------------------------------------------------------------------ */
void inst_push_event(ps5xr_instance *inst, const void *event, size_t size)
{
    pthread_mutex_lock(&inst->lock);
    if (inst->event_count < MAX_EVENTS) {
        uint32_t slot = (inst->event_head + inst->event_count) % MAX_EVENTS;
        memset(&inst->events[slot], 0, sizeof inst->events[slot]);
        memcpy(&inst->events[slot], event, size < sizeof(XrEventDataBuffer) ? size : sizeof(XrEventDataBuffer));
        inst->event_count++;
    }
    pthread_mutex_unlock(&inst->lock);
}

static XrResult poll_event_body(XrInstance instance, XrEventDataBuffer *data)
{
    ps5xr_instance *inst = inst_get(instance);
    if (!inst)
        return XR_ERROR_HANDLE_INVALID;
    if (!data)
        return XR_ERROR_VALIDATION_FAILURE;
    /* An exit asked for outside the app (debug server, the shell) becomes
     * the session's STOPPING here, on the app's thread. */
    ps5xr_session *s = inst->session;
    if (s && psvr2_exit_requested() && !s->exit_requested) {
        s->exit_requested = true;
        if (s->running)
            sess_set_state(s, XR_SESSION_STATE_STOPPING);
        else if (s->state == XR_SESSION_STATE_IDLE || s->state == XR_SESSION_STATE_READY)
            sess_set_state(s, XR_SESSION_STATE_EXITING);
    }
    pthread_mutex_lock(&inst->lock);
    if (!inst->event_count) {
        pthread_mutex_unlock(&inst->lock);
        return XR_EVENT_UNAVAILABLE;
    }
    memcpy(data, &inst->events[inst->event_head], sizeof *data);
    inst->event_head = (inst->event_head + 1) % MAX_EVENTS;
    inst->event_count--;
    pthread_mutex_unlock(&inst->lock);
    return XR_SUCCESS;
}

static XrResult XRAPI_CALL x_PollEvent(XrInstance instance, XrEventDataBuffer *data)
{
    render_probe_call(PROBE_CALL_POLL, 0, 0);
    const XrResult rc = poll_event_body(instance, data);
    render_probe_call(PROBE_CALL_POLL, 1, rc);
    return rc;
}

/* -- paths ------------------------------------------------------------------- */
static bool path_valid(const char *s)
{
    if (!s || s[0] != '/' || strlen(s) >= XR_MAX_PATH_LENGTH)
        return false;
    for (const char *p = s; *p; p++) {
        const char c = *p;
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '/'))
            return false;
        if (c == '/' && p[1] == '/')
            return false;
    }
    size_t n = strlen(s);
    return n == 1 || s[n - 1] != '/';
}

XrPath path_get(ps5xr_instance *inst, const char *str)
{
    pthread_mutex_lock(&inst->lock);
    for (uint32_t i = 0; i < inst->path_count; i++)
        if (!strcmp(inst->paths[i], str)) {
            pthread_mutex_unlock(&inst->lock);
            return (XrPath)(i + 1);
        }
    XrPath p = 0;
    if (inst->path_count < MAX_PATHS) {
        inst->paths[inst->path_count] = strdup(str);
        p = (XrPath)(++inst->path_count);
    }
    pthread_mutex_unlock(&inst->lock);
    return p;
}

const char *path_str(ps5xr_instance *inst, XrPath path)
{
    if (!path || path > inst->path_count)
        return "";
    return inst->paths[path - 1];
}

static XrResult XRAPI_CALL x_StringToPath(XrInstance instance, const char *str, XrPath *path)
{
    ps5xr_instance *inst = inst_get(instance);
    if (!inst)
        return XR_ERROR_HANDLE_INVALID;
    if (!path_valid(str))
        return XR_ERROR_PATH_FORMAT_INVALID;
    *path = path_get(inst, str);
    return *path ? XR_SUCCESS : XR_ERROR_PATH_COUNT_EXCEEDED;
}

static XrResult XRAPI_CALL x_PathToString(XrInstance instance, XrPath path, uint32_t cap, uint32_t *count,
                                          char *buffer)
{
    ps5xr_instance *inst = inst_get(instance);
    if (!inst)
        return XR_ERROR_HANDLE_INVALID;
    if (!path || path > inst->path_count)
        return XR_ERROR_PATH_INVALID;
    const char *s = path_str(inst, path);
    uint32_t need = (uint32_t)strlen(s) + 1;
    *count = need;
    if (!cap)
        return XR_SUCCESS;
    if (cap < need)
        return XR_ERROR_SIZE_INSUFFICIENT;
    memcpy(buffer, s, need);
    return XR_SUCCESS;
}

/* -- strings ----------------------------------------------------------------- */
#define RESULT_CASE(name, value) case name: return #name;
static const char *result_name(XrResult r)
{
    switch (r) {
        XR_LIST_ENUM_XrResult(RESULT_CASE)
    default:
        return NULL;
    }
}

static XrResult XRAPI_CALL x_ResultToString(XrInstance instance, XrResult value, char buffer[XR_MAX_RESULT_STRING_SIZE])
{
    (void)instance;
    const char *n = result_name(value);
    if (n)
        snprintf(buffer, XR_MAX_RESULT_STRING_SIZE, "%s", n);
    else
        snprintf(buffer, XR_MAX_RESULT_STRING_SIZE, "XR_%s_%d", XR_SUCCEEDED(value) ? "UNKNOWN_SUCCESS" : "UNKNOWN_FAILURE", (int)value);
    return XR_SUCCESS;
}

#define STYPE_CASE(name, value) case name: return #name;
static const char *stype_name(XrStructureType t)
{
    switch (t) {
        XR_LIST_ENUM_XrStructureType(STYPE_CASE)
    default:
        return NULL;
    }
}

static XrResult XRAPI_CALL x_StructureTypeToString(XrInstance instance, XrStructureType value,
                                                   char buffer[XR_MAX_STRUCTURE_NAME_SIZE])
{
    (void)instance;
    const char *n = stype_name(value);
    snprintf(buffer, XR_MAX_STRUCTURE_NAME_SIZE, "%s", n ? n : "XR_UNKNOWN_STRUCTURE_TYPE");
    return XR_SUCCESS;
}

/* -- extensions ---------------------------------------------------------------- */
static const XrExtensionProperties kExtensions[] = {
    {XR_TYPE_EXTENSION_PROPERTIES, NULL, XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME, 2},
    {XR_TYPE_EXTENSION_PROPERTIES, NULL, XR_KHR_VULKAN_ENABLE_EXTENSION_NAME, 8},
    {XR_TYPE_EXTENSION_PROPERTIES, NULL, XR_KHR_CONVERT_TIMESPEC_TIME_EXTENSION_NAME, 1},
    {XR_TYPE_EXTENSION_PROPERTIES, NULL, XR_EXT_LOCAL_FLOOR_EXTENSION_NAME, 1},
    {XR_TYPE_EXTENSION_PROPERTIES, NULL, XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME, 1},
    {XR_TYPE_EXTENSION_PROPERTIES, NULL, XR_EXT_DEBUG_UTILS_EXTENSION_NAME, 5},
    /* .../input/palm_ext/pose: read as the grip pose (eval_source) */
    {XR_TYPE_EXTENSION_PROPERTIES, NULL, XR_EXT_PALM_POSE_EXTENSION_NAME, 3},
    /* PS VR2 eye tracker through Hmd2 (psvr2_gaze); the gaze pose action */
    {XR_TYPE_EXTENSION_PROPERTIES, NULL, XR_EXT_EYE_GAZE_INTERACTION_EXTENSION_NAME, 2},
    /* PS VR2 camera hand tracking (libSceVrHand through psvr2_hand) */
    {XR_TYPE_EXTENSION_PROPERTIES, NULL, XR_EXT_HAND_TRACKING_EXTENSION_NAME, 4},
    /* composed by the layer pass (xr_vulkan.c, shaders/layer.comp) */
    {XR_TYPE_EXTENSION_PROPERTIES, NULL, XR_KHR_COMPOSITION_LAYER_CYLINDER_EXTENSION_NAME,
     XR_KHR_composition_layer_cylinder_SPEC_VERSION},
    {XR_TYPE_EXTENSION_PROPERTIES, NULL, XR_KHR_COMPOSITION_LAYER_COLOR_SCALE_BIAS_EXTENSION_NAME,
     XR_KHR_composition_layer_color_scale_bias_SPEC_VERSION},
    /* frame times from GPU timestamps (xr_vulkan.c) */
    {XR_TYPE_EXTENSION_PROPERTIES, NULL, XR_META_PERFORMANCE_METRICS_EXTENSION_NAME,
     XR_META_performance_metrics_SPEC_VERSION},
    /* ours: action sets attach again on a running session (xr_input.c) */
    {XR_TYPE_EXTENSION_PROPERTIES, NULL, XR_PS5XR_REATTACH_ACTION_SETS_EXTENSION_NAME, 1},
    /* quad views (quads.h), last: on offer only when the player asked for them (extension_count). Varjo's names are the
     * ones games look for; OpenXR 1.1 has the same view configuration without an extension. */
    {XR_TYPE_EXTENSION_PROPERTIES, NULL, XR_VARJO_QUAD_VIEWS_EXTENSION_NAME, XR_VARJO_quad_views_SPEC_VERSION},
    {XR_TYPE_EXTENSION_PROPERTIES, NULL, XR_VARJO_FOVEATED_RENDERING_EXTENSION_NAME, XR_VARJO_foveated_rendering_SPEC_VERSION},
};
static uint32_t extension_count(void)
{
    const uint32_t n = sizeof kExtensions / sizeof *kExtensions;
    return set_early(VRSET_QUADS) != 0.0f ? n : n - 2;
}

static XrResult XRAPI_CALL x_EnumerateInstanceExtensionProperties(const char *layer, uint32_t cap,
                                                                  uint32_t *count, XrExtensionProperties *props)
{
    if (layer)
        return XR_ERROR_API_LAYER_NOT_PRESENT;
    const uint32_t n = extension_count();
    *count = n;
    if (!cap)
        return XR_SUCCESS;
    if (cap < n)
        return XR_ERROR_SIZE_INSUFFICIENT;
    for (uint32_t i = 0; i < n; i++) {
        void *next = props[i].next;
        props[i] = kExtensions[i];
        props[i].next = next;
    }
    return XR_SUCCESS;
}

static XrResult XRAPI_CALL x_EnumerateApiLayerProperties(uint32_t cap, uint32_t *count, XrApiLayerProperties *props)
{
    (void)cap;
    (void)props;
    *count = 0;
    return XR_SUCCESS;
}

/* -- instance ---------------------------------------------------------------- */
static XrResult XRAPI_CALL x_CreateInstance(const XrInstanceCreateInfo *info, XrInstance *out)
{
    if (!info || info->type != XR_TYPE_INSTANCE_CREATE_INFO || !out)
        return XR_ERROR_VALIDATION_FAILURE;
    if (XR_VERSION_MAJOR(info->applicationInfo.apiVersion) != 1)
        return XR_ERROR_API_VERSION_UNSUPPORTED;
    if (info->enabledApiLayerCount)
        return XR_ERROR_API_LAYER_NOT_PRESENT;
    if (g_instance)
        return XR_ERROR_LIMIT_REACHED;
    ps5xr_instance *inst = calloc(1, sizeof *inst);
    if (!inst)
        return XR_ERROR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < info->enabledExtensionCount; i++) {
        const char *e = info->enabledExtensionNames[i];
        bool known = false;
        for (size_t k = 0; k < extension_count(); k++)
            known |= !strcmp(e, kExtensions[k].extensionName);
        if (!known) {
            XRLOG("xrCreateInstance: extension %s not supported", e);
            free(inst);
            return XR_ERROR_EXTENSION_NOT_PRESENT;
        }
        if (!strcmp(e, XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME)) inst->ext.vulkan2 = true;
        if (!strcmp(e, XR_KHR_VULKAN_ENABLE_EXTENSION_NAME)) inst->ext.vulkan1 = true;
        if (!strcmp(e, XR_KHR_CONVERT_TIMESPEC_TIME_EXTENSION_NAME)) inst->ext.timespec = true;
        if (!strcmp(e, XR_EXT_LOCAL_FLOOR_EXTENSION_NAME)) inst->ext.local_floor = true;
        if (!strcmp(e, XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME)) inst->ext.refresh_rate = true;
        if (!strcmp(e, XR_EXT_DEBUG_UTILS_EXTENSION_NAME)) inst->ext.debug_utils = true;
        if (!strcmp(e, XR_EXT_EYE_GAZE_INTERACTION_EXTENSION_NAME)) inst->ext.eye_gaze = true;
        if (!strcmp(e, XR_EXT_HAND_TRACKING_EXTENSION_NAME)) inst->ext.hand_tracking = true;
        if (!strcmp(e, XR_PS5XR_REATTACH_ACTION_SETS_EXTENSION_NAME)) inst->ext.reattach_sets = true;
        if (!strcmp(e, XR_VARJO_QUAD_VIEWS_EXTENSION_NAME)) inst->ext.quad_views = true;
        if (!strcmp(e, XR_VARJO_FOVEATED_RENDERING_EXTENSION_NAME)) inst->ext.quad_gaze = true;
    }
    if (inst->ext.quad_views || XR_VERSION_MINOR(info->applicationInfo.apiVersion) >= 1) {
        inst->quads = (int)set_early(VRSET_QUADS);
        inst->quad_detail = (int)set_early(VRSET_QUADDETAIL);
        if (inst->quads)
            XRLOG("quad views: on offer (%s, detail %d)", inst->quads == QUADS_EYES ? "where the player looks" : "the middle",
                  inst->quad_detail);
    }
    /* view_width: how much of the headset's width the game draws, as Virtual Desktop's Horizontal FOV Tangent has it: both
     * sides' tangents and the picture's width by the same share, so straight ahead stays where it was in the picture and
     * a pixel as sharp. Some games put their crosshair and HUD by the size of the picture and not by the view: Borderlands
     * 2 VR's crosshair sits right of where the gun shoots (690, 699), on a Quest too, where its players line it up with that
     * setting at 88%, or 90% with a picture 130% the size. The player sets it per game. */
    const float width = cfg_float("view_width", 1.0f);
    inst->view_width = width >= 0.6f && width < 1.0f ? width : 1.0f;
    if (inst->view_width < 1.0f)
        XRLOG("view width: the game draws %.0f%% of the headset's width (view_width)", (double)(inst->view_width * 100.0f));
    /* Core in OpenXR 1.1: an app can use LOCAL_FLOOR without enabling the extension (Unity does) */
    if (XR_VERSION_MINOR(info->applicationInfo.apiVersion) >= 1)
        inst->ext.local_floor = true;
    XRLOG("xrCreateInstance: API %u.%u", (unsigned)XR_VERSION_MAJOR(info->applicationInfo.apiVersion),
          (unsigned)XR_VERSION_MINOR(info->applicationInfo.apiVersion));
    inst->magic = MAGIC_INSTANCE;
    snprintf(inst->app_name, sizeof inst->app_name, "%s", info->applicationInfo.applicationName);
    snprintf(inst->engine_name, sizeof inst->engine_name, "%s", info->applicationInfo.engineName);
    pthread_mutex_init(&inst->lock, NULL);
    g_instance = inst;
    *out = (XrInstance)inst;
    XRLOG("instance for \"%s\" (engine \"%s\"), %u extensions", inst->app_name, inst->engine_name,
          info->enabledExtensionCount);
    debug_start();
    return XR_SUCCESS;
}

static void render_probe_stop(void);

static XrResult XRAPI_CALL x_DestroyInstance(XrInstance instance)
{
    ps5xr_instance *inst = inst_get(instance);
    if (!inst)
        return XR_ERROR_HANDLE_INVALID;
    input_instance_gone(inst);
    for (uint32_t i = 0; i < inst->path_count; i++)
        free(inst->paths[i]);
    inst->magic = 0;
    g_instance = NULL;
    /* kept until the next one goes, so the next instance can't get this one's address: a handle to this one that's used
     * again (an Unreal game's plugin, after UEVR took its place) is refused, not mistaken for the new instance */
    static ps5xr_instance *last_gone;
    free(last_gone);
    last_gone = inst;
    render_probe_stop();
    debug_stop();
    gpustart_stop();
    clock_stop();
    set_stop();
#ifdef PS5XR_QSSR
    qssr_stop();
#endif
    XRLOG("instance destroyed");
    if (host.shutdown_on_destroy) {
        frames_halt();
        psvr2_shutdown();
    }
    return XR_SUCCESS;
}

/* The runtime's name as a game reads it. PC games are made against SteamVR's OpenXR runtime and some take no
 * other: VR Kanojo (389, 440, screenshot) asks the name and shows "OpenXR runtime must be set to SteamVR"
 * over a running session. A game asking for itself gets SteamVR's name; Ghost VR's own layers in between
 * (OpenComposite_<game>, UEVR_<game>) keep PS5XR's, which they were made with. ps5xr.ini runtime_name = ps5xr
 * gives every app PS5XR's. */
#define STEAMVR_RUNTIME_NAME "SteamVR/OpenXR"
static const char *runtime_name_for(const char *app)
{
    if (!strncmp(app, "OpenComposite_", 14) || !strncmp(app, "UEVR_", 5))
        return PS5XR_RUNTIME_NAME;
    return strcmp(cfg_str("runtime_name", "steamvr"), "ps5xr") ? STEAMVR_RUNTIME_NAME : PS5XR_RUNTIME_NAME;
}

/* The headset's name and maker go with the runtime's: SteamVR calls a system "SteamVR/OpenXR : <its driver>", made by
 * Valve ("SteamVR/OpenXR : lighthouse", 10462), so a game that reads the one name and then the other sees the same PC.
 * VR Kanojo (539, 636) still showed its message with the runtime's name right. PS VR2's driver is playstation_vr2; a
 * streamed headset comes to SteamVR through vrlink. `own` is the headset's own name, "" for PS VR2. */
#define VALVE 0x28de
static const char *system_name_for(const char *app, const char *own, uint32_t maker, uint32_t *vendor)
{
    const bool steam = !strcmp(runtime_name_for(app), STEAMVR_RUNTIME_NAME);
    *vendor = steam ? VALVE : maker ? maker : 0x054c; /* Sony */
    return !steam ? (own[0] ? own : "PlayStation VR2")
           : own[0] ? STEAMVR_RUNTIME_NAME " : vrlink" : STEAMVR_RUNTIME_NAME " : playstation_vr2";
}

static XrResult XRAPI_CALL x_GetInstanceProperties(XrInstance instance, XrInstanceProperties *props)
{
    ps5xr_instance *inst = inst_get(instance);
    if (!inst)
        return XR_ERROR_HANDLE_INVALID;
    const char *name = runtime_name_for(inst->app_name);
    props->runtimeVersion = PS5XR_RUNTIME_VERSION;
    snprintf(props->runtimeName, sizeof props->runtimeName, "%s", name);
    static int asked;
    if (asked++ < 2)
        XRLOG("instance: the app asked the runtime's name and version (\"%s\")", name);
    return XR_SUCCESS;
}

/* -- system ------------------------------------------------------------------ */
static XrResult XRAPI_CALL x_GetSystem(XrInstance instance, const XrSystemGetInfo *info, XrSystemId *id)
{
    if (!inst_get(instance))
        return XR_ERROR_HANDLE_INVALID;
    if (!info || info->type != XR_TYPE_SYSTEM_GET_INFO)
        return XR_ERROR_VALIDATION_FAILURE;
    if (info->formFactor != XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY)
        return XR_ERROR_FORM_FACTOR_UNSUPPORTED;
    if (psvr2_init() != 0)
        return XR_ERROR_FORM_FACTOR_UNAVAILABLE;
    /* selftest_frames = N: N solid-colour frames straight to Hmd2 first (tests). */
    static int tested;
    const int test_frames = (int)cfg_float("selftest_frames", 0.0f);
    if (test_frames > 0 && !tested) {
        tested = 1;
        psvr2_selftest("xrGetSystem", test_frames);
    }
    *id = PS5XR_SYSTEM_ID;
    return XR_SUCCESS;
}

static XrResult XRAPI_CALL x_GetSystemProperties(XrInstance instance, XrSystemId id, XrSystemProperties *props)
{
    if (!inst_get(instance))
        return XR_ERROR_HANDLE_INVALID;
    if (id != PS5XR_SYSTEM_ID)
        return XR_ERROR_SYSTEM_INVALID;
    psvr2_info hmd;
    psvr2_get_info(&hmd);
    props->systemId = id;
    snprintf(props->systemName, sizeof props->systemName, "%s",
             system_name_for(inst_get(instance)->app_name, hmd.system_name, hmd.vendor_id, &props->vendorId));
    props->graphicsProperties.maxSwapchainImageWidth = PS5XR_MAX_SWAPCHAIN_SIZE;
    props->graphicsProperties.maxSwapchainImageHeight = PS5XR_MAX_SWAPCHAIN_SIZE;
    props->graphicsProperties.maxLayerCount = MAX_LAYERS;
    props->trackingProperties.orientationTracking = XR_TRUE;
    props->trackingProperties.positionTracking = XR_TRUE;
    for (XrBaseOutStructure *n = (XrBaseOutStructure *)props->next; n; n = n->next) {
        switch (n->type) {
        case XR_TYPE_SYSTEM_EYE_GAZE_INTERACTION_PROPERTIES_EXT:
            /* PS VR2 has the eye tracker; report it when the app enabled the
             * extension (psvr2_gaze reads it through Hmd2). */
            ((XrSystemEyeGazeInteractionPropertiesEXT *)n)->supportsEyeGazeInteraction =
                inst_get(instance)->ext.eye_gaze ? XR_TRUE : XR_FALSE;
            break;
        case XR_TYPE_SYSTEM_HAND_TRACKING_PROPERTIES_EXT:
            /* The PS VR2 cameras track hands (libSceVrHand); report it when the
             * app enabled the extension and the library is present. */
            ((XrSystemHandTrackingPropertiesEXT *)n)->supportsHandTracking =
                (inst_get(instance)->ext.hand_tracking && psvr2_hands_supported()) ? XR_TRUE : XR_FALSE;
            break;
        case XR_TYPE_SYSTEM_FOVEATED_RENDERING_PROPERTIES_VARJO:
            ((XrSystemFoveatedRenderingPropertiesVARJO *)n)->supportsFoveatedRendering =
                inst_get(instance)->quads == QUADS_EYES ? XR_TRUE : XR_FALSE;
            break;
        default:
            break;
        }
    }
    return XR_SUCCESS;
}

/* How many views a configuration has here: 2, 4 for quad views when they are on offer, 0 = not supported. */
static uint32_t views_of(const ps5xr_instance *inst, XrViewConfigurationType vct)
{
    return vct == XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO ? 2
           : vct == XR_VIEW_CONFIGURATION_TYPE_PRIMARY_QUAD_VARJO && inst->quads ? 4
                                                                                 : 0;
}

static XrResult XRAPI_CALL x_EnumerateEnvironmentBlendModes(XrInstance instance, XrSystemId id,
                                                            XrViewConfigurationType vct, uint32_t cap,
                                                            uint32_t *count, XrEnvironmentBlendMode *modes)
{
    if (!inst_get(instance))
        return XR_ERROR_HANDLE_INVALID;
    if (id != PS5XR_SYSTEM_ID)
        return XR_ERROR_SYSTEM_INVALID;
    if (!views_of(inst_get(instance), vct))
        return XR_ERROR_VIEW_CONFIGURATION_TYPE_UNSUPPORTED;
    *count = 1;
    if (!cap)
        return XR_SUCCESS;
    modes[0] = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    return XR_SUCCESS;
}

static XrResult XRAPI_CALL x_EnumerateViewConfigurations(XrInstance instance, XrSystemId id, uint32_t cap,
                                                         uint32_t *count, XrViewConfigurationType *types)
{
    if (!inst_get(instance))
        return XR_ERROR_HANDLE_INVALID;
    if (id != PS5XR_SYSTEM_ID)
        return XR_ERROR_SYSTEM_INVALID;
    const uint32_t n = inst_get(instance)->quads ? 2 : 1;
    *count = n;
    if (!cap)
        return XR_SUCCESS;
    if (cap < n)
        return XR_ERROR_SIZE_INSUFFICIENT;
    types[0] = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_QUAD_VARJO; /* the one to prefer first */
    types[n - 1] = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    return XR_SUCCESS;
}

static XrResult XRAPI_CALL x_GetViewConfigurationProperties(XrInstance instance, XrSystemId id,
                                                            XrViewConfigurationType vct,
                                                            XrViewConfigurationProperties *props)
{
    if (!inst_get(instance))
        return XR_ERROR_HANDLE_INVALID;
    if (id != PS5XR_SYSTEM_ID)
        return XR_ERROR_SYSTEM_INVALID;
    if (!views_of(inst_get(instance), vct))
        return XR_ERROR_VIEW_CONFIGURATION_TYPE_UNSUPPORTED;
    props->viewConfigurationType = vct;
    props->fovMutable = XR_FALSE;
    return XR_SUCCESS;
}

/* The output eye Hmd2 is handed: the panel (2000x2040) scaled by ps5xr.ini output_scale,
 * rounded to 64 x 32 texels so the side-by-side output keeps a 256-byte pitch. 1.6 (the
 * most) by default: measured on the panel (research/06 section 7b), a stored picture denser
 * than the panel still reaches it sharper, as Hmd2's own bilinear step blurs less (9 c/deg:
 * 0.65 at 1.0, 0.77 at 1.3, 0.85 at 1.6), for about 1.6 ms of GPU and three 84 MB buffers;
 * vk_output_start steps down when the memory isn't there. (eye_scale, the old key, is in
 * every player's shared ps5xr.ini as 1.0, so it no longer sets this.) */
void eye_size_at(float scale, uint32_t *w, uint32_t *h)
{
    if (scale < 0.4f) scale = 0.4f;
    /* 4.1 = 8192 per eye: the side-by-side picture at 16384, the most a T# holds */
    if (scale > 4.1f) scale = 4.1f;
    *w = (uint32_t)(2000 * scale + 32) & ~63u;
    *h = (uint32_t)(2040 * scale + 16) & ~31u;
}

float output_scale(void)
{
    return cfg_float("output_scale", 1.7f);
}

void eye_size(uint32_t *w, uint32_t *h)
{
    eye_size_at(output_scale(), w, h);
}

/* -- output size per game ---------------------------------------------------------- */
/* Each game's output eye scale, learned over its launches (user 11-06: "start at 1.7x, step down
 * when the game can't hold its frame rate, and step up toward 2.5x when it has GPU to spare").
 * The output is made at the start of a session, so a launch uses what the last one decided; one
 * line per game in ps5xr-output.txt next to ps5xr.ini: "name<TAB>scale". ps5xr.ini output_scale
 * fixes it instead. The compositor's GPU time grows with the output's pixels (Earth: 0.7 ms at
 * 1.0x, 1.5 at 1.6x, 3 at 2.5x; research/06 7b), so it is taken as k x scale^2. */
#define OUTPUT_FIRST 1.7f
#define OUTPUT_LEAST 1.0f
#define OUTPUT_MOST 2.5f

static void output_path(char *out, size_t n)
{
    const char *slash = strrchr(host_config_path, '/');
    snprintf(out, n, "%.*s/ps5xr-output.txt", slash ? (int)(slash - host_config_path) : 1, slash ? host_config_path : ".");
}

/* One line per app in ps5xr-output.txt: "name<TAB>scale". Up to 1.4.17 a refresh could stand behind it: a game that
 * didn't hold 120 went to 90 Hz at its next start. Every game runs at 120 now (refresh_mode): it is read past. */
static float output_read(const char *app)
{
    char path[300], line[512];
    output_path(path, sizeof path);
    FILE *f = fopen(path, "r");
    if (!f)
        return 0.0f;
    float scale = 0.0f;
    const size_t len = strlen(app);
    while (fgets(line, sizeof line, f))
        if (!strncmp(line, app, len) && line[len] == '\t' && sscanf(line + len + 1, "%f", &scale) == 1)
            break;
    fclose(f);
    return scale;
}

static void output_write(const char *app, float scale)
{
    char path[300], line[512], *keep = NULL;
    size_t keep_len = 0;
    output_path(path, sizeof path);
    const size_t len = strlen(app);
    FILE *f = fopen(path, "r");
    if (f) {
        while (fgets(line, sizeof line, f)) {
            if (!strncmp(line, app, len) && line[len] == '\t')
                continue;
            const size_t n = strlen(line);
            char *grown = realloc(keep, keep_len + n + 1);
            if (!grown)
                break;
            keep = grown;
            memcpy(keep + keep_len, line, n + 1);
            keep_len += n;
        }
        fclose(f);
    }
    f = fopen(path, "w");
    if (f) {
        if (keep_len)
            fwrite(keep, 1, keep_len, f);
        fprintf(f, "%s\t%.2f\n", app, (double)scale);
        fclose(f);
    }
    free(keep);
}

float output_scale_for(const char *app)
{
    if (*cfg_str("output_scale", ""))
        return cfg_float("output_scale", OUTPUT_FIRST);
    const float s = output_read(app);
    return s >= OUTPUT_LEAST && s <= OUTPUT_MOST ? s : OUTPUT_FIRST;
}

/* From the means of a launch, or of a part of it (the first 10 s left out): the game's GPU time, ours, the time
 * from one frame to the next and the headset's refresh. A game shows a frame every n refreshes
 * (120, 60, 40 at 120 Hz); "could" is the smallest n its own GPU time fits in (95%). When it ran
 * slower than that and our output is what cost it its rate (The Lab at 1.7x, 11-06: 7.4 ms of its own
 * fit 120 Hz, with our 1.5 ms it ran at 60), the output steps down to the largest scale that keeps
 * both inside 95% of that step, 1.0x at least, unless 1.0x wouldn't bring that step back either.
 * Otherwise it steps up toward 2.5x, at most 25% a launch, while both fit in 80% of the step it
 * holds or could (a game paced to 60, or held up by its CPU), and trims back to that, though not
 * below the 1.7x every game starts at: one that holds its rate there gains nothing from a softer
 * picture. */
float output_next(float scale, double app_ms, double comp_ms, double frame_ms, double refresh_ms, int *holds,
                  int *could)
{
    const double k = comp_ms / ((double)scale * scale);
    int now = (int)lround(frame_ms / refresh_ms);
    now = now < 1 ? 1 : now;
    int best = 1;
    while (best < 4 && app_ms > 0.95 * best * refresh_ms)
        best++;
    double next = scale;
    const double faster = 0.95 * best * refresh_ms - app_ms;
    if (best < now && comp_ms > faster) {
        if (app_ms + k * OUTPUT_LEAST * OUTPUT_LEAST <= best * refresh_ms)
            next = fmin(scale, faster > 0.0 ? sqrt(faster / k) : OUTPUT_LEAST);
    } else {
        const double room = 0.8 * (best < now ? best : now) * refresh_ms - app_ms;
        const double least = scale < OUTPUT_FIRST ? scale : OUTPUT_FIRST;
        next = room > 0.0 ? sqrt(room / k) : least;
        if (next > scale * 1.25)
            next = scale * 1.25;
        if (next < least)
            next = least;
    }
    next = next < OUTPUT_LEAST ? OUTPUT_LEAST : next > OUTPUT_MOST ? OUTPUT_MOST : next;
    *holds = now;
    *could = best;
    return (float)(floor(next * 20.0 + 0.5) / 20.0);
}

/* `least`: the smallest any part of this launch asked for so far, 0 none (a menu at 120 fps doesn't undo what the
 * levels need). While the game runs (`playing`) the size doesn't grow past what every game starts at: larger ones are
 * for a launch that ended by itself and is known whole. Gives back the new least. */
float output_learn(const char *app, float scale, double app_ms, double comp_ms, double frame_ms, double refresh_ms,
                   float least, bool playing)
{
    if (*cfg_str("output_scale", "") || scale <= 0.0f || app_ms <= 0.0 || comp_ms <= 0.0 || frame_ms <= 0.0 ||
        refresh_ms <= 0.0)
        return least;
    int now, best;
    float next = output_next(scale, app_ms, comp_ms, frame_ms, refresh_ms, &now, &best);
    if (next < scale && (least <= 0.0f || next < least))
        least = next;
    if (least > 0.0f && next > least)
        next = least;
    const float most = scale > OUTPUT_FIRST ? scale : OUTPUT_FIRST;
    if (playing && next > most)
        next = most;
    const float was = output_read(app);
    if (fabsf(next - (was > 0.0f ? was : OUTPUT_FIRST)) < 0.01f)
        return least; /* what the next launch gets already */
    output_write(app, next);
    XRLOG("output size for \"%s\": %.2fx next launch (this one %.2fx: game GPU %.1f ms, ours %.1f ms, a frame every "
          "%.1f ms of %.1f ms refreshes; it holds 1 in %d, could hold 1 in %d)",
          app, (double)next, (double)scale, app_ms, comp_ms, frame_ms, refresh_ms, now, best);
    return least;
}

/* How the headset runs, from ps5xr.ini's or the tile's refresh (PW_PS5XR_REFRESH). Always its 120 Hz mode: a game that
 * can't fill every refresh is shown on each second one, 60 frames a second, and Hmd2 reprojects the rest, as Resident
 * Evil Village and Gran Turismo 7 do it (user, 12-28: every VR game at 120, reprojected). "120" lets a game go faster
 * than 60 where it can. Anything less, a Quest game's 72 and 90 too, is told 60 and paced on it. 90 Hz is for tests. */
int refresh_mode(const char *asked)
{
    const int hz = asked && *asked ? atoi(asked) : 120;
    if (hz == 90 && cfg_float("test_90hz", 0.0f) != 0.0f)
        return PSVR2_MODE_90;
    return hz == 120 && strcmp(asked ? asked : "", "120half") ? PSVR2_MODE_120 : PSVR2_MODE_120_HALF;
}

/* -- render size ---------------------------------------------------------------- */
/* How far the output picture is spread evenly over angle (warp.h): 0 = rectilinear, 1 = even;
 * above 1 the middle gets more than an even share (one-to-one up to 2.9). 1.3 by default: it
 * follows PS VR2's lens within 2% from the middle to 50 degrees out (research/06 7b). */
float warp_strength(void)
{
    const float k = cfg_float("warp", 1.3f);
    return k < 0.0f ? 0.0f : k > 2.0f ? 2.0f : k;
}

/* The size apps are told to render (recommendedImageRect) is the largest picture each game
 * still renders, found over its launches (research/06 7c: RE7 PC stops rendering past
 * 2360x2407, when its 12 GiB of direct memory runs out, and never says so). Sizes are a
 * fraction f of the target, ps5xr.ini render_target x 2000x2040 (1.7: 3400x3468, what the
 * panel shows straight ahead, 22 px/deg measured). A launch renders if it passes 300 frames;
 * a size fails if frames stop for 20 s with the headset worn at any point of a launch
 * (probe_watch), even after it rendered at the menu. The first
 * launch tries the target; after a failure each launch tries halfway (geometrically) between
 * the largest that rendered (2000x2040 at least) and the smallest that didn't, until they are
 * within 3%, then keeps the largest that rendered. A launch with no verdict (closed early,
 * headset off) is tried once more before it counts as a failure. One line per app in
 * ps5xr-probe.txt next to ps5xr.ini: "name<TAB>rendered<TAB>failed<TAB>tried<TAB>pending".
 * ps5xr.ini render_scale > 0 sets a fixed f instead (a game page's Picture size, or a shared settings mod's, as
 * PW_PS5XR_RENDER_SCALE), up to the size this game ran this console's memory out at: above that the learner picks, and
 * a fixed size's launch is watched for memory like a learned one. HL:A 744 (chapter 8): a settings mod set 0.72, the
 * record had the game run the memory out at 1440x1469, it rendered at 2448x2497, the memory ran out 80 s in with no
 * verdict written, and the game died 130 s later. render_cap > 0 is the largest size the learner picks, x 2000x2040
 * (RE Engine games, entry.js REFW_CAP): the first launch starts there, not at the target. */
typedef struct {
    float ok, fail, tried;
    int pending;
    int mem; /* a failure came with memory run out: sizes below 2000x2040 are tried too. 3: the console's direct memory;
              * 1: the graphics memory budget, or either (records up to 1.5.3), see probe_past_budget */
    float speed; /* the largest size that keeps the game's GPU work near 15 ms a frame (0: no cap) */
} probe_rec;

/* Direct memory counts as run out when its largest free block is smaller than what DXVK and vkd3d-proton take at a
 * time (their device memory chunks): the next allocation fails. Kayak 318/322/370, Titanic 324/372/373, HL:A 358,
 * RE2 359/382: `DxvkMemoryAllocator: Memory allocation failed` / `vkd3d_allocate_device_memory`, the size learner
 * already down to 2137x2180 and 2608x2660, and the console's direct memory 8.5-9.8 GB of 12 GB in use by the
 * second session. */
#define PROBE_MEM_LOW (256ull << 20)
/* The largest side of a new texture with `left` bytes of direct memory free, 0 for any (x_TextureLimitPS5XR) */
uint32_t texture_limit_at(uint64_t left, bool ran_out_before)
{
    const uint64_t mb = left == UINT64_MAX ? UINT64_MAX : (left >> 20) < (ran_out_before ? 2048u : 0u) ? 0 :
                        (left >> 20) - (ran_out_before ? 2048u : 0u);
    return mb >= 4096 ? 0 : mb >= 2560 ? 2048 : mb >= 1280 ? 1024 : 512;
}
/* The smallest size a game that runs out of memory steps down to: 0.72 of 2000x2040 (1440x1469) */
#define PROBE_MEM_FLOOR 0.72f
/* Sizes this close are one size: the record keeps 4 decimals, and 2000x2040 is 0.588235 live and 0.5882 read back. A game
 * that rendered at it once and ran the memory out at it later kept "rendered up to" it, and was given it for good. */
#define PROBE_SAME 1e-4f

static struct {
    pthread_mutex_t lock;
    char app[XR_MAX_APPLICATION_NAME_SIZE];
    float f;
    uint32_t w, h;
    bool decided, open; /* open: this launch's verdict is still to come */
    bool watch;         /* frames stopping now counts against this size (until the launch ends) */
    bool mem_watch;     /* memory running out now counts against this size: a learned one or a fixed one (HL:A 744) */
    bool fixed;         /* this launch's size is a fixed render_scale (the page's or a settings mod's) */
    uint64_t frames, frames_at, at_us;
    bool watching;
    bool told_off;      /* the headset-off stop below is logged once per stop */
    bool told_empty;    /* a stop with the app still ending frames (no picture) is logged once per stop */
    bool told_early;    /* the first 3 s of a stop are logged once per stop: players close a frozen game sooner than the
                         * 20 s verdict, and Moss VR 518 froze at its menu and was closed after ~10 s with nothing logged */
    bool stop;          /* probe_watch returns: the instance is going, and PS5XR may be unloaded */
    uint64_t mem_least; /* the smallest largest-free direct memory block seen this launch */
    int mem_low_s;      /* seconds in a row it has been under PROBE_MEM_LOW */
    int vk_low_s;       /* seconds in a row the game's Vulkan device-local heap was within PROBE_MEM_LOW of its budget */
    int vk_past_s;      /* and past it by more than that */
    bool budget_said, budget_open; /* a verdict from the budget alone stands; whether this launch's was still open then */
    probe_rec budget_was; /* the record before it, to take it back */
    uint64_t tell_at_us;  /* when the player is told about it, 0: nothing to tell */
    pthread_t thread;
} probe = {.lock = PTHREAD_MUTEX_INITIALIZER, .mem_least = UINT64_MAX};

static void probe_path(char *out, size_t n)
{
    const char *slash = strrchr(host_config_path, '/');
    snprintf(out, n, "%.*s/ps5xr-probe.txt", slash ? (int)(slash - host_config_path) : 1, slash ? host_config_path : ".");
}

static bool probe_read(const char *app, probe_rec *r)
{
    char path[300], line[512];
    probe_path(path, sizeof path);
    FILE *f = fopen(path, "r");
    if (!f)
        return false;
    bool found = false;
    const size_t len = strlen(app);
    while (!found && fgets(line, sizeof line, f))
        found = !strncmp(line, app, len) && line[len] == '\t' &&
                sscanf(line + len + 1, "%f\t%f\t%f\t%d\t%d\t%f", &r->ok, &r->fail, &r->tried, &r->pending, &r->mem,
                       &r->speed) >= 4;
    fclose(f);
    return found;
}

static void probe_write(const char *app, const probe_rec *r)
{
    char path[300], line[512], *keep = NULL;
    size_t keep_len = 0;
    probe_path(path, sizeof path);
    const size_t len = strlen(app);
    FILE *f = fopen(path, "r");
    if (f) {
        while (fgets(line, sizeof line, f)) {
            if (!strncmp(line, app, len) && line[len] == '\t')
                continue;
            const size_t n = strlen(line);
            char *grown = realloc(keep, keep_len + n + 1);
            if (!grown)
                break;
            keep = grown;
            memcpy(keep + keep_len, line, n + 1);
            keep_len += n;
        }
        fclose(f);
    }
    f = fopen(path, "w");
    if (f) {
        if (keep_len)
            fwrite(keep, 1, keep_len, f);
        fprintf(f, "%s\t%.4f\t%.4f\t%.4f\t%d\t%d\t%.4f\n", app, (double)r->ok, (double)r->fail, (double)r->tried,
                r->pending, r->mem, (double)r->speed);
        fclose(f);
    } else {
        XRLOG("render: can't write %s", path);
    }
    free(keep);
}

/* What size 1.0 stands for: PS VR2's 2000x2040 times render_target, or the size a streamed headset asks for (the
 * Quest 3 asks 2476x2594 through WiVRn). MADiSON 472 rendered at the Quest 3's size with nothing learning (the
 * learner and its memory watch only ran for PS VR2) and ran the console's direct memory out. */
static uint32_t asked_w, asked_h;
static bool asked_quads; /* a game that draws quad views: what it renders that way is learned apart too */

static void probe_size(float f, uint32_t *w, uint32_t *h)
{
    const float target = cfg_float("render_target", 1.7f);
    const float tw = asked_w && asked_h ? (float)asked_w : 2000.0f * target;
    const float th = asked_w && asked_h ? (float)asked_h : 2040.0f * target;
    *w = (uint32_t)(tw * f + 0.5f);
    *h = (uint32_t)(th * f + 0.5f);
    if (*w > PS5XR_MAX_SWAPCHAIN_SIZE)
        *w = PS5XR_MAX_SWAPCHAIN_SIZE;
    if (*h > PS5XR_MAX_SWAPCHAIN_SIZE)
        *h = PS5XR_MAX_SWAPCHAIN_SIZE;
}

void render_size(const char *app, uint32_t *w, uint32_t *h) { render_size_asked(app, 0, 0, w, h); }

/* render_cap as a fraction of what 1.0 stands for, 0 for no cap (none set, or the cap is above the target anyway).
 * RE7 can't render the target: it draws 40 fps at 2000x2040, 32 at 2360x2407, and has no memory for 2440x2489
 * (research/06 7c). The first launch still tried 3400x3468, ran the console's memory out, and the player was told to
 * start the game again (Discord 12-27); no RE Engine report ever rendered above 2441x2489 (RE2 368, RE3 367). */
static float probe_cap(void)
{
    const float cap = cfg_float("render_cap", 0.0f);
    const float tw = asked_w && asked_h ? (float)asked_w : 2000.0f * cfg_float("render_target", 1.7f);
    return cap > 0.0f && 2000.0f * cap < tw ? 2000.0f * cap / tw : 0.0f;
}

/* The game's record: its name, with "@stream" while a streamed headset asks its own size, "@quads" with quad views,
 * "@cap" under a render_cap: the sizes an RE Engine game failed at before it had one were learned from 3400x3468 down,
 * with every quality setting forced to its highest (pc/refw/ps5vr_settings.lua until 1.4.16), and say nothing now. */
static void probe_key(const char *game, char *key, size_t n)
{
    const bool stream = asked_w && asked_h, capped = probe_cap() > 0.0f;
    const size_t room = 1 + (stream ? 7 : 0) + (asked_quads ? 6 : 0) + (capped ? 4 : 0);
    snprintf(key, n, "%.*s%s%s%s", (int)(n > room ? n - room : 0), game, stream ? "@stream" : "",
             asked_quads ? "@quads" : "", capped ? "@cap" : "");
}

/* Decided once per launch (apps ask more than once). A streamed headset's asked size (ask_w x ask_h, 0 for PS VR2) is
 * the size the learner starts from, with a record of its own ("<app>@stream"): what a game renders on PS VR2 and what
 * it renders for a headset asking another size are learned apart. */
void render_size_asked(const char *game, uint32_t ask_w, uint32_t ask_h, uint32_t *w, uint32_t *h)
{
    char key[XR_MAX_APPLICATION_NAME_SIZE];
    pthread_mutex_lock(&probe.lock);
    asked_w = ask_w;
    asked_h = ask_h;
    probe_key(game, key, sizeof key);
    const char *app = key;
    if (probe.decided && !strcmp(probe.app, app)) {
        *w = probe.w;
        *h = probe.h;
        pthread_mutex_unlock(&probe.lock);
        return;
    }
    if (probe.decided && probe.open) { /* decided under another name first (ordinary views, then quads): not a launch of it */
        probe_rec o = {0.0f, 2.0f, 0.0f, 0, 0};
        if (probe_read(probe.app, &o) && o.pending > 0) {
            o.pending--;
            probe_write(probe.app, &o);
        }
    }
    const float target = cfg_float("render_target", 1.7f);
    const float base = target > 1.0f ? 1.0f / target : 1.0f; /* 2000x2040 */
    const float fixed = cfg_float("render_scale", 0.0f), cap = probe_cap();
    probe_rec r = {0.0f, 2.0f, 0.0f, 0, 0};
    const bool known = probe_read(app, &r);
    float f;
    const char *why;
    bool open = false;
    /* A fixed size at or above the one this game ran the console's memory out at runs it out again (HL:A 744: set
     * 2448x2497 by a settings mod, the record's 1440x1469): the learner's size instead */
    const bool over_mem = fixed > 0.0f && r.mem && r.fail <= 1.0f && fixed + 1e-4f >= r.fail;
    char why_fixed[160];
    if (fixed > 0.0f && !over_mem) {
        f = fixed;
        why = "render_scale";
    } else {
        if (r.pending >= 2) { /* two launches without a verdict: count it as a failure */
            if (r.tried < r.fail)
                r.fail = r.tried;
            r.pending = 0;
        }
        /* 2000x2040 at least, unless the console's memory ran out at a size near it */
        const float floor_f = r.mem ? base * PROBE_MEM_FLOOR : base;
        const float lo = r.ok > floor_f ? r.ok : floor_f, hi = r.fail;
        if (r.pending == 1) {
            f = r.tried;
            why = "no verdict last launch, again";
        } else if (hi > 1.0f) {
            f = 1.0f;
            why = r.ok >= 1.0f ? "renders at the target" : "trying the target";
        } else if (hi <= lo * 1.03f) {
            f = lo;
            why = "settled: the largest it renders";
        } else if (r.mem && r.ok > 0.0f) {
            /* After memory ran out, a size between is another crash minutes into play (Titanic 421: rendered at
             * 3182x3245, failed at 3400x3468, then ran out at 3289x3355 in between 73 s in): the largest that rendered */
            f = lo;
            why = "settled after running out of memory: the largest it renders";
        } else {
            f = sqrtf(lo * hi);
            why = "trying between what rendered and what didn't";
        }
        if (cap > 0.0f && f > cap) {
            f = cap;
            why = "render_cap";
        }
        /* A size the game renders but too slowly: the speed cap (render_learn_speed) */
        if (r.speed > 0.0f && f > r.speed) {
            f = r.speed;
            why = "capped for speed: its GPU work at the larger size took too long";
        }
        open = f > r.ok + 1e-4f;
        if (open) {
            r.tried = f;
            r.pending++;
            probe_write(app, &r);
        }
        if (over_mem) {
            uint32_t sw, sh, mw, mh;
            probe_size(fixed, &sw, &sh);
            probe_size(r.fail, &mw, &mh);
            snprintf(why_fixed, sizeof why_fixed, "render_scale %.4g is %ux%u, but this game ran the console's memory out "
                     "at %ux%u: %s", (double)fixed, sw, sh, mw, mh, why);
            why = why_fixed;
        }
    }
    probe_size(f, w, h);
    snprintf(probe.app, sizeof probe.app, "%s", app);
    probe.f = f;
    probe.w = *w;
    probe.h = *h;
    probe.decided = true;
    probe.open = open;
    probe.fixed = fixed > 0.0f && !over_mem;
    probe.watch = !probe.fixed;
    probe.mem_watch = true;
    probe.frames = probe.frames_at = 0;
    probe.at_us = 0;
    probe.mem_least = UINT64_MAX;
    probe.mem_low_s = 0;
    probe.vk_low_s = probe.vk_past_s = 0;
    probe.budget_said = false;
    probe.tell_at_us = 0;
    pthread_mutex_unlock(&probe.lock);
    uint32_t ew, eh, okw = 0, okh = 0, fw = 0, fh = 0;
    eye_size_at(output_scale_for(game), &ew, &eh);
    if (r.ok > 0.0f)
        probe_size(r.ok, &okw, &okh);
    if (r.fail <= 1.0f)
        probe_size(r.fail, &fw, &fh);
    XRLOG("render size for \"%s\": %ux%u per eye (%s; rendered up to %ux%u, failed at %ux%u%s; output %ux%u)", app, *w,
          *h, why, okw, okh, fw, fh, known ? "" : ", first launch", ew, eh);
}

/* xrAddressPS5XR: what the console maps at an address, for the fault line wineopenxr writes before a game's own handlers
 * see the fault (pc/wineopenxr/pe/faultnote.h; G-Rebels 712's read of 0x100fc1d902 that Unreal caught). `kind` as
 * Windows gives it: 0 read, 1 write, 8 running code there. The text's length, out always ends in a 0. No lock: it runs in
 * the faulting thread. */
static uint64_t XRAPI_CALL x_AddressPS5XR(uint64_t addr, uint64_t kind, char *out, uint64_t cap)
{
    if (!out || !cap)
        return 0;
    return dh_address_text(out, (size_t)cap, addr, (int)kind, dh_ps5_next_map, NULL);
}

/* xrMemoryLeftPS5XR: the console's largest free direct memory block, for wineopenxr's census of the game's own memory
 * (pc/wineopenxr/pe/memnote.h): HL:A 744's Wine held 5.4 GB that PS5XR's census could only call 'anon' */
static uint64_t XRAPI_CALL x_MemoryLeftPS5XR(void)
{
    return psvr2_direct_largest_free();
}

/* xrTextureLimitPS5XR: how large a new texture may be with the memory there is left. A PC game loads its textures for a
 * card with 8 GB of its own and a PC's memory beside it; here both come out of 12 GB, and Kayak 598, Arizona Sunshine
 * Remake 661, Gunman Contracts 572, MADiSON 581 and Blade and Sorcery 591 loaded until nothing was left and stopped.
 * The half-size picture of a texture is a quarter of its memory. A game whose memory ran out before starts earlier.
 * Never up again: a smaller texture can't fill a larger one later (a level's textures copied into bigger ones). */
static uint32_t XRAPI_CALL x_TextureLimitPS5XR(void)
{
    static pthread_mutex_t one = PTHREAD_MUTEX_INITIALIZER;
    static uint64_t at;
    static uint32_t limit;
    pthread_mutex_lock(&one);
    const uint64_t now = psvr2_now_us();
    if (!at || now - at >= 50000u) {
        at = now ? now : 1;
        const uint64_t left = psvr2_direct_largest_free();
        pthread_mutex_lock(&probe.lock);
        probe_rec r = {0.0f, 2.0f, 0.0f, 0, 0};
        static char asked[sizeof probe.app];
        static bool before;
        if (strcmp(asked, probe.app)) {
            snprintf(asked, sizeof asked, "%s", probe.app);
            before = probe_read(probe.app, &r) && r.mem;
        }
        pthread_mutex_unlock(&probe.lock);
        const uint32_t to = cfg_float("texture_limit", 1.0f) > 0.0f ? texture_limit_at(left, before) : 0;
        if (to && (!limit || to < limit)) {
            limit = to;
            XRLOG("memory: %llu MB left%s: new textures are %u a side at most from here", (unsigned long long)(left >> 20),
                  before ? " (it ran out before)" : "", limit);
        }
    }
    const uint32_t result = limit;
    pthread_mutex_unlock(&one);
    return result;
}

/* Each frame the app ends: 300 of them = this size renders. */
void render_probe_frame(uint64_t frames)
{
    pthread_mutex_lock(&probe.lock);
    probe.frames = frames;
    if (probe.open && frames >= 300) {
        probe.open = false;
        probe_rec r = {0.0f, 2.0f, 0.0f, 0, 0};
        probe_read(probe.app, &r);
        if (probe.f > r.ok)
            r.ok = probe.f;
        r.pending = 0;
        probe_write(probe.app, &r);
        XRLOG("render: \"%s\" renders at %ux%u", probe.app, probe.w, probe.h);
    }
    pthread_mutex_unlock(&probe.lock);
}

/* A launch's frame costs (x_DestroySession, as output_learn): a game whose own GPU work takes most of a frame that
 * runs below 54 fps renders smaller next time, sized so that work comes near 15 ms; one with room grows back, up to
 * the target. Never below 2000x2040 for speed alone (memory can go lower). Moss II 384 33.5 fps with 24.9 ms of GPU
 * work at 3400x3468, VR Kanojo 389 22 fps / 40 ms, Kayak 345 41 fps / 17.5 ms: the learner only asked whether a size
 * renders. A frame held to 3 refreshes by GPU work that only just misses 2 counts too: THRASHER 386 ran 40 fps with
 * 15.65 ms of its own and 1.62 ms of ours, 17.3 ms against 16.7 for 60 fps, and its 25 ms frames hid it from the 75%
 * rule; its work then aims to fit 2 refreshes with ours beside it. refresh_ms 0: not known, that rule is off. */
void render_learn_speed(const char *game, double app_gpu_ms, double comp_gpu_ms, double frame_ms, double refresh_ms)
{
    char key[XR_MAX_APPLICATION_NAME_SIZE];
    pthread_mutex_lock(&probe.lock);
    probe_key(game, key, sizeof key);
    const char *app = key;
    const bool ours = probe.decided && probe.watch && !strcmp(probe.app, app);
    const float f = probe.f;
    const uint32_t w = probe.w, h = probe.h;
    pthread_mutex_unlock(&probe.lock);
    if (!ours || app_gpu_ms <= 0.0 || frame_ms <= 0.0)
        return;
    const float target = cfg_float("render_target", 1.7f);
    const float base = target > 1.0f ? 1.0f / target : 1.0f;
    probe_rec r = {0.0f, 2.0f, 0.0f, 0, 0, 0.0f};
    probe_read(app, &r);
    const double two = 2.0 * refresh_ms; /* 60 fps at 120 Hz */
    const bool over_two = refresh_ms > 0.0 && app_gpu_ms + (comp_gpu_ms > 0.0 ? comp_gpu_ms : 0.0) > two;
    const bool slow = frame_ms > 18.5 && (app_gpu_ms > 0.75 * frame_ms || over_two);
    const bool room = r.speed > 0.0f && frame_ms < 13.0;
    if (!slow && !room)
        return;
    double aim = 15.0;
    if (refresh_ms > 0.0) {
        const double fit = 0.85 * two - (comp_gpu_ms > 0.0 ? comp_gpu_ms : 0.0);
        if (fit < aim)
            aim = fit > 4.0 ? fit : 4.0;
    }
    float cap = f * sqrtf((float)(aim / app_gpu_ms));
    if (cap < base)
        cap = base;
    if (room && cap < r.speed)
        return; /* room, but the formula wouldn't grow it */
    r.speed = cap >= 1.0f ? 0.0f : cap;
    probe_write(app, &r);
    uint32_t nw, nh;
    probe_size(cap >= 1.0f ? 1.0f : cap, &nw, &nh);
    XRLOG("render: \"%s\" ran at %.1f fps with %.1f ms of GPU work a frame (%.1f ours) at %ux%u: the next launch "
          "renders at %ux%u", app, 1000.0 / frame_ms, app_gpu_ms, comp_gpu_ms, w, h, nw, nh);
}

/* The system's notification (as the tile shell's): the player is told what to do after a size failed. */
typedef struct probe_notify { char reserved[45]; char message[3075]; } probe_notify_t;
int sceKernelSendNotificationRequest(int, probe_notify_t *, size_t, int);
static void probe_tell(const char *message)
{
    static probe_notify_t request;
    memset(&request, 0, sizeof request);
    snprintf(request.message, sizeof request.message, "%s", message);
    (void)sceKernelSendNotificationRequest(0, &request, sizeof request, 0);
}

/* What the app's frame loop last did. I Expect You To Die (240) and Virtual Virtual Reality (239) stopped
 * at frame 3 of the session OpenComposite made after "Restarting session for inputs", at every size the
 * learner tried, and the log couldn't say whether the app still called in or sat inside one of ours. */
static struct {
    volatile uint64_t calls, in_us, out_us;
    volatile int rc, inside;
} probe_calls[PROBE_CALL_N];

void render_probe_call(int which, int out, int rc)
{
    if (which < 0 || which >= PROBE_CALL_N)
        return;
    const uint64_t now = psvr2_now_us();
    if (!out) {
        probe_calls[which].calls++;
        probe_calls[which].in_us = now;
        probe_calls[which].inside = 1;
    } else {
        probe_calls[which].out_us = now;
        probe_calls[which].rc = rc;
        probe_calls[which].inside = 0;
    }
}

static void probe_calls_line(uint64_t now)
{
    static const char *const names[PROBE_CALL_N] = {"xrWaitFrame", "xrBeginFrame", "xrEndFrame", "xrPollEvent",
                                                     "xrAcquireSwapchainImage", "xrWaitSwapchainImage",
                                                     "xrReleaseSwapchainImage"};
    char line[1000];
    size_t n = 0;
    for (int k = 0; k < PROBE_CALL_N && n < sizeof line; k++) {
        const uint64_t in = probe_calls[k].in_us, out = probe_calls[k].out_us;
        n += (size_t)snprintf(line + n, sizeof line - n, "%s%s %llu calls, ", k ? "; " : "", names[k],
                              (unsigned long long)probe_calls[k].calls);
        if (n >= sizeof line)
            break;
        if (probe_calls[k].inside)
            n += (size_t)snprintf(line + n, sizeof line - n, "inside one for %.1f s", (double)(now - in) / 1e6);
        else if (out > now) /* returned on another thread after `now` was read */
            n += (size_t)snprintf(line + n, sizeof line - n, "last returned %d just now", probe_calls[k].rc);
        else if (out)
            n += (size_t)snprintf(line + n, sizeof line - n, "last returned %d %.1f s ago", probe_calls[k].rc,
                                  (double)(now - out) / 1e6);
        else
            n += (size_t)snprintf(line + n, sizeof line - n, "never");
    }
    XRLOG("render: where the app was when its frames stopped: %s; headset %s", line, psvr2_worn() ? "worn" : "off");
}

/* The app's frame loop still runs: xrEndFrame returned within the last 2 s (or just now, on another thread).
 * Half-Life: Alyx (424) loads a level behind an interstitial: 34 s of frames with no layers ("53 had none"),
 * xrWaitFrame/BeginFrame/EndFrame going on, only its swapchain calls stopped; that cost it a smaller size each time. */
bool probe_loop_alive(uint64_t now, uint64_t last_end_out)
{
    return last_end_out && (last_end_out > now || now - last_end_out < 2000000u);
}

/* What holds the process's direct memory (core/dmem_holders.h): two lines at the session's start, then each time the
 * largest free block falls another step, falls under 256 MB, or the learner below finds memory run out. G-Rebels 693:
 * the block went 2358 MB to 0 in 22 s while Unreal's movie player started three movies, Wine's own direct memory
 * steady at 2.7 GB, and nothing said which allocations took it. probe_watch's thread only; `reset` and `forced` are
 * set under probe.lock. */
static struct {
    dh_trigger trig;
    dh_census census[2];
    dh_holders holders[2];
    unsigned cur;
    bool have, reset, forced;
    uint64_t at_us;
} dmem_watch = {.reset = true};

/* The walks find nothing where no backend answers them (the WiVRn Mac builds link no psvr2.c): psvr2.c on the console
 * and the tests' psvr2_null.c define them for real, and their definitions win. */
__attribute__((weak)) int dh_ps5_next_block(void *ctx, int64_t at, dh_block *out)
{
    (void)ctx, (void)at, (void)out;
    return -1;
}
__attribute__((weak)) int dh_ps5_next_map(void *ctx, uint64_t at, dh_map *out)
{
    (void)ctx, (void)at, (void)out;
    return -1;
}

static void dmem_census_line(int why, uint64_t largest, uint64_t now)
{
    dh_census *c = &dmem_watch.census[dmem_watch.cur];
    dh_holders *h = &dmem_watch.holders[dmem_watch.cur];
    const dh_census *was = dmem_watch.have ? &dmem_watch.census[dmem_watch.cur ^ 1u] : NULL;
    const dh_holders *hwas = dmem_watch.have ? &dmem_watch.holders[dmem_watch.cur ^ 1u] : NULL;
    dh_census_walk(c, (uint64_t)INT64_MAX, dh_ps5_next_block, NULL);
    dh_holders_walk(h, dh_ps5_next_map, NULL);
    dh_change top[DH_TOP];
    const unsigned n = dh_census_diff(was, c, top, DH_TOP);
    char changes[560], heaps[200], free_text[32], since[48];
    dh_changes_text(changes, sizeof changes, top, n);
    vk_heaps_text(heaps, sizeof heaps);
    if (largest == UINT64_MAX)
        snprintf(free_text, sizeof free_text, "unknown");
    else
        snprintf(free_text, sizeof free_text, "%llu MB", (unsigned long long)(largest >> 20));
    if (was)
        snprintf(since, sizeof since, "since the last line (%.1f s)", (double)(now - dmem_watch.at_us) / 1e6);
    else
        snprintf(since, sizeof since, "the most");
    XRLOG("memory: %s: direct %llu MB allocated in %u blocks, largest free %s, mapped here %llu MB, allocated but "
          "not mapped here %llu MB; graphics heaps %s; %s: %s",
          dh_why(why), (unsigned long long)(c->allocated >> 20), c->blocks, free_text,
          (unsigned long long)(h->mapped >> 20),
          (unsigned long long)((c->allocated > h->mapped ? c->allocated - h->mapped : 0) >> 20), heaps, since,
          n ? changes : "nothing");
    char holders[900];
    dh_holders_text(holders, sizeof holders, hwas, h, 8);
    XRLOG("memory holders (mapped direct memory by name, protection and type): %s%s", h->n ? holders : "none",
          h->other ? " and more" : "");
    dmem_watch.cur ^= 1u;
    dmem_watch.have = true;
    dmem_watch.at_us = now;
}

#define PROBE_RAN_OUT "This game ran out of console memory. Close it and start it again: Ghost VR gives it a smaller " \
                      "picture size and smaller textures next time."
/* A game that is past its graphics memory budget and runs on isn't stopped by it: Fallout 4 VR holds 9.5 GB of an 8 GB
 * budget with 6.6 GB of direct memory free, where Ghostrunner 461 failed at 8243 of 8192 MB. Fallout's way there counted
 * as run out at every size, down to 1605x1637. So a verdict that came from the budget alone is taken back, and a record
 * that puts the game below 2000x2040, not known to be from direct memory (mem 1), goes back to 2000x2040 once the game
 * has run 10 s like that with 3 GB free. Called with probe.lock held, once a second. */
static void probe_past_budget(uint64_t largest, uint64_t used, uint64_t budget)
{
    if (probe.budget_said) {
        probe.budget_said = false;
        probe.tell_at_us = 0;
        probe_write(probe.app, &probe.budget_was);
        probe.watch = !probe.fixed;
        probe.open = probe.budget_open;
        probe.mem_watch = true;
        XRLOG("render: \"%s\" runs on past its graphics memory budget (%llu of %llu MB): %ux%u isn't too large after all",
              probe.app, (unsigned long long)(used >> 20), (unsigned long long)(budget >> 20), probe.w, probe.h);
    }
    if (!probe.vk_past_s || probe.vk_past_s % 10 || largest == UINT64_MAX || largest < (3ull << 30))
        return;
    const float target = cfg_float("render_target", 1.7f), base = target > 1.0f ? 1.0f / target : 1.0f;
    probe_rec r = {0.0f, 2.0f, 0.0f, 0, 0};
    if (!probe_read(probe.app, &r) || r.mem != 1 || r.fail > base + PROBE_SAME)
        return;
    r.ok = base;
    r.fail = base * 1.02f; /* settled there */
    r.pending = r.mem = 0;
    probe_write(probe.app, &r);
    probe.open = false;
    uint32_t w, h;
    probe_size(base, &w, &h);
    XRLOG("render: \"%s\" has %llu of %llu MB of graphics memory in use and %llu MB free beside it: it never ran out, the "
          "next launch renders at %ux%u again", probe.app, (unsigned long long)(used >> 20),
          (unsigned long long)(budget >> 20), (unsigned long long)(largest >> 20), w, h);
}

/* Frames that stop for 20 s with the headset worn at any point of the launch, or none in the first 60 s
 * of the session, while the app has stopped ending frames: this size failed
 * (the game hangs; the player closes it, and the next launch tries smaller). */
static void *probe_watch(void *arg)
{
    (void)arg;
    for (int tick = 0;; tick++) {
        sceKernelUsleep(100000);
        pthread_mutex_lock(&probe.lock);
        if (probe.stop) {
            pthread_mutex_unlock(&probe.lock);
            return NULL;
        }
        if (tick % 10) {
            pthread_mutex_unlock(&probe.lock);
            continue;
        }
        const uint64_t now = psvr2_now_us();
        const uint64_t largest = psvr2_direct_largest_free();
        if (largest < probe.mem_least)
            probe.mem_least = largest;
        probe.mem_low_s = largest < PROBE_MEM_LOW ? probe.mem_low_s + 1 : 0;
        /* the game's own Vulkan budget too: DXVK fails there first (Ghostrunner 461). Near it, that is: well past it, it
         * wasn't the game's limit */
        uint64_t vk_used = 0, vk_budget = 0;
        const bool vk_known = vk_device_local_budget(&vk_used, &vk_budget);
        const bool vk_past = vk_known && vk_used >= vk_budget + PROBE_MEM_LOW;
        probe.vk_low_s = vk_known && !vk_past && vk_used + PROBE_MEM_LOW > vk_budget ? probe.vk_low_s + 1 : 0;
        probe.vk_past_s = vk_past ? probe.vk_past_s + 1 : 0;
        if (vk_past)
            probe_past_budget(largest, vk_used, vk_budget);
        if (probe.tell_at_us && now >= probe.tell_at_us) {
            probe.tell_at_us = 0;
            probe_tell(PROBE_RAN_OUT);
        }
        /* two seconds in a row: a dip while a level loads that frees itself again doesn't cost the size. Worn or
         * not: memory runs out the same with the headset down, and the sensor can read "off" for a whole launch that
         * was played (HL:A 499: worn 0 from open to exit, recentred, 50 fps, under 256 MB for 25 s, then DXVK's
         * allocations failed and the game was gone with nothing learned). */
        if (probe.mem_watch && (probe.mem_low_s >= 2 || probe.vk_low_s >= 2)) {
            /* The console's direct memory ran out while the game renders at this size: count it against the
             * size whether or not frames stop (Titanic 372/373 went on drawing a black picture). A fixed size too:
             * the next launch keeps under it (HL:A 744 ran 130 s on 217 MB, then died, with nothing recorded) */
            const bool was_fixed = probe.fixed, direct = probe.mem_low_s >= 2;
            probe_rec r = {0.0f, 2.0f, 0.0f, 0, 0};
            probe_read(probe.app, &r);
            if (!direct) {
                probe.budget_was = r;
                probe.budget_said = true;
                probe.budget_open = probe.open;
            }
            probe.watch = probe.open = probe.mem_watch = false;
            if (probe.f < r.fail)
                r.fail = probe.f;
            if (r.ok >= r.fail - PROBE_SAME)
                r.ok = 0.0f;
            r.pending = 0;
            r.mem |= direct ? 3 : 1;
            probe_write(probe.app, &r);
            dmem_watch.forced = true;
            XRLOG("render: \"%s\" ran %s out at %ux%u%s (largest free block %llu MB; graphics heap %llu of %llu MB; "
                  "frame %lu): the next launch tries smaller",
                  probe.app, direct ? "the console's direct memory" : "its graphics memory budget", probe.w,
                  probe.h, was_fixed ? ", the size set for it" : "", (unsigned long long)(largest >> 20),
                  (unsigned long long)(vk_used >> 20), (unsigned long long)(vk_budget >> 20), (unsigned long)probe.frames);
            if (!direct) /* the game may still go past it */
                probe.tell_at_us = now + 10000000u;
            else
                probe_tell(was_fixed ? "This game ran out of console memory at the picture size set for it. Close it and start "
                                       "it again: Ghost VR gives it a smaller picture size and smaller textures next time."
                                     : PROBE_RAN_OUT);
        } else if (probe.watch && probe.frames != probe.frames_at) {
            probe.frames_at = probe.frames;
            probe.at_us = now;
            probe.told_off = false;
            probe.told_empty = false;
            probe.told_early = false;
        } else if (probe.watch && probe.at_us && probe.frames && !probe.told_early && now - probe.at_us >= 3000000u &&
                   now - probe.at_us < 20000000u) {
            /* frames stopped 3 s ago: where the app's frame loop was, before the player closes it */
            probe.told_early = true;
            XRLOG("render: \"%s\" has handed no frame for %.0f s at %ux%u (frame %lu, headset %s)", probe.app,
                  (double)(now - probe.at_us) / 1e6, probe.w, probe.h, (unsigned long)probe.frames, psvr2_worn() ? "on" : "off");
            probe_calls_line(now);
        } else if (probe.watch && probe.at_us && now - probe.at_us >= (probe.frames ? 20000000u : 60000000u) &&
                   probe_loop_alive(now, probe_calls[2].out_us)) {
            /* no picture, but the app goes on ending frames: a loading screen, not a size it can't render */
            if (!probe.told_empty) {
                probe.told_empty = true;
                XRLOG("render: \"%s\" showed no picture for %.0f s at %ux%u while it kept ending frames (frame %lu): a "
                      "loading screen, not counted against this size", probe.app, (double)(now - probe.at_us) / 1e6,
                      probe.w, probe.h, (unsigned long)probe.frames);
                probe_calls_line(now);
            }
        } else if (probe.watch && probe.at_us && now - probe.at_us >= (probe.frames ? 20000000u : 60000000u) &&
                   !psvr2_worn() && !probe.told_off) {
            /* The same stop with the headset off counts against nothing (the player may just have put it
             * down), but where the app was still goes in the log: RE2 343 and RE3 344 handed one frame, then
             * nothing for 25 and 70 s, with "worn 0" all along, and the log never said where they stopped. */
            probe.told_off = true;
            XRLOG("render: \"%s\" stopped rendering at %ux%u (frame %lu, headset off: not counted against this size)",
                  probe.app, probe.w, probe.h, (unsigned long)probe.frames);
            probe_calls_line(now);
        } else if (probe.watch && probe.at_us && now - probe.at_us >= (probe.frames ? 20000000u : 60000000u) &&
                   psvr2_worn()) {
            /* At any point of the launch: a size that rendered at the menu can still run out of
             * memory later, when a level streams its textures in. */
            probe.watch = probe.open = probe.mem_watch = false;
            probe_rec r = {0.0f, 2.0f, 0.0f, 0, 0};
            probe_read(probe.app, &r);
            if (probe.f < r.fail)
                r.fail = probe.f;
            if (r.ok >= r.fail - PROBE_SAME)
                r.ok = 0.0f;
            r.pending = 0;
            /* memory that ran out before the frames stopped lets the next sizes go below 2000x2040 */
            const bool mem = probe.mem_least < PROBE_MEM_LOW;
            r.mem |= mem ? 3 : 0;
            probe_write(probe.app, &r);
            XRLOG("render: \"%s\" stopped rendering at %ux%u (frame %lu, headset worn): the next launch tries smaller",
                  probe.app, probe.w, probe.h, (unsigned long)probe.frames);
            if (probe.mem_least != UINT64_MAX)
                XRLOG("render: direct memory's largest free block this launch went down to %llu MB%s",
                      (unsigned long long)(probe.mem_least >> 20), mem ? " (ran out)" : "");
            probe_calls_line(now);
            /* RE2's first launch at the full size ran out of graphics memory and showed black (11-08): the
             * player otherwise waits on a black headset with no word of what to do. Only what was seen,
             * though: frames stopping is all PS5XR knows (I Expect You To Die's tester took the old
             * "ran out of graphics memory" for the cause, report 240, where nothing ran out). */
            probe_tell("This game stopped sending pictures to the headset. Close it and start it again: Ghost VR "
                       "tries a smaller picture size for it next time.");
        }
        const bool reset = dmem_watch.reset, forced = dmem_watch.forced;
        dmem_watch.reset = dmem_watch.forced = false;
        pthread_mutex_unlock(&probe.lock);
        /* outside the lock: the walks take a few milliseconds, and the frame loop takes the lock every frame */
        if (reset) {
            memset(&dmem_watch.trig, 0, sizeof dmem_watch.trig);
            dmem_watch.have = false;
        }
        const int why = dh_due(&dmem_watch.trig, largest, forced);
        if (why != DH_NO)
            dmem_census_line(why, largest, now);
    }
    return NULL;
}

void render_probe_start(void)
{
    pthread_mutex_lock(&probe.lock);
    const bool start = !probe.watching;
    probe.watching = true;
    /* the clock starts with the session: a game that runs out of memory before its first frame
     * shows none at all (RE7 at 2440x2489, 11-04) */
    probe.frames_at = probe.frames;
    probe.at_us = psvr2_now_us();
    probe.stop = false;
    dmem_watch.reset = true; /* each session starts with a census of its own */
    if (start && pthread_create(&probe.thread, NULL, probe_watch, NULL) != 0)
        probe.watching = false;
    pthread_mutex_unlock(&probe.lock);
}

/* With the instance: OpenComposite destroys its first instance and Wine unloads PS5XR before the
 * game's own one (The Lab, 11-06): a watcher still running woke in unmapped code, and Wine's
 * signal handler died on that thread (SIGSEGV, fault address 0x84, in ntdll). */
static void render_probe_stop(void)
{
    pthread_mutex_lock(&probe.lock);
    const bool running = probe.watching;
    probe.stop = true;
    probe.watching = false;
    pthread_mutex_unlock(&probe.lock);
    if (running)
        pthread_join(probe.thread, NULL);
}

static XrResult XRAPI_CALL x_EnumerateViewConfigurationViews(XrInstance instance, XrSystemId id,
                                                             XrViewConfigurationType vct, uint32_t cap,
                                                             uint32_t *count, XrViewConfigurationView *views)
{
    if (!inst_get(instance))
        return XR_ERROR_HANDLE_INVALID;
    if (id != PS5XR_SYSTEM_ID)
        return XR_ERROR_SYSTEM_INVALID;
    const ps5xr_instance *inst = inst_get(instance);
    const uint32_t n = views_of(inst, vct);
    if (!n)
        return XR_ERROR_VIEW_CONFIGURATION_TYPE_UNSUPPORTED;
    *count = n;
    if (!cap)
        return XR_SUCCESS;
    if (cap < n)
        return XR_ERROR_SIZE_INSUFFICIENT;
    uint32_t w, h;
    psvr2_info hmd;
    psvr2_get_info(&hmd);
    if (n == 4)
        asked_quads = true;
    render_size_asked(inst->app_name, hmd.render_w, hmd.render_h, &w, &h);
    const quads_plan plan = quads_for(inst->quads, inst->quad_detail);
    for (uint32_t i = 0; i < n; i++) {
        const float share = n == 2 ? 1.0f : i < 2 ? plan.wide : plan.part;
        uint32_t vw = n == 2 ? view_px(inst, w) : quads_px(w, share), vh = n == 2 ? h : quads_px(h, share);
        if (n == 2 || i >= 2) /* fewer pixels for a picture that QSSR finishes */
            qsr_size(&vw, &vh);
        views[i].recommendedImageRectWidth = vw;
        views[i].recommendedImageRectHeight = vh;
        views[i].maxImageRectWidth = PS5XR_MAX_SWAPCHAIN_SIZE;
        views[i].maxImageRectHeight = PS5XR_MAX_SWAPCHAIN_SIZE;
        views[i].recommendedSwapchainSampleCount = 1;
        views[i].maxSwapchainSampleCount = 1; /* the compositor blits, and multisampled images cannot be blitted */
    }
    return XR_SUCCESS;
}

/* -- time conversion --------------------------------------------------------- */
static XrResult XRAPI_CALL x_ConvertTimespecTimeToTimeKHR(XrInstance instance, const struct timespec *ts, XrTime *t)
{
    if (!inst_get(instance))
        return XR_ERROR_HANDLE_INVALID;
    *t = (XrTime)ts->tv_sec * 1000000000 + ts->tv_nsec - mono_offset_ns();
    return XR_SUCCESS;
}

static XrResult XRAPI_CALL x_ConvertTimeToTimespecTimeKHR(XrInstance instance, XrTime t, struct timespec *ts)
{
    if (!inst_get(instance))
        return XR_ERROR_HANDLE_INVALID;
    const int64_t mono = t + mono_offset_ns();
    ts->tv_sec = mono / 1000000000;
    ts->tv_nsec = mono % 1000000000;
    return XR_SUCCESS;
}

/* -- debug utils (messages go to the log) ------------------------------------- */
static XrResult XRAPI_CALL x_CreateDebugUtilsMessengerEXT(XrInstance instance,
                                                          const XrDebugUtilsMessengerCreateInfoEXT *info,
                                                          XrDebugUtilsMessengerEXT *out)
{
    ps5xr_instance *inst = inst_get(instance);
    if (!inst)
        return XR_ERROR_HANDLE_INVALID;
    inst->messenger.cb = info->userCallback;
    inst->messenger.user = info->userData;
    inst->messenger.sev = info->messageSeverities;
    static uint32_t token = MAGIC_MESSENGER;
    *out = (XrDebugUtilsMessengerEXT)&token;
    return XR_SUCCESS;
}

static XrResult XRAPI_CALL x_DestroyDebugUtilsMessengerEXT(XrDebugUtilsMessengerEXT m)
{
    (void)m;
    if (g_instance)
        g_instance->messenger.cb = NULL;
    return XR_SUCCESS;
}

static XrResult XRAPI_CALL x_SetDebugUtilsObjectNameEXT(XrInstance instance, const XrDebugUtilsObjectNameInfoEXT *info)
{
    (void)info;
    return inst_get(instance) ? XR_SUCCESS : XR_ERROR_HANDLE_INVALID;
}

static XrResult XRAPI_CALL x_SubmitDebugUtilsMessageEXT(XrInstance instance, XrDebugUtilsMessageSeverityFlagsEXT sev,
                                                        XrDebugUtilsMessageTypeFlagsEXT types,
                                                        const XrDebugUtilsMessengerCallbackDataEXT *data)
{
    (void)sev;
    (void)types;
    if (!inst_get(instance))
        return XR_ERROR_HANDLE_INVALID;
    XRLOG("app message: %s", data && data->message ? data->message : "");
    return XR_SUCCESS;
}

static XrResult XRAPI_CALL x_DebugLabelNoop(XrSession session, const XrDebugUtilsLabelEXT *label)
{
    (void)label;
    return sess_get(session) ? XR_SUCCESS : XR_ERROR_HANDLE_INVALID;
}

static XrResult XRAPI_CALL x_DebugLabelEnd(XrSession session)
{
    return sess_get(session) ? XR_SUCCESS : XR_ERROR_HANDLE_INVALID;
}

/* -- the function table ------------------------------------------------------ */
/* Defined in the other files. */
#define EXTERN_FN(name) extern PFN_##name ps5xr_##name;
#define XR_SESSION_FNS(X)                                                                   \
    X(xrCreateSession) X(xrDestroySession) X(xrBeginSession) X(xrEndSession)                \
    X(xrRequestExitSession) X(xrWaitFrame) X(xrBeginFrame) X(xrEndFrame) X(xrLocateViews)   \
    X(xrEnumerateReferenceSpaces) X(xrCreateReferenceSpace) X(xrGetReferenceSpaceBoundsRect) \
    X(xrCreateActionSpace) X(xrLocateSpace) X(xrLocateSpaces) X(xrDestroySpace)             \
    X(xrEnumerateSwapchainFormats) X(xrCreateSwapchain) X(xrDestroySwapchain)               \
    X(xrEnumerateSwapchainImages) X(xrAcquireSwapchainImage) X(xrWaitSwapchainImage)        \
    X(xrReleaseSwapchainImage) X(xrCreateActionSet) X(xrDestroyActionSet) X(xrCreateAction) \
    X(xrDestroyAction) X(xrSuggestInteractionProfileBindings) X(xrAttachSessionActionSets)  \
    X(xrGetCurrentInteractionProfile) X(xrGetActionStateBoolean) X(xrGetActionStateFloat)   \
    X(xrGetActionStateVector2f) X(xrGetActionStatePose) X(xrSyncActions)                    \
    X(xrEnumerateBoundSourcesForAction) X(xrGetInputSourceLocalizedName)                    \
    X(xrApplyHapticFeedback) X(xrStopHapticFeedback)                                        \
    X(xrGetVulkanGraphicsRequirements2KHR) X(xrCreateVulkanInstanceKHR)                     \
    X(xrCreateVulkanDeviceKHR) X(xrGetVulkanGraphicsDevice2KHR)                             \
    X(xrGetVulkanInstanceExtensionsKHR) X(xrGetVulkanDeviceExtensionsKHR)                   \
    X(xrGetVulkanGraphicsDeviceKHR) X(xrGetVulkanGraphicsRequirementsKHR)                   \
    X(xrEnumerateDisplayRefreshRatesFB) X(xrGetDisplayRefreshRateFB)                        \
    X(xrRequestDisplayRefreshRateFB)                                                        \
    X(xrEnumeratePerformanceMetricsCounterPathsMETA) X(xrSetPerformanceMetricsStateMETA)    \
    X(xrGetPerformanceMetricsStateMETA) X(xrQueryPerformanceMetricsCounterMETA)                 \
    X(xrCreateHandTrackerEXT) X(xrDestroyHandTrackerEXT) X(xrLocateHandJointsEXT)
XR_SESSION_FNS(EXTERN_FN)

static XrResult XRAPI_CALL x_GetInstanceProcAddr(XrInstance instance, const char *name, PFN_xrVoidFunction *fn);

typedef struct { const char *name; PFN_xrVoidFunction fn; } fn_entry;
#define LOCAL_ENTRY(name, impl) {#name, (PFN_xrVoidFunction)impl},
#define SESSION_ENTRY(name) {#name, NULL},

static fn_entry kFns[] = {
    LOCAL_ENTRY(xrGetInstanceProcAddr, x_GetInstanceProcAddr)
    LOCAL_ENTRY(xrEnumerateApiLayerProperties, x_EnumerateApiLayerProperties)
    LOCAL_ENTRY(xrEnumerateInstanceExtensionProperties, x_EnumerateInstanceExtensionProperties)
    LOCAL_ENTRY(xrCreateInstance, x_CreateInstance)
    LOCAL_ENTRY(xrDestroyInstance, x_DestroyInstance)
    LOCAL_ENTRY(xrGetInstanceProperties, x_GetInstanceProperties)
    LOCAL_ENTRY(xrPollEvent, x_PollEvent)
    LOCAL_ENTRY(xrResultToString, x_ResultToString)
    LOCAL_ENTRY(xrStructureTypeToString, x_StructureTypeToString)
    LOCAL_ENTRY(xrGetSystem, x_GetSystem)
    LOCAL_ENTRY(xrGetSystemProperties, x_GetSystemProperties)
    LOCAL_ENTRY(xrEnumerateEnvironmentBlendModes, x_EnumerateEnvironmentBlendModes)
    LOCAL_ENTRY(xrEnumerateViewConfigurations, x_EnumerateViewConfigurations)
    LOCAL_ENTRY(xrGetViewConfigurationProperties, x_GetViewConfigurationProperties)
    LOCAL_ENTRY(xrEnumerateViewConfigurationViews, x_EnumerateViewConfigurationViews)
    LOCAL_ENTRY(xrStringToPath, x_StringToPath)
    LOCAL_ENTRY(xrPathToString, x_PathToString)
    LOCAL_ENTRY(xrConvertTimespecTimeToTimeKHR, x_ConvertTimespecTimeToTimeKHR)
    LOCAL_ENTRY(xrConvertTimeToTimespecTimeKHR, x_ConvertTimeToTimespecTimeKHR)
    LOCAL_ENTRY(xrCreateDebugUtilsMessengerEXT, x_CreateDebugUtilsMessengerEXT)
    LOCAL_ENTRY(xrDestroyDebugUtilsMessengerEXT, x_DestroyDebugUtilsMessengerEXT)
    LOCAL_ENTRY(xrSetDebugUtilsObjectNameEXT, x_SetDebugUtilsObjectNameEXT)
    LOCAL_ENTRY(xrSubmitDebugUtilsMessageEXT, x_SubmitDebugUtilsMessageEXT)
    LOCAL_ENTRY(xrSessionBeginDebugUtilsLabelRegionEXT, x_DebugLabelNoop)
    LOCAL_ENTRY(xrSessionInsertDebugUtilsLabelEXT, x_DebugLabelNoop)
    LOCAL_ENTRY(xrSessionEndDebugUtilsLabelRegionEXT, x_DebugLabelEnd)
    LOCAL_ENTRY(xrSetVulkanLoaderPS5XR, x_SetVulkanLoaderPS5XR)
    LOCAL_ENTRY(xrTextureLimitPS5XR, x_TextureLimitPS5XR)
    LOCAL_ENTRY(xrAddressPS5XR, x_AddressPS5XR)
    LOCAL_ENTRY(xrMemoryLeftPS5XR, x_MemoryLeftPS5XR)
    LOCAL_ENTRY(gvrUpscale, sess_upscale)
#ifdef PS5XR_QSSR
    LOCAL_ENTRY(gvrQssr, sess_qssr)
#endif
    LOCAL_ENTRY(gvrWindow, menu_window_io)
    XR_SESSION_FNS(SESSION_ENTRY)
};

#define FILL_SESSION(fname)                                                  \
    for (size_t i = 0; i < sizeof kFns / sizeof *kFns; i++)                 \
        if (!strcmp(kFns[i].name, #fname))                                  \
            kFns[i].fn = (PFN_xrVoidFunction)ps5xr_##fname;

static XrResult XRAPI_CALL x_GetInstanceProcAddr(XrInstance instance, const char *name, PFN_xrVoidFunction *fn)
{
    static int filled;
    if (!filled) {
        XR_SESSION_FNS(FILL_SESSION)
        filled = 1;
    }
    if (!name || !fn)
        return XR_ERROR_VALIDATION_FAILURE;
    *fn = NULL;
    /* Before an instance exists only the global functions are given out. */
    if (!instance) {
        if (strcmp(name, "xrEnumerateInstanceExtensionProperties") && strcmp(name, "xrEnumerateApiLayerProperties") &&
            strcmp(name, "xrCreateInstance") && strcmp(name, "xrGetInstanceProcAddr"))
            return XR_ERROR_HANDLE_INVALID;
    } else if (!inst_get(instance)) {
        return XR_ERROR_HANDLE_INVALID;
    }
    for (size_t i = 0; i < sizeof kFns / sizeof *kFns; i++)
        if (!strcmp(kFns[i].name, name)) {
            *fn = kFns[i].fn;
            return *fn ? XR_SUCCESS : XR_ERROR_FUNCTION_UNSUPPORTED;
        }
    return XR_ERROR_FUNCTION_UNSUPPORTED;
}

/* -- the loader's exports ------------------------------------------------------ */
XRAPI_ATTR XrResult XRAPI_CALL xrGetInstanceProcAddr(XrInstance instance, const char *name, PFN_xrVoidFunction *fn)
{
    return x_GetInstanceProcAddr(instance, name, fn);
}

XRAPI_ATTR XrResult XRAPI_CALL xrEnumerateApiLayerProperties(uint32_t cap, uint32_t *count, XrApiLayerProperties *props)
{
    return x_EnumerateApiLayerProperties(cap, count, props);
}

XRAPI_ATTR XrResult XRAPI_CALL xrEnumerateInstanceExtensionProperties(const char *layer, uint32_t cap, uint32_t *count,
                                                                      XrExtensionProperties *props)
{
    return x_EnumerateInstanceExtensionProperties(layer, cap, count, props);
}

XRAPI_ATTR XrResult XRAPI_CALL xrCreateInstance(const XrInstanceCreateInfo *info, XrInstance *instance)
{
    return x_CreateInstance(info, instance);
}

/* The function table without an instance check, for the exported trampolines
 * (xr_exports.c). */
PFN_xrVoidFunction ps5xr_proc(const char *name)
{
    PFN_xrVoidFunction fn = NULL;
    x_GetInstanceProcAddr((XrInstance)g_instance, name, &fn);
    if (!fn) {
        for (size_t i = 0; i < sizeof kFns / sizeof *kFns; i++)
            if (!strcmp(kFns[i].name, name))
                fn = kFns[i].fn;
    }
    return fn;
}
