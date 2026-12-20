/*
 * A game's own picture settings (core/vrset.h, vr.ini) in PS5XR, on the Mac's GPU with the null PS VR2. The
 * references are the PS4 side's own GPU sources built for the host (ps4/gpu/filter.c, compose.c) and look.h in C, so
 * a pass here also says that a step looks the same in a PS4 game and in a PC, flat or Quest one.
 *
 *   test_picture <folder>              every filter, colour control, upscaler, dither, the compare view, live changes
 *   test_picture <folder> tenbit       10 bits a channel (decided when the output starts, so a run of its own)
 *   test_picture <folder> die|shown|long|state  the bad-launch guard, a run each (run.sh puts them together)
 *   test_picture <folder> bench        GPU time of the compositor with each setting
 * The folder stands for /data/ghostvr/games/<TITLE>. Run with PW_PS5XR_WARP=0 and PW_PS5XR_OUTPUT_SCALE=1.0.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#define main layers_main /* the Vulkan and OpenXR half of test_layers.c */
#include "test_layers.c"
#undef main

#include <unistd.h>

#include "comfort.h"
#include "look.h"
#include "vrset.h"
#include "xr_buttons.h"
#include "xr_menu.h"
#include "xr_perf.h"
#include "xr_set.h"

/* -- the PS4's GPU sources on the host ----------------------------------------------------------------- */
typedef float float4 __attribute__((ext_vector_type(4)));
typedef int int4 __attribute__((ext_vector_type(4)));
typedef int int8 __attribute__((ext_vector_type(8)));
struct filter_k { int8 src; int4 samp; int8 dst; int mode, w, h; float rw, rh, sharp, fxaa; int quality; float split[2]; int mid, pad;
    float area[4], view[2][4]; };
struct ck_layer {
    int8 t; int4 s;
    float sx, ox, sy, oy, amul, aadd, cellx, celly, rmul, radd, tw, th, x0, y0, x1, y1;
    int filter, filter0, pad[2];
};
struct ck {
    int8 out, colu, rowv;
    int w, h, nlayers;
    float grid, tx0, tdx, ty0, tdy, minc[3], split, contrast, inv_gamma, lift, black, gain[3], saturation;
    int look, pad1[3];
    float area[4], pad2[4];
    struct ck_layer layer[4];
};
void filter_host(const struct filter_k *k, int x, int y);
void compose_host(const struct ck *k, int x, int y);

static struct { float *px; int w, h, root; } ref_src; /* what the PS4 code reads: 3 floats a texel */
static float4 ref_got;                                /* and what it wrote last */

static float4 ref_at(int x, int y)
{
    const float *p = ref_src.px + ((size_t)y * (size_t)ref_src.w + (size_t)x) * 3;
    return (float4){p[0], p[1], p[2], 1};
}
static float4 ref_root(float4 c) /* linear light: the filters work on its square root (filter.comp) */
{
    return ref_src.root ? (float4){sqrtf(c.x), sqrtf(c.y), sqrtf(c.z), 1} : c;
}
float4 LOAD_host(int8 t, int x, int y);
float4 SAMPLE_host(int8 t, int4 s, float u, float v);
void STORE_host(float4 c, int8 t, int x, int y);
float LOAD1_host(int8 t, int x);
float4 LOAD_host(int8 t, int x, int y) { (void)t; return ref_root(ref_at(x, y)); }
float4 SAMPLE_host(int8 t, int4 s, float u, float v)
{
    (void)t, (void)s;
    const float x = u * (float)ref_src.w - 0.5f, y = v * (float)ref_src.h - 0.5f;
    const int x0 = (int)floorf(x), y0 = (int)floorf(y);
    const float fx = x - (float)x0, fy = y - (float)y0;
#define C_(v, n) ((v) < 0 ? 0 : (v) >= (n) ? (n) - 1 : (v))
    const int xa = C_(x0, ref_src.w), xb = C_(x0 + 1, ref_src.w), ya = C_(y0, ref_src.h), yb = C_(y0 + 1, ref_src.h);
    return ref_root((ref_at(xa, ya) * (1 - fx) + ref_at(xb, ya) * fx) * (1 - fy) +
                    (ref_at(xa, yb) * (1 - fx) + ref_at(xb, yb) * fx) * fy);
}
void STORE_host(float4 c, int8 t, int x, int y) { (void)t, (void)x, (void)y; ref_got = c; }
static int ref_out_w;
float LOAD1_host(int8 t, int x) { (void)t; return ((float)x + 0.5f) / (float)ref_out_w; }

/* -- pictures ------------------------------------------------------------------------------------------- */
typedef void (*picture)(int e, double u, double v, double c[3]); /* display values at u, v (0..1) of eye e */

static double smooth01(double t) { return t <= 0 ? 0 : t >= 1 ? 1 : t * t * (3 - 2 * t); }

/* Slanted edges of several contrasts, thin lines, rings of rising frequency and soft shading: what a filter has to
 * deal with. Continuous, so the same scene can be drawn at any size. */
static void scene(int e, double u, double v, double c[3])
{
    const double x = u * 64 + e * 3, y = v * 64;
    double s = 0.45 + 0.25 * sin(x * 0.21 + e) * cos(y * 0.17);
    const double stripe = sin((x * 0.93 + y * 0.37) * 1.7);
    s += 0.18 * (2 * smooth01(stripe * 6 + 0.5) - 1) * (0.3 + 0.7 * smooth01(u * 1.4));
    const double dx = u - 0.5, dy = v - 0.5, r2 = (dx * dx + dy * dy) * 1400;
    s += 0.12 * cos(r2) * smooth01(1.5 - sqrt(dx * dx + dy * dy) * 3);
    const double line = fabs(fmod(x * 0.6 - y * 1.1 + 400, 7) - 3.5);
    s += 0.3 * smooth01(1 - line * 8);
    for (int k = 0; k < 3; k++) {
        const double t = s * (k == 0 ? 1.1 : k == 1 ? 0.95 : 0.8) + 0.06 * sin(x * 0.5 + k * 2.1);
        c[k] = t < 0 ? 0 : t > 1 ? 1 : t;
    }
}
/* The same without any smoothing, as a game without anti-aliasing draws: hard slanted edges, thin lines and dots. */
static void jagged(int e, double u, double v, double c[3])
{
    const double x = u * 2000 + e * 5, y = v * 2000;
    double s = 0.25 + 0.2 * sin(x * 0.004) + (fmod(x * 0.31 + y * 0.87, 46) < 20 ? 0.4 : 0);
    if (fabs(fmod(x * 0.95 - y * 0.18 + 900, 61) - 30) < 0.8)
        s = 0.95;
    if (fmod(x, 37) < 4 && fmod(y, 29) < 3)
        s = 0.05;
    c[0] = s, c[1] = s * 0.9 + 0.05, c[2] = s * 0.7 + (fmod(y * 0.96 + x * 0.21, 90) < 33 ? 0.2 : 0);
}
/* every 8-bit colour mix a colour control can meet, in flat 4-texel steps */
static void colours(int e, double u, double v, double c[3])
{
    c[0] = u, c[1] = v, c[2] = fabs(u - v) * (e ? 1 : 0.5) + (e ? 0 : 0.5) * fmod(u * 7, 1);
}
static void dark_ramp(int e, double u, double v, double c[3]) /* a slope under one 8-bit step a texel */
{
    c[0] = 0.10 + 0.04 * u, c[1] = 0.08 + 0.05 * v, c[2] = 0.12 + 0.02 * (u + v) + 0.0 * e;
}

#define MARGIN 6 /* texels of the other eye's and of no picture around each one: a filter must not read them */
typedef struct { VkFormat f; uint32_t w, h; swapchain sc; } eyes_sc;
static eyes_sc made[8];

static swapchain *eyes_swapchain(VkFormat f, uint32_t w, uint32_t h)
{
    for (int i = 0; i < 8; i++) {
        if (made[i].w == w && made[i].h == h && made[i].f == f)
            return &made[i].sc;
        if (!made[i].w) {
            made[i] = (eyes_sc){f, w, h, make_swapchain(f, 2 * w + 3 * MARGIN, h + 2 * MARGIN, 1, 0)};
            return &made[i].sc;
        }
    }
    printf("FAIL: too many sizes\n");
    exit(1);
}

/* What a texel of that format gives a reader: UNORM its bytes, sRGB and float linear light. gain: float only. */
static double stored(VkFormat f, double display, double gain)
{
    const double b = floor(display * 255 + 0.5) / 255;
    return f == VK_FORMAT_R8G8B8A8_SRGB ? to_lin(b) : f == VK_FORMAT_R16G16B16A16_SFLOAT ? to_lin(display) * gain : b;
}

static double pic_gain = 1;

/* Both eyes' pictures (w x h each, side by side in one texture) shown as the only layer, plus `over` when given. */
static const uint8_t *show(VkFormat f, uint32_t w, uint32_t h, picture fn, const XrCompositionLayerBaseHeader *over)
{
    static const void *drawn_fn[8];
    static double drawn_gain[8];
    static int drawn_idx[8];
    swapchain *sc = eyes_swapchain(f, w, h);
    const int slot = (int)((eyes_sc *)((char *)sc - offsetof(eyes_sc, sc)) - made);
    const size_t ts = f == VK_FORMAT_R16G16B16A16_SFLOAT ? 8 : 4;
    begin(view_space);
    uint32_t idx;
    XR(xrAcquireSwapchainImage(sc->h, NULL, &idx));
    XrSwapchainImageWaitInfo wi = {XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    wi.timeout = XR_INFINITE_DURATION;
    XR(xrWaitSwapchainImage(sc->h, &wi));
    if (drawn_fn[slot] != (const void *)fn || drawn_gain[slot] != pic_gain)
        drawn_idx[slot] = 0;
    if (!(drawn_idx[slot] & 1 << idx)) {
        uint8_t *px = malloc((size_t)sc->w * sc->h_ * ts);
        for (uint32_t y = 0; y < sc->h_; y++)
            for (uint32_t x = 0; x < sc->w; x++) {
                const int e = x >= w + MARGIN + MARGIN / 2;
                const int px_ = (int)x - (e ? (int)w + 2 * MARGIN : MARGIN), py = (int)y - MARGIN;
                double c[3] = {1, 0, 1}; /* the margin: loud, so one texel read from it shows */
                if (px_ >= 0 && px_ < (int)w && py >= 0 && py < (int)h)
                    fn(e, (px_ + 0.5) / w, (py + 0.5) / h, c);
                uint8_t *o = px + ((size_t)y * sc->w + x) * ts;
                for (int k = 0; k < 3; k++)
                    if (ts == 8)
                        ((uint16_t *)o)[k] = half(stored(f, c[k], pic_gain));
                    else
                        o[k] = (uint8_t)(c[k] * 255 + 0.5);
                if (ts == 8)
                    ((uint16_t *)o)[3] = half(1);
                else
                    o[3] = 255;
            }
        upload(sc->img[idx], 0, sc->w, sc->h_, px, ts);
        free(px);
        drawn_idx[slot] |= 1 << idx;
        drawn_fn[slot] = (const void *)fn;
        drawn_gain[slot] = pic_gain;
    }
    XrSwapchainImageReleaseInfo ri = {XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    XR(xrReleaseSwapchainImage(sc->h, &ri));
    XrCompositionLayerProjectionView v[2];
    XrCompositionLayerProjection p = {XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    p.space = view_space;
    p.viewCount = 2;
    p.views = v;
    for (int e = 0; e < 2; e++) {
        v[e] = (XrCompositionLayerProjectionView){XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW};
        v[e].pose = views_in[e].pose;
        v[e].fov = views_in[e].fov;
        v[e].subImage = (XrSwapchainSubImage){
            sc->h, {{e ? (int)w + 2 * MARGIN : MARGIN, MARGIN}, {(int32_t)w, (int32_t)h}}, 0};
    }
    const XrCompositionLayerBaseHeader *l[2] = {(void *)&p, over};
    return end(l, over ? 2 : 1);
}

static char dir[200];

/* The game's vr.ini as the app writes it (a new file renamed over the old one), and a second gone by. */
static void ini(const char *text)
{
    char a[240], b[240];
    snprintf(a, sizeof a, "%s/vr.ini.part", dir);
    snprintf(b, sizeof b, "%s/vr.ini", dir);
    if (!text) {
        remove(b);
    } else {
        FILE *f = fopen(a, "wb");
        if (!f || fputs(text, f) < 0 || fclose(f) || rename(a, b)) {
            printf("FAIL: can't write %s\n", b);
            exit(1);
        }
    }
    g_null.ahead_us += 1100000;
}

static char trial_letter(void)
{
    char p[240], t[32] = "";
    snprintf(p, sizeof p, "%s/vr-trial.txt", dir);
    FILE *f = fopen(p, "rb");
    const size_t n = f ? fread(t, 1, sizeof t - 1, f) : 0;
    if (f)
        fclose(f);
    return n >= 10 ? t[9] : '-';
}

/* -- checks ---------------------------------------------------------------------------------------------- */
typedef struct { int x, y, w, h; } window;
static const window WINDOWS[3] = {{0, 0, 160, 120}, {900, 880, 200, 200}, {-150, -130, 150, 130}}; /* corners, middle */

typedef struct { long n, off1, off2; int worst; double sum; } tally;
static void score(tally *t, const uint8_t *got, const double want[3])
{
    for (int k = 0; k < 3; k++) {
        const double w = want[k] < 0 ? 0 : want[k] > 1 ? 1 : want[k], d = fabs(got[k] - w * 255);
        t->n++;
        t->sum += d;
        t->off1 += d > 1.01;
        t->off2 += d > 2.01;
        if (d > t->worst)
            t->worst = (int)ceil(d);
    }
}
/* A GPU and the C code differ in the last bit of a sum, and at an edge's threshold that decides the pixel: such
 * pixels may be one in `rare`. Everything else is within one 8-bit step. */
static void verdict(const char *name, const tally *t, int rare)
{
    const int ok = t->off2 * rare <= t->n && t->off1 * (rare / 4 + 1) <= t->n && t->sum / (double)t->n < 0.5;
    printf("%-44s %s (%ld values, %.3f steps off on average, %ld over 1, %ld over 2, worst %d)\n", name,
           ok ? "ok" : "FAIL", t->n, t->sum / (double)t->n, t->off1, t->off2, t->worst);
    failures += !ok;
}

static void ref_picture(VkFormat f, int e, int w, int h, picture fn)
{
    free(ref_src.px);
    ref_src.px = malloc((size_t)w * (size_t)h * 3 * sizeof(float));
    ref_src.w = w, ref_src.h = h;
    ref_src.root = f != VK_FORMAT_R8G8B8A8_UNORM;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            double c[3];
            fn(e, (x + 0.5) / w, (y + 0.5) / h, c);
            for (int k = 0; k < 3; k++)
                ref_src.px[((size_t)y * (size_t)w + (size_t)x) * 3 + (size_t)k] = (float)stored(f, c[k], pic_gain);
        }
}

/* from what the filters work on to display values */
static double shown(double v) { return ref_src.root ? to_enc(v * v) : v; }

static void check_filter(const char *name, picture fn, VkFormat f, const char *text, float sharp, float fxaa, int quality)
{
    ini(text);
    const uint8_t *out = show(f, eye_w, eye_h, fn, NULL);
    struct filter_k k = {0};
    k.mode = 1, k.w = (int)eye_w, k.h = (int)eye_h, k.rw = 1.0f / (float)eye_w, k.rh = 1.0f / (float)eye_h;
    k.sharp = sharp, k.fxaa = fxaa, k.quality = quality;
    tally t = {0};
    long moved_ = 0, nudged = 0;
    for (int e = 0; e < 2; e++) {
        ref_picture(f, e, (int)eye_w, (int)eye_h, fn);
        for (int i = 0; i < 3; i++) {
            const window *q = &WINDOWS[i];
            const int x0 = q->x < 0 ? (int)eye_w + q->x : q->x, y0 = q->y < 0 ? (int)eye_h + q->y : q->y;
            for (int y = y0; y < y0 + q->h; y++)
                for (int x = x0; x < x0 + q->w; x++) {
                    /* A pixel midway along an edge is as far from one end as from the other, and the last bit of the
                     * PS4 code's own sum decides which it takes. Its answers with that bit nudged either way count
                     * too (quality form only; the nudge moves a sample by a thousandth of a texel). */
                    const uint8_t *got = pixel(out, e, (uint32_t)x, (uint32_t)y);
                    double want[3] = {0}, best = 1e9;
                    for (int n = 0; n < (quality ? 5 : 1) && best > 3; n++) {
                        struct filter_k kn = k;
                        kn.rw *= 1 + (float)(n == 1 ? 1 : n == 2 ? -1 : 0) * 4e-7f;
                        kn.rh *= 1 + (float)(n == 3 ? 1 : n == 4 ? -1 : 0) * 4e-7f;
                        filter_host(&kn, x, y);
                        const double w[3] = {shown(ref_got.x), shown(ref_got.y), shown(ref_got.z)};
                        const double off = fabs(got[0] - w[0] * 255) + fabs(got[1] - w[1] * 255) + fabs(got[2] - w[2] * 255);
                        if (off < best)
                            best = off, memcpy(want, w, sizeof w);
                        nudged += n && off <= 3;
                    }
                    score(&t, got, want);
                    moved_ += fabs(want[1] - shown(LOAD_host((int8){0}, x, y).y)) > 2.0 / 255;
                }
        }
    }
    verdict(name, &t, 400);
    if (nudged)
        printf("  (%ld pixels midway along an edge took the other end)\n", nudged);
    CHECK(moved_ > 1000, "%s: the filter changes next to nothing (%ld pixels)", name, moved_);
}

static void look_c(const vrset_look *k, const double in[3], double c[3])
{
    float o[3];
    for (int i = 0; i < 3; i++)
        o[i] = look_tone((float)in[i], k->gain[i], k->contrast, k->inv_gamma, k->lift, k->black);
    const float l = look_luma(o[0], o[1], o[2]);
    for (int i = 0; i < 3; i++)
        c[i] = look_sat(o[i], l, k->saturation);
}

static void check_colours(const char *text)
{
    float v[VRSET_N];
    vrset_look k;
    vrset_defaults(v);
    vrset_parse(text, strlen(text), VRSET_PC, v);
    CHECK(vrset_look_of(v, &k), "no colour control in: %s", text);
    ini(text);
    const uint8_t *out = show(VK_FORMAT_R8G8B8A8_UNORM, eye_w, eye_h, colours, NULL);
    tally t = {0};
    for (int e = 0; e < 2; e++)
        for (uint32_t y = 3; y < eye_h; y += 7)
            for (uint32_t x = 5; x < eye_w; x += 7) {
                double c[3], in[3], want[3];
                colours(e, (x + 0.5) / eye_w, (y + 0.5) / eye_h, c);
                for (int i = 0; i < 3; i++)
                    in[i] = stored(VK_FORMAT_R8G8B8A8_UNORM, c[i], 1);
                look_c(&k, in, want);
                score(&t, pixel(out, e, x, y), want);
            }
    char name[64];
    snprintf(name, sizeof name, "colour: %.*s", (int)strcspn(text, "\n"), text);
    verdict(name, &t, 1000000);
}

static double psnr(double err, double n) { return 10 * log10(n / (err > 0 ? err : 1e-9)); }

/* The upscalers: a game drawing at 1/1.5 of the headset's eye, each against the PS4 code's pixel, and all of them
 * against the scene drawn at full size. */
static void check_upscalers(void)
{
    /* (highlights does nothing to an 8-bit picture: it keeps the bilinear one on the shader, not the plain copy) */
    static const struct { const char *name, *text; int ps4; } U[4] = {{"bilinear", "upscale = 1\nhighlights = 1\n", 0},
                                                                      {"Catmull-Rom", "upscale = 2\n", 3},
                                                                      {"Lanczos", "upscale = 3\n", 2},
                                                                      {"FSR 1 (EASU)", "upscale = 4\n", 1}};
    const uint32_t w = eye_w * 2 / 3, h = eye_h * 2 / 3;
    double q[4];
    for (int i = 0; i < 4; i++) {
        ini(U[i].text);
        const uint8_t *out = show(VK_FORMAT_R8G8B8A8_UNORM, w, h, scene, NULL);
        double err = 0;
        long n = 0;
        tally t = {0};
        for (int e = 0; e < 2; e++) {
            ref_picture(VK_FORMAT_R8G8B8A8_UNORM, e, (int)w, (int)h, scene);
            struct ck k = {0};
            k.w = (int)eye_w, k.h = (int)eye_h, k.nlayers = 1;
            k.tdx = k.tdy = 1;
            k.layer[0].sx = k.layer[0].sy = 1;
            k.layer[0].tw = k.layer[0].x1 = (float)w, k.layer[0].th = k.layer[0].y1 = (float)h;
            k.layer[0].filter = U[i].ps4;
            for (int j = 0; j < 3; j++) {
                const window *a = &WINDOWS[j];
                const int x0 = a->x < 0 ? (int)eye_w + a->x : a->x, y0 = a->y < 0 ? (int)eye_h + a->y : a->y;
                for (int y = y0; y < y0 + a->h; y++)
                    for (int x = x0; x < x0 + a->w; x++) {
                        const uint8_t *p = pixel(out, e, (uint32_t)x, (uint32_t)y);
                        double c[3];
                        scene(e, (x + 0.5) / eye_w, (y + 0.5) / eye_h, c);
                        for (int l = 0; l < 3; l++, n++)
                            err += (p[l] / 255.0 - c[l]) * (p[l] / 255.0 - c[l]);
                        /* LOAD1_host gives the place across the axis asked for: columns, then rows */
                        struct ck one = k;
                        ref_out_w = (int)eye_w;
                        const float u = LOAD1_host((int8){0}, x);
                        ref_out_w = (int)eye_h;
                        const float v = LOAD1_host((int8){0}, y);
                        one.tx0 = u, one.ty0 = v, one.tdx = one.tdy = 0;
                        compose_host(&one, x, y);
                        const double want[3] = {ref_got.x, ref_got.y, ref_got.z};
                        score(&t, p, want);
                    }
            }
        }
        q[i] = psnr(err, (double)n);
        char name[64];
        snprintf(name, sizeof name, "upscaler: %s, as the PS4's", U[i].name);
        verdict(name, &t, 200);
    }
    printf("upscalers at 1.5x against the full-size scene: bilinear %.2f dB, Catmull-Rom %.2f, Lanczos %.2f, FSR 1 %.2f\n",
           q[0], q[1], q[2], q[3]);
    CHECK(q[1] > q[0] && q[2] > q[0] && q[3] > q[0], "an upscaler is worse than one bilinear sample");
}

/* A float picture with highlights to 2.5: `highlights` keeps shape where the plain cut is flat white. */
static void check_highlights(void)
{
    pic_gain = 2.5;
    tally plain = {0}, soft = {0};
    long flat = 0, shaped = 0;
    for (int on = 0; on < 2; on++) {
        ini(on ? "highlights = 1\n" : "dither = 0\n");
        const uint8_t *out = show(VK_FORMAT_R16G16B16A16_SFLOAT, eye_w, eye_h, colours, NULL);
        for (int e = 0; e < 2; e++)
            for (uint32_t y = 3; y < eye_h; y += 11)
                for (uint32_t x = 5; x < eye_w; x += 11) {
                    double c[3], want[3];
                    colours(e, (x + 0.5) / eye_w, (y + 0.5) / eye_h, c);
                    const uint8_t *p = pixel(out, e, x, y);
                    for (int i = 0; i < 3; i++) {
                        const double lin = stored(VK_FORMAT_R16G16B16A16_SFLOAT, c[i], pic_gain);
                        want[i] = to_enc(on ? look_knee((float)lin, 0.75f) : lin);
                        if (lin > 1.2)
                            *(on ? &shaped : &flat) += on ? p[i] < 254 : p[i] == 255;
                    }
                    score(on ? &soft : &plain, p, want);
                }
    }
    verdict("float picture, highlights cut (as before)", &plain, 1000000);
    verdict("float picture, soft highlights", &soft, 1000000);
    CHECK(flat && shaped * 10 > flat * 8, "soft highlights keep no shape (%ld of %ld)", shaped, flat);
    pic_gain = 1;
}

/* Dither: a slope too gentle for 8 bits. Averaged over 16x16 pixels the dithered picture is nearer the truth. */
static void check_dither(void)
{
    double err[2];
    for (int on = 0; on < 2; on++) {
        ini(on ? "dither = 1\n" : "");
        const uint8_t *out = show(VK_FORMAT_R16G16B16A16_SFLOAT, eye_w, eye_h, dark_ramp, NULL);
        double s = 0;
        int n = 0, worst = 0;
        for (uint32_t y = 64; y + 16 < eye_h; y += 61)
            for (uint32_t x = 64; x + 16 < eye_w; x += 61) {
                double got = 0, want = 0;
                for (uint32_t j = 0; j < 16; j++)
                    for (uint32_t i = 0; i < 16; i++) {
                        double c[3];
                        dark_ramp(0, (x + i + 0.5) / eye_w, (y + j + 0.5) / eye_h, c);
                        const int g = pixel(out, 0, x + i, y + j)[0];
                        got += g, want += c[0] * 255;
                        const int d = (int)ceil(fabs(g - c[0] * 255));
                        worst = d > worst ? d : worst;
                    }
                s += fabs(got - want) / 256, n++;
            }
        err[on] = s / n;
        CHECK(worst <= 2, "dither %d: a pixel %d steps off", on, worst);
    }
    printf("%-44s %s (16x16 averages %.3f steps off, %.3f without)\n", "dither", err[1] * 4 < err[0] ? "ok" : "FAIL", err[1], err[0]);
    failures += !(err[1] * 4 < err[0]);
}

/* A menu drawn as a quad layer gets the colour controls too (and keeps its alpha), but no sharpening. */
static void check_over(void)
{
    const char *text = "brightness = 20\nsaturation = -30\nsharpen = 1\n";
    float v[VRSET_N];
    vrset_look k;
    vrset_defaults(v);
    vrset_parse(text, strlen(text), VRSET_PC, v);
    vrset_look_of(v, &k);
    static swapchain sc;
    if (!sc.n) {
        sc = make_swapchain(VK_FORMAT_R8G8B8A8_UNORM, 64, 32, 2, 1);
        const texture t[2] = {{{{200, 90, 40, 255}}}, {{{100, 45, 20, 128}}}}; /* opaque; half, premultiplied */
        draw(&sc, t, VK_FORMAT_R8G8B8A8_UNORM);
    }
    const double tex[2][3] = {{200 / 255.0, 90 / 255.0, 40 / 255.0}, {100 / 255.0, 45 / 255.0, 20 / 255.0}};
    for (int half_ = 0; half_ < 2; half_++) {
        ini(text);
        const texture dummy = {{{0}}};
        ref_layer r = ref_quad(pose_at(0, 0, -1, 0, 0), 0.4, 0.2, &dummy,
                               half_ ? XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT : 0);
        XrCompositionLayerQuad q = xr_quad(view_space, &r, whole(&sc, (uint32_t)half_));
        const uint8_t *out = show(VK_FORMAT_R8G8B8A8_UNORM, eye_w, eye_h, colours, (void *)&q);
        const uint32_t cx = out_px(0, 0, (0.0315 + 1.8418) / 2.789), cy = eye_h / 2;
        double want[3];
        if (!half_) {
            look_c(&k, tex[0], want);
        } else {
            /* the layer's own colour (alpha taken out, in linear light as the blend is) through the controls, then
             * the blend over the graded picture below it */
            const double a = 128 / 255.0;
            double own[3], under[3], c[3], in[3];
            for (int i = 0; i < 3; i++)
                own[i] = to_enc(to_lin(tex[1][i]) / a);
            look_c(&k, own, own);
            colours(0, (cx + 0.5) / eye_w, (cy + 0.5) / eye_h, c);
            for (int i = 0; i < 3; i++)
                in[i] = stored(VK_FORMAT_R8G8B8A8_UNORM, c[i], 1);
            look_c(&k, in, under);
            for (int i = 0; i < 3; i++)
                want[i] = to_enc(to_lin(own[i]) * a + to_lin(under[i]) * (1 - a));
        }
        const uint8_t *p = pixel(out, 0, cx, cy);
        int ok = 1;
        for (int i = 0; i < 3; i++)
            ok &= fabs(p[i] - want[i] * 255) <= 2.5;
        printf("%-44s %s (%u %u %u, want %.1f %.1f %.1f)\n", half_ ? "colour on a half-transparent menu" : "colour on a menu layer",
               ok ? "ok" : "FAIL", p[0], p[1], p[2], want[0] * 255, want[1] * 255, want[2] * 255);
        failures += !ok;
    }
}

/* compare = 1: left of straight ahead as the game drew it, right with everything. */
static void check_compare(void)
{
    const size_t size = (size_t)eye_w * 2 * eye_h * 4;
    uint8_t *was = malloc(size), *all = malloc(size);
    ini(NULL);
    memcpy(was, show(VK_FORMAT_R8G8B8A8_UNORM, eye_w, eye_h, scene, NULL), size);
    ini("sharpen = 1\ncontrast = 40\n");
    memcpy(all, show(VK_FORMAT_R8G8B8A8_UNORM, eye_w, eye_h, scene, NULL), size);
    ini("sharpen = 1\ncontrast = 40\ncompare = 1\n");
    const uint8_t *out = show(VK_FORMAT_R8G8B8A8_UNORM, eye_w, eye_h, scene, NULL);
    long bad = 0, side[2] = {0, 0};
    for (int e = 0; e < 2; e++) {
        const XrFovf *f = &views_in[e].fov;
        const double at = tan(-f->angleLeft) / (tan(-f->angleLeft) + tan(f->angleRight)) * eye_w;
        for (uint32_t y = 0; y < eye_h; y++)
            for (uint32_t x = 0; x < eye_w; x++) {
                if (fabs(x + 0.5 - at) < 1.5)
                    continue;
                const int right = x + 0.5 > at;
                bad += memcmp(pixel(out, e, x, y), pixel(right ? all : was, e, x, y), 4) != 0;
                side[right] += memcmp(pixel(was, e, x, y), pixel(all, e, x, y), 4) != 0;
            }
    }
    printf("%-44s %s (%ld pixels wrong; the two sides differ in %ld and %ld)\n", "compare view", bad ? "FAIL" : "ok", bad, side[0], side[1]);
    failures += bad != 0 || side[0] < 100000 || side[1] < 100000;
    free(was), free(all);
}

static void check_unset(const char *name, const char *text)
{
    ini(text);
    const uint8_t *out = show(VK_FORMAT_R8G8B8A8_UNORM, eye_w, eye_h, scene, NULL);
    long bad = 0;
    for (int e = 0; e < 2; e++)
        for (uint32_t y = 0; y < eye_h; y++)
            for (uint32_t x = 0; x < eye_w; x++) {
                double c[3];
                if ((x * 7 + y) % 13) /* scene() is slow: a thirteenth of them */
                    continue;
                scene(e, (x + 0.5) / eye_w, (y + 0.5) / eye_h, c);
                const uint8_t *p = pixel(out, e, x, y);
                for (int i = 0; i < 3; i++)
                    bad += p[i] != (uint8_t)(c[i] * 255 + 0.5);
            }
    printf("%-44s %s (%ld values changed)\n", name, bad ? "FAIL" : "ok", bad);
    failures += bad != 0;
}

/* -- 10 bits ------------------------------------------------------------------------------------------------ */
static void tenbit(void)
{
    CHECK(g_null.tenbit, "the headset wasn't told of 10 bits a channel");
    const uint8_t *out = show(VK_FORMAT_R16G16B16A16_SFLOAT, eye_w, eye_h, dark_ramp, NULL);
    long bad = 0, n = 0;
    unsigned char seen[1024] = {0};
    for (int e = 0; e < 2; e++)
        for (uint32_t y = 1; y < eye_h; y += 3)
            for (uint32_t x = 1; x < eye_w; x += 3) {
                double c[3];
                uint32_t v;
                dark_ramp(e, (x + 0.5) / eye_w, (y + 0.5) / eye_h, c);
                memcpy(&v, pixel(out, e, x, y), 4);
                seen[v & 1023] = 1;
                for (int i = 0; i < 3; i++, n++)
                    bad += fabs((double)(v >> (10 * i) & 1023) - c[i] * 1023) > 1.01;
                bad += v >> 30 != 3;
            }
    int steps = 0;
    for (int i = 0; i < 1024; i++)
        steps += seen[i];
    /* red runs over 0.04 of the range: 41 steps of 1023, 10 of 255 */
    printf("%-44s %s (%ld of %ld values wrong, %d steps of red where 8 bits have 11)\n", "10 bits a channel",
           bad || steps < 40 ? "FAIL" : "ok", bad, n, steps);
    failures += bad != 0 || steps < 40;
    /* a menu blended on top of it, and the 8-bit picture a plain copy would have put there */
    static swapchain sc;
    sc = make_swapchain(VK_FORMAT_R8G8B8A8_UNORM, 64, 32, 1, 1);
    const texture t = {{{128, 0, 0, 128}}}; /* half red, premultiplied */
    draw(&sc, &t, VK_FORMAT_R8G8B8A8_UNORM);
    ref_layer r = ref_quad(pose_at(0, 0, -1, 0, 0), 0.4, 0.2, &t, XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT);
    XrCompositionLayerQuad q = xr_quad(view_space, &r, whole(&sc, 0));
    out = show(VK_FORMAT_R8G8B8A8_UNORM, eye_w, eye_h, colours, (void *)&q);
    const uint32_t at[2][2] = {{out_px(0, 0, (0.0315 + 1.8418) / 2.789), eye_h / 2}, {100, 200}};
    for (int i = 0; i < 2; i++) {
        double c[3], want[3];
        uint32_t v;
        colours(0, (at[i][0] + 0.5) / eye_w, (at[i][1] + 0.5) / eye_h, c);
        memcpy(&v, pixel(out, 0, at[i][0], at[i][1]), 4);
        int ok = 1;
        for (int k = 0; k < 3; k++) {
            want[k] = stored(VK_FORMAT_R8G8B8A8_UNORM, c[k], 1);
            if (!i)
                want[k] = to_enc((k ? 0 : to_lin(128 / 255.0)) + to_lin(want[k]) * (1 - 128 / 255.0));
            ok &= fabs((double)(v >> (10 * k) & 1023) - want[k] * 1023) <= 2.5;
        }
        printf("%-44s %s (%u %u %u, want %.1f %.1f %.1f)\n", i ? "10 bits: an 8-bit game beside it" : "10 bits: a menu blended over it",
               ok ? "ok" : "FAIL", v & 1023, v >> 10 & 1023, v >> 20 & 1023, want[0] * 1023, want[1] * 1023, want[2] * 1023);
        failures += !ok;
    }
    /* the blinders over it: each of the three 10-bit channels taken down by the same part, nothing moved inside them */
    float cone[2];
    cmf_cone(1, 1, cone);
    memset(g_null.ctl, 0, sizeof g_null.ctl);
    for (int side = 0; side < 2; side++)
        g_null.ctl[side] = (psvr2_controller){.connected = 1, .source = 1, .pose = {.quat = {0, 0, 0, 1}}};
    uint32_t *plain = malloc((size_t)eye_w * 2 * eye_h * 4);
    memcpy(plain, show(VK_FORMAT_R8G8B8A8_UNORM, eye_w, eye_h, colours, NULL), (size_t)eye_w * 2 * eye_h * 4);
    ini("tenbit = 1\nblinders = 1\n");
    g_null.ctl[0].stick[1] = 1;
    for (int k = 0; k < 12; k++, g_null.ahead_us += 60000)
        out = show(VK_FORMAT_R8G8B8A8_UNORM, eye_w, eye_h, colours, NULL);
    long off = 0, inside = 0, dark = 0;
    for (int e = 0; e < 2; e++) {
        const XrFovf *f = &views_in[e].fov;
        const double l = tan(f->angleLeft), r = tan(f->angleRight), up = tan(f->angleUp), down = tan(f->angleDown);
        for (uint32_t y = 1; y < eye_h; y += 3)
            for (uint32_t x = 1; x < eye_w; x += 3) {
                const double tx = l + (x + 0.5) / eye_w * (r - l), ty = up + (y + 0.5) / eye_h * (down - up);
                double keep = fmin(1, fmax(0, 1 - (sqrt(tx * tx + ty * ty) - cone[0]) * cone[1]));
                uint32_t v, was;
                memcpy(&v, pixel(out, e, x, y), 4);
                memcpy(&was, pixel((const uint8_t *)plain, e, x, y), 4);
                inside += keep > 0.9999, dark += keep < 0.0001;
                off += keep > 0.9999 && v != was;
                keep = keep * keep * (3 - 2 * keep);
                for (int k = 0; k < 3; k++)
                    off += fabs((double)(v >> (10 * k) & 1023) - keep * (was >> (10 * k) & 1023)) > 1.5;
            }
    }
    free(plain);
    CHECK(!off && inside > 10000 && dark > 10000, "blinders at 10 bits: %ld values wrong, %ld pixels clear, %ld black", off, inside, dark);
    printf("10 bits: the blinders over it                %s (%ld clear, %ld black)\n", off ? "FAIL" : "ok", inside, dark);
}

/* -- GPU time ------------------------------------------------------------------------------------------------ */
/* The sharp area: inside it the picture is what the settings give everywhere, past its rim it is what it is without
 * them, and between the two somewhere between. (gx, gy): the area's middle, tangents x right and y up. */
static void area_holds(const char *name, const uint8_t *got, const uint8_t *whole, const uint8_t *none, double gx, double gy, double size)
{
    long in = 0, rim = 0, past = 0, bad_in = 0, bad_rim = 0, bad_past = 0, differ = 0, mixed = 0;
    const double gl = sqrt(gx * gx + gy * gy + 1);
    for (int e = 0; e < 2; e++) {
        const XrFovf *f = &views_in[e].fov;
        const double l = tan(f->angleLeft), r = tan(f->angleRight), u = tan(f->angleUp), d = tan(f->angleDown);
        for (uint32_t y = 0; y < eye_h; y++)
            for (uint32_t x = 0; x < eye_w; x++) {
                const double tx = l + (x + 0.5) / eye_w * (r - l), ty = u + (y + 0.5) / eye_h * (d - u);
                const double a = acos((tx * gx + ty * gy + 1) / (gl * sqrt(tx * tx + ty * ty + 1))) * 57.29577951;
                const uint8_t *p = pixel(got, e, x, y), *w = pixel(whole, e, x, y), *n = pixel(none, e, x, y);
                int far_w = 0, far_n = 0, out = 0;
                for (int c = 0; c < 3; c++) {
                    const int lo = w[c] < n[c] ? w[c] : n[c], hi = w[c] < n[c] ? n[c] : w[c];
                    far_w = abs(p[c] - w[c]) > far_w ? abs(p[c] - w[c]) : far_w;
                    far_n = abs(p[c] - n[c]) > far_n ? abs(p[c] - n[c]) : far_n;
                    out |= p[c] < lo - 1 || p[c] > hi + 1;
                    differ += c == 0 && abs(w[c] - n[c]) > 3;
                }
                if (a < size - 0.25)
                    in++, bad_in += far_w > 1;
                else if (a > size + GAZE_RIM + 0.25)
                    past++, bad_past += far_n > 0;
                else
                    rim++, bad_rim += out, mixed += far_w > 1 && far_n > 1;
            }
    }
    CHECK(in > 1000 && past > 1000 && rim > 1000 && differ > 5000, "%s: nothing to see (%ld in, %ld rim, %ld past, %ld differ)", name, in, rim, past, differ);
    CHECK(!bad_in && !bad_past && bad_rim * 2000 < rim && mixed, "%s: wrong pixels: %ld of %ld inside, %ld of %ld on the rim, %ld of %ld past it (%ld mixed)",
          name, bad_in, in, bad_rim, rim, bad_past, past, mixed);
    printf("%-34s %.0f%% of the picture inside, %.0f%% rim\n", name, 100.0 * (double)in / (double)(in + rim + past), 100.0 * (double)rim / (double)(in + rim + past));
}

static uint8_t *kept(const uint8_t *out)
{
    const size_t n = (size_t)(pixel(out, 1, eye_w - 1, eye_h - 1) - out) + 4;
    uint8_t *k = malloc(n);
    return memcpy(k, out, n);
}

static void check_area(void)
{
    static const struct { const char *name, *set, *none; int sharpen; } W[] = {
        {"sharpening", "sharpen = 1\n", NULL, 1},
        {"sharpening and smooth", "sharpen = 1\nsmooth = 1\n", "smooth = 1\n", 1},
        {"Catmull-Rom", "upscale = 2\n", "upscale = 1\nhighlights = 1\n", 0},
        {"Lanczos", "upscale = 3\n", "upscale = 1\nhighlights = 1\n", 0},
        {"FSR 1", "upscale = 4\n", "upscale = 1\nhighlights = 1\n", 0}};
    for (int i = 0; i < (int)(sizeof W / sizeof *W); i++) {
        const uint32_t w = W[i].sharpen ? eye_w : eye_w * 2 / 3, h = W[i].sharpen ? eye_h : eye_h * 2 / 3;
        const picture fn = W[i].sharpen ? jagged : scene;
        char text[120], name[80];
        g_null.gaze = 0;
        ini(W[i].set);
        uint8_t *whole = kept(show(VK_FORMAT_R8G8B8A8_UNORM, w, h, fn, NULL));
        ini(W[i].none);
        uint8_t *none = kept(show(VK_FORMAT_R8G8B8A8_UNORM, w, h, fn, NULL));
        snprintf(text, sizeof text, "%sarea = 2\nareasize = 15\n", W[i].set);
        ini(text);
        snprintf(name, sizeof name, "%s in the middle, 15 degrees", W[i].name);
        area_holds(name, show(VK_FORMAT_R8G8B8A8_UNORM, w, h, fn, NULL), whole, none, 0, 0, 15);
        snprintf(text, sizeof text, "%sarea = 1\n", W[i].set);
        ini(text);
        const uint8_t *out = NULL;
        if (i == 0) { /* not tracked yet: the middle, wider */
            for (int k = 0; k < 3; k++)
                out = show(VK_FORMAT_R8G8B8A8_UNORM, w, h, fn, NULL);
            area_holds("no gaze yet: the middle, wider", out, whole, none, 0, 0, 20 + GAZE_WIDER);
        }
        g_null.gaze = 1, g_null.gaze_at[0] = 0.35f - 0.2f * (float)i, g_null.gaze_at[1] = 0.25f;
        for (int k = 0; k < 4; k++, g_null.ahead_us += 100000)
            out = show(VK_FORMAT_R8G8B8A8_UNORM, w, h, fn, NULL);
        snprintf(name, sizeof name, "%s where you look", W[i].name);
        area_holds(name, out, whole, none, g_null.gaze_at[0], g_null.gaze_at[1], 20);
        if (i == 0) { /* the eyes lost (the headset off, or a tracker that stopped) */
            g_null.gaze = 0;
            for (int k = 0; k < 12; k++, g_null.ahead_us += 100000)
                out = show(VK_FORMAT_R8G8B8A8_UNORM, w, h, fn, NULL);
            area_holds("the gaze lost: the middle, wider", out, whole, none, 0, 0, 20 + GAZE_WIDER);
        }
        free(whole), free(none);
    }
    g_null.gaze = 0;
}

/* -- the menu in the headset (xr_menu.c) ------------------------------------------------------------------ */
static uint8_t panel[VRM_W * VRM_H * 4];

/* a panel and the game behind it, pixel by pixel: its picture (w x h, in `panel`) where a ray meets it, the game's own
 * pixel elsewhere. Upright, `away` in front of the head, `size` metres wide, its middle `below` the eyes. */
static void check_panel_at(const char *name, const uint8_t *out, picture fn, int w_px, int h_px, double away, double size, double below)
{
    tally t = {0};
    long inside = 0, outside = 0, touched = 0;
    const double high = size * h_px / w_px;
    for (int e = 0; e < 2; e++) {
        const XrFovf *f = &views_in[e].fov;
        const double ex = views_in[e].pose.position.x, l = tan(f->angleLeft), r = tan(f->angleRight), up = tan(f->angleUp), down = tan(f->angleDown);
        for (int y = 2; y < (int)eye_h; y += 3)
            for (int x = 2; x < (int)eye_w; x += 3) {
                const double tx = l + (x + 0.5) / eye_w * (r - l), ty = up + (y + 0.5) / eye_h * (down - up);
                const double u = (ex + away * tx) / size + 0.5, v = 0.5 - (away * ty + below) / high;
                const uint8_t *got = pixel(out, e, (uint32_t)x, (uint32_t)y);
                double c[3];
                fn(e, (x + 0.5) / eye_w, (y + 0.5) / eye_h, c);
                if (u < -0.002 || u > 1.002 || v < -0.002 || v > 1.002) {
                    outside++;
                    for (int k = 0; k < 3; k++)
                        touched += fabs(got[k] - floor(c[k] * 255 + 0.5)) > (g_null.tenbit ? 1.01 : 0.01);
                    continue;
                }
                if (u < 0.002 || u > 0.998 || v < 0.002 || v > 0.998)
                    continue; /* the rim */
                inside++;
                const double px = u * w_px - 0.5, py = v * h_px - 0.5;
                const int x0 = C_((int)floor(px), w_px - 1), y0 = C_((int)floor(py), h_px - 1);
                const double fx = px - x0, fy = py - y0;
                double q[4] = {0};
                for (int j = 0; j < 2; j++)
                    for (int i = 0; i < 2; i++) {
                        const uint8_t *m = panel + ((size_t)(y0 + j) * VRM_W + (size_t)(x0 + i)) * 4;
                        const double w = (i ? fx : 1 - fx) * (j ? fy : 1 - fy);
                        for (int k = 0; k < 4; k++)
                            q[k] += w * (k < 3 ? to_lin(m[k] / 255.0) : m[k] / 255.0);
                    }
                double want[3];
                for (int k = 0; k < 3; k++)
                    want[k] = to_enc(to_lin(floor(c[k] * 255 + 0.5) / 255) * (1 - q[3]) + q[k] * q[3]);
                score(&t, got, want);
            }
    }
    verdict(name, &t, 50); /* the GPU's bilinear weights are 1/256 steps: an edge of a letter is off by one or two */
    CHECK(touched == 0 && outside > 10000 && inside > 2000, "%s: %ld of %ld values beside the panel changed (%ld inside)", name, touched, outside, inside);
}

static void check_panel(const char *name, const uint8_t *out, picture fn)
{
    menu_draw(panel, VRM_W);
    check_panel_at(name, out, fn, VRM_W, VRM_H, VRM_AWAY_M, VRM_SIZE_M, VRM_BELOW_M);
}

static const uint8_t *menu_press(uint32_t pad)
{
    g_null.pad = pad;
    show(VK_FORMAT_R8G8B8A8_UNORM, eye_w, eye_h, colours, NULL);
    g_null.pad = 0;
    return show(VK_FORMAT_R8G8B8A8_UNORM, eye_w, eye_h, colours, NULL);
}

static int vr_ini(char *text, size_t n)
{
    char path[240];
    snprintf(path, sizeof path, "%s/vr.ini", dir);
    FILE *f = fopen(path, "rb");
    const size_t got = f ? fread(text, 1, n - 1, f) : 0;
    if (f)
        fclose(f);
    text[got] = 0;
    return f != NULL;
}

static void check_menu(void)
{
    const uint32_t open = VRM_PAD_L1 | VRM_PAD_R1 | VRM_PAD_TOUCH;
    char text[400];
    ini(NULL);
    g_null.pad_on = 1;
    const uint8_t *out = menu_press(open);
    CHECK(menu_open(), "L1 + R1 + touchpad opens the menu");
    check_panel("the menu's panel over the game", out, colours);
    /* the game's controllers: nothing while it is open */
    psvr2_controller c[2] = {{.connected = 1, .buttons = PSVR2_BTN_A | PSVR2_BTN_TRIGGER, .trigger = 1, .stick = {1, 0}, .tracked = 1}, {0}};
    c[1] = c[0];
    menu_controllers(c);
    CHECK(!c[0].buttons && !c[1].buttons && c[0].trigger == 0 && c[1].stick[0] == 0 && c[0].connected && c[0].tracked, "Sense: connected and tracked, no input");
    ps5xr_pad p = {.size = sizeof p, .held = VRM_PAD_CROSS, .pressed = VRM_PAD_CROSS, .lx = 255, .ly = 10, .rx = 3, .ry = 4, .l2 = 9, .r2 = 200};
    CHECK(ps5xr_host_pad(&p) && !p.held && !p.pressed && p.neutral && p.lx == 0x80 && p.r2 == 0, "DualSense: no input");
    memset(g_null.ctl, 0, sizeof g_null.ctl);
    p = (ps5xr_pad){.size = sizeof p, .lx = 128, .ly = 128, .rx = 128, .ry = 128};
    ps5xr_host_pad(&p);
    g_null.ahead_us += 1000000; /* the title's pad is quiet again: the peek counts */
    show(VK_FORMAT_R8G8B8A8_UNORM, eye_w, eye_h, colours, NULL);
    show(VK_FORMAT_R8G8B8A8_UNORM, eye_w, eye_h, colours, NULL);
    while (menu_open()) { /* the cross above chose a line: closed and opened afresh */
        menu_press(VRM_PAD_CIRCLE);
    }
    ini(NULL);
    menu_press(open);
    /* a change is live, written only once kept */
    menu_press(VRM_PAD_RIGHT);
    CHECK(set_value(VRSET_SHARPEN) == 0.25f && !vr_ini(text, sizeof text), "sharpen 25%% is live, nothing written");
    menu_press(VRM_PAD_R1);
    for (int i = 0; i < 3; i++)
        menu_press(VRM_PAD_DOWN);
    out = menu_press(VRM_PAD_LEFT);
    CHECK(set_value(VRSET_SATURATION) == -15, "saturation -15%% (%g)", (double)set_value(VRSET_SATURATION));
    for (int i = 0; i < 2; i++)
        out = menu_press(VRM_PAD_LEFT);
    CHECK(set_value(VRSET_SATURATION) == -100, "grey (%g)", (double)set_value(VRSET_SATURATION));
    const uint8_t *far = pixel(out, 0, 30, 30);
    CHECK(abs(far[0] - far[1]) <= 1 && abs(far[1] - far[2]) <= 1, "the game is grey (%d %d %d)", far[0], far[1], far[2]);
    int mint = 0;
    for (uint32_t y = 0; y < eye_h; y++)
        for (uint32_t x = 0; x < eye_w; x++) {
            const uint8_t *q = pixel(out, 0, x, y);
            mint += q[1] > q[0] + 90 && q[1] > q[2] + 60;
        }
    CHECK(mint > 2000, "the panel keeps its colours (%d mint pixels)", mint);
    menu_press(VRM_PAD_CIRCLE);
    CHECK(menu_open() && set_value(VRSET_SATURATION) == -100, "the question, still live");
    menu_press(VRM_PAD_CROSS);
    CHECK(!menu_open() && vr_ini(text, sizeof text) && strstr(text, "sharpen = 0.25\n") && strstr(text, "saturation = -100\n"), "kept: vr.ini has both (%s)", text);
    g_null.ahead_us += 1100000;
    show(VK_FORMAT_R8G8B8A8_UNORM, eye_w, eye_h, colours, NULL);
    CHECK(set_value(VRSET_SATURATION) == -100 && set_value(VRSET_SHARPEN) == 0.25f, "in force from the file");
    /* undone by no answer */
    menu_press(open);
    menu_press(VRM_PAD_RIGHT);
    menu_press(VRM_PAD_CIRCLE);
    CHECK(menu_open() && set_value(VRSET_SATURATION) == -30, "changed again (%g)", (double)set_value(VRSET_SATURATION));
    g_null.ahead_us += 16000000;
    show(VK_FORMAT_R8G8B8A8_UNORM, eye_w, eye_h, colours, NULL);
    CHECK(!menu_open() && set_value(VRSET_SATURATION) == -100, "no answer for 15 s: as before");
    /* both grips and both sticks; what the game sees of it */
    g_null.pad_on = 0;
    ini(NULL);
    show(VK_FORMAT_R8G8B8A8_UNORM, eye_w, eye_h, colours, NULL);
    for (int side = 0; side < 2; side++)
        g_null.ctl[side] = (psvr2_controller){.connected = 1, .source = 1, .buttons = PSVR2_BTN_GRIP | PSVR2_BTN_STICK, .grip = 1, .pose = {.quat = {0, 0, 0, 1}}};
    memcpy(c, g_null.ctl, sizeof c);
    menu_controllers(c);
    CHECK(c[0].buttons == PSVR2_BTN_GRIP && c[1].buttons == PSVR2_BTN_GRIP && c[0].grip == 1, "the game keeps the grips, not the two stick clicks");
    show(VK_FORMAT_R8G8B8A8_UNORM, eye_w, eye_h, colours, NULL);
    CHECK(menu_open(), "the Sense shortcut opens it");
    for (int side = 0; side < 2; side++)
        g_null.ctl[side].buttons = 0, g_null.ctl[side].grip = 0;
    g_null.ahead_us += 200000;
    show(VK_FORMAT_R8G8B8A8_UNORM, eye_w, eye_h, colours, NULL);
    g_null.ahead_us += 200000;
    g_null.ctl[1].buttons = PSVR2_BTN_B;
    show(VK_FORMAT_R8G8B8A8_UNORM, eye_w, eye_h, colours, NULL);
    CHECK(!menu_open(), "circle closes it");
    memcpy(c, g_null.ctl, sizeof c);
    menu_controllers(c);
    CHECK(!c[1].buttons, "and isn't the game's");
    memset(g_null.ctl, 0, sizeof g_null.ctl);
    out = show(VK_FORMAT_R8G8B8A8_UNORM, eye_w, eye_h, colours, NULL);
    check_unset("the menu closed: the game's own pixels again", NULL);
}

/* -- the performance view (xr_perf.c, core/perf.h) ---------------------------------------------------------- */
static int sensed, sensed_power;
static void nothing(void);
void perf_sensors(prf_sensors *out, bool power) /* the console's, stood in for */
{
    *out = (prf_sensors){.cpu_c = 61, .gpu_c = 63, .mhz = 3500, .watts = power ? 142 : 0};
    sensed++, sensed_power += power;
}

static void check_perf_panel(const char *name, const uint8_t *out)
{
    const int rows = perf_draw(panel, VRM_W);
    check_panel_at(name, out, colours, PRF_W, rows, PRF_AWAY_M, PRF_W * PRF_M_PER_PX, PRF_LOW_M + 0.5 * rows * PRF_M_PER_PX);
}

static const uint8_t *frames(int n, uint64_t us)
{
    const uint8_t *out = NULL;
    for (int i = 0; i < n; i++, g_null.ahead_us += us)
        out = show(VK_FORMAT_R8G8B8A8_UNORM, eye_w, eye_h, colours, NULL);
    return out;
}

static void check_perf(void)
{
    const uint32_t open = VRM_PAD_L1 | VRM_PAD_R1 | VRM_PAD_TOUCH;
    memset(g_null.ctl, 0, sizeof g_null.ctl);
    check_unset("no performance view: the game's own pixels", NULL);
    CHECK(perf_level() == PRF_OFF && !sensed, "off: the sensors are left alone");
    ini("perf = 1\n");
    const uint8_t *out = frames(60, 20000);
    CHECK(perf_level() == PRF_FPS && perf_rows() == 56 && !sensed, "frames a second only (%d rows)", perf_rows());
    check_perf_panel("performance view: frames a second", out);
    ini("perf = 2\n");
    out = frames(8, 20000);
    for (int i = 0; i < 100 && !sensed; i++)
        usleep(20000); /* the sensors' own thread */
    usleep(30000);
    out = frames(60, 20000);
    prf_numbers o = {0};
    CHECK(perf_level() == PRF_ALL && sensed && sensed_power, "everything, with the sensors");
    check_perf_panel("performance view: everything", out);
    perf_look(&o);
    CHECK(o.real > 35 && o.real < 50.5 && o.low > 1 && o.low <= o.real + 0.5f && o.hz == 90, "%g fps, 1%% low %g, of %g Hz", (double)o.real, (double)o.low, (double)o.hz);
    CHECK(fabsf(o.shown - o.real) < 5, "shown %g", (double)o.shown);
    CHECK(o.gpu_ours > 0 && o.game_w == (int)eye_w && o.out_w == (int)eye_w && o.sense.cpu_c == 61 && o.sense.watts == 142, "our GPU time %g ms, %d wide, %d degrees, %d W", (double)o.gpu_ours, o.game_w, o.sense.cpu_c, o.sense.watts);
    /* with the menu open its line is on the menu, and the panel is the menu's */
    g_null.pad_on = 1;
    menu_press(open);
    out = frames(3, 20000);
    CHECK(menu_open() && strstr(perf_strip(), " fps    1% low "), "on the menu: %s", perf_strip());
    check_panel("the menu with the numbers on it", out, colours);
    menu_press(VRM_PAD_CIRCLE);
    g_null.pad_on = 0;
    out = frames(2, 20000);
    CHECK(!menu_open(), "closed");
    check_perf_panel("performance view: back after the menu", out);
    /* only while a Sense controller is turned over */
    ini("perf = 3\n");
    check_unset("turned over: not yet", "perf = 3\n");
    g_null.ctl[0] = (psvr2_controller){.connected = 1, .source = 1, .pose = {.quat = {0, 0, 1, 0}}};
    out = frames(10, 200000);
    CHECK(perf_level() == PRF_ALL, "turned over");
    check_perf_panel("performance view: controller turned over", out);
    g_null.ctl[0].pose.quat[2] = 0, g_null.ctl[0].pose.quat[3] = 1;
    frames(10, 200000);
    CHECK(perf_level() == PRF_OFF, "upright again");
    memset(g_null.ctl, 0, sizeof g_null.ctl);
    check_unset("the view gone: the game's own pixels", NULL);
    /* a frame without pictures stays none: the last one is shown again, not a panel on black */
    ini("perf = 2\n");
    frames(3, 20000);
    const int submits = g_null.submits;
    begin(view_space);
    nothing();
    CHECK(g_null.submits == submits, "no picture from the game: none from the view");
    ini(NULL);
    frames(1, 20000);
}

/* -- comfort (xr_comfort.c, core/comfort.h) ---------------------------------------------------------------- */
/* the blinders over the game's picture: every value the game's, darkened past the cone, black beyond its rim */
static void check_blinders(const char *name, const uint8_t *out, float strength, float closed)
{
    float cone[2];
    cmf_cone(strength, closed, cone);
    tally t = {0};
    long clear = 0, moved = 0, black = 0, lit = 0;
    for (int e = 0; e < 2; e++) {
        const XrFovf *f = &views_in[e].fov;
        const double l = tan(f->angleLeft), r = tan(f->angleRight), up = tan(f->angleUp), down = tan(f->angleDown);
        for (int y = 1; y < (int)eye_h; y += 3)
            for (int x = 1; x < (int)eye_w; x += 3) {
                const double tx = l + (x + 0.5) / eye_w * (r - l), ty = up + (y + 0.5) / eye_h * (down - up);
                double keep = 1 - (sqrt(tx * tx + ty * ty) - cone[0]) * cone[1], c[3], want[3];
                keep = keep < 0 ? 0 : keep > 1 ? 1 : keep;
                const double k = keep * keep * (3 - 2 * keep);
                colours(e, (x + 0.5) / eye_w, (y + 0.5) / eye_h, c);
                const uint8_t *got = pixel(out, e, (uint32_t)x, (uint32_t)y);
                int sum = 0;
                for (int i = 0; i < 3; i++)
                    want[i] = floor(c[i] * 255 + 0.5) / 255 * k, sum += got[i];
                if (keep > 0.9999)
                    for (int i = 0; i < 3; i++)
                        clear++, moved += got[i] != (int)floor(c[i] * 255 + 0.5);
                if (keep < 0.0001)
                    black++, lit += sum != 0;
                score(&t, got, want);
            }
    }
    verdict(name, &t, 100000);
    CHECK(clear > 10000 && black > 10000 && !moved && !lit, "%s: %ld clear values, %ld of them changed; %ld black pixels, %ld of them lit", name, clear, moved, black, lit);
}

static XrSpace space_of(XrReferenceSpaceType type)
{
    XrReferenceSpaceCreateInfo ci = {XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    ci.referenceSpaceType = type;
    ci.poseInReferenceSpace.orientation.w = 1;
    XrSpace out = XR_NULL_HANDLE;
    XR(xrCreateReferenceSpace(ss, &ci, &out));
    return out;
}
/* the head as the game sees it at `time` in `space`: its place and how far it is turned, to the left positive */
static float head_in(XrSpace space, XrTime time, float pos[3])
{
    XrSpaceLocation at = {XR_TYPE_SPACE_LOCATION};
    XR(xrLocateSpace(view_space, space, time, &at));
    pos[0] = at.pose.position.x, pos[1] = at.pose.position.y, pos[2] = at.pose.position.z;
    const float q[4] = {at.pose.orientation.x, at.pose.orientation.y, at.pose.orientation.z, at.pose.orientation.w};
    return cmf_yaw(q);
}
static bool near_to(const float a[3], const float b[3], float off)
{
    return fabsf(a[0] - b[0]) < off && fabsf(a[1] - b[1]) < off && fabsf(a[2] - b[2]) < off;
}

/* a frame of a game that reads its controllers and shows a picture */
static void frame_of(void)
{
    psvr2_controller c[2];
    memcpy(c, g_null.ctl, sizeof c);
    menu_controllers(c);
    show(VK_FORMAT_R8G8B8A8_UNORM, eye_w, eye_h, colours, NULL);
}
/* one without a picture */
static void nothing(void)
{
    XrFrameEndInfo ei = {XR_TYPE_FRAME_END_INFO};
    ei.displayTime = frame_time;
    ei.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    XR(xrEndFrame(ss, &ei));
}

static void check_comfort(void)
{
    psvr2_controller c[2];
    char text[80];
    memset(g_null.ctl, 0, sizeof g_null.ctl);
    for (int side = 0; side < 2; side++)
        g_null.ctl[side] = (psvr2_controller){.connected = 1, .source = 1, .pose = {.quat = {0, 0, 0, 1}}};
    /* blinders: open while nobody moves, closed while the left stick is pushed, gone again after */
    check_unset("blinders, standing still: the game's own pixels", "blinders = 1\n");
    static const float strength[3] = {0.35f, 0.6f, 1};
    const uint8_t *out = NULL;
    for (int i = 0; i < 3; i++) {
        snprintf(text, sizeof text, "blinders = %g\n", (double)strength[i]);
        ini(text);
        g_null.ctl[0].stick[1] = 1;
        for (int k = 0; k < 12; k++, g_null.ahead_us += 60000)
            out = show(VK_FORMAT_R8G8B8A8_UNORM, eye_w, eye_h, colours, NULL);
        snprintf(text, sizeof text, "blinders %g%%, walking", (double)strength[i] * 100);
        check_blinders(text, out, strength[i], 1);
        g_null.ctl[0].stick[1] = 0;
        for (int k = 0; k < 12; k++, g_null.ahead_us += 60000)
            show(VK_FORMAT_R8G8B8A8_UNORM, eye_w, eye_h, colours, NULL);
    }
    check_unset("blinders, standing again", "blinders = 1\n");
    /* the menu over them keeps its picture */
    ini("blinders = 1\n");
    g_null.ctl[0].stick[1] = 1;
    for (int k = 0; k < 12; k++, g_null.ahead_us += 60000)
        show(VK_FORMAT_R8G8B8A8_UNORM, eye_w, eye_h, colours, NULL);
    g_null.ctl[0].stick[1] = 0;

    /* turning in steps: the head stays where it is and is turned, in every space, and the headset gets its real pose */
    const XrSpace local = space_of(XR_REFERENCE_SPACE_TYPE_LOCAL), stage = space_of(XR_REFERENCE_SPACE_TYPE_STAGE);
    const psvr2_pose still = g_null.head;
    float was[2][3], is[3], yaw;
    ini(NULL);
    frame_of();
    g_null.head.pos[0] += 0.4f, g_null.head.pos[2] -= 0.3f; /* a step away from where LOCAL was placed */
    g_null.ahead_us += 1000000;
    begin(local);
    const float yaw0 = head_in(local, frame_time, was[0]);
    head_in(stage, frame_time, was[1]);
    nothing();
    CHECK(fabsf(yaw0) < 0.01f, "straight ahead before any turn (%g)", (double)yaw0);
    buttons_read(); /* a game that reads its hands, though not right here: no gamepad for it */
    ini("turn = 1\nturnback = 1\n");
    for (int k = 0; k < 2; k++, g_null.ahead_us += 60000)
        show(VK_FORMAT_R8G8B8A8_UNORM, eye_w, eye_h, colours, NULL);
    const XrTime before = frame_time;
    g_null.ctl[1].stick[0] = 1;
    memcpy(c, g_null.ctl, sizeof c);
    menu_controllers(c);
    CHECK(c[1].stick[0] == 0 && c[0].connected && c[1].connected, "the turning stick isn't the game's");
    ps5xr_pad p = {.size = sizeof p, .lx = 200, .ly = 10, .rx = 128, .ry = 128};
    CHECK(!ps5xr_host_pad(&p) && p.lx == 200 && p.rx == 128, "a resting pad is the game's as it is");
    p.rx = 10, p.ry = 30;
    CHECK(ps5xr_host_pad(&p) && p.rx == 0x80 && p.ry == 30 && p.lx == 200, "the pad's right stick: sideways taken, ahead left (%d %d)", p.rx, p.ry);
    p.rx = 128, p.ry = 128;
    ps5xr_host_pad(&p);
    begin(local);
    for (int i = 0; i < 2; i++) {
        yaw = head_in(i ? stage : local, frame_time, is);
        CHECK(fabsf(yaw + 30) < 0.01f && near_to(is, was[i], 0.001f), "%s: turned %g degrees on the spot (%g %g %g, was %g %g %g)", i ? "STAGE" : "LOCAL", (double)yaw,
              (double)is[0], (double)is[1], (double)is[2], (double)was[i][0], (double)was[i][1], (double)was[i][2]);
    }
    /* a game a frame ahead of its picture: the frame before is still counted from before the turn */
    yaw = head_in(local, before, is);
    CHECK(fabsf(yaw) < 0.01f && near_to(is, was[0], 0.001f), "the frame before keeps its own place (%g)", (double)yaw);
    {
        XrCompositionLayerProjectionView v[2];
        XrCompositionLayerProjection l = {XR_TYPE_COMPOSITION_LAYER_PROJECTION};
        l.space = local, l.viewCount = 2, l.views = v;
        swapchain *sc = eyes_swapchain(VK_FORMAT_R8G8B8A8_UNORM, eye_w, eye_h);
        for (int e = 0; e < 2; e++) {
            v[e] = (XrCompositionLayerProjectionView){XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW};
            v[e].pose = views_in[e].pose, v[e].fov = views_in[e].fov;
            v[e].subImage = (XrSwapchainSubImage){sc->h, {{e ? (int)eye_w + 2 * MARGIN : MARGIN, MARGIN}, {(int32_t)eye_w, (int32_t)eye_h}}, 0};
        }
        const XrCompositionLayerBaseHeader *layer = (void *)&l;
        end(&layer, 1);
        CHECK(near_to(g_null.last_pose.pos, g_null.head.pos, 0.001f) && fabsf(cmf_yaw(g_null.last_pose.quat)) < 0.02f, "the headset is told the head's real pose (turned %g)",
              (double)cmf_yaw(g_null.last_pose.quat));
    }
    g_null.ctl[1].stick[0] = 0;
    frame_of();
    g_null.ctl[1].stick[1] = -1;
    frame_of();
    begin(local);
    yaw = head_in(local, frame_time, is);
    CHECK(fabsf(yaw - 150) < 0.01f && near_to(is, was[0], 0.001f), "round: %g degrees", (double)yaw);
    nothing();
    g_null.ctl[1].stick[1] = 0;
    /* centred again by the menu: straight ahead is where the head looks */
    sess_recenter((ps5xr_session *)ss, true);
    begin(local);
    yaw = head_in(local, frame_time, is);
    CHECK(fabsf(yaw) < 0.01f && near_to(is, (float[3]){0, 0, 0}, 0.001f), "centred: turned by nothing (%g)", (double)yaw);
    nothing();

    /* height, and sitting down in a standing game */
    begin(stage), head_in(local, frame_time, was[0]), head_in(stage, frame_time, was[1]), nothing();
    ini("height = 20\n");
    frame_of();
    begin(stage);
    head_in(local, frame_time, is);
    CHECK(fabsf(is[1] - was[0][1] - 0.2f) < 0.001f, "20 cm higher in LOCAL");
    head_in(stage, frame_time, is);
    CHECK(fabsf(is[1] - was[1][1] - 0.2f) < 0.001f, "and in STAGE");
    nothing();
    g_null.head.pos[1] = 1.15f; /* sitting */
    sess_recenter((ps5xr_session *)ss, true);
    ini("seated = 1\n");
    frame_of();
    begin(stage);
    head_in(stage, frame_time, is);
    CHECK(fabsf(is[1] - 1.6f) < 0.001f, "sitting: the eyes as high as a standing player's (%g)", (double)is[1]);
    head_in(local, frame_time, is);
    CHECK(fabsf(is[1]) < 0.001f, "a game that counts from the head is left as it is");
    nothing();
    /* looking further */
    g_null.head = still;
    sess_recenter((ps5xr_session *)ss, true);
    ini("neck = 1.5\n");
    frame_of();
    for (int d = 2; d <= 40; d += 2) { /* 40 to the left, as a neck turns */
        if (d > 2)
            nothing();
        g_null.head.quat[1] = sinf((float)d * 0.5f * 0.017453293f), g_null.head.quat[3] = cosf((float)d * 0.5f * 0.017453293f);
        begin(local);
    }
    yaw = head_in(local, frame_time, is);
    CHECK(fabsf(yaw - 60) < 0.02f && near_to(is, (float[3]){0, 0, 0}, 0.001f), "half as far again: %g", (double)yaw);
    nothing();
    for (int d = 38; d >= 0; d -= 2) {
        if (d < 38)
            nothing();
        g_null.head.quat[1] = sinf((float)d * 0.5f * 0.017453293f), g_null.head.quat[3] = cosf((float)d * 0.5f * 0.017453293f);
        begin(local);
    }
    yaw = head_in(local, frame_time, is);
    CHECK(fabsf(yaw) < 0.01f, "and back to straight ahead (%g)", (double)yaw);
    nothing();
    xrDestroySpace(local), xrDestroySpace(stage);
    memset(g_null.ctl, 0, sizeof g_null.ctl);
    g_null.ahead_us += 1000000;
    check_unset("comfort all off: the game's own pixels", NULL);
}

/* -- buttons (xr_buttons.c, core/buttons.h) ----------------------------------------------------------------- */
/* buttons.txt as the app writes it */
static void map(const char *text)
{
    char a[240];
    snprintf(a, sizeof a, "%s/buttons.txt", dir);
    remove(a);
    if (text) {
        FILE *f = fopen(a, "wb");
        if (!f || fputs(text, f) < 0 || fclose(f))
            exit(1);
    }
    g_null.ahead_us += 1100000;
    frame_of();
}

/* a game with Touch bindings for everything on both controllers */
enum { G_X, G_Y, G_A, G_B, G_MENU, G_L3, G_R3, G_TOUCHX, G_TOUCHA, G_BOOLS, G_LT = G_BOOLS, G_RT, G_LG, G_RG, G_FLOATS,
       G_LS = G_FLOATS, G_RS, G_HAND, G_BUZZ, G_N };
static XrAction act_of[G_N];
static XrActionSet game_set;
static XrPath hand_path[2];
static XrSpace hand_space[2];
static struct { uint32_t on, touched; float v[4], stick[2][2]; } got; /* what the game has of them: a letter's bit, LT RT LG RG */

static void game_init(void)
{
    static const struct { const char *name, *path; XrActionType type; } A[] = {
        {"x", "left/input/x/click", XR_ACTION_TYPE_BOOLEAN_INPUT}, {"y", "left/input/y/click", XR_ACTION_TYPE_BOOLEAN_INPUT},
        {"a", "right/input/a/click", XR_ACTION_TYPE_BOOLEAN_INPUT}, {"b", "right/input/b/click", XR_ACTION_TYPE_BOOLEAN_INPUT},
        {"menu", "left/input/menu/click", XR_ACTION_TYPE_BOOLEAN_INPUT},
        {"l3", "left/input/thumbstick/click", XR_ACTION_TYPE_BOOLEAN_INPUT}, {"r3", "right/input/thumbstick/click", XR_ACTION_TYPE_BOOLEAN_INPUT},
        {"touch_x", "left/input/x/touch", XR_ACTION_TYPE_BOOLEAN_INPUT}, {"touch_a", "right/input/a/touch", XR_ACTION_TYPE_BOOLEAN_INPUT},
        {"lt", "left/input/trigger/value", XR_ACTION_TYPE_FLOAT_INPUT}, {"rt", "right/input/trigger/value", XR_ACTION_TYPE_FLOAT_INPUT},
        {"lg", "left/input/squeeze/value", XR_ACTION_TYPE_FLOAT_INPUT}, {"rg", "right/input/squeeze/value", XR_ACTION_TYPE_FLOAT_INPUT},
        {"ls", "left/input/thumbstick", XR_ACTION_TYPE_VECTOR2F_INPUT}, {"rs", "right/input/thumbstick", XR_ACTION_TYPE_VECTOR2F_INPUT},
        {"hand", "input/grip/pose", XR_ACTION_TYPE_POSE_INPUT}, {"buzz", "output/haptic", XR_ACTION_TYPE_VIBRATION_OUTPUT}};
    XrActionSetCreateInfo sc = {XR_TYPE_ACTION_SET_CREATE_INFO};
    strcpy(sc.actionSetName, "play"), strcpy(sc.localizedActionSetName, "play");
    XR(xrCreateActionSet(xi, &sc, &game_set));
    XR(xrStringToPath(xi, "/user/hand/left", &hand_path[0]));
    XR(xrStringToPath(xi, "/user/hand/right", &hand_path[1]));
    XrActionSuggestedBinding b[G_N + 2];
    uint32_t n = 0;
    char path[80];
    for (int i = 0; i < G_N; i++) {
        XrActionCreateInfo ci = {XR_TYPE_ACTION_CREATE_INFO};
        ci.actionType = A[i].type;
        strcpy(ci.actionName, A[i].name), strcpy(ci.localizedActionName, A[i].name);
        const int both = i >= G_HAND;
        ci.countSubactionPaths = both ? 2 : 0, ci.subactionPaths = hand_path;
        XR(xrCreateAction(game_set, &ci, &act_of[i]));
        for (int side = 0; side <= both; side++) {
            snprintf(path, sizeof path, "/user/hand/%s%s", both ? side ? "right/" : "left/" : "", A[i].path);
            b[n].action = act_of[i];
            XR(xrStringToPath(xi, path, &b[n++].binding));
        }
    }
    XrInteractionProfileSuggestedBinding sb = {XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
    XR(xrStringToPath(xi, "/interaction_profiles/oculus/touch_controller", &sb.interactionProfile));
    sb.countSuggestedBindings = n, sb.suggestedBindings = b;
    XR(xrSuggestInteractionProfileBindings(xi, &sb));
    XrSessionActionSetsAttachInfo at = {XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
    at.countActionSets = 1, at.actionSets = &game_set;
    XR(xrAttachSessionActionSets(ss, &at));
    for (int side = 0; side < 2; side++) {
        XrActionSpaceCreateInfo si = {XR_TYPE_ACTION_SPACE_CREATE_INFO};
        si.action = act_of[G_HAND], si.subactionPath = hand_path[side], si.poseInActionSpace.orientation.w = 1;
        XR(xrCreateActionSpace(ss, &si, &hand_space[side]));
    }
}

/* the player's controllers: libScePad's bits, as a game of both hands would see them */
static void hold(uint32_t b, float l2, float r2)
{
    static const struct { uint32_t pad, btn; int side; } K[] = {
        {0x8000, PSVR2_BTN_X, 0}, {0x1000, PSVR2_BTN_Y, 0}, {0x4000, PSVR2_BTN_A, 1}, {0x2000, PSVR2_BTN_B, 1}, {0x1, PSVR2_BTN_MENU, 0},
        {0x8, PSVR2_BTN_MENU, 1}, {0x2, PSVR2_BTN_STICK, 0}, {0x4, PSVR2_BTN_STICK, 1}, {0x400, PSVR2_BTN_GRIP, 0}, {0x800, PSVR2_BTN_GRIP, 1}};
    for (int side = 0; side < 2; side++)
        g_null.ctl[side].buttons = (side ? r2 : l2) > 0.5f ? PSVR2_BTN_TRIGGER : 0, g_null.ctl[side].trigger = side ? r2 : l2, g_null.ctl[side].grip = 0;
    for (unsigned i = 0; i < sizeof K / sizeof K[0]; i++)
        if (b & K[i].pad) {
            g_null.ctl[K[i].side].buttons |= K[i].btn;
            if (K[i].btn == PSVR2_BTN_GRIP)
                g_null.ctl[K[i].side].grip = 1;
        }
}

static void game_reads(void)
{
    XrActiveActionSet one = {game_set, XR_NULL_PATH};
    XrActionsSyncInfo si = {XR_TYPE_ACTIONS_SYNC_INFO};
    si.countActiveActionSets = 1, si.activeActionSets = &one;
    XR(xrSyncActions(ss, &si));
    memset(&got, 0, sizeof got);
    XrActionStateGetInfo gi = {XR_TYPE_ACTION_STATE_GET_INFO};
    for (int i = 0; i < G_HAND; i++) {
        gi.action = act_of[i];
        if (i < G_BOOLS) {
            XrActionStateBoolean s = {XR_TYPE_ACTION_STATE_BOOLEAN};
            XR(xrGetActionStateBoolean(ss, &gi, &s));
            got.on |= s.currentState ? 1u << i : 0;
        } else if (i < G_FLOATS) {
            XrActionStateFloat s = {XR_TYPE_ACTION_STATE_FLOAT};
            XR(xrGetActionStateFloat(ss, &gi, &s));
            got.v[i - G_BOOLS] = s.currentState;
        } else {
            XrActionStateVector2f s = {XR_TYPE_ACTION_STATE_VECTOR2F};
            XR(xrGetActionStateVector2f(ss, &gi, &s));
            got.stick[i - G_FLOATS][0] = s.currentState.x, got.stick[i - G_FLOATS][1] = s.currentState.y;
        }
    }
    got.touched = got.on & (1u << G_TOUCHX | 1u << G_TOUCHA); /* a pressed button is touched too */
    got.on &= ~got.touched;
}
static uint32_t press(uint32_t b) { hold(b, 0, 0); game_reads(); return got.on; }

/* where the game finds its hand */
static void hand_at(int side, XrSpace base, float pos[3])
{
    XrSpaceLocation at = {XR_TYPE_SPACE_LOCATION};
    XR(xrLocateSpace(hand_space[side], base, frame_time, &at));
    pos[0] = at.pose.position.x, pos[1] = at.pose.position.y, pos[2] = at.pose.position.z;
}
static void shake(int side, float amp, float frequency)
{
    XrHapticActionInfo hi = {XR_TYPE_HAPTIC_ACTION_INFO};
    hi.action = act_of[G_BUZZ], hi.subactionPath = hand_path[side];
    XrHapticVibration v = {XR_TYPE_HAPTIC_VIBRATION};
    v.amplitude = amp, v.duration = 100000000, v.frequency = frequency;
    XR(xrApplyHapticFeedback(ss, &hi, (XrHapticBaseHeader *)&v));
}

static ps5xr_pad pad_now = {.size = sizeof(ps5xr_pad), .lx = 128, .ly = 128, .rx = 128, .ry = 128};
/* one sample of the host's DualSense, the edges as the host counts them */
static ps5xr_pad sample(uint32_t held)
{
    static uint32_t was;
    ps5xr_pad p = pad_now;
    p.held = held, p.pressed = held & ~was, p.released = was & ~held;
    was = held;
    ps5xr_host_pad(&p);
    return p;
}

/* the Sense pair as the game's gamepad (core/sense_pad.h): by the player's setting here, by REFramework's name for its
 * game below */
static void check_sense_pad(void)
{
    for (int side = 0; side < 2; side++)
        g_null.ctl[side] = (psvr2_controller){.connected = 1, .tracked = 1, .source = 1, .pose = {.quat = {0, 0, 0, 1}}};
    ini(NULL), map(NULL);
    frame_of();
    hold(0x4000, 0, 0), game_reads();
    ps5xr_pad p = sample(0);
    CHECK(!p.connected && !p.held, "a game with hands: its gamepad is the DualSense alone (%x)", p.held);
    ini("gamepad = 1\n");
    g_null.ahead_us += 2000000;
    frame_of();
    hold(0x4000 | 0x800, 0.5f, 0), game_reads();
    g_null.ctl[0].stick[0] = -1, g_null.ctl[0].stick[1] = 0.5f;
    game_reads();
    p = sample(0);
    CHECK(p.connected && p.held == (0x4000 | 0x800 | 0x100) && p.pressed == p.held && p.l2 == 128 && p.r2 == 0 && p.lx == 1 && p.ly == 65 && p.rx == 128,
          "Cross, R1, half of L2 and the left stick reach the gamepad (%x, %d, %d %d)", p.held, p.l2, p.lx, p.ly);
    p = sample(0x8000 | 0x4000);
    CHECK(p.held == (0x8000 | 0x4000 | 0x800 | 0x100) && p.pressed == (0x8000 | 0x4000), "the DualSense's buttons with them (%x %x)", p.held, p.pressed);
    g_null.ctl[0].stick[0] = g_null.ctl[0].stick[1] = 0;
    hold(0x800, 0, 0), game_reads();
    p = sample(0x4000);
    CHECK(p.held == (0x4000 | 0x800) && p.released == (0x8000 | 0x100), "Cross stays down on the DualSense (%x, %x let go)", p.held, p.released);
    hold(0x1, 0, 0), g_null.ctl[1].stick[1] = 1, game_reads();
    p = sample(0);
    CHECK(p.held == 0x10 && p.ry == 128, "Create and the right stick up: the D-pad (%x)", p.held);
    g_null.ctl[1].stick[1] = 0;
    /* its rumble runs in the hands too */
    hold(0, 0, 0), game_reads();
    ps5xr_pad r = pad_now;
    g_null.buzz[0] = g_null.buzz[1] = 0;
    for (int i = 0; i < 2; i++, g_null.ahead_us += 20000) {
        r = pad_now, r.large = 255;
        ps5xr_host_pad(&r);
    }
    frame_of();
    CHECK(g_null.buzz[0] == 1 && g_null.buzz[1] == 0, "the gamepad's large motor is felt in the left hand (%g %g)", (double)g_null.buzz[0], (double)g_null.buzz[1]);
    r = pad_now;
    ps5xr_host_pad(&r);
    /* taken off, or put down: let go of, and gone with the setting */
    hold(0x4000, 0, 0), game_reads();
    p = sample(0);
    g_null.ctl[0].connected = g_null.ctl[1].connected = 0;
    game_reads();
    ps5xr_pad q = sample(0);
    CHECK(p.held == 0x4000 && q.held == 0 && q.released == 0x4000 && !q.connected, "the controllers off: let go, and no gamepad (%x %x)", p.held, q.released);
    g_null.ctl[0].connected = g_null.ctl[1].connected = 1;
    ini(NULL);
    g_null.ahead_us += 2000000;
    frame_of();
    /* by itself: REFramework's name for Devil May Cry 5, not for Resident Evil 2, whose controls it has; off when the
     * player says so; and a game that never asks for a motion controller */
    static const struct { const char *name, *ini; bool reads, pad; } AUTO[] = {
        {"dmc5", NULL, true, true}, {"re2", NULL, true, false}, {"dmc5", "gamepad = 2\n", true, false}, {"Flat Game", NULL, false, true}};
    for (int i = 0; i < 4; i++) {
        buttons_start(AUTO[i].name);
        ini(AUTO[i].ini);
        g_null.ahead_us += 9000000;
        frame_of();
        hold(0x2000, 0, 0);
        psvr2_controller c[2] = {g_null.ctl[0], g_null.ctl[1]};
        if (AUTO[i].reads)
            game_reads();
        else
            menu_controllers(c); /* as the menu looks at them once a frame */
        p = sample(0);
        CHECK(p.connected == AUTO[i].pad && p.held == (AUTO[i].pad ? 0x2000u : 0), "%s: %s (%x)", AUTO[i].name, AUTO[i].pad ? "a gamepad by itself" : "its own controls", p.held);
        hold(0, 0, 0), game_reads(), sample(0);
    }
    ini(NULL);
    g_null.ahead_us += 2000000;
    frame_of();
}

static void check_buttons(void)
{
#define ON(i) (1u << (i))
    float a[3], b[3], c[3];
    memset(g_null.ctl, 0, sizeof g_null.ctl);
    for (int side = 0; side < 2; side++)
        g_null.ctl[side] = (psvr2_controller){.connected = 1, .tracked = 1, .source = 1, .pose = {.quat = {0, 0, 0, 1}}};
    g_null.ctl[0].pose.pos[0] = -0.3f, g_null.ctl[1].pose.pos[0] = 0.3f, g_null.ctl[0].pose.pos[1] = g_null.ctl[1].pose.pos[1] = 1.1f;
    const XrSpace local = space_of(XR_REFERENCE_SPACE_TYPE_LOCAL), stage = space_of(XR_REFERENCE_SPACE_TYPE_STAGE);
    sess_recenter((ps5xr_session *)ss, true);
    ini(NULL), map(NULL);
    game_init();
    for (int i = 0; i < 3; i++)
        frame_of();
    /* nothing chosen: everything as it is */
    CHECK(press(0x8000) == ON(G_X) && press(0x1000) == ON(G_Y) && press(0x4000) == ON(G_A) && press(0x2000) == ON(G_B) && press(0x1) == ON(G_MENU) &&
              press(0x2) == ON(G_L3) && press(0x4) == ON(G_R3), "every button is itself (%x)", got.on);
    hold(0, 0.3f, 0.9f), game_reads();
    CHECK(fabsf(got.v[0] - 0.3f) < 1e-6f && fabsf(got.v[1] - 0.9f) < 1e-6f && !got.on, "the triggers as far as they are pulled");

    /* the player's map: changed while the game runs, presses and touches, a pull onto a button and back */
    map("cross = circle\ncircle = cross\nl1 = l1 stays\nsquare = off\nr2 = r1\nshift = l3\nshift+cross = create\nshift+circle = up\n");
    CHECK(press(0x4000) == ON(G_B) && press(0x2000) == ON(G_A) && press(0x8000) == 0 && press(0x1000) == ON(G_Y), "Cross and Circle changed over, Square nothing");
    g_null.ctl[1].touches = PSVR2_BTN_B, g_null.ctl[0].touches = PSVR2_BTN_X;
    CHECK(press(0) == 0 && got.touched == ON(G_TOUCHA), "a finger on Circle rests on Cross, one on Square on nothing (%x)", got.touched);
    g_null.ctl[0].touches = g_null.ctl[1].touches = 0;
    hold(0, 0, 0.8f), game_reads();
    CHECK(got.v[1] == 0 && fabsf(got.v[3] - 0.8f) < 1e-6f, "R2 is R1, as far as it is pulled (%g, %g)", (double)got.v[1], (double)got.v[3]);
    press(0x400);
    CHECK(got.v[2] == 1, "L1 stays on: pressed");
    press(0);
    CHECK(got.v[2] == 1, "still on, let go");
    press(0x400), press(0);
    CHECK(got.v[2] == 0, "off again with the next press");
    CHECK(press(0x2) == 0 && press(0x2 | 0x4000) == ON(G_MENU), "the second set: L3 held, Cross is Create");
    CHECK(press(0x2) == 0, "and let go");
    press(0x2 | 0x2000);
    CHECK(got.on == 0 && got.stick[0][1] == 1, "up, on a controller without a D-pad, pushes the stick");
    CHECK(press(0) == 0 && got.stick[0][1] == 0, "and lets it go");
    /* a controller that is switched off leaves nothing on; nor does the menu */
    press(0x400), press(0);
    g_null.ctl[0].connected = 0, game_reads();
    g_null.ctl[0].connected = 1, game_reads();
    CHECK(got.v[2] == 0, "a lost controller leaves nothing on");
    press(0x400), press(0);
    CHECK(got.v[2] == 1, "on once more");
    hold(0x400 | 0x800 | 0x2 | 0x4, 0, 0); /* the menu's shortcut on the Sense pair, whatever the map says of L3 */
    frame_of(), g_null.ahead_us += 20000;
    CHECK(menu_open(), "the shortcut opens the menu with its buttons mapped away");
    press(0);
    CHECK(got.v[2] == 0, "and nothing stays on under it");
    frame_of(), hold(0x2000, 0, 0), frame_of(), hold(0, 0, 0), frame_of();
    CHECK(!menu_open(), "closed with Circle, though Circle is Cross to the game");
    CHECK(press(0) == 0 && got.v[2] == 0, "the game's again");
    map(NULL);
    CHECK(press(0x4000) == ON(G_A), "the map taken away while it runs");

    /* swapped hands: places, buttons, triggers, sticks, rumble and trigger effects all change over */
    g_null.ctl[0].stick[0] = 0.5f, g_null.ctl[1].stick[0] = -0.25f;
    hold(0x8000, 0.7f, 0), game_reads();
    begin(local), hand_at(0, local, a), hand_at(1, local, b), nothing();
    CHECK(got.on == ON(G_X) && a[0] < -0.2f && b[0] > 0.2f, "hands as they are (%g, %g)", (double)a[0], (double)b[0]);
    ini("hands = 1\n"), frame_of();
    hold(0, 0, 0), game_reads(), hold(0x8000, 0.7f, 0), game_reads();
    begin(local), hand_at(0, local, c), nothing();
    CHECK(near_to(c, b, 0.001f), "the game's left hand is the right controller (%g %g %g)", (double)c[0], (double)c[1], (double)c[2]);
    begin(local), hand_at(1, local, c), nothing();
    CHECK(near_to(c, a, 0.001f), "and its right hand the left one");
    CHECK(got.on == ON(G_A) && got.v[0] == 0 && fabsf(got.v[1] - 0.7f) < 1e-6f, "Square is Cross, L2 is R2 (%x, %g)", got.on, (double)got.v[1]);
    CHECK(got.stick[1][0] == 0.5f && got.stick[0][0] == -0.25f, "the sticks go along");
    shake(1, 0.6f, 0);
    CHECK(g_null.buzz[0] > 0.5f && g_null.buzz[1] == 0, "the game's right hand shakes the left controller (%g, %g)", (double)g_null.buzz[0], (double)g_null.buzz[1]);
    shake(1, 0, 0);
    g_null.trigger[0] = g_null.trigger[1] = 9;
    shake(1, 0, -121000);
    CHECK(g_null.trigger[0] == 2 && g_null.trigger[1] == 9, "and its trigger effect is on the left trigger (%u, %u)", g_null.trigger[0], g_null.trigger[1]);
    /* A frequency below 0 that is no trigger code is a game's own odd number: a plain vibration (Fruit Ninja VR 2 655,
     * which closed on the refusal), and the triggers stay as they were. */
    const uint32_t trigger_was = g_null.trigger[0];
    static const float odd_hz[] = {-1.0f, -0.5f, -99999.0f, -200000.0f, -1e9f};
    for (unsigned i = 0; i < sizeof odd_hz / sizeof *odd_hz; i++) {
        g_null.buzz[0] = 0;
        shake(1, 0.6f, odd_hz[i]);
        CHECK(g_null.buzz[0] > 0.1f && g_null.trigger[0] == trigger_was, "a vibration at %g Hz: %.2f, trigger %u", odd_hz[i],
              g_null.buzz[0], g_null.trigger[0]);
    }
    ini("hands = 2\n"), frame_of(), game_reads();
    CHECK(got.on == ON(G_A) && got.stick[0][0] == 0.5f && got.stick[1][0] == -0.25f, "swapped, the sticks where they are");
    /* a DualSense standing in for both hands: its places stay, its shoulders change over */
    g_null.ctl[0].source = g_null.ctl[1].source = 2;
    ini("hands = 1\n"), frame_of(), hold(0x400, 0, 0), game_reads();
    begin(local), hand_at(0, local, c), nothing();
    CHECK(c[0] < -0.2f && got.v[3] == 1 && got.v[2] == 0, "a DualSense's stand-in hands stay in their place (%g)", (double)c[0]);
    g_null.ctl[0].source = g_null.ctl[1].source = 1;

    /* dead zone and curve of a stick */
    ini("deadzone = 0.25\n"), frame_of();
    g_null.ctl[0].stick[0] = 0.2f, g_null.ctl[1].stick[0] = 1, hold(0, 0, 0), game_reads();
    CHECK(got.stick[0][0] == 0 && fabsf(got.stick[1][0] - 1) < 1e-4f, "a drift of 0.2 is none, all the way stays all the way (%g)", (double)got.stick[1][0]);
    g_null.ctl[0].stick[0] = g_null.ctl[1].stick[0] = 0;

    /* crouching with the right stick's click: the view and the hands go down together, and up again */
    ini("crouch = 2\n"), frame_of(), hold(0, 0, 0), game_reads();
    float up[3], down[3], hand_up[3], hand_down[3];
    begin(stage), head_in(stage, frame_time, up), hand_at(1, stage, hand_up), nothing();
    CHECK(press(0x4) == 0, "the click isn't the game's");
    press(0);
    float low = 0, last = up[1];
    int smooth = 1;
    for (int i = 0; i < 40; i++, g_null.ahead_us += 11000) {
        begin(stage), head_in(stage, frame_time, down), hand_at(1, stage, hand_down), nothing();
        low = last - down[1] > low ? last - down[1] : low, smooth &= down[1] <= last + 1e-4f, last = down[1];
    }
    CHECK(fabsf(up[1] - down[1] - 0.55f) < 0.002f && fabsf(hand_up[1] - hand_down[1] - 0.55f) < 0.002f, "crouched: %g m lower, the hand %g", (double)(up[1] - down[1]), (double)(hand_up[1] - hand_down[1]));
    CHECK(smooth && low < 0.12f, "eased: at most %g m a frame", (double)low);
    begin(local), head_in(local, frame_time, c), nothing();
    CHECK(fabsf(c[1] + 0.55f) < 0.002f, "also for a game that counts from the head (%g)", (double)c[1]);
    press(0x4), press(0);
    for (int i = 0; i < 40; i++, g_null.ahead_us += 11000)
        begin(stage), head_in(stage, frame_time, down), nothing();
    CHECK(fabsf(up[1] - down[1]) < 0.001f, "standing again");
    press(0x4), press(0);
    ini(NULL);
    for (int i = 0; i < 40; i++, g_null.ahead_us += 11000)
        frame_of();
    begin(stage), head_in(stage, frame_time, down), nothing();
    CHECK(fabsf(up[1] - down[1]) < 0.001f, "and when crouching is switched off");

    /* the DualSense of a hosted game */
    ps5xr_pad p = sample(0);
    p = sample(0x4000);
    CHECK(p.held == 0x4000 && p.pressed == 0x4000, "the pad as it is");
    sample(0);
    map("cross = square\nl2 = r2 stays\nl1 = cross\nshift = touchpad\nshift+stick = dpad\n");
    p = sample(0x4000);
    CHECK(p.held == 0x8000 && p.pressed == 0x8000 && !p.released, "Cross is Square, with its edge (%x %x)", p.held, p.pressed);
    p = sample(0x4400);
    CHECK(p.held == 0xc000 && p.pressed == 0x4000, "L1 is Cross (%x)", p.held);
    p = sample(0);
    CHECK(!p.held && p.released == 0xc000 && !p.pressed, "both let go (%x)", p.released);
    pad_now.l2 = 40, p = sample(0), pad_now.l2 = 220, p = sample(0x100);
    CHECK(p.held == 0x200 && p.r2 == 255 && p.l2 == 0, "L2 pulled: R2 on (%x, %u)", p.held, p.r2);
    pad_now.l2 = 0, p = sample(0);
    CHECK(p.held == 0x200 && p.r2 == 255 && !p.pressed && !p.released, "and stays");
    pad_now.ly = 5, p = sample(0x100000);
    CHECK(p.held == (0x200 | 0x10) && p.ly == 128 && p.pressed == 0x10, "the stick is the D-pad while the touchpad is pressed (%x)", p.held);
    pad_now.ly = 128, p = sample(0);
    CHECK(p.held == 0x200 && p.released == 0x10 && p.ly == 128, "and the stick again");
    p = sample(0x400 | 0x800 | 0x100000); /* the menu's shortcut */
    CHECK(!(p.held & 0x100000), "the shortcut's touchpad isn't the game's");
    frame_of(), g_null.ahead_us += 20000;
    p = sample(0);
    CHECK(menu_open() && !p.held && p.neutral && p.released & 0x200, "the menu: what stayed on is let go (%x)", p.released);
    frame_of(), g_null.ahead_us += 20000, sample(0x2000), frame_of(), g_null.ahead_us += 20000, p = sample(0), frame_of();
    CHECK(!menu_open(), "closed");
    map(NULL);
    pad_now.lx = 199, pad_now.ry = 3, pad_now.l2 = 77, p = sample(0x2000);
    CHECK(p.held == 0x2000 && p.lx == 199 && p.ry == 3 && p.l2 == 77, "without a map the pad is itself to the last bit");
    ini("hands = 1\n"), frame_of(), p = sample(0);
    CHECK(p.rx == 199 && p.ly == 3 && p.r2 == 77 && p.l2 == 0, "swapped hands: sticks and triggers change over (%u %u %u)", p.rx, p.ly, p.r2);
    pad_now = (ps5xr_pad){.size = sizeof pad_now, .lx = 128, .ly = 128, .rx = 128, .ry = 128};
    sample(0);
    xrDestroySpace(local), xrDestroySpace(stage);
    memset(g_null.ctl, 0, sizeof g_null.ctl);
    g_null.ahead_us += 1000000;
    check_unset("buttons all as they come: the game's own pixels", NULL);
#undef ON
}

static int by_size(const void *a, const void *b)
{
    const uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : x > y;
}
static void bench(void)
{
    static const struct { const char *name, *text; } B[] = {{"nothing set", ""},
                                                            {"colour controls", "contrast = 20\nsaturation = 15\n"},
                                                            {"dither", "dither = 1\n"},
                                                            {"sharpen", "sharpen = 0.5\n"},
                                                            {"smooth (light, full)", "smooth = 1\n"},
                                                            {"smooth (high quality)", "smooth = 2\n"},
                                                            {"sharpen + smooth", "sharpen = 0.5\nsmooth = 1\n"},
                                                            {"Catmull-Rom", "upscale = 2\n"},
                                                            {"Lanczos", "upscale = 3\n"},
                                                            {"FSR 1", "upscale = 4\n"},
                                                            {"sharpen, the middle 20", "sharpen = 0.5\narea = 2\n"},
                                                            {"Catmull-Rom, the middle", "upscale = 2\narea = 2\n"},
                                                            {"Lanczos, the middle 20", "upscale = 3\narea = 2\n"},
                                                            {"FSR 1, the middle 20", "upscale = 4\narea = 2\n"},
                                                            {"performance view", "perf = 2\n"},
                                                            {"blinders closed", "blinders = 0.6\n"},
                                                            {"the menu open", ""}};
    enum { N = sizeof B / sizeof *B, ROUNDS = 6, FRAMES = 24 };
    const uint32_t w = eye_w * 3 / 4, h = eye_h * 3 / 4;
    static uint64_t us[N][ROUNDS * FRAMES];
    /* The Mac slows its GPU down between frames: no waiting for the headset, the settings in turn, round after
     * round, and the fastest quarter of each. */
    g_null.rusher = pthread_self();
    g_null.rush = 1;
    for (int r = 0; r < ROUNDS; r++)
        for (int i = 0; i < N; i++) {
            ini(B[i].text);
            g_null.pad_on = i == N - 1;
            g_null.ctl[0].connected = i == N - 2, g_null.ctl[0].stick[1] = i == N - 2;
            for (int k = 0; k < 8 && i >= N - 2; k++, g_null.ahead_us += 60000) /* closing, and open again */
                show(VK_FORMAT_R8G8B8A8_UNORM, w, h, scene, NULL);
            if (i == N - 1)
                menu_press(VRM_PAD_L1 | VRM_PAD_R1 | VRM_PAD_TOUCH);
            for (int k = -6; k < FRAMES; k++) {
                show(VK_FORMAT_R8G8B8A8_UNORM, w, h, scene, NULL);
                if (k >= 0)
                    us[i][r * FRAMES + k] = g_null.gpu_us;
            }
            if (i == N - 1)
                menu_press(VRM_PAD_CIRCLE);
        }
    const char *flat = getenv("PW_PS5XR_WARP");
    printf("GPU time of the compositor, %s, %ux%u an eye in, %ux%u out (fastest quarter of %d frames):\n",
           flat && !strcmp(flat, "0") ? "flat output" : "warped output", w, h, eye_w, eye_h, ROUNDS * FRAMES);
    double base = 0;
    for (int i = 0; i < N; i++) {
        qsort(us[i], ROUNDS * FRAMES, sizeof us[i][0], by_size);
        double ms = 0;
        for (int k = 0; k < ROUNDS * FRAMES / 4; k++)
            ms += (double)us[i][k] / 1000 / (ROUNDS * FRAMES / 4);
        base = i ? base : ms;
        printf("  %-24s %6.2f ms  (%+.2f)\n", B[i].name, ms, ms - base);
    }
    const uint64_t t0 = psvr2_now_us();
    for (int i = 0; i < 50; i++)
        menu_draw(panel, VRM_W);
    printf("  the menu's picture on the CPU, only when something on it changes: %.2f ms\n", (double)(psvr2_now_us() - t0) / 50000);
    ini("perf = 2\n");
    for (int k = 0; k < 8; k++)
        show(VK_FORMAT_R8G8B8A8_UNORM, w, h, scene, NULL);
    const uint64_t t1 = psvr2_now_us();
    for (int i = 0; i < 50; i++)
        perf_draw(panel, VRM_W);
    printf("  the performance view's, twice a second: %.2f ms\n", (double)(psvr2_now_us() - t1) / 50000);
}

int main(int argc, char **argv)
{
    if (argc < 2)
        return 2;
    const char *what = argc > 2 ? argv[2] : "";
    snprintf(dir, sizeof dir, "%s", argv[1]);
    setenv("PW_PS5XR_VR_DIR", dir, 1);
    if (!strcmp(what, "tenbit"))
        ini("tenbit = 1\n");
    vk_init();
    xr_init();
    if (!strcmp(what, "tenbit")) {
        tenbit();
    } else if (!strcmp(what, "bench")) {
        bench();
    } else if (!strcmp(what, "buttons")) { /* that part alone, while working on it */
        check_buttons();
        check_sense_pad();
    } else if (!strcmp(what, "die") || !strcmp(what, "long") || !strcmp(what, "shown")) {
        /* a game with the folder's vr.ini as it is: shown for a few frames (or past the proof), then gone without
         * a word, as a crash or the console's Close Game leaves it */
        const int frames = !strcmp(what, "long") ? VRSET_PROVEN + 20 : 20;
        const uint8_t *out = NULL;
        for (int i = 0; i < frames; i++)
            out = show(VK_FORMAT_R8G8B8A8_UNORM, 256, 256, colours, NULL);
        const uint8_t *p = pixel(out, 0, 8 * 100, 8 * 50);
        /* the guard's file, and whether the settings show (grey: saturation -100) */
        printf("%c %s\n", trial_letter(), abs(p[0] - p[1]) <= 1 && abs(p[1] - p[2]) <= 1 ? "on" : "off");
        fflush(stdout);
        _exit(0);
    } else {
        CHECK(!g_null.tenbit, "10 bits without the setting");
        check_unset("no vr.ini: the game's own pixels", NULL);
        check_unset("vr.ini with only defaults and rubbish", "sharpen = 0\n# sharpen = 1\nnonsense\nsmooth = x\n[a]\n=3\n");
        check_filter("sharpen 50%", scene, VK_FORMAT_R8G8B8A8_UNORM, "sharpen = 0.5\n", 0.5f, 0, 0);
        check_filter("smooth light", jagged, VK_FORMAT_R8G8B8A8_UNORM, "smooth = 0.5\n", 0, 0.5f, 0);
        check_filter("smooth full", jagged, VK_FORMAT_R8G8B8A8_UNORM, "smooth = 1\n", 0, 1, 0);
        check_filter("smooth high quality", jagged, VK_FORMAT_R8G8B8A8_UNORM, "smooth = 2\n", 0, 1, 1);
        check_filter("sharpen 100% and smooth", jagged, VK_FORMAT_R8G8B8A8_UNORM, "sharpen = 1\nsmooth = 1\n", 1, 1, 0);
        check_filter("sharpen and smooth, sRGB picture", jagged, VK_FORMAT_R8G8B8A8_SRGB, "sharpen = 0.75\nsmooth = 1\n", 0.75f, 1, 0);
        check_filter("sharpen and smooth, float picture", jagged, VK_FORMAT_R16G16B16A16_SFLOAT, "sharpen = 0.5\nsmooth = 2\n", 0.5f, 1, 1);
        check_colours("brightness = 30\n");
        check_colours("brightness = -30\n");
        check_colours("contrast = 60\n");
        check_colours("contrast = -40\n");
        check_colours("gamma = 1.2\n");
        check_colours("saturation = 30\n");
        check_colours("saturation = -100\n");
        check_colours("warmth = 50\n");
        check_colours("warmth = -50\n");
        check_colours("darklift = 66\n");
        check_colours("black = 2\n");
        check_colours("darklift = 33\ngamma = 0.9\ncontrast = 20\nbrightness = 10\nsaturation = 15\nwarmth = 25\nblack = 1\n");
        check_over();
        check_upscalers();
        check_highlights();
        check_dither();
        check_compare();
        check_area();
        check_menu();
        check_comfort();
        check_buttons();
        check_sense_pad();
        check_perf();
        check_unset("vr.ini gone: the game's own pixels again", NULL);
    }
    printf("%s: %d failure(s)\n", failures ? "FAILED" : "ok", failures);
    return failures != 0;
}
