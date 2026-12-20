/*
 * The grip and aim poses a game gets from a Sense controller (xr_session.c), in whole sessions of PS5XR hosted with the
 * null PS VR2. PS5XR shows the Sense controllers as Touch controllers, whose aim pose is 60 degrees below the grip pose
 * and 10 cm ahead of it: until 1.4.4 both were one pose, so gloves and lasers drawn from the aim pose stood 60 degrees
 * too high (Boxing Underdog 680 "16 degree down still have hands up too far", Ancient Dungeon 306 453 503).
 *
 *   the grip     32 degrees above the tracked pose, where it has been since Half-Life: Alyx was measured
 *   the aim      60 degrees below that grip, at the offset Meta's runtime has, on both hands
 *   Hand angle   the app's setting (PW_PS5XR_GRIP_PITCH and PW_PS5XR_AIM_PITCH, equal) turns both by the same angle
 *   the rest     a remote headset's aim pose and the DualSense's hand stay as they are
 */
#define main reattach_main
#include "test_reattach.c"
#undef main

static XrActionSet set;
static XrAction grip, aim;
static XrSpace local, gs[2], as[2];
static const char *const HANDS[2] = {"/user/hand/left", "/user/hand/right"};

static XrPath path(const char *s)
{
    XrPath p;
    XR(xrStringToPath(xi, s, &p));
    return p;
}

static void poses_open(void)
{
    xr_open(0);
    XrActionSetCreateInfo si = {XR_TYPE_ACTION_SET_CREATE_INFO};
    strcpy(si.actionSetName, "hands");
    strcpy(si.localizedActionSetName, "hands");
    XR(xrCreateActionSet(xi, &si, &set));
    XrPath sub[2] = {path(HANDS[0]), path(HANDS[1])};
    XrAction *acts[2] = {&grip, &aim};
    const char *names[2] = {"devicepose", "pointer"};
    XrActionSuggestedBinding b[4];
    for (int i = 0; i < 2; i++) {
        XrActionCreateInfo ai = {XR_TYPE_ACTION_CREATE_INFO};
        strcpy(ai.actionName, names[i]);
        strcpy(ai.localizedActionName, names[i]);
        ai.actionType = XR_ACTION_TYPE_POSE_INPUT;
        ai.countSubactionPaths = 2;
        ai.subactionPaths = sub;
        XR(xrCreateAction(set, &ai, acts[i]));
        for (int h = 0; h < 2; h++) {
            char s[64];
            snprintf(s, sizeof s, "%s/input/%s/pose", HANDS[h], i ? "aim" : "grip");
            b[i * 2 + h] = (XrActionSuggestedBinding){*acts[i], path(s)};
        }
    }
    XrInteractionProfileSuggestedBinding sb = {XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
    sb.interactionProfile = path("/interaction_profiles/oculus/touch_controller");
    sb.countSuggestedBindings = 4;
    sb.suggestedBindings = b;
    XR(xrSuggestInteractionProfileBindings(xi, &sb));
    XrSessionActionSetsAttachInfo at = {XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
    at.countActionSets = 1;
    at.actionSets = &set;
    XR(xrAttachSessionActionSets(ss, &at));
    XrReferenceSpaceCreateInfo ri = {XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    ri.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_STAGE;
    ri.poseInReferenceSpace.orientation.w = 1;
    XR(xrCreateReferenceSpace(ss, &ri, &local));
    for (int h = 0; h < 2; h++)
        for (int i = 0; i < 2; i++) {
            XrActionSpaceCreateInfo ci = {XR_TYPE_ACTION_SPACE_CREATE_INFO};
            ci.action = *acts[i];
            ci.subactionPath = sub[h];
            ci.poseInActionSpace.orientation.w = 1;
            XR(xrCreateActionSpace(ss, &ci, i ? &as[h] : &gs[h]));
        }
}

static void poses_close(void)
{
    XR(xrDestroyActionSet(set));
    XR(xrDestroySession(ss));
    XR(xrDestroyInstance(xi));
}

static void sync(void)
{
    XrActiveActionSet one = {set, XR_NULL_PATH};
    XrActionsSyncInfo si = {XR_TYPE_ACTIONS_SYNC_INFO};
    si.countActiveActionSets = 1;
    si.activeActionSets = &one;
    XR(xrSyncActions(ss, &si));
}

/* where a space is in the base: its pose, and how far its forward (-z) points up, in degrees */
static XrPosef at(XrSpace sp, XrSpace base, float *up)
{
    XrSpaceLocation l = {XR_TYPE_SPACE_LOCATION};
    XR(xrLocateSpace(sp, base, (XrTime)psvr2_now_us() * 1000, &l));
    CHECK((l.locationFlags & 3) == 3, "the pose is valid");
    const XrQuaternionf q = l.pose.orientation;
    const float fy = -2 * (q.y * q.z - q.w * q.x);
    if (up)
        *up = asinf(fmaxf(-1, fminf(1, fy))) * 57.29578f;
    return l.pose;
}

static void hold(int h, int source, float pitch)
{
    psvr2_controller *c = &g_null.ctl[h];
    memset(c, 0, sizeof *c);
    c->connected = c->tracked = 1;
    c->source = source;
    c->pose.quat[0] = sinf(pitch / 57.29578f / 2), c->pose.quat[3] = cosf(pitch / 57.29578f / 2);
    c->pose.pos[0] = h ? 0.2f : -0.2f, c->pose.pos[1] = 1.2f, c->pose.pos[2] = -0.4f;
    c->aim = c->pose;
    c->aim.pos[1] = 1.25f;
}

static void check_sense(const char *what, float want)
{
    for (int h = 0; h < 2; h++) {
        float g, a;
        hold(h, 1, 0);
        at(gs[h], local, &g);
        at(as[h], local, &a);
        CHECK(fabsf(g - want) < 0.1f, "%s, %s: the grip points %.1f up, %.1f asked", what, HANDS[h], (double)g, (double)want);
        CHECK(fabsf(a - (want - 60)) < 0.1f, "%s, %s: the aim points %.1f up, a Touch controller's would at %.1f", what,
              HANDS[h], (double)a, (double)(want - 60));
        XrPosef d = at(as[h], gs[h], NULL);
        CHECK(fabsf(d.position.x) < 1e-4f && fabsf(d.position.y + 0.06727f) < 1e-4f && fabsf(d.position.z + 0.07348f) < 1e-4f,
              "%s, %s: the aim is %.4f %.4f %.4f m from the grip", what, HANDS[h], (double)d.position.x, (double)d.position.y,
              (double)d.position.z);
        XrPosef p = at(gs[h], local, NULL);
        CHECK(fabsf(p.position.x - (h ? 0.2f : -0.2f)) < 1e-4f, "%s, %s: the grip stays at the hand", what, HANDS[h]);
    }
}

int main(void)
{
    vk_init();
    poses_open();
    sync();
    check_sense("as it is", 32);
    for (int h = 0; h < 2; h++) {
        float g, a;
        hold(h, 4, 10);
        at(gs[h], local, &g);
        XrPosef p = at(as[h], local, &a);
        CHECK(fabsf(g - 10) < 0.1f && fabsf(a - 10) < 0.1f && fabsf(p.position.y - 1.25f) < 1e-3f,
              "a remote headset's own grip and aim poses stay: %.1f %.1f", (double)g, (double)a);
        hold(h, 2, -20);
        at(gs[h], local, &g);
        at(as[h], local, &a);
        CHECK(fabsf(g + 20) < 0.1f && fabsf(a + 20) < 0.1f, "the DualSense's hand stays: %.1f %.1f", (double)g, (double)a);
    }
    poses_close();
    /* the app's Hand angle, 16 down: what Boxing Underdog's player had set */
    setenv("PW_PS5XR_GRIP_PITCH", "16", 1);
    setenv("PW_PS5XR_AIM_PITCH", "16", 1);
    poses_open();
    sync();
    check_sense("16 degrees down", 16);
    poses_close();
    printf(failures ? "hand pose: %d failure(s)\n" : "hand pose: ok (the aim pose is a Touch controller's, 60 degrees below the grip)\n", failures);
    return failures != 0;
}
