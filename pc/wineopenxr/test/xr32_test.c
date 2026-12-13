/*
 * The 32-bit wineopenxr.dll's conversion (pe/xr32.gen.c) on the Mac: an i386 exe under Wine's WoW64 with
 * wineopenxr.c built in (XR32_TEST) and, as its Unix side, a mock PS5XR that reads and writes the x86-64
 * structures (the generated mirrors, pointers as 64-bit integers). Each call goes the way a 32-bit game's does:
 * w_GetInstanceProcAddr's thunk (or wineopenxr.c's own function and its forward()), the conversion, the mock.
 * The mock checks what arrives; the test checks what comes back.
 *
 *   built and run by test/run_xr32.sh
 */
#define XR32_TEST
#include "../pe/wineopenxr.c"

static int fails;
#define CHECK(cond, ...)                                                   \
    do {                                                                   \
        if (cond) printf("ok   " __VA_ARGS__);                             \
        else { printf("FAIL " __VA_ARGS__); fails++; }                     \
        printf("\n");                                                      \
    } while (0)
#define M(p) ((void *)(ULONG_PTR)(p))   /* a mirror's pointer field */

/* -- the mock PS5XR: x86-64 structures in, x86-64 structures out ----------------------------------- */
/* Its handles sit above 4 GiB, as PS5XR's do on the console: a handle cut to 32 bits on the way fails the test
 * (1.0.21 passed small ones and every 32-bit game got XR_ERROR_HANDLE_INVALID from xrCreateSession). */
static int mock_fails;
#define MOCK(cond) do { if (!(cond)) { printf("FAIL mock: %s (line %d)\n", #cond, __LINE__); mock_fails++; } } while (0)

static XrResult m_CreateInstance(UINT64 *a)
{
    const struct XrInstanceCreateInfo64 *ci = M(a[0]);
    const UINT64 *ext = M(ci->enabledExtensionNames);
    MOCK(ci->type == XR_TYPE_INSTANCE_CREATE_INFO);
    MOCK(!strcmp(ci->applicationInfo.applicationName, "xr32 test") && ci->applicationInfo.apiVersion == XR_API_VERSION_1_0);
    MOCK(ci->enabledExtensionCount == 2 && !strcmp(M(ext[0]), "XR_KHR_vulkan_enable2") && !strcmp(M(ext[1]), "XR_EXT_hand_tracking"));
    MOCK(ci->next == 0 && ci->enabledApiLayerCount == 0);
    *(XrInstance *)M(a[1]) = (XrInstance)0x800001234ULL;
    return XR_SUCCESS;
}

static XrResult m_GetSystemProperties(UINT64 *a)
{
    struct XrSystemProperties64 *p = M(a[2]);
    struct XrSystemHandTrackingPropertiesEXT64 *h = M(p->next);
    MOCK(a[0] == 0x800001234ULL && a[1] == 7);
    MOCK(p->type == XR_TYPE_SYSTEM_PROPERTIES && h && h->type == XR_TYPE_SYSTEM_HAND_TRACKING_PROPERTIES_EXT && !h->next);
    p->systemId = 7;
    p->vendorId = 0x54c;
    strcpy(p->systemName, "PS VR2");
    p->graphicsProperties.maxSwapchainImageWidth = 4096;
    p->graphicsProperties.maxLayerCount = 16;
    p->trackingProperties.positionTracking = XR_TRUE;
    if (h)
        h->supportsHandTracking = XR_TRUE;
    return XR_SUCCESS;
}

static XrResult m_EnumerateViewConfigurationViews(UINT64 *a)
{
    uint32_t cap = (uint32_t)a[3], *count = M(a[4]);
    struct XrViewConfigurationView64 *v = M(a[5]);
    *count = 2;
    if (!cap)
        return XR_SUCCESS;
    if (cap < 2)
        return XR_ERROR_SIZE_INSUFFICIENT;
    for (int i = 0; i < 2; i++) {
        MOCK(v[i].type == XR_TYPE_VIEW_CONFIGURATION_VIEW);
        v[i].recommendedImageRectWidth = 2000 + i;
        v[i].recommendedImageRectHeight = 2040;
        v[i].maxImageRectWidth = 4096;
        v[i].recommendedSwapchainSampleCount = 1;
    }
    return XR_SUCCESS;
}

static XrResult m_LocateViews(UINT64 *a)
{
    const struct XrViewLocateInfo64 *li = M(a[1]);
    struct XrViewState64 *st = M(a[2]);
    uint32_t cap = (uint32_t)a[3], *count = M(a[4]);
    struct XrView64 *v = M(a[5]);
    MOCK(li->type == XR_TYPE_VIEW_LOCATE_INFO && li->displayTime == 123456789012LL && li->space == 0x800005005ULL);
    *count = 2;
    st->viewStateFlags = XR_VIEW_STATE_ORIENTATION_VALID_BIT | XR_VIEW_STATE_POSITION_VALID_BIT;
    for (uint32_t i = 0; i < cap && i < 2; i++) {
        MOCK(v[i].type == XR_TYPE_VIEW);
        v[i].pose.orientation.w = 1;
        v[i].pose.position.x = i ? 0.032f : -0.032f;
        v[i].fov.angleLeft = -0.9f;
        v[i].fov.angleUp = 0.8f + i;
    }
    return XR_SUCCESS;
}

static XrResult m_EndFrame(UINT64 *a)
{
    const struct XrFrameEndInfo64 *fe = M(a[1]);
    const UINT64 *layers = M(fe->layers);
    const struct XrCompositionLayerProjection64 *proj = M(layers[0]);
    const struct XrCompositionLayerProjectionView64 *views = M(proj->views);
    const struct XrCompositionLayerQuad64 *quad = M(layers[1]);
    MOCK(a[0] == 0x800005e55ULL);
    MOCK(fe->type == XR_TYPE_FRAME_END_INFO && fe->displayTime == 987654321LL && fe->layerCount == 2);
    MOCK(proj->type == XR_TYPE_COMPOSITION_LAYER_PROJECTION && proj->space == 0x800005005ULL && proj->viewCount == 2);
    for (int i = 0; i < 2; i++) {
        MOCK(views[i].type == XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW && views[i].subImage.swapchain == (XrSwapchain)0x800005c00ULL);
        MOCK(views[i].subImage.imageRect.offset.x == 2000 * i && views[i].subImage.imageRect.extent.width == 2000);
        MOCK(views[i].subImage.imageArrayIndex == 0 && views[i].pose.position.x == (i ? 0.032f : -0.032f));
        MOCK(views[i].fov.angleUp == (i ? 1.8f : 0.8f)); /* (i386 x87: 0.8f + i is wider than a float) */
    }
    MOCK(quad->type == XR_TYPE_COMPOSITION_LAYER_QUAD && quad->layerFlags == XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT);
    MOCK(quad->size.width == 0.5f && quad->pose.position.z == -1.0f && quad->eyeVisibility == XR_EYE_VISIBILITY_BOTH);
    return XR_SUCCESS;
}

static XrResult m_PollEvent(UINT64 *a)
{
    struct XrEventDataSessionStateChanged64 *e = M(a[1]);
    MOCK(e->type == XR_TYPE_EVENT_DATA_BUFFER);
    e->type = XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED;
    e->next = 0;
    e->session = (XrSession)0x800005e55ULL;
    e->state = XR_SESSION_STATE_READY;
    e->time = 4242424242LL;
    return XR_SUCCESS;
}

static XrResult m_CreateAction(UINT64 *a)
{
    const struct XrActionCreateInfo64 *ci = M(a[1]);
    const XrPath *paths = M(ci->subactionPaths);
    MOCK(a[0] == 0x80000a5e7ULL && ci->type == XR_TYPE_ACTION_CREATE_INFO && ci->actionType == XR_ACTION_TYPE_POSE_INPUT);
    MOCK(!strcmp(ci->actionName, "hand_pose") && !strcmp(ci->localizedActionName, "Hand pose"));
    MOCK(ci->countSubactionPaths == 2 && paths[0] == 11 && paths[1] == 12);
    *(XrAction *)M(a[2]) = (XrAction)0x80000ac71ULL;
    return XR_SUCCESS;
}

static XrResult m_SuggestBindings(UINT64 *a)
{
    const struct XrInteractionProfileSuggestedBinding64 *s = M(a[1]);
    const XrActionSuggestedBinding *b = M(s->suggestedBindings);
    MOCK(s->interactionProfile == 99 && s->countSuggestedBindings == 2);
    MOCK(b[0].action == (XrAction)0x80000ac71ULL && b[0].binding == 21 && b[1].binding == 22);
    return XR_SUCCESS;
}

static XrResult m_SyncActions(UINT64 *a)
{
    const struct XrActionsSyncInfo64 *s = M(a[1]);
    const XrActiveActionSet *sets = M(s->activeActionSets);
    MOCK(s->countActiveActionSets == 1 && sets[0].actionSet == (XrActionSet)0x80000a5e7ULL && sets[0].subactionPath == 0);
    return XR_SUCCESS;
}

static XrResult m_GetActionStatePose(UINT64 *a)
{
    const struct XrActionStateGetInfo64 *g = M(a[1]);
    struct XrActionStatePose64 *st = M(a[2]);
    MOCK(g->action == (XrAction)0x80000ac71ULL && g->subactionPath == 11 && st->type == XR_TYPE_ACTION_STATE_POSE);
    st->isActive = XR_TRUE;
    return XR_SUCCESS;
}

static XrResult m_ApplyHaptic(UINT64 *a)
{
    const struct XrHapticVibration64 *v = M(a[2]);
    MOCK(v->type == XR_TYPE_HAPTIC_VIBRATION && v->duration == 50000000 && v->frequency == XR_FREQUENCY_UNSPECIFIED && v->amplitude == 0.75f);
    return XR_SUCCESS;
}

static XrResult m_LocateSpace(UINT64 *a)
{
    struct XrSpaceLocation64 *l = M(a[3]);
    struct XrSpaceVelocity64 *v = M(l->next);
    MOCK(a[0] == 0x800005001ULL && a[1] == 0x800005005ULL && (XrTime)a[2] == 55555);
    MOCK(l->type == XR_TYPE_SPACE_LOCATION && v && v->type == XR_TYPE_SPACE_VELOCITY);
    l->locationFlags = XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    l->pose.position.y = 1.6f;
    if (v)
        v->linearVelocity.x = 2.5f, v->velocityFlags = XR_SPACE_VELOCITY_LINEAR_VALID_BIT;
    return XR_SUCCESS;
}

static XrResult m_EnumerateSwapchainImages(UINT64 *a)
{
    uint32_t cap = (uint32_t)a[1], *count = M(a[2]);
    struct XrSwapchainImageVulkanKHR64 *img = M(a[3]);
    *count = 3;
    for (uint32_t i = 0; i < cap && i < 3; i++) {
        MOCK(img[i].type == XR_TYPE_SWAPCHAIN_IMAGE_VULKAN_KHR);
        img[i].image = (VkImage)(0x100000000ULL * (i + 1) + 0x77);
    }
    return XR_SUCCESS;
}

static XrResult m_CreateSession(UINT64 *a)
{
    const struct XrSessionCreateInfo64 *ci = M(a[1]);
    const struct XrGraphicsBindingVulkanKHR64 *b = M(ci->next);
    MOCK(ci->type == XR_TYPE_SESSION_CREATE_INFO && ci->systemId == 7 && b && b->type == XR_TYPE_GRAPHICS_BINDING_VULKAN_KHR);
    /* the conversion unwrapped the client handles (the mock's unwrap: + 0x7000000000) */
    MOCK(b->instance == 0x7000000000ULL + 0x1110 && b->physicalDevice == 0x7000000000ULL + 0x2220 && b->device == 0x7000000000ULL + 0x3330);
    MOCK(b->queueFamilyIndex == 1 && b->queueIndex == 0);
    *(XrSession *)M(a[2]) = (XrSession)0x800005e55ULL;
    return XR_SUCCESS;
}

static XrResult m_EnumerateInstanceExtensionProperties(UINT64 *a)
{
    uint32_t cap = (uint32_t)a[1], *count = M(a[2]);
    struct XrExtensionProperties64 *p = M(a[3]);
    static const char *names[] = {"XR_KHR_vulkan_enable", "XR_EXT_debug_utils", "XR_EXT_hand_tracking"};
    *count = 3;
    for (uint32_t i = 0; i < cap && i < 3; i++) {
        MOCK(p[i].type == XR_TYPE_EXTENSION_PROPERTIES);
        strcpy(p[i].extensionName, names[i]);
        p[i].extensionVersion = i + 1;
    }
    return XR_SUCCESS;
}

static XrResult m_StringToPath(UINT64 *a)
{
    MOCK(!strcmp(M(a[1]), "/user/hand/left"));
    *(XrPath *)M(a[2]) = 11;
    return XR_SUCCESS;
}

static XrResult m_PathToString(UINT64 *a)
{
    uint32_t cap = (uint32_t)a[2], *count = M(a[3]);
    char *buf = M(a[4]);
    MOCK(a[1] == 11);
    *count = 16;
    if (cap >= 16)
        strcpy(buf, "/user/hand/left");
    return XR_SUCCESS;
}

static const struct { const char *name; XrResult (*fn)(UINT64 *); } mock[] = {
    {"xrCreateInstance", m_CreateInstance}, {"xrGetSystemProperties", m_GetSystemProperties},
    {"xrEnumerateViewConfigurationViews", m_EnumerateViewConfigurationViews}, {"xrLocateViews", m_LocateViews},
    {"xrEndFrame", m_EndFrame}, {"xrPollEvent", m_PollEvent}, {"xrCreateAction", m_CreateAction},
    {"xrSuggestInteractionProfileBindings", m_SuggestBindings}, {"xrSyncActions", m_SyncActions},
    {"xrGetActionStatePose", m_GetActionStatePose}, {"xrApplyHapticFeedback", m_ApplyHaptic},
    {"xrLocateSpace", m_LocateSpace}, {"xrEnumerateSwapchainImages", m_EnumerateSwapchainImages},
    {"xrCreateSession", m_CreateSession}, {"xrEnumerateInstanceExtensionProperties", m_EnumerateInstanceExtensionProperties},
    {"xrStringToPath", m_StringToPath}, {"xrPathToString", m_PathToString},
};

NTSTATUS WINAPI xr32_test_dispatcher(unixlib_handle_t lib, unsigned int code, void *params)
{
    (void)lib;
    switch (code) {
    case WXR_GET_PROC: {
        struct wxr_get_proc *p = params;
        p->fn = 0;
        for (unsigned i = 0; i < ARRAYSIZE(mock); i++)
            if (!strcmp(mock[i].name, p->name))
                p->fn = 0x10000 + i;
        return 0;
    }
    case WXR_CALL: {
        struct wxr_call *p = params;
        unsigned i = (unsigned)(p->fn - 0x10000);
        p->ret = i < ARRAYSIZE(mock) ? (UINT64)(INT64)mock[i].fn(p->a) : (UINT64)(INT64)XR_ERROR_FUNCTION_UNSUPPORTED;
        return 0;
    }
    case WXR_UNWRAP: {
        struct wxr_unwrap *p = params;
        for (uint32_t i = 0; i < p->count; i++)
            p->native[i] = p->handle[i] ? 0x7000000000ULL + p->handle[i] : 0;
        return 0;
    }
    case WXR_LOG:
        printf("     log: %s\n", ((struct wxr_log *)params)->text);
        return 0;
    default:
        return 0;
    }
}

/* -- the game's side: 32-bit structures ----------------------------------------------------------- */
#define GET(name) PFN_##name name = NULL; w_GetInstanceProcAddr((XrInstance)0x800001234ULL, #name, (PFN_xrVoidFunction *)&name)

int main(void)
{
    DllMain(GetModuleHandleA(NULL), DLL_PROCESS_ATTACH, NULL);
    setvbuf(stdout, NULL, _IONBF, 0);
    printf("i386: XrInstanceCreateInfo %u bytes, mirror %u; %u commands converted\n", (unsigned)sizeof(XrInstanceCreateInfo),
           (unsigned)sizeof(struct XrInstanceCreateInfo64), (unsigned)XR32_COMMANDS);

    /* wineopenxr.c's own function and its forward(): extensions, debug utils hidden */
    uint32_t n = 0;
    XrExtensionProperties props[8];
    XrResult r = w_EnumerateInstanceExtensionProperties(NULL, 0, &n, NULL);
    for (uint32_t i = 0; i < ARRAYSIZE(props); i++) props[i] = (XrExtensionProperties){XR_TYPE_EXTENSION_PROPERTIES};
    r = w_EnumerateInstanceExtensionProperties(NULL, n, &n, props);
    BOOL hand = FALSE, debug = FALSE;
    for (uint32_t i = 0; i < n; i++) {
        hand |= !strcmp(props[i].extensionName, "XR_EXT_hand_tracking") && props[i].extensionVersion == 3;
        debug |= !strcmp(props[i].extensionName, "XR_EXT_debug_utils");
    }
    CHECK(r == XR_SUCCESS && hand && !debug, "extensions through forward(): %u, hand tracking v3 there, debug utils hidden", n);

    /* a strings array goes as 64-bit pointers (wineopenxr.c asks vulkan_enable2 for vulkan_enable) */
    const char *exts[] = {"XR_KHR_vulkan_enable", "XR_EXT_hand_tracking"};
    XrInstanceCreateInfo ci = {XR_TYPE_INSTANCE_CREATE_INFO, NULL};
    strcpy(ci.applicationInfo.applicationName, "xr32 test");
    ci.applicationInfo.apiVersion = XR_API_VERSION_1_0;
    ci.enabledExtensionCount = 2;
    ci.enabledExtensionNames = exts;
    XrInstance inst = XR_NULL_HANDLE;
    r = w_CreateInstance(&ci, &inst);
    CHECK(r == XR_SUCCESS && inst == 0x800001234ULL, "xrCreateInstance: %d, instance %#llx", r, (unsigned long long)inst);

    GET(xrGetSystemProperties);
    /* an output chain with a structure the conversion doesn't know in it: left out going in, kept in the game's */
    XrSystemHandTrackingPropertiesEXT ht = {XR_TYPE_SYSTEM_HAND_TRACKING_PROPERTIES_EXT};
    XrBaseOutStructure unknown = {(XrStructureType)1000999000, (XrBaseOutStructure *)&ht};
    XrSystemProperties sp = {XR_TYPE_SYSTEM_PROPERTIES, &unknown};
    r = xrGetSystemProperties ? xrGetSystemProperties(inst, 7, &sp) : XR_ERROR_FUNCTION_UNSUPPORTED;
    CHECK(r == XR_SUCCESS && !strcmp(sp.systemName, "PS VR2") && sp.vendorId == 0x54c && sp.graphicsProperties.maxLayerCount == 16 &&
          sp.trackingProperties.positionTracking && ht.supportsHandTracking && sp.next == &unknown && unknown.next == (void *)&ht,
          "xrGetSystemProperties, an output chain with an unknown structure in it: '%s', hand tracking %u", sp.systemName, ht.supportsHandTracking);

    GET(xrEnumerateViewConfigurationViews);
    XrViewConfigurationView vcv[2] = {{XR_TYPE_VIEW_CONFIGURATION_VIEW}, {XR_TYPE_VIEW_CONFIGURATION_VIEW}};
    n = 0;
    r = xrEnumerateViewConfigurationViews(inst, 7, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 0, &n, NULL);
    CHECK(r == XR_SUCCESS && n == 2, "two-call idiom, count: %u", n);
    r = xrEnumerateViewConfigurationViews(inst, 7, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 2, &n, vcv);
    CHECK(r == XR_SUCCESS && vcv[0].recommendedImageRectWidth == 2000 && vcv[1].recommendedImageRectWidth == 2001 &&
          vcv[1].recommendedImageRectHeight == 2040 && vcv[0].type == XR_TYPE_VIEW_CONFIGURATION_VIEW,
          "xrEnumerateViewConfigurationViews: %ux%u", vcv[0].recommendedImageRectWidth, vcv[0].recommendedImageRectHeight);

    GET(xrLocateViews);
    XrViewLocateInfo li = {XR_TYPE_VIEW_LOCATE_INFO, NULL, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 123456789012LL, (XrSpace)0x800005005ULL};
    XrViewState vs = {XR_TYPE_VIEW_STATE};
    XrView views[2] = {{XR_TYPE_VIEW}, {XR_TYPE_VIEW}};
    r = xrLocateViews((XrSession)0x800005e55ULL, &li, &vs, 2, &n, views);
    CHECK(r == XR_SUCCESS && n == 2 && views[1].pose.position.x == 0.032f && views[0].pose.orientation.w == 1 &&
          views[1].fov.angleUp == 1.8f && (vs.viewStateFlags & XR_VIEW_STATE_POSITION_VALID_BIT),
          "xrLocateViews: right eye x %.3f, fov up %.2f", views[1].pose.position.x, views[1].fov.angleUp);

    XrCompositionLayerProjectionView pv[2];
    for (int i = 0; i < 2; i++) {
        pv[i] = (XrCompositionLayerProjectionView){XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW, NULL, views[i].pose, views[i].fov};
        pv[i].subImage.swapchain = (XrSwapchain)0x800005c00ULL;
        pv[i].subImage.imageRect.offset.x = 2000 * i;
        pv[i].subImage.imageRect.extent.width = 2000;
        pv[i].subImage.imageRect.extent.height = 2040;
    }
    XrCompositionLayerProjection proj = {XR_TYPE_COMPOSITION_LAYER_PROJECTION, NULL, 0, (XrSpace)0x800005005ULL, 2, pv};
    XrCompositionLayerQuad quad = {XR_TYPE_COMPOSITION_LAYER_QUAD, NULL, XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT,
                                   (XrSpace)0x800005001ULL, XR_EYE_VISIBILITY_BOTH};
    quad.pose.orientation.w = 1;
    quad.pose.position.z = -1;
    quad.size.width = 0.5f;
    quad.size.height = 0.25f;
    const XrCompositionLayerBaseHeader *layers[] = {(void *)&proj, (void *)&quad};
    XrFrameEndInfo fe = {XR_TYPE_FRAME_END_INFO, NULL, 987654321LL, XR_ENVIRONMENT_BLEND_MODE_OPAQUE, 2, layers};
    int before = mock_fails;
    r = forward(NATIVE(xrEndFrame), H((XrSession)0x800005e55ULL), P(&fe), 0, 0, 0, 0, 0, 0);
    CHECK(r == XR_SUCCESS && mock_fails == before, "xrEndFrame through forward(): a projection layer (two views) and a quad");

    GET(xrPollEvent);
    XrEventDataBuffer ev = {XR_TYPE_EVENT_DATA_BUFFER};
    r = xrPollEvent(inst, &ev);
    const XrEventDataSessionStateChanged *sc = (const void *)&ev;
    CHECK(r == XR_SUCCESS && sc->type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED && sc->session == 0x800005e55ULL &&
          sc->state == XR_SESSION_STATE_READY && sc->time == 4242424242LL && !sc->next,
          "xrPollEvent: session state %d at %lld, in the 32-bit layout", sc->state, (long long)sc->time);

    GET(xrStringToPath);
    GET(xrPathToString);
    XrPath left = 0;
    char text[64] = "";
    r = xrStringToPath(inst, "/user/hand/left", &left);
    XrResult r2 = xrPathToString(inst, left, sizeof text, &n, text);
    CHECK(r == XR_SUCCESS && r2 == XR_SUCCESS && left == 11 && !strcmp(text, "/user/hand/left") && n == 16, "paths: %llu <-> %s", (unsigned long long)left, text);

    GET(xrCreateAction);
    XrPath subs[2] = {11, 12};
    XrActionCreateInfo ac = {XR_TYPE_ACTION_CREATE_INFO, NULL, "hand_pose", XR_ACTION_TYPE_POSE_INPUT, 2, subs, "Hand pose"};
    XrAction act = XR_NULL_HANDLE;
    r = xrCreateAction((XrActionSet)0x80000a5e7ULL, &ac, &act);
    CHECK(r == XR_SUCCESS && act == 0x80000ac71ULL, "xrCreateAction with subaction paths: %#llx", (unsigned long long)act);

    GET(xrSuggestInteractionProfileBindings);
    XrActionSuggestedBinding sb[2] = {{act, 21}, {act, 22}};
    XrInteractionProfileSuggestedBinding ips = {XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING, NULL, 99, 2, sb};
    before = mock_fails;
    r = xrSuggestInteractionProfileBindings(inst, &ips);
    CHECK(r == XR_SUCCESS && mock_fails == before, "xrSuggestInteractionProfileBindings");

    GET(xrSyncActions);
    XrActiveActionSet as = {(XrActionSet)0x80000a5e7ULL, 0};
    XrActionsSyncInfo sync = {XR_TYPE_ACTIONS_SYNC_INFO, NULL, 1, &as};
    before = mock_fails;
    r = xrSyncActions((XrSession)0x800005e55ULL, &sync);
    CHECK(r == XR_SUCCESS && mock_fails == before, "xrSyncActions");

    GET(xrGetActionStatePose);
    XrActionStateGetInfo gi = {XR_TYPE_ACTION_STATE_GET_INFO, NULL, act, 11};
    XrActionStatePose ps = {XR_TYPE_ACTION_STATE_POSE};
    r = xrGetActionStatePose((XrSession)0x800005e55ULL, &gi, &ps);
    CHECK(r == XR_SUCCESS && ps.isActive, "xrGetActionStatePose: active %u", ps.isActive);

    GET(xrApplyHapticFeedback);
    XrHapticActionInfo hai = {XR_TYPE_HAPTIC_ACTION_INFO, NULL, act, 11};
    XrHapticVibration vib = {XR_TYPE_HAPTIC_VIBRATION, NULL, 50000000, XR_FREQUENCY_UNSPECIFIED, 0.75f};
    before = mock_fails;
    r = xrApplyHapticFeedback((XrSession)0x800005e55ULL, &hai, (const XrHapticBaseHeader *)&vib);
    CHECK(r == XR_SUCCESS && mock_fails == before, "xrApplyHapticFeedback (a base header)");

    GET(xrLocateSpace);
    XrSpaceVelocity vel = {XR_TYPE_SPACE_VELOCITY};
    XrSpaceLocation loc = {XR_TYPE_SPACE_LOCATION, &vel};
    r = xrLocateSpace((XrSpace)0x800005001ULL, (XrSpace)0x800005005ULL, 55555, &loc);
    CHECK(r == XR_SUCCESS && loc.pose.position.y == 1.6f && vel.linearVelocity.x == 2.5f && loc.next == &vel,
          "xrLocateSpace with a velocity: y %.1f, vx %.1f", loc.pose.position.y, vel.linearVelocity.x);

    /* a derived type's array (wineopenxr.c's D3D11 swapchains ask for PS5XR's Vulkan images this way) */
    XrSwapchainImageVulkanKHR imgs[3];
    for (int i = 0; i < 3; i++) imgs[i] = (XrSwapchainImageVulkanKHR){XR_TYPE_SWAPCHAIN_IMAGE_VULKAN_KHR};
    r = forward(NATIVE(xrEnumerateSwapchainImages), P((XrSwapchain)0x800005c00ULL), 3, P(&n), P(imgs), 0, 0, 0, 0);
    CHECK(r == XR_SUCCESS && n == 3 && (UINT64)imgs[2].image == 0x300000077ULL && (UINT64)imgs[0].image == 0x100000077ULL,
          "xrEnumerateSwapchainImages (Vulkan images, 64-bit handles): %#llx", (unsigned long long)(UINT64)imgs[2].image);

    /* the Vulkan binding: client handles, unwrapped by the conversion */
    XrGraphicsBindingVulkanKHR vb = {XR_TYPE_GRAPHICS_BINDING_VULKAN_KHR, NULL, (VkInstance)0x1110, (VkPhysicalDevice)0x2220,
                                     (VkDevice)0x3330, 1, 0};
    XrSessionCreateInfo sci = {XR_TYPE_SESSION_CREATE_INFO, &vb, 0, 7};
    XrSession sess = XR_NULL_HANDLE;
    before = mock_fails;
    r = forward(NATIVE(xrCreateSession), P(inst), P(&sci), P(&sess), 0, 0, 0, 0, 0);
    CHECK(r == XR_SUCCESS && sess == 0x800005e55ULL && mock_fails == before, "xrCreateSession with a Vulkan binding: host handles reach PS5XR");

    /* what 32-bit gets no conversion for */
    PFN_xrVoidFunction fn = NULL;
    r = w_GetInstanceProcAddr(inst, "xrCreateDebugUtilsMessengerEXT", &fn);
    CHECK(r == XR_ERROR_FUNCTION_UNSUPPORTED && !fn, "debug utils (a callback into 32-bit code) unsupported");

    CHECK(mock_fails == 0, "the mock PS5XR found everything where the x86-64 layout has it (%d wrong)", mock_fails);
    printf(fails ? "XR32 TEST FAIL (%d)\n" : "XR32 TEST PASS\n", fails);
    return fails ? 1 : 0;
}
