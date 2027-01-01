/*
 * QSSR in every VR game (xr_qssr.c) through the whole runtime on the Mac's GPU, with a stand-in for Sony's library that
 * checks what it is given (the picture, the motion, the place in the pixel) against a scene with an exact answer
 * (qssr_room.h), and gives back the exact finished picture: what the headset then shows says whether that is laid where it
 * belongs.
 *
 *   test_qssr_stage <dir> whole|walk|turn|part|quads|late|once|sizes|deep|refuse|turns|short|off     dir: where its vr.ini is written
 *   test_qssr_stage <dir> dump <file> <frames> [noshift|walk]   the library's inputs and the exact pictures (tests/qssr/room.c)
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#define PS5XR_QSSR 1
#include <pthread.h>
#include <unistd.h>
#define main layers_main /* the Vulkan half of test_layers.c */
#include "test_layers.c"
#undef main
#include "xr_made.h"
#include "../../pc/ps5xr/runtime/src/xr_qssr.c"
#include "qssr_room.h"
#include "xr_log.h"

static ps5xr_session *S;
static bool quad_run;
static XrView v4[4], past[3][4]; /* this frame's views; the ones of the frames before */
static swapchain wide_, sharp_, other_; /* other_: the right eye's own, for a game that draws one eye a frame */
static XrCompositionLayerProjectionView p4[4];
static int view_n = 2;

/* -- the stand-in ---------------------------------------------------------------------------------------------------------- */
typedef struct { room_eye eye; double drawn[4], meant[4]; } seen_view; /* tangents of the part QSSR gets */
static seen_view now_v[2], was_v[2];
static float drawn_tan[2][4];     /* what the game really drew the pictures with */
static struct {
    int needs, makes, frees, draws, sends, alive, resets;
    bool refuse, exact, silent;
    int have;
    qssr_ask ask[2];
    double off, bad, lost, jitter, thing_lost, thing_off; /* the last picture's: mean error of the motion in pixels, share over half a pixel; ... */
    uint32_t in[2], out[2], most[2], work; /* most, work: what the last context was made for */
    uint64_t mb; /* what all of the network takes */
} M = {.mb = 90};
static FILE *dump_to;

static double half_of(uint16_t h)
{
    const int e = h >> 10 & 31, m = h & 1023;
    const double v = e == 31 ? (m ? NAN : 65536) : e ? ldexp(1024 + m, e - 25) : ldexp(m, -24);
    return h & 0x8000 ? -v : v;
}
static uint8_t *texture_at(const uint32_t t[8], uint32_t *w, uint32_t *h)
{
    *w = ((t[1] >> 30) | (t[2] & 0xFFF) << 2) + 1, *h = (t[2] >> 14 & 0x3FFF) + 1;
    return (uint8_t *)(uintptr_t)((uint64_t)(t[1] & 0xFF) << 40 | (uint64_t)t[0] << 8);
}
static double ray(const double t[4], int axis, double u) { return axis ? t[2] - u * (t[2] + t[3]) : u * (t[0] + t[1]) - t[0]; } /* right, up */
static double unray(const double t[4], int axis, double x) { return axis ? (t[2] - x) / (t[2] + t[3]) : (x + t[0]) / (t[0] + t[1]); }

/* rows of a picture on every core */
typedef struct { void (*row)(int y, void *with); void *with; int rows; _Atomic int next; } rows_job;
static void *rows_run(void *a)
{
    rows_job *j = a;
    for (int y; (y = j->next++) < j->rows;)
        j->row(y, j->with);
    return NULL;
}
static void rows(int n, void (*row)(int, void *), void *with)
{
    rows_job j = {row, with, n, 0};
    pthread_t t[8];
    for (int i = 0; i < 8; i++)
        pthread_create(&t[i], NULL, rows_run, &j);
    for (int i = 0; i < 8; i++)
        pthread_join(t[i], NULL);
}
typedef struct { const seen_view *v; uint32_t w, h; uint16_t *px; size_t row; double x, y; } exact_job_;
static void exact_row(int y, void *with)
{
    const exact_job_ *j = with;
    const double dx = (j->v->meant[0] + j->v->meant[1]) / j->w, dy = -(j->v->meant[2] + j->v->meant[3]) / j->h;
    for (uint32_t x = 0; x < j->w; x++) {
        double c[3];
        room_area(&j->v->eye, ray(j->v->meant, 0, (double)x / j->w), ray(j->v->meant, 1, (double)y / j->h), dx, dy, 3, c);
        uint16_t *const o = (uint16_t *)(void *)((uint8_t *)j->px + (size_t)y * j->row) + x * 4;
        for (int k = 0; k < 3; k++)
            o[k] = half(room_light(c[k]));
        o[3] = 0x3C00;
    }
}

/* where in its pixel the game drew */
static void drawn_at(const seen_view *n, const uint32_t in[2], double j[2])
{
    for (int k = 0; k < 2; k++)
        j[k] = unray(n->meant, k, ray(n->drawn, k, 0.5)) * in[k] - 0.5 * in[k];
}
/* what a pixel shows, and where that was in the last picture: false: nowhere in it */
static bool moved_by(const seen_view *n, const seen_view *p, const uint32_t in[2], const double j[2], uint32_t x, uint32_t y, room_spot *s, double want[2])
{
    *s = room_look(&n->eye, ray(n->drawn, 0, (x + 0.5) / in[0]), ray(n->drawn, 1, (y + 0.5) / in[1]), (n->drawn[0] + n->drawn[1]) / in[0], (n->drawn[2] + n->drawn[3]) / in[1]);
    double at[3] = {s->at[0], s->at[1], s->at[2]}, t[2];
    want[0] = want[1] = 0;
    if (s->thing)
        at[0] += room_disc_was - room_disc[0];
    if (!room_see(&p->eye, at, t))
        return false;
    const double u = unray(p->meant, 0, t[0]), v = unray(p->meant, 1, t[1]);
    want[0] = u * in[0] - (x + 0.5 + j[0]), want[1] = v * in[1] - (y + 0.5 + j[1]);
    return u >= 0.01 && v >= 0.01 && u <= 0.99 && v <= 0.99;
}
static void check_inputs(int e)
{
    const qssr_ask *const a = &M.ask[e];
    uint32_t w, h, mw, mh, lw, lh;
    const uint8_t *const color = texture_at(a->t[QSSR_T_COLOR], &w, &h);
    const uint8_t *const motion_ = texture_at(a->t[QSSR_T_MOTION], &mw, &mh);
    const uint8_t *const lost_ = a->t[QSSR_T_LOST][3] ? texture_at(a->t[QSSR_T_LOST], &lw, &lh) : NULL;
    const uint32_t iw = a->in[0], ih = a->in[1];
    CHECK(w == mw && h == mh && iw <= w && ih <= h && iw * 5 >= a->out[0] && a->in[0] <= a->out[0] && a->in[1] <= a->out[1], "eye %d: sizes", e);
    const seen_view *const n = &now_v[e], *const p = &was_v[e];
    /* where in its pixel the game drew, and what QSSR is told of it (the other way round) */
    double j[2];
    drawn_at(n, a->in, j);
    const double told = fmax(fabs(j[0] + a->jitter[0]), fabs(j[1] + a->jitter[1]));
    M.jitter = fmax(M.jitter, told);
    static double by[8][3]; /* SAY=2: by surface: how many, error, share lost */
    memset(by, 0, sizeof by);
    double colour = 0, looked = 0, sum = 0, bad = 0, many = 0, lost = 0, thing = 0, thing_lost = 0, thing_off = 0;
    for (uint32_t y = 6; y < ih - 6; y += 3)
        for (uint32_t x = 6; x < iw - 6; x += 3) {
            room_spot s;
            double want[2];
            const bool there = moved_by(n, p, a->in, j, x, y, &s, want);
            const uint16_t *const c = (const uint16_t *)(const void *)(color + (size_t)y * qssr_row(QSSR_RGBA16F, w)) + x * 4;
            double worst = 0;
            for (int k = 0; k < 3; k++)
                worst = fmax(worst, fabs(room_shown(half_of(c[k])) - s.c[k]));
            colour += worst > 0.004, looked++; /* (a tile's edge can fall to either side) */
            if (a->reset || !there)
                continue;
            const bool gone = lost_ && lost_[(size_t)y * qssr_row(QSSR_R8, w) + x];
            const uint16_t *const m = (const uint16_t *)(const void *)(motion_ + (size_t)y * qssr_row(QSSR_RG16F, w)) + x * 2;
            const double off = hypot(half_of(m[0]) - want[0], half_of(m[1]) - want[1]);
            double *const b = by[s.thing ? 7 : s.wall];
            b[0]++, b[1] += gone ? 0 : fmin(off, 4), b[2] += gone;
            many++, lost += gone, thing += s.thing, thing_lost += s.thing && gone;
            if (!gone)
                sum += fmin(off, 4), bad += off > 0.5, thing_off += s.thing ? fmin(off, 4) : 0;
        }
    if (getenv("SAY") && atoi(getenv("SAY")) > 1 && many > 0) {
        static const char *const name[8] = {"far", "behind", "floor", "roof", "left", "right", "", "disc"};
        printf("      eye %d: ", e);
        for (int i = 0; i < 8; i++)
            if (by[i][0] > 200)
                printf(" %s %.0f%%: off %.3f lost %.0f%%;", name[i], by[i][0] / many * 100, by[i][1] / (by[i][0] - by[i][2] + 1), by[i][2] / by[i][0] * 100);
        printf("\n");
    }
    CHECK(colour < looked * 0.001, "eye %d: the picture is off in %.2f%% of its pixels", e, colour / looked * 100);
    if (many > 0)
        M.off = sum / (many - lost + 1), M.bad = bad / many, M.lost = lost / many, M.thing_lost = thing > 0 ? thing_lost / thing : 0, M.thing_off = thing > 0 ? thing_off / thing : 0;
}

/* everything a picture of the left eye takes, for the real library: sizes, jitter, four planes tight (the picture, the motion
 * found, the lost places, the true motion), the picture a game with endless samples would draw at the finished size */
typedef struct { const seen_view *n, *p; const uint32_t *in; double j[2]; uint16_t *to; } truth_job;
static void truth_row(int y, void *with)
{
    const truth_job *const j = with;
    for (uint32_t x = 0; x < j->in[0]; x++) {
        room_spot s;
        double want[2];
        moved_by(j->n, j->p, j->in, j->j, x, (uint32_t)y, &s, want);
        for (int k = 0; k < 2; k++)
            j->to[((size_t)y * j->in[0] + x) * 2 + (size_t)k] = (uint16_t)(half(fabs(want[k])) | (want[k] < 0) << 15);
    }
}
static void dump_ask(int e)
{
    const qssr_ask *const a = &M.ask[e];
    uint32_t w, h;
    if (e)
        return;
    const struct { uint32_t in[2], out[2], reset; float jitter[2]; } head = {{a->in[0], a->in[1]}, {a->out[0], a->out[1]}, a->reset, {a->jitter[0], a->jitter[1]}};
    fwrite(&head, sizeof head, 1, dump_to);
    static const int what[3] = {QSSR_T_COLOR, QSSR_T_MOTION, QSSR_T_LOST}, kind[3] = {QSSR_RGBA16F, QSSR_RG16F, QSSR_R8};
    for (int i = 0; i < 3; i++) {
        static const uint8_t none[8192];
        const uint8_t *const px = a->t[what[i]][3] ? texture_at(a->t[what[i]], &w, &h) : NULL;
        for (uint32_t y = 0; y < a->in[1]; y++)
            fwrite(px ? px + (size_t)y * qssr_row(kind[i], w) : none, qssr_bytes(kind[i]), a->in[0], dump_to);
    }
    uint16_t *const all = malloc((size_t)a->out[0] * a->out[1] * 8);
    truth_job t = {.n = &now_v[e], .p = a->reset ? &now_v[e] : &was_v[e], .in = a->in, .to = all};
    drawn_at(t.n, a->in, t.j);
    rows((int)a->in[1], truth_row, &t);
    fwrite(all, 4, (size_t)a->in[0] * a->in[1], dump_to);
    exact_job_ j = {.v = &now_v[e], .w = a->out[0], .h = a->out[1], .px = all, .row = (size_t)a->out[0] * 8};
    rows((int)a->out[1], exact_row, &j);
    fwrite(all, 8, (size_t)a->out[0] * a->out[1], dump_to);
    free(all);
}

void qssr_stop(void) {}
int32_t qssr_answer(qssr_ask *a)
{
    a->result = 0, a->say[0] = 0;
    switch (a->op) {
    case QSSR_OPEN: snprintf(a->say, sizeof a->say, "the stand-in is in"); break;
    case QSSR_NEED: M.needs++, a->bytes = (M.mb << 20) * (a->work >= QSSR_ALL ? 8 : a->work > QSSR_LEAST ? 4 : 1) / 8; break;
    case QSSR_MAKE:
        M.makes++, M.alive++, a->handle = (uint64_t)M.makes;
        memcpy(M.most, a->in, sizeof M.most), M.work = a->work;
        CHECK(a->in[0] && a->in[1] && a->in[0] <= a->out[0] && a->in[1] <= a->out[1] && a->work, "made for %ux%u, %u", a->in[0], a->in[1], a->work);
        break;
    case QSSR_FREE: M.frees++, M.alive--; break;
    case QSSR_DRAW:
        M.draws++;
        if (M.refuse) {
            snprintf(a->say, sizeof a->say, "the stand-in won't");
            return a->result = QSSR_E_LIBRARY;
        }
        CHECK(a->in[0] <= M.most[0] && a->in[1] <= M.most[1], "%ux%u for a network that may be no bigger than %ux%u", a->in[0], a->in[1], M.most[0], M.most[1]);
        M.ask[M.have++ & 1] = *a;
        M.resets += a->reset != 0;
        break;
    case QSSR_SEND:
        M.sends += M.have > 0;
        for (int e = 0; e < M.have && e < 2; e++) {
            const qssr_ask *const d = &M.ask[e];
            /* which part of the picture this is */
            const float *const whole_ = drawn_tan[e];
            float part[4], meant[4], back[4];
            if (quad_run) {
                sess_quad_part(S, sess_head(S, frame_time), e, meant);
            } else {
                xpose at;
                sess_eye_view(S, frame_time, e, &at, meant);
            }
            const uint32_t pw = (quad_run ? sharp_ : wide_).w, ph = (quad_run ? sharp_ : wide_).h_;
            const float px[2] = {(float)(S->qsr->part ? pw : d->in[0]), (float)(S->qsr->part ? ph : d->in[1])};
            const int32_t rect[4] = {(int32_t)((int64_t)S->qsr->corner[e][0] * (int)px[0] / 65536) * S->qsr->part,
                                     (int32_t)((int64_t)S->qsr->corner[e][1] * (int)px[1] / 65536) * S->qsr->part, (int32_t)d->in[0], (int32_t)d->in[1]};
            qsr_window(part, meant, px, rect), qsr_window(back, whole_, px, rect);
            for (int k = 0; k < 4; k++)
                now_v[e].meant[k] = (double)part[k], now_v[e].drawn[k] = (double)back[k];
            if (!M.silent)
                check_inputs(e);
            if (dump_to)
                dump_ask(e);
            uint32_t w, h;
            uint8_t *const o = texture_at(d->t[QSSR_T_OUT], &w, &h);
            M.in[0] = d->in[0], M.in[1] = d->in[1], M.out[0] = w, M.out[1] = h;
            if (M.exact) {
                exact_job_ j = {.v = &now_v[e], .w = w, .h = h, .px = (uint16_t *)(void *)o, .row = qssr_row(QSSR_RGBA16F, w)};
                rows((int)h, exact_row, &j);
            }
            was_v[e] = now_v[e];
        }
        M.have = 0;
        break;
    default: a->result = QSSR_E_ASK;
    }
    return a->result;
}

/* -- the game ---------------------------------------------------------------------------------------------------------------- */
static void settings(const char *dir, const char *lines)
{
    char a[600];
    snprintf(a, sizeof a, "%s/vr.ini", dir);
    FILE *f = fopen(a, "w");
    fprintf(f, "wearcentre = 0\n%s", lines); /* (centring itself moves the room by the clock on the wall) */
    fclose(f);
}
static void start(bool quads)
{
    vk_init();
    const char *ext[] = {XR_KHR_VULKAN_ENABLE_EXTENSION_NAME, XR_VARJO_QUAD_VIEWS_EXTENSION_NAME, XR_VARJO_FOVEATED_RENDERING_EXTENSION_NAME};
    XrInstanceCreateInfo ci = {XR_TYPE_INSTANCE_CREATE_INFO};
    strcpy(ci.applicationInfo.applicationName, "ghostvr qssr test");
    ci.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 0);
    ci.enabledExtensionCount = quads ? 3 : 1;
    ci.enabledExtensionNames = ext;
    XR(xrCreateInstance(&ci, &xi));
    XrSystemGetInfo gi = {XR_TYPE_SYSTEM_GET_INFO};
    gi.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    XR(xrGetSystem(xi, &gi, &sys));
    GET(xrGetVulkanGraphicsDeviceKHR);
    GET(xrGetVulkanGraphicsRequirementsKHR);
    XR(xrGetInstanceProcAddr(xi, PS5XR_SET_VULKAN_LOADER_NAME, (PFN_xrVoidFunction *)&set_loader));
    XR(set_loader(xi, vkGetInstanceProcAddr));
    XrGraphicsRequirementsVulkanKHR req = {XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN_KHR};
    XR(xrGetVulkanGraphicsRequirementsKHR_p(xi, sys, &req));
    VkPhysicalDevice phys;
    XR(xrGetVulkanGraphicsDeviceKHR_p(xi, sys, vki, &phys));
    vk_device(phys);
}
static void session(bool quads)
{
    const XrGraphicsBindingVulkanKHR gb = {XR_TYPE_GRAPHICS_BINDING_VULKAN_KHR, NULL, vki, vkp, vkd, qfam, 0};
    XrSessionCreateInfo sci = {XR_TYPE_SESSION_CREATE_INFO, &gb};
    sci.systemId = sys;
    XR(xrCreateSession(xi, &sci, &ss));
    XrEventDataBuffer ev = {XR_TYPE_EVENT_DATA_BUFFER};
    while (xrPollEvent(xi, &ev) == XR_SUCCESS)
        ev.type = XR_TYPE_EVENT_DATA_BUFFER;
    XrSessionBeginInfo bi = {XR_TYPE_SESSION_BEGIN_INFO};
    bi.primaryViewConfigurationType = quads ? XR_VIEW_CONFIGURATION_TYPE_PRIMARY_QUAD_VARJO : XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    XR(xrBeginSession(ss, &bi));
    S = (ps5xr_session *)ss;
    quad_run = quads, view_n = quads ? 4 : 2;
    XrReferenceSpaceCreateInfo rs = {XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    rs.poseInReferenceSpace.orientation.w = 1;
    rs.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_STAGE;
    XR(xrCreateReferenceSpace(ss, &rs, &stage_space));
    eye_w = g_null.eye_w, eye_h = g_null.eye_h;
}

/* where the game has put the player's room in its world: a stick walks and turns it (walk), the headset knows nothing of that */
static double roam_at[3], roam_yaw;
static room_eye eye_of(const XrPosef *p)
{
    const double q[4] = {0, sin(roam_yaw / 2), 0, cos(roam_yaw / 2)}, m[4] = {p->orientation.x, p->orientation.y, p->orientation.z, p->orientation.w};
    const double at[3] = {p->position.x, p->position.y, p->position.z};
    room_eye e;
    room_turn(q, at, e.p, 0);
    for (int i = 0; i < 3; i++)
        e.p[i] += roam_at[i];
    e.q[0] = q[3] * m[0] + q[1] * m[2], e.q[1] = q[3] * m[1] + q[1] * m[3], e.q[2] = q[3] * m[2] - q[1] * m[0], e.q[3] = q[3] * m[3] - q[1] * m[1];
    return e;
}

/* the head n frames in: it looks about and moves a little, as one does; still: hardly */
static double calm = 1;
static void head_at(int n)
{
    const double t = n / 90.0, yaw = calm * 0.25 * sin(t * 2.1), pitch = calm * 0.1 * sin(t * 1.7 + 1), roll = calm * 0.03 * sin(t * 1.1);
    const double y[4] = {0, sin(yaw / 2), 0, cos(yaw / 2)}, p[4] = {sin(pitch / 2), 0, 0, cos(pitch / 2)}, r[4] = {0, 0, sin(roll / 2), cos(roll / 2)};
    double a[4], b[4];
    #define MUL(o, l, m) o[0] = l[3] * m[0] + l[0] * m[3] + l[1] * m[2] - l[2] * m[1], o[1] = l[3] * m[1] - l[0] * m[2] + l[1] * m[3] + l[2] * m[0], \
                         o[2] = l[3] * m[2] + l[0] * m[1] - l[1] * m[0] + l[2] * m[3], o[3] = l[3] * m[3] - l[0] * m[0] - l[1] * m[1] - l[2] * m[2]
    MUL(a, y, p);
    MUL(b, a, r);
    for (int i = 0; i < 4; i++)
        g_null.head.quat[i] = (float)b[i];
    g_null.head.pos[0] = (float)(calm * 0.09 * sin(t * 2.6));
    g_null.head.pos[1] = (float)(1.6 + calm * 0.03 * sin(t * 3.3));
    g_null.head.pos[2] = (float)(calm * 0.12 * sin(t * 1.9));
    room_disc_was = room_disc[0];
    room_disc[0] = -0.6 + 0.8 * t * calm;
}
static void begin_frame(void)
{
    XrFrameWaitInfo wi = {XR_TYPE_FRAME_WAIT_INFO};
    XrFrameState st = {XR_TYPE_FRAME_STATE};
    XR(xrWaitFrame(ss, &wi, &st));
    XrFrameBeginInfo bi = {XR_TYPE_FRAME_BEGIN_INFO};
    XR(xrBeginFrame(ss, &bi));
    frame_time = st.predictedDisplayTime;
    XrViewLocateInfo li = {XR_TYPE_VIEW_LOCATE_INFO};
    li.viewConfigurationType = quad_run ? XR_VIEW_CONFIGURATION_TYPE_PRIMARY_QUAD_VARJO : XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    li.displayTime = frame_time;
    li.space = stage_space;
    XrViewState vs = {XR_TYPE_VIEW_STATE};
    uint32_t n;
    memcpy(past[1], past[0], sizeof past[0]);
    memcpy(past[0], v4, sizeof v4);
    for (int i = 0; i < 4; i++)
        v4[i].type = XR_TYPE_VIEW;
    XR(xrLocateViews(ss, &li, &vs, 4, &n, v4));
}
typedef struct { room_eye eye; double t[4]; uint32_t w, h; uint8_t *px; VkFormat f; } paint_job;
static void paint_row(int y, void *with)
{
    const paint_job *j = with;
    const size_t ts = j->f == VK_FORMAT_R16G16B16A16_SFLOAT ? 8 : 4;
    for (uint32_t x = 0; x < j->w; x++) { /* one sample a pixel, as a game without smooth edges draws */
        const room_spot s = room_look(&j->eye, ray(j->t, 0, (x + 0.5) / j->w), ray(j->t, 1, (y + 0.5) / j->h), (j->t[0] + j->t[1]) / j->w, (j->t[2] + j->t[3]) / j->h);
        uint8_t *const o = j->px + ((size_t)y * j->w + x) * ts;
        if (ts == 8) {
            for (int k = 0; k < 3; k++)
                ((uint16_t *)(void *)o)[k] = half(room_light(s.c[k]));
            ((uint16_t *)(void *)o)[3] = 0x3C00;
        } else {
            for (int k = 0; k < 3; k++)
                o[k] = (uint8_t)(s.c[k] * 255 + 0.5);
            o[3] = 255;
        }
    }
}
/* Both eyes' pictures of w x h in the corner of the swapchain, drawn with those frustums from this frame's eyes. */
static void paint(swapchain *sc, VkFormat f, const XrView *from, const XrView *with, uint32_t w, uint32_t h, int only)
{
    uint32_t idx;
    XR(xrAcquireSwapchainImage(sc->h, NULL, &idx));
    XrSwapchainImageWaitInfo wi = {XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    wi.timeout = XR_INFINITE_DURATION;
    XR(xrWaitSwapchainImage(sc->h, &wi));
    uint8_t *px = malloc((size_t)w * h * 8);
    for (int e = 0; e < 2; e++) {
        if (only >= 0 && e != only)
            continue;
        paint_job j = {.w = w, .h = h, .px = px, .f = f};
        j.eye = eye_of(&from[e].pose);
        float t[4];
        vk_tangents(&with[e].fov, t);
        for (int k = 0; k < 4; k++)
            j.t[k] = (double)t[k];
        if (!quad_run || sc == &sharp_) {
            memcpy(drawn_tan[e], t, sizeof t);
            now_v[e].eye = j.eye;
        }
        rows((int)h, paint_row, &j);
        upload(sc->img[idx], (uint32_t)e, w, h, px, f == VK_FORMAT_R16G16B16A16_SFLOAT ? 8 : 4);
    }
    free(px);
    XrSwapchainImageReleaseInfo ri = {XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    XR(xrReleaseSwapchainImage(sc->h, &ri));
}
static const uint8_t *finish(uint32_t w, uint32_t h)
{
    layer_proj = (XrCompositionLayerProjection){XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    layer_proj.space = stage_space;
    layer_proj.viewCount = (uint32_t)view_n;
    layer_proj.views = p4;
    for (int i = 0; i < view_n; i++) {
        p4[i] = (XrCompositionLayerProjectionView){XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW};
        p4[i].pose = v4[i].pose;
        p4[i].fov = v4[i].fov;
        p4[i].subImage = i == 1 && other_.h ? whole(&other_, 1) : whole(i < 2 ? &wide_ : &sharp_, (uint32_t)i & 1);
        if (!quad_run && w)
            p4[i].subImage.imageRect.extent = (XrExtent2Di){(int32_t)w, (int32_t)h};
    }
    const XrCompositionLayerBaseHeader *const ls[1] = {(const XrCompositionLayerBaseHeader *)&layer_proj};
    return end(ls, 1);
}
static void later(double s) { g_null.ahead_us += (uint64_t)(s * 1e6); }

/* PSNR of what the headset got against the room, over the middle of each eye, looked at (dx, dy) of an output pixel aside */
typedef struct { const uint8_t *out; int e; room_eye eye; double all[4], in, dx, dy, sum[4096], n[4096]; } score_job;
static void score_row(int i, void *with)
{
    score_job *j = with;
    const uint32_t y = eye_h / 4 + (uint32_t)i * 2;
    const bool w = S->warp[j->e][0].strength > 0;
    for (uint32_t x = eye_w / 5; x < eye_w * 4 / 5; x += 2) {
        double t[2][2];
        for (int k = 0; k < 2; k++) {
            const double u = (x + k + j->dx) / eye_w, v = (y + k + j->dy) / eye_h;
            t[k][0] = ray(j->all, 0, w ? warp_u_of_w(&S->warp[j->e][0], u) : u), t[k][1] = ray(j->all, 1, w ? warp_u_of_w(&S->warp[j->e][1], v) : v);
        }
        if (j->in > 0 && (fabs(t[0][0]) > j->in || fabs(t[0][1]) > j->in))
            continue;
        double c[3];
        room_area(&j->eye, t[0][0], t[0][1], t[1][0] - t[0][0], t[1][1] - t[0][1], 3, c);
        const uint8_t *const o = pixel(j->out, j->e, x, y);
        for (int k = 0; k < 3; k++)
            j->sum[i] += (o[k] / 255.0 - c[k]) * (o[k] / 255.0 - c[k]);
        j->n[i] += 3;
    }
}
static double score(const uint8_t *out, double in, double dx, double dy)
{
    double sum = 0, n = 0;
    for (int e = 0; e < 2; e++) {
        score_job *const j = calloc(1, sizeof *j);
        j->out = out, j->e = e, j->in = in, j->dx = dx, j->dy = dy;
        j->eye = eye_of(&v4[e].pose);
        for (int k = 0; k < 4; k++)
            j->all[k] = (double)g_null.last_tan[e][k]; /* the frustum the headset was told */
        rows((int)(eye_h / 4), score_row, j);
        for (uint32_t i = 0; i < eye_h / 4; i++)
            sum += j->sum[i], n += j->n[i];
        free(j);
    }
    return -10 * log10(sum / n + 1e-12);
}

static int logged(const char *what)
{
    static char log[262144];
    ps5xr_log_tail(log, sizeof log);
    int n = 0;
    for (const char *p = log; (p = strstr(p, what)); p++)
        n++;
    return n;
}

static void arithmetic(void)
{
    const float tan[4] = {1.8f, 0.9f, 1.3f, 1.4f}, px[2] = {1000, 900};
    float o[4];
    qsr_window(o, tan, px, (const int32_t[4]){0, 0, 1000, 900});
    CHECK(farthest(o, tan) < 1e-6f, "all of it");
    qsr_window(o, tan, px, (const int32_t[4]){500, 450, 500, 450});
    CHECK(fabsf(o[0] - 0.45f) < 1e-5f && fabsf(o[1] - 0.9f) < 1e-5f && fabsf(o[2] + 0.05f) < 1e-5f && fabsf(o[3] - 1.4f) < 1e-5f, "a corner of it: %f %f %f %f",
          (double)o[0], (double)o[1], (double)o[2], (double)o[3]);
    /* which shift a game's pictures follow, told from the motion alone: things drift, the search is off by a tenth */
    for (int truth = 0; truth < QSR_LAGS; truth++) {
        qsr_follow f = {0};
        float at[6][2] = {{0}};
        int took = -1;
        for (int n = 1; n < 200; n++) {
            memmove(at + 1, at, sizeof at - sizeof *at);
            at[0][0] = halton((uint32_t)n % 18 + 1, 2) - 0.5f, at[0][1] = halton((uint32_t)n % 18 + 1, 3) - 0.5f;
            float guess[QSR_LAGS][2] = {{0}}, saw[2];
            for (int i = 0; i < QSR_LAGS - 1; i++)
                for (int k = 0; k < 2; k++)
                    guess[i][k] = at[i][k] - at[i + 1][k];
            const float *const used = guess[f.lag];
            for (int k = 0; k < 2; k++)
                saw[k] = used[k] - guess[truth][k] + 0.8f * sinf((float)n * 0.07f) + 0.1f * ((float)(rand() % 200) / 100.0f - 1);
            if (qsr_follows(&f, saw, (const float(*)[2])guess, used) == truth && took < 0)
                took = n;
        }
        CHECK(f.lag == truth && took > 0 && took < 60, "a game that follows the shift %d frames late: told %d after %d", truth, f.lag, took);
    }
}

static int run(const char *dir, const char *how, int argc, char **argv)
{
    const bool part = !strcmp(how, "part"), quads = !strcmp(how, "quads"), late = !strcmp(how, "late"), once = !strcmp(how, "once"),
               sizes = !strcmp(how, "sizes"), deep = !strcmp(how, "deep"), refuse = !strcmp(how, "refuse"), off = !strcmp(how, "off"),
               turns = !strcmp(how, "turns"), tight = !strcmp(how, "short"), walk = !strcmp(how, "walk") || !strcmp(how, "turn") || (argc > 5 && !strcmp(argv[5], "walk")), spin = !strcmp(how, "turn"), dump = !strcmp(how, "dump"), noshift = dump && argc > 5 && !strcmp(argv[5], "noshift");
    settings(dir, off ? "upwhere = 2\n" : part ? "qssr = 1\nupwhere = 0\nuppart = 2\n" : quads ? "qssr = 1\nquads = 2\nupwhere = 2\n" : "qssr = 1\nupwhere = 2\n");
    if (!strcmp(how, "whole"))
        arithmetic();
    start(quads);
    XrViewConfigurationView vv[4];
    uint32_t n = 0;
    for (int i = 0; i < 4; i++)
        vv[i] = (XrViewConfigurationView){XR_TYPE_VIEW_CONFIGURATION_VIEW};
    XR(xrEnumerateViewConfigurationViews(xi, sys, quads ? XR_VIEW_CONFIGURATION_TYPE_PRIMARY_QUAD_VARJO : XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 4, &n, vv));
    uint32_t full[2], less[2];
    render_size_asked("ghostvr qssr test", 0, 0, &full[0], &full[1]);
    if (quads)
        full[0] = quads_px(full[0], quads_for(QUADS_MIDDLE, 0).part), full[1] = quads_px(full[1], quads_for(QUADS_MIDDLE, 0).part);
    memcpy(less, full, sizeof less);
    qsr_size(&less[0], &less[1]);
    const uint32_t w = vv[quads ? 2 : 0].recommendedImageRectWidth, h = vv[quads ? 2 : 0].recommendedImageRectHeight;
    CHECK(w == less[0] && h == less[1] && (off ? w == full[0] && h == full[1] : fabs(full[0] / 1.5 - w) < 8 && fabs(full[1] / 1.5 - h) < 8), "told %ux%u of %ux%u",
          w, h, full[0], full[1]);
    session(quads);
    const VkFormat f = deep ? VK_FORMAT_R16G16B16A16_SFLOAT : late ? VK_FORMAT_R8G8B8A8_UNORM : VK_FORMAT_R8G8B8A8_SRGB;
    wide_ = make_swapchain(f, vv[0].recommendedImageRectWidth, vv[0].recommendedImageRectHeight, 2, 0);
    if (quads)
        sharp_ = make_swapchain(f, w, h, 2, 0);
    if (turns)
        other_ = make_swapchain(f, w, h, 2, 0);
    printf("  %s: told %ux%u of %ux%u\n", how, w, h, full[0], full[1]);

    /* a while of play: the head looks about, the disc flies */
    const int frames = dump ? atoi(argv[4]) + 44 : late || once ? 130 : 70;
    double raw = 0, done = 0, off_sum = 0, bad = 0;
    int counted = 0, shifted = 0;
    XrView first[4];
    M.silent = dump || turns, M.refuse = refuse, M.exact = false;
    if (tight) /* room for the least of the network alone */
        M.mb = 4000, g_null.dmem_largest = 2ull << 30;
    for (int i = 0; i < frames; i++) {
        head_at(i);
        if (walk) { /* 2.5 m a second ahead and a step aside; turn: 90 degrees a second on top, from the middle on */
            const double go = i < 15 ? 0 : fmin((i - 15) / 10.0, 1) / 90;
            roam_at[2] -= 2.5 * go * (spin ? 0.4 : 1), roam_at[0] += 0.8 * go * (i > 40 ? -1 : 1);
            roam_yaw += spin && i > 35 ? 1.5708 / 90 : 0;
        }
        if (part)
            g_null.gaze = 1, g_null.gaze_at[0] = 0.25f * sinf((float)i * 0.05f), g_null.gaze_at[1] = -0.1f;
        begin_frame();
        if (!i)
            memcpy(first, v4, sizeof v4);
        /* a late game takes the last frame's frustum, one that asked once its first: its eyes are this frame's */
        const XrView *const with = late && i ? past[0] : once ? first : v4;
        const double scale = sizes ? 0.75 + 0.25 * sin(i * 0.4) * (i > 20) : 1;
        const uint32_t pw = (uint32_t)(wide_.w * scale) & ~1u, ph = (uint32_t)(wide_.h_ * scale) & ~1u;
        const bool last = i == frames - 1;
        M.exact = last && !dump;
        M.off = M.bad = M.jitter = 0;
        if (dump && i == 44) /* (the library starts anew there, tests/qssr/room.c; the stage has been going for a while) */
            dump_to = fopen(argv[3], "wb");
        shifted += fabsf(v4[quads ? 2 : 0].fov.angleLeft - first[quads ? 2 : 0].fov.angleLeft) > 1e-6f;
        const int draws = M.draws;
        paint(turns && (i & 1) ? &other_ : &wide_, f, v4, with, pw, ph, turns && i ? i & 1 : -1);
        if (turns && !i)
            paint(&other_, f, v4, with, pw, ph, -1);
        if (quads)
            paint(&sharp_, f, v4 + 2, with + 2, sharp_.w, sharp_.h_, -1);
        if (S->qsr)
            S->qsr->at_us = psvr2_now_us(); /* a picture takes this test so long that it could start anew each time */
        const uint8_t *const out = finish(sizes ? pw : 0, ph);
        if (last && !dump) {
            const double in = part ? 0.22 : quads ? 0.4 : 0;
            done = score(out, in, 0, 0);
            const double aside[4] = {score(out, in, 0.35, 0), score(out, in, -0.35, 0), score(out, in, 0, 0.35), score(out, in, 0, -0.35)};
            printf("  shown: %.2f dB; read 0.35 of a pixel aside %.2f %.2f %.2f %.2f\n", done, aside[0], aside[1], aside[2], aside[3]);
            if (!off && !refuse && !turns && !once)
                for (int k = 0; k < 4; k++)
                    CHECK(aside[k] < done - 0.3, "the finished picture doesn't lie where it belongs");
        }
        if (M.draws > draws && i > (late || once ? 90 : 20)) {
            counted++, off_sum += M.off, bad += M.bad;
            CHECK(M.jitter < 0.03 || dump, "frame %d: told a place in the pixel that is off by %.3f", i, M.jitter);
        }
        if (getenv("SAY") && S->qsr && S->qsr->built) {
            const float *const m = (const float *)(const void *)(S->qsr->ptr + S->qsr->at[B_MODEL]);
            const float *const h = m + KNOWN + 8;
            printf("       camera went %.2f %.2f %.2f mm (the headset says %.2f %.2f %.2f), turned %.3f %.3f px %.5f; off by %.2f px, believed %.2f, weight %.1f\n",
                   (double)m[0] * 1e3, (double)m[1] * 1e3, (double)m[2] * 1e3, (double)h[0] * 1e3, (double)h[1] * 1e3, (double)h[2] * 1e3, (double)m[3],
                   (double)m[4], (double)m[5], (double)m[11], (double)m[12], (double)m[8]);
        }
        if (getenv("SAY"))
            printf("   %3d: off %.3f, %.1f%% over half, lost %.1f%% (the disc: off %.2f, lost %.0f%%), place %.3f, shift %.2g, reset %d\n", i, M.off, M.bad * 100, M.lost * 100, M.thing_off, M.thing_lost * 100,
                   M.jitter, (double)S->shift_px[0], M.resets);
        if (noshift)
            S->shift_px[0] = 0; /* (for the next one) */
        later(1 / 90.0);
    }
    (void)raw;
    if (dump) {
        fclose(dump_to);
        printf("  %d pictures an eye\n", frames - 44);
    } else if (off || refuse || turns) {
        CHECK(off ? !M.draws && !M.makes && !S->qsr : refuse ? M.draws == 9 : M.draws <= 40, "%d drawn", M.draws);
        CHECK(M.alive == 0 || turns, "%d contexts kept", M.alive);
        CHECK(!off || !shifted, "the frustum moves with the setting off");
        CHECK(done > 20, "the game's own picture: %.2f dB", done);
    } else {
        printf("  %ux%u to %ux%u: the motion is off by %.3f of a pixel, %.2f%% by more than half, over %d frames; %d resets\n", M.in[0], M.in[1], M.out[0], M.out[1],
               off_sum / counted, bad / counted * 100, counted, M.resets);
        /* Standing: what the head's own move makes of it; walking, turning with the stick: found in the pictures alone. The real
         * library (tests/qssr/room.c, 640 x 648 to 1504 x 1376, against plain scaling) makes 1.5 dB of that standing, where the
         * exact motion makes 1.6, and 0.5 of 1.3 walking. A twentieth of a pixel here is worth more than it looks. */
        CHECK(counted > 30 && off_sum / counted < (walk ? 0.2 : 0.08) && bad / counted < (walk ? 0.05 : 0.03), "the motion");
        CHECK(part || once ? shifted < 100 : shifted > 25, "the frustum moved in %d of %d frames", shifted, frames);
        CHECK(!once || S->shift_px[0] == 0, "a game that doesn't follow is still moved");
        CHECK(M.resets == 2 + 2 * (M.makes > 2), "%d pictures without a past", M.resets);
        CHECK(M.alive == 2 && M.makes == 2 + 2 * (sizes && M.makes > 2), "%d contexts made, %d alive", M.makes, M.alive);
        CHECK(!late || logged("of a frame before") == 1, "late: not told");
        CHECK(!once || logged("it got at its start") == 1, "once: not told");
        /* the same picture once more is no new one; and with the setting off in the middle all is let go */
        const int draws = M.draws;
        begin_frame();
        finish(sizes ? (uint32_t)p4[0].subImage.imageRect.extent.width : 0, (uint32_t)p4[0].subImage.imageRect.extent.height);
        CHECK(M.draws == draws, "the same picture went in twice");
        CHECK(M.work == (tight ? QSSR_LEAST : QSSR_ALL) && logged("less of it than picked") == tight, "%u %% of the network", M.work);
        float v[VRSET_N];
        memcpy(v, set_values(), sizeof v);
        if (!part && !quads && !sizes && !late && !once && !tight) /* another pick in the middle of the game: soon after */
            for (int pick = 2; pick >= 0; pick--) {
                v[VRSET_UPWORK] = (float)pick;
                set_try(v);
                for (int i = 0; i < 300 && M.work != qssr_work((float)pick); i++)
                    begin_frame(), paint(&wide_, f, v4, v4, wide_.w, wide_.h_, -1), finish(0, 0);
                CHECK(M.work == qssr_work((float)pick) && M.alive == 2, "picked %d: %u %% of the network, %d contexts", pick, M.work, M.alive);
            }
        const int before = M.draws;
        v[VRSET_QSSR] = 0;
        set_try(v);
        for (int i = 0; i < 3; i++)
            begin_frame(), paint(&wide_, f, v4, v4, wide_.w, wide_.h_, -1), quads ? paint(&sharp_, f, v4 + 2, v4 + 2, sharp_.w, sharp_.h_, -1) : (void)0, finish(0, 0);
        CHECK(M.draws == before && M.alive == 0 && M.frees == M.makes, "off: %d kept", M.alive);
        set_try(NULL);
    }
    XR(xrDestroySession(ss));
    CHECK(M.alive == 0, "%d contexts left behind", M.alive);
    XR(xrDestroyInstance(xi));
    printf("test_qssr_stage %s: %s\n", how, failures ? "FAILED" : "all ok");
    return failures != 0;
}

int main(int argc, char **argv)
{
    if (argc < 3)
        return 2;
    setenv("PW_PS5XR_VR_DIR", argv[1], 1);
    return run(argv[1], argv[2], argc, argv);
}
