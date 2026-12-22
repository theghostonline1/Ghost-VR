/*
 * view_width (xr_instance.c, xr_session.c): the share of the headset's width a game draws, the app's Picture width. PS5XR
 * hosted with the null PS VR2, whose eyes see PS VR2's 61.5 degrees outwards and 43.4 inwards. Borderlands 2 VR puts its
 * crosshair by the size of its picture (690 "crossair 20* deg off to the right", 699 "crossair and aim mismatch"), and on
 * a Quest its players line it up with Virtual Desktop's Horizontal FOV Tangent, which this is for PS VR2.
 *
 *   unset        the game's eyes and its picture's size are what they were
 *   0.88         both sides' tangents and the width are 88%, up and down and the height stay; straight ahead is at the
 *                same place in the picture and a degree has as many pixels as before
 *   nonsense     a share under 60%, over all of it or no number at all changes nothing
 * What the headset shows of it (the same tangents reach Hmd2) is pc_layers' with the same setting.
 */
#define main reattach_main
#include "test_reattach.c"
#undef main

typedef struct {
    uint32_t w, h;
    float tan[2][4]; /* left, right, up, down */
} eyes_seen;

static eyes_seen look(const char *width)
{
    if (width)
        setenv("PW_PS5XR_VIEW_WIDTH", width, 1);
    else
        unsetenv("PW_PS5XR_VIEW_WIDTH");
    xr_open(0);
    eyes_seen e;
    memset(&e, 0, sizeof e);
    XrViewConfigurationView v[2] = {{XR_TYPE_VIEW_CONFIGURATION_VIEW}, {XR_TYPE_VIEW_CONFIGURATION_VIEW}};
    uint32_t n = 0;
    XR(xrEnumerateViewConfigurationViews(xi, PS5XR_SYSTEM_ID, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 2, &n, v));
    CHECK(n == 2 && v[0].recommendedImageRectWidth == v[1].recommendedImageRectWidth, "two eyes of one size");
    e.w = v[0].recommendedImageRectWidth, e.h = v[0].recommendedImageRectHeight;
    XrReferenceSpaceCreateInfo ri = {XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    ri.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_STAGE;
    ri.poseInReferenceSpace.orientation.w = 1;
    XrSpace stage;
    XR(xrCreateReferenceSpace(ss, &ri, &stage));
    XrViewLocateInfo li = {XR_TYPE_VIEW_LOCATE_INFO};
    li.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    li.displayTime = (XrTime)psvr2_now_us() * 1000;
    li.space = stage;
    XrViewState st = {XR_TYPE_VIEW_STATE};
    XrView views[2] = {{XR_TYPE_VIEW}, {XR_TYPE_VIEW}};
    XR(xrLocateViews(ss, &li, &st, 2, &n, views));
    for (int i = 0; i < 2; i++) {
        e.tan[i][0] = tanf(-views[i].fov.angleLeft), e.tan[i][1] = tanf(views[i].fov.angleRight);
        e.tan[i][2] = tanf(views[i].fov.angleUp), e.tan[i][3] = tanf(-views[i].fov.angleDown);
    }
    XR(xrDestroySession(ss));
    XR(xrDestroyInstance(xi));
    return e;
}

static bool same(const eyes_seen *a, const eyes_seen *b)
{
    bool ok = a->w == b->w && a->h == b->h;
    for (int i = 0; i < 8; i++)
        ok = ok && fabsf(a->tan[0][i] - b->tan[0][i]) < 1e-5f;
    return ok;
}

int main(void)
{
    vk_init();
    const eyes_seen all = look(NULL);
    CHECK(all.w && fabsf(all.tan[0][0] - 1.8418f) < 1e-3f && fabsf(all.tan[0][1] - 0.9472f) < 1e-3f, "PS VR2's own eyes: %.4f %.4f",
          (double)all.tan[0][0], (double)all.tan[0][1]);
    const eyes_seen part = look("0.88");
    CHECK(abs((int)part.w - (int)lroundf((float)all.w * 0.88f)) <= 1 && !(part.w & 1), "88%% wide: %u of %u pixels", part.w, all.w);
    CHECK(part.h == all.h, "as high as before: %u of %u", part.h, all.h);
    for (int e = 0; e < 2; e++) {
        for (int side = 0; side < 4; side++) {
            const float want = all.tan[e][side] * (side < 2 ? 0.88f : 1.0f);
            CHECK(fabsf(part.tan[e][side] - want) < 1e-4f, "eye %d side %d sees %.4f, %.4f asked", e, side, (double)part.tan[e][side],
                  (double)want);
        }
        CHECK(fabsf(part.tan[e][0] / (part.tan[e][0] + part.tan[e][1]) - all.tan[e][0] / (all.tan[e][0] + all.tan[e][1])) < 1e-4f,
              "eye %d: straight ahead stays at its place in the picture", e);
        CHECK(fabsf((float)part.w / (part.tan[e][0] + part.tan[e][1]) / ((float)all.w / (all.tan[e][0] + all.tan[e][1])) - 1) < 1e-3f,
              "eye %d: as many pixels a degree", e);
    }
    static const char *const nonsense[] = {"1", "1.2", "0.3", "0", "-1", "wide"};
    for (unsigned i = 0; i < sizeof nonsense / sizeof *nonsense; i++) {
        const eyes_seen odd = look(nonsense[i]);
        CHECK(same(&odd, &all), "view_width = %s changes nothing", nonsense[i]);
    }
    printf(failures ? "view width: %d failure(s)\n" : "view width: ok (the width and both sides' tangents by the same share)\n", failures);
    return failures != 0;
}
