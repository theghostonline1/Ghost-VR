/*
 * Quad views (core/quads.h) through the whole runtime on the Mac's GPU: what a game is offered, where its sharp pictures
 * are, and the two blended into one, against the exact scene.
 *
 *   test_quads <dir> off|eyes|middle    dir: where its vr.ini is written
 *   test_quads <dir> die                a game that dies as it makes its instance (the bad-launch guard)
 *   test_quads <dir> cost <w> <h>       our GPU time a frame: whole pictures of w x h, then quad views as fine
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <sys/wait.h>
#include <unistd.h>
#define main layers_main /* the Vulkan half of test_layers.c */
#include "test_layers.c"
#undef main
#include "quads.h"
#include "xr_log.h"
#include "xr_set.h"

static ps5xr_session *S;
static bool quad_run;
static XrView v4[4];
static swapchain wide_, sharp_;
static XrCompositionLayerProjectionView p4[4];

static void settings(const char *dir, const char *lines)
{
    char a[600];
    snprintf(a, sizeof a, "%s/vr.ini", dir);
    FILE *f = fopen(a, "w");
    fputs(lines, f);
    fclose(f);
}

static bool offers(const char *name)
{
    XrExtensionProperties e[40];
    uint32_t n = 0;
    for (int i = 0; i < 40; i++)
        e[i] = (XrExtensionProperties){XR_TYPE_EXTENSION_PROPERTIES};
    XR(xrEnumerateInstanceExtensionProperties(NULL, 40, &n, e));
    for (uint32_t i = 0; i < n; i++)
        if (!strcmp(e[i].extensionName, name))
            return true;
    return false;
}

static XrResult instance(bool with_quads, uint32_t minor)
{
    const char *ext[] = {XR_KHR_VULKAN_ENABLE_EXTENSION_NAME, XR_VARJO_QUAD_VIEWS_EXTENSION_NAME,
                         XR_VARJO_FOVEATED_RENDERING_EXTENSION_NAME};
    XrInstanceCreateInfo ci = {XR_TYPE_INSTANCE_CREATE_INFO};
    strcpy(ci.applicationInfo.applicationName, "ghostvr quad test");
    ci.applicationInfo.apiVersion = XR_MAKE_VERSION(1, minor, 0);
    ci.enabledExtensionCount = with_quads ? 3 : 1;
    ci.enabledExtensionNames = ext;
    return xrCreateInstance(&ci, &xi);
}

static XrSpace space_of(XrReferenceSpaceType type, XrResult *r)
{
    XrReferenceSpaceCreateInfo rs = {XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    XrSpace sp = XR_NULL_HANDLE;
    rs.poseInReferenceSpace.orientation.w = 1;
    rs.referenceSpaceType = type;
    const XrResult got = xrCreateReferenceSpace(ss, &rs, &sp);
    if (r)
        *r = got;
    else
        XR(got);
    return sp;
}

static void session(XrViewConfigurationType vct)
{
    GET(xrGetVulkanGraphicsDeviceKHR);
    GET(xrGetVulkanGraphicsRequirementsKHR);
    XR(xrGetInstanceProcAddr(xi, PS5XR_SET_VULKAN_LOADER_NAME, (PFN_xrVoidFunction *)&set_loader));
    XR(set_loader(xi, vkGetInstanceProcAddr));
    XrGraphicsRequirementsVulkanKHR req = {XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN_KHR};
    XR(xrGetVulkanGraphicsRequirementsKHR_p(xi, sys, &req));
    VkPhysicalDevice phys;
    XR(xrGetVulkanGraphicsDeviceKHR_p(xi, sys, vki, &phys));
    vk_device(phys);
    const XrGraphicsBindingVulkanKHR gb = {XR_TYPE_GRAPHICS_BINDING_VULKAN_KHR, NULL, vki, vkp, vkd, qfam, 0};
    XrSessionCreateInfo sci = {XR_TYPE_SESSION_CREATE_INFO, &gb};
    sci.systemId = sys;
    XR(xrCreateSession(xi, &sci, &ss));
    XrEventDataBuffer ev = {XR_TYPE_EVENT_DATA_BUFFER};
    while (xrPollEvent(xi, &ev) == XR_SUCCESS)
        ev.type = XR_TYPE_EVENT_DATA_BUFFER;
    XrSessionBeginInfo bi = {XR_TYPE_SESSION_BEGIN_INFO};
    bi.primaryViewConfigurationType = vct;
    XR(xrBeginSession(ss, &bi));
    S = (ps5xr_session *)ss;
    quad_run = vct == XR_VIEW_CONFIGURATION_TYPE_PRIMARY_QUAD_VARJO;
    view_space = space_of(XR_REFERENCE_SPACE_TYPE_VIEW, NULL);
    stage_space = space_of(XR_REFERENCE_SPACE_TYPE_STAGE, NULL);
    eye_w = g_null.eye_w, eye_h = g_null.eye_h;
}

static void locate(XrTime t, const void *next, XrView *v)
{
    XrViewLocateInfo li = {XR_TYPE_VIEW_LOCATE_INFO, next};
    li.viewConfigurationType = quad_run ? XR_VIEW_CONFIGURATION_TYPE_PRIMARY_QUAD_VARJO : XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    li.displayTime = t;
    li.space = stage_space;
    XrViewState vs = {XR_TYPE_VIEW_STATE};
    uint32_t n;
    for (int i = 0; i < 4; i++)
        v[i].type = XR_TYPE_VIEW;
    XR(xrLocateViews(ss, &li, &vs, 4, &n, v));
    CHECK(n == (quad_run ? 4u : 2u), "%u views", n);
}

static void start_frame(const void *next)
{
    XrFrameWaitInfo wi = {XR_TYPE_FRAME_WAIT_INFO};
    XrFrameState st = {XR_TYPE_FRAME_STATE};
    XR(xrWaitFrame(ss, &wi, &st));
    XrFrameBeginInfo bi = {XR_TYPE_FRAME_BEGIN_INFO};
    XR(xrBeginFrame(ss, &bi));
    frame_time = st.predictedDisplayTime;
    locate(frame_time, next, v4);
}

static void tans(const XrFovf *f, double t[4])
{
    t[0] = tan(-(double)f->angleLeft), t[1] = tan((double)f->angleRight), t[2] = tan((double)f->angleUp), t[3] = tan(-(double)f->angleDown);
}

/* What there is to see in a direction: slow colours and a fine grain, one wave every `grain` of tangent. */
static double grain = 0.0125;
static bool flat_;
static void scene(double x, double y, double c[3])
{
    const double g = flat_ ? 0 : 0.5 * (sin(2 * M_PI * x / grain) + sin(2 * M_PI * y / grain));
    c[0] = flat_ ? 0.6 : 0.5 + 0.2 * sin(x * 3) + 0.2 * g;
    c[1] = flat_ ? 0.3 : 0.5 + 0.2 * sin(y * 4 + 1) + 0.2 * g;
    c[2] = flat_ ? 0.8 : 0.5 + 0.2 * cos(x * 2 - y * 3) - 0.2 * g;
}

/* Both eyes of a swapchain, drawn for the views v[0] and v[1]. */
static void paint(swapchain *sc, const XrView *v)
{
    uint32_t idx;
    XR(xrAcquireSwapchainImage(sc->h, NULL, &idx));
    XrSwapchainImageWaitInfo wi = {XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    wi.timeout = XR_INFINITE_DURATION;
    XR(xrWaitSwapchainImage(sc->h, &wi));
    uint8_t *px = malloc((size_t)sc->w * sc->h_ * 4);
    for (uint32_t e = 0; e < 2; e++) {
        double t[4], c[3];
        tans(&v[e].fov, t);
        for (uint32_t y = 0; y < sc->h_; y++)
            for (uint32_t x = 0; x < sc->w; x++) {
                scene(-t[0] + (x + 0.5) / sc->w * (t[0] + t[1]), t[2] - (y + 0.5) / sc->h_ * (t[2] + t[3]), c);
                uint8_t *o = px + ((size_t)y * sc->w + x) * 4;
                for (int k = 0; k < 3; k++)
                    o[k] = (uint8_t)(c[k] * 255 + 0.5);
                o[3] = 255;
            }
        upload(sc->img[idx], e, sc->w, sc->h_, px, 4);
    }
    free(px);
    XrSwapchainImageReleaseInfo ri = {XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    XR(xrReleaseSwapchainImage(sc->h, &ri));
}

static const uint8_t *finish(void)
{
    layer_proj = (XrCompositionLayerProjection){XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    layer_proj.space = stage_space;
    layer_proj.viewCount = quad_run ? 4 : 2;
    layer_proj.views = p4;
    for (uint32_t i = 0; i < layer_proj.viewCount; i++) {
        p4[i] = (XrCompositionLayerProjectionView){XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW};
        p4[i].pose = v4[i].pose;
        p4[i].fov = v4[i].fov;
        p4[i].subImage = whole(i < 2 ? &wide_ : &sharp_, i & 1);
    }
    const XrCompositionLayerBaseHeader *const ls[1] = {(const XrCompositionLayerBaseHeader *)&layer_proj};
    return end(ls, 1);
}

static const uint8_t *frame(const void *next)
{
    start_frame(next);
    paint(&wide_, v4);
    if (quad_run)
        paint(&sharp_, v4 + 2);
    return finish();
}

/* PSNR against the scene over the part of each eye that lies `in` parts of the sharp picture's half size around its
 * middle (in > 0), or outside all of it (in = 0). */
static double score(const uint8_t *out, double in)
{
    double sum = 0, n = 0;
    for (int e = 0; e < 2; e++) {
        double all[4], t[4], c[3];
        tans(&v4[e].fov, all);
        tans(&v4[2 + e].fov, t);
        const double mx = 0.5 * (t[1] - t[0]), my = 0.5 * (t[2] - t[3]), hx = 0.5 * (t[0] + t[1]), hy = 0.5 * (t[2] + t[3]);
        for (uint32_t y = eye_h / 10; y < eye_h * 9 / 10; y++)
            for (uint32_t x = eye_w / 10; x < eye_w * 9 / 10; x++) {
                const bool w = S->warp[e][0].strength > 0;
                const double u = (x + 0.5) / eye_w, v = (y + 0.5) / eye_h;
                const double tx = -all[0] + (w ? warp_u_of_w(&S->warp[e][0], u) : u) * (all[0] + all[1]);
                const double ty = all[2] - (w ? warp_u_of_w(&S->warp[e][1], v) : v) * (all[2] + all[3]);
                const double r = fmax(fabs(tx - mx) / hx, fabs(ty - my) / hy);
                if (in > 0 ? r > in : r < 1)
                    continue;
                scene(tx, ty, c);
                const uint8_t *o = pixel(out, e, x, y);
                for (int k = 0; k < 3; k++)
                    sum += (o[k] / 255.0 - c[k]) * (o[k] / 255.0 - c[k]);
                n += 3;
            }
    }
    return -10 * log10(sum / n + 1e-12);
}

/* Where the sharp parts are: around (x, y) as far as each eye's view goes, and of the planned size. */
static void parts_at(const char *what, double x, double y, double part)
{
    for (int e = 0; e < 2; e++) {
        double a[4], t[4];
        tans(&v4[e].fov, a);
        tans(&v4[2 + e].fov, t);
        const double w = t[0] + t[1], h = t[2] + t[3], W = a[0] + a[1], H = a[2] + a[3];
        const double cx = fmin(fmax(x, -a[0] + w / 2), a[1] - w / 2), cy = fmin(fmax(y, -a[3] + h / 2), a[2] - h / 2);
        CHECK(fabs(w / W - part) < 1e-4 && fabs(h / H - part) < 1e-4, "%s: eye %d: %.4f x %.4f of the view", what, e, w / W, h / H);
        CHECK(fabs((t[1] - t[0]) / 2 - cx) < w / sharp_.w && fabs((t[2] - t[3]) / 2 - cy) < h / sharp_.h_,
              "%s: eye %d: around %.4f %.4f, not %.4f %.4f", what, e, (t[1] - t[0]) / 2, (t[2] - t[3]) / 2, cx, cy);
        CHECK(t[0] <= a[0] + 1e-5 && t[1] <= a[1] + 1e-5 && t[2] <= a[2] + 1e-5 && t[3] <= a[3] + 1e-5, "%s: eye %d: past the view", what, e);
        CHECK(!memcmp(&v4[e].pose, &v4[2 + e].pose, sizeof v4[e].pose), "%s: eye %d: another pose", what, e);
    }
}

static void later(double s) { g_null.ahead_us += (uint64_t)(s * 1e6); }
static void follow(double s) /* frames for that long, each a 90th */
{
    for (int i = 0; i < (int)(s * 90); i++) {
        start_frame(NULL);
        finish();
        later(1 / 90.0);
    }
    start_frame(NULL);
}

static void geometry(void)
{
    const float tan[4] = {1.8f, 1.0f, 1.2f, 1.3f};
    float out[4];
    for (int i = 0; i < 20000; i++) {
        const float at[2] = {(float)(rand() % 6001 - 3000) / 1000.0f, (float)(rand() % 6001 - 3000) / 1000.0f};
        const float part = 0.2f + (float)(rand() % 80) / 100.0f;
        const uint32_t px = 64u + (uint32_t)(rand() % 200) * 16u;
        quads_part(out, tan, at, part, px, px);
        const float w = out[0] + out[1], h = out[2] + out[3], step = w / (float)px;
        const float n = -out[0] / step;
        CHECK(fabsf(w - 2.8f * part) < 1e-5f && fabsf(h - 2.5f * part) < 1e-5f, "a part of %.3f x %.3f", (double)w, (double)h);
        CHECK(out[0] <= tan[0] + 1e-5f && out[1] <= tan[1] + 1e-5f && out[2] <= tan[2] + 1e-5f && out[3] <= tan[3] + 1e-5f, "past the view");
        CHECK(fabsf(n - roundf(n)) < 2e-2f || 2.5f - h < 2.5f * part / (float)px || 2.8f - w < 2 * step, "not in whole texels: %.4f", (double)n);
        if (failures)
            break;
    }
    CHECK(quads_px(3400, 0.4f) == 1360 && quads_px(2000, 0.33f) == 656 && quads_px(10, 0.5f) == 64, "sizes");
}

/* The eyes the game draws from, told once a session: how far apart, beside the headset's IPD, and where their middle is
 * in the space it asked in (Gal*Gun 2 692: "some menus shows too much closer to the player", and its log didn't say) */
static void views_told(void)
{
    static char log[65536];
    const char *want = "views: the game's eyes are 63.0 mm apart (the headset's IPD 63.0 mm), turned 0.0 degrees from each other; "
                       "their middle is +0.00 m right, +1.60 m up, +0.00 m back in the stage space it asks in";
    frame(NULL);
    ps5xr_log_tail(log, sizeof log);
    unsigned n = 0, all = 0;
    for (const char *p = log; (p = strstr(p, want)); p++)
        n++;
    for (const char *p = log; (p = strstr(p, "views: the game's eyes")); p++)
        all++;
    const char *line = strstr(log, "views: the game");
    CHECK(n == 1 && all == 1, "the game's eyes told once, 63 mm apart, 1.6 m above the stage floor: %u of %u lines (%.*s)", n, all,
          line ? (int)strcspn(line, "\n") : 4, line ? line : "none");
}

static int run(const char *dir, const char *how)
{
    const bool off = !strcmp(how, "off"), eyes = !strcmp(how, "eyes");
    char mark[600];
    snprintf(mark, sizeof mark, "%s/vr-trial.txt", dir);
    settings(dir, off ? "" : eyes ? "quads = 1\n" : "quads = 2\nquaddetail = 2\n");
    vk_init();
    CHECK(offers(XR_VARJO_QUAD_VIEWS_EXTENSION_NAME) == !off && offers(XR_VARJO_FOVEATED_RENDERING_EXTENSION_NAME) == !off, "the extensions");
    if (off)
        CHECK(instance(true, 0) == XR_ERROR_EXTENSION_NOT_PRESENT, "an instance with an extension that isn't offered");
    XR(instance(eyes, eyes ? 0 : 1)); /* the middle: as an OpenXR 1.1 game, without any extension */
    CHECK((access(mark, F_OK) == 0) == !off, "the guard is %s", off ? "there" : "missing");
    XrSystemGetInfo gi = {XR_TYPE_SYSTEM_GET_INFO};
    gi.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    XR(xrGetSystem(xi, &gi, &sys));
    XrSystemFoveatedRenderingPropertiesVARJO fp = {XR_TYPE_SYSTEM_FOVEATED_RENDERING_PROPERTIES_VARJO};
    XrSystemProperties sp = {XR_TYPE_SYSTEM_PROPERTIES, &fp};
    XR(xrGetSystemProperties(xi, sys, &sp));
    CHECK(fp.supportsFoveatedRendering == (eyes ? XR_TRUE : XR_FALSE), "supportsFoveatedRendering %d", fp.supportsFoveatedRendering);
    XrViewConfigurationType types[4];
    uint32_t n = 0;
    XR(xrEnumerateViewConfigurations(xi, sys, 4, &n, types));
    CHECK(off ? n == 1 && types[0] == XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO
              : n == 2 && types[0] == XR_VIEW_CONFIGURATION_TYPE_PRIMARY_QUAD_VARJO && types[1] == XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, "%u view configurations", n);
    XrViewConfigurationView vv[4], st[2] = {{XR_TYPE_VIEW_CONFIGURATION_VIEW}, {XR_TYPE_VIEW_CONFIGURATION_VIEW}};
    for (int i = 0; i < 4; i++)
        vv[i] = (XrViewConfigurationView){XR_TYPE_VIEW_CONFIGURATION_VIEW};
    XR(xrEnumerateViewConfigurationViews(xi, sys, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 2, &n, st));
    const XrResult q = xrEnumerateViewConfigurationViews(xi, sys, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_QUAD_VARJO, 4, &n, vv);
    if (off) {
        CHECK(q == XR_ERROR_VIEW_CONFIGURATION_TYPE_UNSUPPORTED, "quad views: %d", q);
        session(XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO);
        XrResult r;
        space_of(XR_REFERENCE_SPACE_TYPE_COMBINED_EYE_VARJO, &r);
        CHECK(r == XR_ERROR_REFERENCE_SPACE_UNSUPPORTED, "the eyes' space: %d", r);
        printf("test_quads off: %s\n", failures ? "FAILED" : "all ok");
        return failures != 0;
    }
    XR(q);
    const quads_plan plan = quads_for(eyes ? QUADS_EYES : QUADS_MIDDLE, eyes ? 0 : 2);
    CHECK(n == 4 && vv[0].recommendedImageRectWidth == quads_px(st[0].recommendedImageRectWidth, plan.wide) &&
              vv[3].recommendedImageRectHeight == quads_px(st[0].recommendedImageRectHeight, plan.part), "the views' sizes");
    session(XR_VIEW_CONFIGURATION_TYPE_PRIMARY_QUAD_VARJO);
    const uint32_t W = st[0].recommendedImageRectWidth, H = st[0].recommendedImageRectHeight;
    wide_ = make_swapchain(VK_FORMAT_R8G8B8A8_UNORM, vv[0].recommendedImageRectWidth, vv[0].recommendedImageRectHeight, 2, 0);
    sharp_ = make_swapchain(VK_FORMAT_R8G8B8A8_UNORM, vv[2].recommendedImageRectWidth, vv[2].recommendedImageRectHeight, 2, 0);
    printf("  whole %ux%u, wide %ux%u, sharp %ux%u: %.0f%% of the pixels\n", W, H, wide_.w, wide_.h_, sharp_.w, sharp_.h_,
           100.0 * (wide_.w * wide_.h_ + sharp_.w * sharp_.h_) / (W * H));

    /* no eyes to follow yet (or ever): the middle */
    const uint8_t *out = frame(NULL);
    parts_at("at the start", 0, 0, (double)plan.part);
    const double in = score(out, 0.78), outside = score(out, 0);
    printf("  inside %.1f dB, outside %.1f dB\n", in, outside);
    CHECK(in > outside + (eyes ? 8 : 6) && in > 30, "the sharp part: %.1f dB inside, %.1f outside", in, outside);
    CHECK(abs((int)S->app_w - (int)W) < 24 && abs((int)S->app_h - (int)H) < 24, "the game's size reads %ux%u", S->app_w, S->app_h);
    CHECK(S->perf.comp_gpu_ms >= 0, "no GPU time");
    views_told();
    flat_ = true; /* the same colour in both pictures: no trace of where they meet */
    out = frame(NULL);
    for (uint32_t i = 0; i < 2 * eye_w * eye_h; i++)
        if (abs(out[i * 4] - 153) > 1 || abs(out[i * 4 + 1] - 77) > 1 || abs(out[i * 4 + 2] - 204) > 1) {
            CHECK(0, "a seam at %u, %u: %d %d %d", i % (2 * eye_w), i / (2 * eye_w), out[i * 4], out[i * 4 + 1], out[i * 4 + 2]);
            break;
        }
    flat_ = false;

    if (eyes) {
        XrSpace look = space_of(XR_REFERENCE_SPACE_TYPE_COMBINED_EYE_VARJO, NULL);
        uint32_t kinds = 0;
        XR(xrEnumerateReferenceSpaces(ss, 0, &kinds, NULL));
        CHECK(kinds == 4, "%u spaces", kinds); /* view, local, stage, the eyes' (OpenXR 1.0 without local floor) */
        XrSpaceLocation l = {XR_TYPE_SPACE_LOCATION};
        XR(xrLocateSpace(look, view_space, frame_time, &l));
        CHECK(l.locationFlags == 0, "eyes that aren't tracked have a pose");
        g_null.gaze = 1, g_null.gaze_at[0] = 0.25f, g_null.gaze_at[1] = -0.15f;
        follow(0.4);
        parts_at("looking aside", 0.25, -0.15, (double)plan.part);
        paint(&wide_, v4), paint(&sharp_, v4 + 2);
        out = finish();
        printf("  looking aside: inside %.1f dB\n", score(out, 0.78));
        CHECK(score(out, 0.78) > in - 1, "looking aside: %.1f dB", score(out, 0.78));
        /* one place a display time, however often it is asked */
        start_frame(NULL);
        XrView again[4];
        g_null.gaze_at[0] = -0.6f;
        later(0.02);
        locate(frame_time, NULL, again);
        CHECK(!memcmp(&again[2].fov, &v4[2].fov, sizeof again[2].fov), "another place for the same time");
        finish();
        g_null.gaze_at[0] = 3, g_null.gaze_at[1] = 3;
        follow(0.1);
        parts_at("as far as it goes", 3, 3, (double)plan.part);
        finish();
        /* a blink keeps it, eyes lost for longer let go */
        g_null.gaze_at[0] = 0.25f, g_null.gaze_at[1] = -0.15f;
        follow(0.2);
        finish();
        g_null.gaze = 0;
        follow(0.15);
        parts_at("in a blink", 0.25, -0.15, (double)plan.part);
        finish();
        follow(1.2);
        parts_at("eyes lost", 0, 0, (double)plan.part);
        finish();
        /* the game asks for the middle */
        g_null.gaze = 1;
        follow(0.4);
        finish();
        XrViewLocateFoveatedRenderingVARJO still = {XR_TYPE_VIEW_LOCATE_FOVEATED_RENDERING_VARJO};
        start_frame(&still);
        parts_at("the game wants it still", 0, 0, (double)plan.part);
        finish();
        still.foveatedRenderingActive = XR_TRUE;
        start_frame(&still);
        parts_at("the game follows", 0.25, -0.15, (double)plan.part);
        /* a game that names the field of view of another frame (DCS World): laid where it was drawn all the same */
        paint(&wide_, v4), paint(&sharp_, v4 + 2);
        XrView was[4];
        memcpy(was, v4, sizeof was);
        for (int e = 0; e < 2; e++)
            v4[2 + e].fov.angleLeft -= 0.2f, v4[2 + e].fov.angleRight -= 0.2f;
        out = finish();
        memcpy(v4, was, sizeof v4);
        CHECK(score(out, 0.78) > in - 1, "another field of view named: %.1f dB", score(out, 0.78));
        /* and one that shows its last frame again, with its own views: those are right */
        start_frame(NULL);
        paint(&wide_, v4), paint(&sharp_, v4 + 2);
        finish();
        memcpy(was, v4, sizeof was);
        g_null.head.pos[0] += 0.05f, g_null.gaze_at[0] = -0.3f;
        later(0.011);
        start_frame(NULL);
        memcpy(v4, was, sizeof v4);
        out = finish();
        CHECK(score(out, 0.78) > in - 1, "the last frame again: %.1f dB", score(out, 0.78));
    }

    /* sharpening works on the sharp part, where the detail is, and leaves the wide one */
    start_frame(NULL);
    paint(&wide_, v4), paint(&sharp_, v4 + 2);
    out = finish();
    uint8_t *plain = malloc((size_t)eye_w * eye_h * 8);
    memcpy(plain, out, (size_t)eye_w * eye_h * 8);
    XrView was[4];
    memcpy(was, v4, sizeof was);
    float v[VRSET_N];
    memcpy(v, set_values(), sizeof v);
    for (int pass = 0; pass < 2; pass++) { /* sharpened; then also with an upscaler and graded */
        v[VRSET_SHARPEN] = 1;
        v[VRSET_UPSCALE] = pass ? 3 : 0;
        set_try(v);
        start_frame(NULL);
        memcpy(v4, was, sizeof v4); /* the same picture: only the setting is new */
        out = finish();
        size_t inside = 0, beside = 0;
        for (int e = 0; e < 2; e++) {
            double a[4], t[4];
            tans(&v4[e].fov, a);
            tans(&v4[2 + e].fov, t);
            for (uint32_t y = 0; y < eye_h; y++)
                for (uint32_t x = 0; x < eye_w; x++) {
                    const bool w = S->warp[e][0].strength > 0;
                    const double u = (x + 0.5) / eye_w, q_ = (y + 0.5) / eye_h;
                    const double tx = -a[0] + (w ? warp_u_of_w(&S->warp[e][0], u) : u) * (a[0] + a[1]);
                    const double ty = a[2] - (w ? warp_u_of_w(&S->warp[e][1], q_) : q_) * (a[2] + a[3]);
                    const bool part = tx > -t[0] && tx < t[1] && ty > -t[3] && ty < t[2];
                    const size_t at = ((size_t)y * 2 * eye_w + (size_t)e * eye_w + x) * 4;
                    int d = 0;
                    for (int k = 0; k < 3; k++)
                        d = abs(out[at + (size_t)k] - plain[at + (size_t)k]) > d ? abs(out[at + (size_t)k] - plain[at + (size_t)k]) : d;
                    inside += part && d > 2;
                    beside += !part && d > 1;
                }
        }
        CHECK(inside > 1000 && beside == 0, "sharpened (%d): %zu pixels inside, %zu beside", pass, inside, beside);
    }
    free(plain);
    set_try(NULL);
    XR(xrDestroySession(ss));
    XR(xrDestroyInstance(xi));
    CHECK(access(mark, F_OK) != 0, "the game ended well: the guard should be gone");
    printf("test_quads %s: %s\n", how, failures ? "FAILED" : "all ok");
    return failures != 0;
}

/* What the upscaler DLL in the game's process is told (core/upscale.h, pc/upscale) */
static int ask(const char *dir)
{
    settings(dir, "");
    gvr_upscale a = {.size = sizeof a, .say = "a line for the log"};
    CHECK(!sess_upscaler(), "nobody asked yet");
    CHECK(sess_upscale(NULL) == -1 && sess_upscale(&(gvr_upscale){.size = 8}) == -1, "a question that makes no sense");
    CHECK(sess_upscale(&a) == 0 && !a.running && !a.say[0] && a.backend == 0 && a.where == UP_EYES && sess_upscaler(), "before the game's session");
    vk_init();
    XR(instance(false, 0));
    XrSystemGetInfo gi = {XR_TYPE_SYSTEM_GET_INFO};
    gi.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    XR(xrGetSystem(xi, &gi, &sys));
    g_null.gaze = 0;
    session(XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO);
    wide_ = make_swapchain(VK_FORMAT_R8G8B8A8_UNORM, 256, 256, 2, 0);
    const double middle = (double)up_share(UP_MIDDLE, 0), balanced = (double)up_share(UP_EYES, 0);
    start_frame(NULL);
    paint(&wide_, v4);
    CHECK(sess_upscale(&a) == 0 && a.running && fabs((double)a.part - balanced) < 1e-6 && fabs((double)a.aspect - (double)eye_w / eye_h) < 0.02, "running, part %.2f, aspect %.2f", (double)a.part, (double)a.aspect);
    float ahead[2][2];
    for (int e = 0; e < 2; e++) { /* straight ahead as the game's own view has it */
        double t[4];
        tans(&v4[e].fov, t);
        ahead[e][0] = a.at[e][0], ahead[e][1] = a.at[e][1];
        CHECK(fabs((double)a.at[e][0] - t[0] / (t[0] + t[1])) < 1e-4 && fabs((double)a.at[e][1] - t[2] / (t[2] + t[3])) < 1e-4, "eye %d: straight ahead at %.3f %.3f", e, (double)a.at[e][0], (double)a.at[e][1]);
    }
    CHECK(ahead[0][0] > ahead[1][0] + 0.05f, "the left eye's straight ahead lies further right: %.3f %.3f", (double)ahead[0][0], (double)ahead[1][0]);
    g_null.gaze = 1, g_null.gaze_at[0] = 0.25f, g_null.gaze_at[1] = -0.15f;
    follow(0.5);
    sess_upscale(&a);
    for (int e = 0; e < 2; e++) {
        double t[4];
        tans(&v4[e].fov, t);
        CHECK(fabs((double)a.at[e][0] - (t[0] + 0.25) / (t[0] + t[1])) < 0.01 && fabs((double)a.at[e][1] - (t[2] + 0.15) / (t[2] + t[3])) < 0.01, "eye %d looks aside: %.3f %.3f", e, (double)a.at[e][0], (double)a.at[e][1]);
    }
    g_null.gaze = 0;
    for (int i = 0; i < 120; i++) /* a game asks for every picture */
        finish(), follow(0.012), sess_upscale(&a);
    CHECK(fabsf(a.at[0][0] - ahead[0][0]) < 0.01f && fabsf(a.at[1][1] - ahead[1][1]) < 0.01f, "eyes lost: straight ahead again, %.3f for %.3f, %.3f for %.3f", (double)a.at[0][0], (double)ahead[0][0], (double)a.at[1][1], (double)ahead[1][1]);
    g_null.gaze = 1;
    follow(0.5);
    float v[VRSET_N];
    memcpy(v, set_values(), sizeof v);
    v[VRSET_UPSCALER] = 2, v[VRSET_UPWHERE] = UP_MIDDLE;
    set_try(v);
    sess_upscale(&a);
    CHECK(a.backend == 2 && up_picked(a.backend) == UP_FSR3 && a.where == UP_MIDDLE && fabs((double)a.part - middle) < 1e-6 && fabsf(a.at[0][0] - ahead[0][0]) < 1e-5f, "FSR 3 in the middle, while the game runs");
    v[VRSET_UPWHERE] = UP_WHOLE, v[VRSET_UPPART] = 1;
    set_try(v);
    sess_upscale(&a);
    CHECK(a.part == 1.0f, "the whole picture: %.2f", (double)a.part);
    v[VRSET_UPWHERE] = UP_EYES;
    set_try(v);
    sess_upscale(&a);
    CHECK(fabs((double)a.part - (double)up_share(UP_EYES, 1)) < 1e-6, "a smaller part: %.2f", (double)a.part);
    finish();
    set_try(NULL);
    XR(xrDestroySession(ss));
    CHECK(sess_upscale(&a) == 0 && !a.running, "after the session");
    XR(xrDestroyInstance(xi));
    printf("test_quads ask: %s\n", failures ? "FAILED" : "all ok");
    return failures != 0;
}

/* The Graphics settings are in the game's engine from its start (the app writes them for UEVR and Unreal): on trial as
 * soon as the game asks for OpenXR, and off at the next start when it died before it drew. */
static int engine(const char *dir)
{
    char mark[600], said[16] = "";
    snprintf(mark, sizeof mark, "%s/vr-trial.txt", dir);
    remove(mark);
    settings(dir, "shadows = 1\n");
    vk_init();
    XR(instance(false, 0));
    CHECK(access(mark, F_OK) == 0, "not on trial from the start");
    XR(xrDestroyInstance(xi));
    CHECK(access(mark, F_OK) != 0, "a game that only looked whether there is a headset leaves a mark");
    for (int i = 0; i < 2; i++) {
        if (fork() == 0) { /* dies with its instance up, twice */
            (void)set_early(VRSET_QUADS);
            _exit(1);
        }
        int st;
        wait(&st);
    }
    FILE *f = fopen(mark, "rb");
    CHECK(f && fread(said, 1, sizeof said - 1, f) >= 10 && said[9] == 'b', "not off after a crash: %s", said);
    if (f)
        fclose(f);
    printf("test_quads engine: %s\n", failures ? "FAILED" : "all ok");
    return failures != 0;
}

static int cost(const char *dir, uint32_t w, uint32_t h)
{
    char mark[600];
    snprintf(mark, sizeof mark, "%s/vr-trial.txt", dir);
    remove(mark);
    settings(dir, "quads = 1\n");
    vk_init();
    XR(instance(true, 0));
    XrSystemGetInfo gi = {XR_TYPE_SYSTEM_GET_INFO};
    gi.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    XR(xrGetSystem(xi, &gi, &sys));
    session(XR_VIEW_CONFIGURATION_TYPE_PRIMARY_QUAD_VARJO);
    const quads_plan plan = quads_for(QUADS_EYES, 0);
    for (int q = 0; q < 2; q++) {
        quad_run = q;
        wide_ = make_swapchain(VK_FORMAT_R8G8B8A8_UNORM, q ? quads_px(w, plan.wide) : w, q ? quads_px(h, plan.wide) : h, 2, 0);
        if (q)
            sharp_ = make_swapchain(VK_FORMAT_R8G8B8A8_UNORM, quads_px(w, plan.part), quads_px(h, plan.part), 2, 0);
        start_frame(NULL);
        paint(&wide_, v4);
        if (q)
            paint(&sharp_, v4 + 2);
        finish();
        double best = 1e9;
        for (int i = 0; i < 40; i++) {
            start_frame(NULL);
            finish();
            best = i > 8 ? fmin(best, (double)S->perf.comp_gpu_ms) : best;
        }
        printf("  %-12s %.2f ms, output %ux%u an eye\n", q ? "quad views" : "whole", best, eye_w, eye_h);
    }
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 3)
        return 2;
    setenv("PW_PS5XR_VR_DIR", argv[1], 1);
    if (!strcmp(argv[2], "cost"))
        return cost(argv[1], (uint32_t)atoi(argv[3]), (uint32_t)atoi(argv[4]));
    if (!strcmp(argv[2], "ask"))
        return ask(argv[1]);
    if (!strcmp(argv[2], "engine"))
        return engine(argv[1]);
    if (!strcmp(argv[2], "die")) {
        const bool there = offers(XR_VARJO_QUAD_VIEWS_EXTENSION_NAME);
        printf("%s", there ? "on" : "off");
        fflush(stdout);
        if (there)
            (void)instance(true, 0);
        _exit(1);
    }
    geometry();
    return run(argv[1], argv[2]);
}
