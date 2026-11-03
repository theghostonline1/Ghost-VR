/*
 * PS5XR - the loader's entry points, the instance, the system, paths, events,
 * time and the function table.
 */
#include "xr_internal.h"
#include "ps5xr_host.h"

#include <openxr/openxr_reflection.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

void ps5xr_host_shutdown(void)
{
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

static XrResult XRAPI_CALL x_PollEvent(XrInstance instance, XrEventDataBuffer *data)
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
    /* composed by the layer pass (xr_vulkan.c, shaders/layer.comp) */
    {XR_TYPE_EXTENSION_PROPERTIES, NULL, XR_KHR_COMPOSITION_LAYER_CYLINDER_EXTENSION_NAME,
     XR_KHR_composition_layer_cylinder_SPEC_VERSION},
    {XR_TYPE_EXTENSION_PROPERTIES, NULL, XR_KHR_COMPOSITION_LAYER_COLOR_SCALE_BIAS_EXTENSION_NAME,
     XR_KHR_composition_layer_color_scale_bias_SPEC_VERSION},
    /* frame times from GPU timestamps (xr_vulkan.c) */
    {XR_TYPE_EXTENSION_PROPERTIES, NULL, XR_META_PERFORMANCE_METRICS_EXTENSION_NAME,
     XR_META_performance_metrics_SPEC_VERSION},
};

static XrResult XRAPI_CALL x_EnumerateInstanceExtensionProperties(const char *layer, uint32_t cap,
                                                                  uint32_t *count, XrExtensionProperties *props)
{
    if (layer)
        return XR_ERROR_API_LAYER_NOT_PRESENT;
    const uint32_t n = sizeof kExtensions / sizeof *kExtensions;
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
        for (size_t k = 0; k < sizeof kExtensions / sizeof *kExtensions; k++)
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
    }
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

static XrResult XRAPI_CALL x_DestroyInstance(XrInstance instance)
{
    ps5xr_instance *inst = inst_get(instance);
    if (!inst)
        return XR_ERROR_HANDLE_INVALID;
    for (uint32_t i = 0; i < inst->path_count; i++)
        free(inst->paths[i]);
    inst->magic = 0;
    g_instance = NULL;
    free(inst);
    XRLOG("instance destroyed");
    if (host.shutdown_on_destroy)
        psvr2_shutdown();
    return XR_SUCCESS;
}

static XrResult XRAPI_CALL x_GetInstanceProperties(XrInstance instance, XrInstanceProperties *props)
{
    if (!inst_get(instance))
        return XR_ERROR_HANDLE_INVALID;
    props->runtimeVersion = PS5XR_RUNTIME_VERSION;
    snprintf(props->runtimeName, sizeof props->runtimeName, "%s", PS5XR_RUNTIME_NAME);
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
    props->systemId = id;
    props->vendorId = 0x054c; /* Sony */
    snprintf(props->systemName, sizeof props->systemName, "PlayStation VR2");
    props->graphicsProperties.maxSwapchainImageWidth = PS5XR_MAX_SWAPCHAIN_SIZE;
    props->graphicsProperties.maxSwapchainImageHeight = PS5XR_MAX_SWAPCHAIN_SIZE;
    props->graphicsProperties.maxLayerCount = MAX_LAYERS;
    props->trackingProperties.orientationTracking = XR_TRUE;
    props->trackingProperties.positionTracking = XR_TRUE;
    for (XrBaseOutStructure *n = (XrBaseOutStructure *)props->next; n; n = n->next) {
        switch (n->type) {
        case XR_TYPE_SYSTEM_EYE_GAZE_INTERACTION_PROPERTIES_EXT:
            ((XrSystemEyeGazeInteractionPropertiesEXT *)n)->supportsEyeGazeInteraction = XR_FALSE;
            break;
        case XR_TYPE_SYSTEM_HAND_TRACKING_PROPERTIES_EXT:
            ((XrSystemHandTrackingPropertiesEXT *)n)->supportsHandTracking = XR_FALSE;
            break;
        default:
            break;
        }
    }
    return XR_SUCCESS;
}

static XrResult XRAPI_CALL x_EnumerateEnvironmentBlendModes(XrInstance instance, XrSystemId id,
                                                            XrViewConfigurationType vct, uint32_t cap,
                                                            uint32_t *count, XrEnvironmentBlendMode *modes)
{
    if (!inst_get(instance))
        return XR_ERROR_HANDLE_INVALID;
    if (id != PS5XR_SYSTEM_ID)
        return XR_ERROR_SYSTEM_INVALID;
    if (vct != XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO)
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
    *count = 1;
    if (!cap)
        return XR_SUCCESS;
    types[0] = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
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
    if (vct != XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO)
        return XR_ERROR_VIEW_CONFIGURATION_TYPE_UNSUPPORTED;
    props->viewConfigurationType = vct;
    props->fovMutable = XR_FALSE;
    return XR_SUCCESS;
}

/* The eye size apps are told to render: the panel (2000x2040) scaled by
 * eye_scale (1.0 by default: Call of the Mountain submits 2000x2040), rounded to
 * 64 x 32 texels so the side-by-side output keeps a 256-byte pitch. An app may
 * render larger (up to PS5XR_MAX_SWAPCHAIN_SIZE, so HL:A's fidelity levels above
 * 3); the compositor scales its image down to this size. */
void eye_size(uint32_t *w, uint32_t *h)
{
    float scale = cfg_float("eye_scale", 1.0f);
    if (scale < 0.4f) scale = 0.4f;
    if (scale > 1.6f) scale = 1.6f;
    uint32_t ew = (uint32_t)(2000 * scale + 32) & ~63u;
    uint32_t eh = (uint32_t)(2040 * scale + 16) & ~31u;
    *w = ew;
    *h = eh;
}

static XrResult XRAPI_CALL x_EnumerateViewConfigurationViews(XrInstance instance, XrSystemId id,
                                                             XrViewConfigurationType vct, uint32_t cap,
                                                             uint32_t *count, XrViewConfigurationView *views)
{
    if (!inst_get(instance))
        return XR_ERROR_HANDLE_INVALID;
    if (id != PS5XR_SYSTEM_ID)
        return XR_ERROR_SYSTEM_INVALID;
    if (vct != XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO)
        return XR_ERROR_VIEW_CONFIGURATION_TYPE_UNSUPPORTED;
    *count = 2;
    if (!cap)
        return XR_SUCCESS;
    if (cap < 2)
        return XR_ERROR_SIZE_INSUFFICIENT;
    uint32_t w, h;
    eye_size(&w, &h);
    for (int i = 0; i < 2; i++) {
        views[i].recommendedImageRectWidth = w;
        views[i].recommendedImageRectHeight = h;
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
    X(xrGetPerformanceMetricsStateMETA) X(xrQueryPerformanceMetricsCounterMETA)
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
