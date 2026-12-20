/*
 * XR_PS5XR_reattach_action_sets (xr_input.c): OpenComposite loads a game's inputs onto the running session instead of
 * restarting it (pc/opencomposite/patches/0006). Unity games hung in that restart on the console (/gvr 340 352 353
 * 356 365 366 377 378 406). PS5XR hosted with the null PS VR2, a MoltenVK device as the app's.
 *
 *   without the extension  a second xrAttachSessionActionSets is refused (OpenXR's rule, nothing else changes)
 *   with it                the second attach takes the new sets: their actions answer, bindings follow them
 *   destroy                a set destroyed while attached leaves nothing behind for the next attach and sync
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
#include "xr_internal.h"

static int failures;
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
        if ((call) != VK_SUCCESS) {                                                                                  \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #call);                                                   \
            exit(1);                                                                                                 \
        }                                                                                                            \
    } while (0)

static VkInstance vki;
static VkDevice vkd;
static uint32_t qfam;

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
    VK(vkCreateInstance(&ici, NULL, &vki));
}

static void vk_device(VkPhysicalDevice phys)
{
    uint32_t n = 16;
    VkQueueFamilyProperties qf[16];
    vkGetPhysicalDeviceQueueFamilyProperties(phys, &n, qf);
    qfam = 0;
    for (uint32_t i = 0; i < n; i++)
        if (qf[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
            qfam = i;
            break;
        }
    float prio = 1;
    VkDeviceQueueCreateInfo qi = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qi.queueFamilyIndex = qfam;
    qi.queueCount = 1;
    qi.pQueuePriorities = &prio;
    uint32_t en = 0;
    vkEnumerateDeviceExtensionProperties(phys, NULL, &en, NULL);
    VkExtensionProperties *ep = calloc(en ? en : 1, sizeof *ep);
    vkEnumerateDeviceExtensionProperties(phys, NULL, &en, ep);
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
    VK(vkCreateDevice(phys, &dci, NULL, &vkd));
}

static XrInstance xi;
static XrSession ss;

static void xr_open(int reattach)
{
    const char *ext[] = {XR_KHR_VULKAN_ENABLE_EXTENSION_NAME, XR_PS5XR_REATTACH_ACTION_SETS_EXTENSION_NAME};
    XrInstanceCreateInfo ci = {XR_TYPE_INSTANCE_CREATE_INFO};
    strcpy(ci.applicationInfo.applicationName, "ghostvr reattach test");
    ci.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 0);
    ci.enabledExtensionCount = reattach ? 2 : 1;
    ci.enabledExtensionNames = ext;
    XR(xrCreateInstance(&ci, &xi));
    PFN_xrSetVulkanLoaderPS5XR set_loader;
    PFN_xrGetVulkanGraphicsDeviceKHR get_dev;
    PFN_xrGetVulkanGraphicsRequirementsKHR get_req;
    XR(xrGetInstanceProcAddr(xi, PS5XR_SET_VULKAN_LOADER_NAME, (PFN_xrVoidFunction *)&set_loader));
    XR(set_loader(xi, vkGetInstanceProcAddr));
    XR(xrGetInstanceProcAddr(xi, "xrGetVulkanGraphicsDeviceKHR", (PFN_xrVoidFunction *)&get_dev));
    XR(xrGetInstanceProcAddr(xi, "xrGetVulkanGraphicsRequirementsKHR", (PFN_xrVoidFunction *)&get_req));
    XrSystemGetInfo gi = {XR_TYPE_SYSTEM_GET_INFO};
    gi.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    XrSystemId sys;
    XR(xrGetSystem(xi, &gi, &sys));
    XrGraphicsRequirementsVulkanKHR req = {XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN_KHR};
    XR(get_req(xi, sys, &req));
    VkPhysicalDevice phys;
    XR(get_dev(xi, sys, vki, &phys));
    if (!vkd)
        vk_device(phys);
    XrGraphicsBindingVulkanKHR gb = {XR_TYPE_GRAPHICS_BINDING_VULKAN_KHR};
    gb.instance = vki;
    gb.physicalDevice = phys;
    gb.device = vkd;
    gb.queueFamilyIndex = qfam;
    XrSessionCreateInfo sci = {XR_TYPE_SESSION_CREATE_INFO, &gb};
    sci.systemId = sys;
    XR(xrCreateSession(xi, &sci, &ss));
}

static XrActionSet make_set(const char *name, XrAction *button, const char *binding)
{
    XrActionSetCreateInfo si = {XR_TYPE_ACTION_SET_CREATE_INFO};
    strcpy(si.actionSetName, name);
    strcpy(si.localizedActionSetName, name);
    XrActionSet set;
    XR(xrCreateActionSet(xi, &si, &set));
    XrActionCreateInfo ai = {XR_TYPE_ACTION_CREATE_INFO};
    snprintf(ai.actionName, sizeof ai.actionName, "%s-button", name);
    snprintf(ai.localizedActionName, sizeof ai.localizedActionName, "%s button", name);
    ai.actionType = XR_ACTION_TYPE_BOOLEAN_INPUT;
    XR(xrCreateAction(set, &ai, button));
    XrPath profile, path;
    XR(xrStringToPath(xi, "/interaction_profiles/oculus/touch_controller", &profile));
    XR(xrStringToPath(xi, binding, &path));
    XrActionSuggestedBinding b = {*button, path};
    XrInteractionProfileSuggestedBinding sb = {XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
    sb.interactionProfile = profile;
    sb.suggestedBindings = &b;
    sb.countSuggestedBindings = 1;
    XR(xrSuggestInteractionProfileBindings(xi, &sb));
    return set;
}

static XrResult attach(XrActionSet *sets, uint32_t n)
{
    XrSessionActionSetsAttachInfo ai = {XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
    ai.countActionSets = n;
    ai.actionSets = sets;
    return xrAttachSessionActionSets(ss, &ai);
}

static XrResult sync_and_read(XrActionSet set, XrAction button)
{
    XrActiveActionSet active = {set, XR_NULL_PATH};
    XrActionsSyncInfo si = {XR_TYPE_ACTIONS_SYNC_INFO};
    si.countActiveActionSets = 1;
    si.activeActionSets = &active;
    XrResult r = xrSyncActions(ss, &si);
    if (XR_FAILED(r))
        return r;
    XrActionStateGetInfo gi = {XR_TYPE_ACTION_STATE_GET_INFO};
    gi.action = button;
    XrActionStateBoolean st = {XR_TYPE_ACTION_STATE_BOOLEAN};
    return xrGetActionStateBoolean(ss, &gi, &st);
}

static bool pressed(XrActionSet set, XrAction button)
{
    ((ps5xr_session *)ss)->state = XR_SESSION_STATE_FOCUSED; /* buttons go to the game in front only */
    XrResult r = sync_and_read(set, button);
    XrActionStateGetInfo gi = {XR_TYPE_ACTION_STATE_GET_INFO};
    gi.action = button;
    XrActionStateBoolean st = {XR_TYPE_ACTION_STATE_BOOLEAN};
    if (XR_SUCCEEDED(r))
        r = xrGetActionStateBoolean(ss, &gi, &st);
    CHECK(XR_SUCCEEDED(r), "reading the button -> %d", r);
    return XR_SUCCEEDED(r) && st.isActive && st.currentState;
}

/* The tracker's frame resets 1.7 s after LOCAL was placed in the old one, a quarter turn and 12 cm away (DiRT Rally 2.0
 * 649), while the headset says it isn't worn, as it did for that whole session: LOCAL goes with it. */
static void relocalised(int unworn)
{
    ps5xr_session *s = (ps5xr_session *)ss;
    const psvr2_pose was = g_null.head;
    g_null.unworn = unworn;
    g_null.head = (psvr2_pose){{-0.08f, 0.43f, 0}, {0, -0.712f, 0, 0.702f}};
    sess_recenter(s, true);
    CHECK(s->local.q[1] < -0.7f, "LOCAL is where the tracker's first frame has the head: %.3f", (double)s->local.q[1]);
    uint64_t now = psvr2_now_us();
    sess_recenter_checks(s, now);
    sess_recenter_checks(s, now += 8300);
    CHECK(s->local.q[1] < -0.7f, "a still head moves nothing");
    g_null.head = (psvr2_pose){{0, 0.43f, -0.09f}, {0, 0, 0, 1}};
    sess_recenter_checks(s, now += 8300);
    CHECK(fabsf(s->local.q[1]) < 0.01f && s->local.q[3] > 0.99f && fabsf(s->local.p[2] + 0.09f) < 0.001f,
          "%s: LOCAL follows the tracker's reset: yaw %.3f %.3f", unworn ? "\"not worn\"" : "worn", (double)s->local.q[1], (double)s->local.q[3]);
    g_null.head = was, g_null.unworn = 0;
    sess_recenter(s, false);
}

static void xr_close(void)
{
    XR(xrDestroySession(ss));
    XR(xrDestroyInstance(xi));
}

int main(void)
{
    vk_init();

    /* OpenXR's rule without the extension: one attach per session */
    xr_open(0);
    XrAction info_button, game_button;
    XrActionSet info = make_set("info", &info_button, "/user/hand/left/input/x/click");
    XrActionSet game = make_set("game", &game_button, "/user/hand/right/input/a/click");
    XR(attach(&info, 1));
    XrResult r = attach(&game, 1);
    CHECK(r == XR_ERROR_ACTIONSETS_ALREADY_ATTACHED, "second attach without the extension -> %d", r);
    r = sync_and_read(game, game_button);
    CHECK(r == XR_ERROR_ACTIONSET_NOT_ATTACHED, "the refused set's action answers %d", r);
    xr_close();

    /* With it: OpenComposite's order (its info set first, the game's sets and legacy set after its manifest) */
    xr_open(1);
    info = make_set("info", &info_button, "/user/hand/left/input/x/click");
    XR(attach(&info, 1));
    XR(sync_and_read(info, info_button));
    game = make_set("game", &game_button, "/user/hand/right/input/a/click");
    XrAction legacy_button;
    XrActionSet legacy = make_set("legacy", &legacy_button, "/user/hand/left/input/y/click");
    XrActionSet both[2] = {game, legacy};
    r = attach(both, 2);
    CHECK(r == XR_SUCCESS, "second attach with XR_PS5XR_reattach_action_sets -> %d", r);
    r = sync_and_read(game, game_button);
    CHECK(r == XR_SUCCESS, "the newly attached set's action answers %d", r);
    ps5xr_session *s = (ps5xr_session *)ss; /* PS5XR's session handle is its own object */
    CHECK(s && s->attached_count == 2, "the session holds the two new sets (%u)", s ? s->attached_count : 0);
    /* a second manifest: the game's set destroyed while attached, a new one attached after */
    XR(xrDestroyActionSet(game));
    CHECK(s && s->attached_count == 1 && s->attached_sets[0] == (ps5xr_actionset *)legacy,
          "a destroyed attached set leaves the session's list (%u left)", s ? s->attached_count : 0);
    XrAction game2_button;
    XrActionSet game2 = make_set("game2", &game2_button, "/user/hand/right/input/b/click");
    XrActionSet again[2] = {game2, legacy};
    r = attach(again, 2);
    CHECK(r == XR_SUCCESS, "third attach after a destroyed set -> %d", r);
    r = sync_and_read(game2, game2_button);
    CHECK(r == XR_SUCCESS, "the third set's action answers %d", r);
    relocalised(0);
    relocalised(1);
    xr_close();

    /* The menu button (The Thrill of the Fight 2, 616): Options is the left hand's when that is the only one the game has */
    xr_open(0);
    XrAction menu_button;
    XrActionSet menu = make_set("menu", &menu_button, "/user/hand/left/input/menu/click");
    XR(attach(&menu, 1));
    g_null.ctl[0].connected = g_null.ctl[1].connected = 1;
    g_null.ctl[0].buttons = g_null.ctl[1].buttons = 0;
    CHECK(!pressed(menu, menu_button), "the menu button is up");
    g_null.ctl[1].buttons = PSVR2_BTN_MENU;
    CHECK(pressed(menu, menu_button), "Options presses a menu button the game has on the left hand only");
    g_null.ctl[1].buttons = PSVR2_BTN_A | PSVR2_BTN_STICK;
    CHECK(!pressed(menu, menu_button), "the right hand's other buttons don't");
    g_null.ctl[1].buttons = 0;
    g_null.ctl[0].buttons = PSVR2_BTN_MENU;
    CHECK(pressed(menu, menu_button), "Create still does");
    g_null.ctl[0].connected = 0;
    g_null.ctl[0].buttons = 0;
    xr_close();

    xr_open(0);
    XrAction left_menu, right_menu;
    XrActionSet two = make_set("two", &left_menu, "/user/hand/left/input/menu/click");
    XrActionCreateInfo ai = {XR_TYPE_ACTION_CREATE_INFO};
    strcpy(ai.actionName, "other-menu");
    strcpy(ai.localizedActionName, "other menu");
    ai.actionType = XR_ACTION_TYPE_BOOLEAN_INPUT;
    XR(xrCreateAction(two, &ai, &right_menu));
    XrPath touch, at[2];
    XR(xrStringToPath(xi, "/interaction_profiles/oculus/touch_controller", &touch));
    XR(xrStringToPath(xi, "/user/hand/left/input/menu/click", &at[0]));
    XR(xrStringToPath(xi, "/user/hand/right/input/menu/click", &at[1]));
    XrActionSuggestedBinding b[2] = {{left_menu, at[0]}, {right_menu, at[1]}};
    XrInteractionProfileSuggestedBinding sb = {XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
    sb.interactionProfile = touch;
    sb.suggestedBindings = b;
    sb.countSuggestedBindings = 2;
    XR(xrSuggestInteractionProfileBindings(xi, &sb));
    XR(attach(&two, 1));
    g_null.ctl[0].connected = g_null.ctl[1].connected = 1;
    g_null.ctl[1].buttons = PSVR2_BTN_MENU;
    CHECK(!pressed(two, left_menu) && pressed(two, right_menu), "a game with a menu button on each hand keeps them apart");
    g_null.ctl[1].buttons = 0;
    xr_close();

    /* Unity's Vive tracker profile puts up to 17 roles on one action (VR HOT 592, 609): refused, Unity attached nothing
     * and the game had no controllers at all. */
    static const char *const roles[] = {"handheld_object", "left_foot", "right_foot", "left_shoulder", "right_shoulder",
                                        "left_elbow", "right_elbow", "left_knee", "right_knee", "waist", "chest",
                                        "camera", "keyboard", "left_wrist", "right_wrist", "left_ankle", "right_ankle"};
    xr_open(0);
    XrAction hand_button, tracker;
    XrActionSet unity = make_set("unity", &hand_button, "/user/hand/right/input/a/click");
    XrActionSetCreateInfo ti = {XR_TYPE_ACTION_SET_CREATE_INFO};
    strcpy(ti.actionSetName, "htcvivetracker");
    strcpy(ti.localizedActionSetName, "HTC Vive Tracker");
    XrActionSet trackers;
    XR(xrCreateActionSet(xi, &ti, &trackers));
    XrPath role[17], htcx, role_pose;
    for (int i = 0; i < 17; i++) {
        char p[96];
        snprintf(p, sizeof p, "/user/vive_tracker_htcx/role/%s", roles[i]);
        XR(xrStringToPath(xi, p, &role[i]));
    }
    XrActionCreateInfo pi = {XR_TYPE_ACTION_CREATE_INFO};
    strcpy(pi.actionName, "devicepose");
    strcpy(pi.localizedActionName, "Device Pose");
    pi.actionType = XR_ACTION_TYPE_POSE_INPUT;
    pi.countSubactionPaths = 17;
    pi.subactionPaths = role;
    r = xrCreateAction(trackers, &pi, &tracker);
    CHECK(r == XR_SUCCESS, "an action with 17 tracker roles -> %d", r);
    if (r == XR_SUCCESS) {
        XR(xrStringToPath(xi, "/interaction_profiles/htc/vive_tracker_htcx", &htcx));
        XR(xrStringToPath(xi, "/user/vive_tracker_htcx/role/right_ankle/input/grip/pose", &role_pose));
        XrActionSuggestedBinding tb = {tracker, role_pose};
        XrInteractionProfileSuggestedBinding ts = {XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
        ts.interactionProfile = htcx;
        ts.suggestedBindings = &tb;
        ts.countSuggestedBindings = 1;
        XR(xrSuggestInteractionProfileBindings(xi, &ts));
        XrActionSpaceCreateInfo as = {XR_TYPE_ACTION_SPACE_CREATE_INFO};
        as.action = tracker;
        as.subactionPath = role[16];
        as.poseInActionSpace.orientation.w = 1;
        XrSpace foot, here;
        XR(xrCreateActionSpace(ss, &as, &foot));
        XrActionSet sets[2] = {unity, trackers};
        XR(attach(sets, 2));
        XrInteractionProfileState ps = {XR_TYPE_INTERACTION_PROFILE_STATE};
        XR(xrGetCurrentInteractionProfile(ss, role[16], &ps));
        CHECK(ps.interactionProfile == XR_NULL_PATH, "a tracker role has no profile");
        g_null.ctl[1].connected = 1;
        g_null.ctl[1].buttons = PSVR2_BTN_A;
        CHECK(pressed(unity, hand_button), "the hands work beside the trackers");
        g_null.ctl[1].buttons = 0;
        XR(sync_and_read(trackers, hand_button));
        XrActionStateGetInfo gi = {XR_TYPE_ACTION_STATE_GET_INFO};
        gi.action = tracker;
        gi.subactionPath = role[16];
        XrActionStatePose sp = {XR_TYPE_ACTION_STATE_POSE};
        XR(xrGetActionStatePose(ss, &gi, &sp));
        CHECK(!sp.isActive, "a tracker nobody wears isn't there");
        /* the set destroyed with a pose space still around (address sanitizer) */
        XrReferenceSpaceCreateInfo rs = {XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
        rs.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
        rs.poseInReferenceSpace.orientation.w = 1;
        XR(xrCreateReferenceSpace(ss, &rs, &here));
        XR(xrDestroyActionSet(trackers));
        XrSpaceLocation loc = {XR_TYPE_SPACE_LOCATION};
        XR(xrLocateSpace(foot, here, 1000000000, &loc));
        CHECK(!loc.locationFlags, "a pose space whose action is gone has no pose");
    }

    /* Unity starts OpenXR anew for a scene and makes the same sets again (DFX 583). The first ones went with their
     * instance, so whatever address the new one gets, the names are free. */
    for (int i = 0; i < 8; i++) {
        xr_close();
        xr_open(0);
        XrActionSetCreateInfo ci = {XR_TYPE_ACTION_SET_CREATE_INFO};
        strcpy(ci.actionSetName, "unity");
        strcpy(ci.localizedActionSetName, "unity");
        XrActionSet once_more;
        r = xrCreateActionSet(xi, &ci, &once_more);
        CHECK(r == XR_SUCCESS, "the same set name on instance %d -> %d", i + 2, r);
    }
    xr_close();

    /* A Quest game's 90 Hz (the tile's PW_PS5XR_REFRESH=90, 616): the session has it from the start, which is when
     * Venture reads it for the game. Asked for after xrBeginSession it comes too late: the headset runs. */
    PFN_xrGetDisplayRefreshRateFB rate_of;
    PFN_xrRequestDisplayRefreshRateFB ask;
    float hz = 0;
    setenv("PW_PS5XR_REFRESH", "90", 1);
    xr_open(0);
    XR(xrGetInstanceProcAddr(xi, "xrGetDisplayRefreshRateFB", (PFN_xrVoidFunction *)&rate_of));
    XR(xrGetInstanceProcAddr(xi, "xrRequestDisplayRefreshRateFB", (PFN_xrVoidFunction *)&ask));
    XR(rate_of(ss, &hz));
    CHECK(hz == 90.0f, "a tile's PW_PS5XR_REFRESH=90 -> %.0f Hz", (double)hz);
    XrSessionBeginInfo bi = {XR_TYPE_SESSION_BEGIN_INFO};
    bi.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    XR(xrBeginSession(ss, &bi));
    XR(ask(ss, 120.0f));
    XR(rate_of(ss, &hz));
    CHECK(hz == 90.0f, "120 Hz asked for once the headset runs -> %.0f Hz", (double)hz);
    xr_close();
    unsetenv("PW_PS5XR_REFRESH");

    printf(failures ? "reattach: %d failure(s)\n" : "reattach: ok (one attach without the extension; with it the new "
                                                    "sets take over, a destroyed set leaves no trace)\n",
           failures);
    return failures != 0;
}
