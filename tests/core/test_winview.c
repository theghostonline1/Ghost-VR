/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * The game's window in the headset (core/winview.h, chat w27: REFramework's menu in RE2 Remake had no way into the
 * headset): the picture fitted on the panel, a hand's ray on it as the pointer, the trigger as the button, the stick as
 * the wheel, Circle closing it, buttons held as it opens doing nothing. With a folder: the panel as .pam. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "winview.h"

static int failed;
#define CHECK(ok, ...) do { if (ok) break; failed++; printf("FAIL " __VA_ARGS__); printf("\n"); } while (0)

static int near(float a, float b) { return fabsf(a - b) < 1e-3f; }

/* a turn of `deg` about up, as a quaternion (x, y, z, w) */
static void yaw(float deg, float q[4])
{
    const float h = deg * 3.14159265f / 360.0f;
    q[0] = q[2] = 0, q[1] = sinf(h), q[3] = cosf(h);
}

int main(int argc, char **argv)
{
    /* fitted in above the strip, the middle kept */
    const wv_box wide = wv_fit(1920, 1080), tall = wv_fit(600, 800), none = wv_fit(0, 10);
    CHECK(wide.w == WV_MAX_W && wide.h == 432 && wide.x == 0 && wide.y == (WV_MAX_H - 432) / 2, "16:9: %d %d at %d %d", wide.w,
          wide.h, wide.x, wide.y);
    CHECK(tall.h == WV_MAX_H && tall.w == 600 * WV_MAX_H / 800 && tall.x == (VRM_W - tall.w) / 2 && tall.y == 0, "3:4: %d %d",
          tall.w, tall.h);
    CHECK(!none.w && !none.h, "nothing to fit");

    /* the panel in front of a head at the origin looking ahead (-z): a ray from the head straight on hits its middle */
    const float head[3] = {0, 1.6f, 0};
    float q[4], u, v;
    yaw(0, q);
    vrm_place at = {{0}, 0, 1};
    vrm_put(&at, head, q, 1);
    CHECK(near(at.pos[2], -VRM_AWAY_M) && near(at.pos[1], 1.6f - VRM_BELOW_M), "placed at %g %g %g", at.pos[0], at.pos[1], at.pos[2]);
    const float from[3] = {0, 1.6f - VRM_BELOW_M, 0}, ahead[3] = {0, 0, -1};
    CHECK(wv_hit(&at, from, ahead, &u, &v) && near(u, 0.5f) && near(v, 0.5f), "straight on: %g %g", u, v);
    /* a quarter of the panel to the right and up: u 0.75, v 0.25 */
    const float d2[3] = {0.25f * VRM_SIZE_M, 0.25f * VRM_SIZE_M, -VRM_AWAY_M};
    CHECK(wv_hit(&at, from, d2, &u, &v) && near(u, 0.75f) && near(v, 0.25f), "right and up: %g %g", u, v);
    const float back[3] = {0, 0, 1}, beside[3] = {VRM_SIZE_M, 0, -VRM_AWAY_M};
    CHECK(!wv_hit(&at, from, back, &u, &v), "pointing away");
    CHECK(!wv_hit(&at, from, beside, &u, &v), "beside it");
    const float behind[3] = {0, 1.5f, -2.0f};
    CHECK(!wv_hit(&at, behind, back, &u, &v), "from behind it");
    /* turned 90 degrees to the left (+y): the panel is at -x and faces +x; a ray along -x hits its middle, and a ray a
     * little towards -z (the player's right) is right on the panel */
    yaw(90, q);
    vrm_put(&at, head, q, 1);
    CHECK(near(at.pos[0], -VRM_AWAY_M) && near(at.pos[2], 0), "turned: at %g %g", at.pos[0], at.pos[2]);
    const float left[3] = {-1, 0, 0}, left_right[3] = {-VRM_AWAY_M, 0, -0.25f * VRM_SIZE_M};
    CHECK(wv_hit(&at, from, left, &u, &v) && near(u, 0.5f) && near(v, 0.5f), "turned, straight on: %g %g", u, v);
    CHECK(wv_hit(&at, from, left_right, &u, &v) && near(u, 0.75f) && near(v, 0.5f), "turned, to the right: %g %g", u, v);
    /* a hand's aim pose: its -z; turned 90 degrees left it points along -x */
    float o[3], d[3];
    wv_ray(from, q, o, d);
    CHECK(near(d[0], -1) && near(d[1], 0) && near(d[2], 0), "the aim pose's ray: %g %g %g", d[0], d[1], d[2]);

    /* the panel's place on the window's picture: the strip and the bars beside it are off it */
    CHECK(wv_on_window(wide, 0.5f, (float)(wide.y + wide.h / 2) / VRM_H, &u, &v) && near(u, 0.5f) && near(v, 0.5f),
          "the picture's middle: %g %g", u, v);
    CHECK(wv_on_window(wide, 0.0f, (float)wide.y / VRM_H, &u, &v) && near(u, 0) && near(v, 0), "its top left: %g %g", u, v);
    CHECK(!wv_on_window(wide, 0.5f, 0.98f, &u, &v), "the strip below it");
    CHECK(!wv_on_window(tall, 0.02f, 0.5f, &u, &v), "the bar beside a tall one");

    /* what of the window is shown: all of it; with REFramework the top left, where its menu opens (50,50 300x500) */
    {
        const wv_box all = wv_crop(WV_WINDOW, 1920, 1080), r1080 = wv_crop(WV_REFRAMEWORK, 1920, 1080),
                     r2160 = wv_crop(WV_REFRAMEWORK, 3840, 2160), small = wv_crop(WV_REFRAMEWORK, 640, 480);
        CHECK(all.x == 0 && all.y == 0 && all.w == 1920 && all.h == 1080, "the whole window");
        CHECK(r1080.x == 0 && r1080.y == 0 && r1080.w == WV_MAX_W && r1080.h == WV_MAX_H, "REFramework at 1080: 1:1 (%d %d)",
              r1080.w, r1080.h);
        CHECK(r1080.w >= 350 && r1080.h >= 550, "its menu's first place fits");
        CHECK(r2160.h == 1296 && r2160.w == 1296 * WV_MAX_W / WV_MAX_H, "at 2160: 60 %% of the height (%d %d)", r2160.w, r2160.h);
        CHECK(small.w == 640 && small.h == 480, "a small window: all of it (%d %d)", small.w, small.h);
        int w, h;
        wv_out_size(r1080, &w, &h);
        CHECK(w == WV_MAX_W && h == WV_MAX_H, "1:1 stays (%d %d)", w, h);
        wv_out_size(all, &w, &h);
        CHECK(w == WV_MAX_W && h == 432, "the whole 1080 window: 768 x 432 (%d %d)", w, h);
        wv_out_size(r2160, &w, &h);
        CHECK(w >= WV_MAX_W - 1 && h == WV_MAX_H, "2160's part: scaled down (%d %d)", w, h);
        wv_out_size(small, &w, &h);
        CHECK(w == 640 && h == 480, "never scaled up (%d %d)", w, h);
    }
    /* the presented pixels as RGBA8: 8 bits either order, 10 bits, half floats; the part's top left first */
    {
        uint8_t in[4 * 2 * 8], out[4 * 4];
        memset(in, 0, sizeof in);
        const wv_box part = {1, 0, 2, 2};
        for (int fmt = WV_FMT_RGBA8; fmt <= WV_FMT_RGBA16F; fmt++) {
            const int bpp = fmt == WV_FMT_RGBA16F ? 8 : 4, pitch = 4 * bpp;
            uint8_t *p = in + bpp; /* x 1, y 0: red 1.0, green 0.5, blue 0 */
            if (fmt == WV_FMT_RGBA8)
                p[0] = 255, p[1] = 128, p[2] = 0;
            else if (fmt == WV_FMT_BGRA8)
                p[2] = 255, p[1] = 128, p[0] = 0;
            else if (fmt == WV_FMT_RGB10A2) {
                const uint32_t v = 1023u | 512u << 10 | 0u << 20 | 3u << 30;
                p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8), p[2] = (uint8_t)(v >> 16), p[3] = (uint8_t)(v >> 24);
            } else
                p[0] = 0x00, p[1] = 0x3c, p[2] = 0x00, p[3] = 0x38, p[4] = 0, p[5] = 0; /* 1.0, 0.5, 0 */
            memset(out, 0, sizeof out);
            CHECK(wv_convert(in, pitch, fmt, part, out, 2, 2), "format %d known", fmt);
            CHECK(out[0] == 255 && (out[1] == 128 || out[1] == 127) && out[2] == 0 && out[3] == 255, "format %d: %d %d %d %d", fmt,
                  out[0], out[1], out[2], out[3]);
            memset(in, 0, sizeof in);
        }
        CHECK(!wv_convert(in, 16, WV_FMT_NONE, part, out, 2, 2), "an unknown format: nothing");
    }

    /* the hand as the mouse */
    wv_hand h = wv_start(0, 0);
    uint64_t t = 1000000;
    CHECK(!wv_step(&h, 0.5f, 0, 0, t) && !h.button, "half in: no button");
    CHECK(!wv_step(&h, 0.7f, 0, 0, t += 11111) && h.button, "pulled: down");
    CHECK(!wv_step(&h, 0.5f, 0, 0, t += 11111) && h.button, "held past half: still down");
    CHECK(!wv_step(&h, 0.3f, 0, 0, t += 11111) && !h.button, "let go: up");
    wv_step(&h, 0, 0, 0.9f, t += 11111);
    for (int i = 0; i < 10; i++)
        wv_step(&h, 0, 0, 0.9f, t += 11111); /* 111 ms more: still the first step */
    CHECK(h.wheel == 1, "a push up: one step at once (%d)", h.wheel);
    wv_step(&h, 0, 0, 0.9f, t += 11111);
    CHECK(h.wheel == 2, "then one each %u ms (%d)", WV_WHEEL_US / 1000, h.wheel);
    wv_step(&h, 0, 0, 0, t += 11111);
    wv_step(&h, 0, 0, -0.9f, t += 11111);
    CHECK(h.wheel == 1, "down takes one off (%d)", h.wheel);
    CHECK(!wv_step(&h, 0, 1, 0, t += 11111), "Circle down: not yet");
    CHECK(wv_step(&h, 0, 0, 0, t += 11111), "Circle let go: close");
    /* held as it opened: nothing until let go */
    h = wv_start(0.9f, 1);
    CHECK(!wv_step(&h, 0.9f, 1, 0, t += 11111) && !h.button, "trigger held from before: no click");
    CHECK(!wv_step(&h, 0.9f, 0, 0, t += 11111), "Circle from before let go: no close");
    CHECK(!wv_step(&h, 0.1f, 0, 0, t += 11111) && !h.button, "trigger let go");
    CHECK(!wv_step(&h, 0.8f, 0, 0, t += 11111) && h.button, "and pulled again: down");

    /* the panel: the picture where wv_fit puts it, the strip's words, the pointer */
    static uint8_t panel[VRM_W * VRM_H * 4], src[320 * 180 * 4];
    for (int y = 0; y < 180; y++)
        for (int x = 0; x < 320; x++) {
            uint8_t *c = src + ((size_t)y * 320 + (size_t)x) * 4;
            c[0] = x < 160 ? 200 : 20, c[1] = y < 90 ? 180 : 40, c[2] = 90, c[3] = 0; /* the game's alpha means nothing */
        }
    const wv_box b = wv_fit(320, 180);
    wv_draw(panel, VRM_W, src, 320, 180, 320 * 4, WV_REFRAMEWORK, -1, -1);
    const uint8_t *tl = panel + ((size_t)(b.y + 2) * VRM_W + (size_t)(b.x + 2)) * 4;
    const uint8_t *br = panel + ((size_t)(b.y + b.h - 3) * VRM_W + (size_t)(b.x + b.w - 3)) * 4;
    CHECK(tl[0] == 200 && tl[1] == 180 && tl[2] == 90 && tl[3] == 255, "its top left: %d %d %d %d", tl[0], tl[1], tl[2], tl[3]);
    CHECK(br[0] == 20 && br[1] == 40 && br[3] == 255, "its bottom right: %d %d %d", br[0], br[1], br[3]);
    int ink = 0;
    for (int y = WV_MAX_H; y < VRM_H; y++)
        for (int x = 0; x < VRM_W; x++)
            ink += panel[((size_t)y * VRM_W + (size_t)x) * 4] > 120;
    CHECK(ink > 200, "the strip says the buttons (%d)", ink);
    wv_draw(panel, VRM_W, src, 320, 180, 320 * 4, WV_REFRAMEWORK, 0.5f, 0.5f);
    const uint8_t *dot = panel + ((size_t)(VRM_H / 2) * VRM_W + VRM_W / 2) * 4;
    CHECK(dot[0] == 255 && dot[1] == 255 && dot[2] == 255, "the pointer: %d %d %d", dot[0], dot[1], dot[2]);
    wv_draw(panel, VRM_W, NULL, 0, 0, 0, WV_WINDOW, -1, -1); /* no picture yet: the glass and the strip */
    if (argc > 1) {
        char path[512];
        snprintf(path, sizeof path, "%s/winview.pam", argv[1]);
        FILE *f = fopen(path, "wb");
        if (f) {
            wv_draw(panel, VRM_W, src, 320, 180, 320 * 4, WV_REFRAMEWORK, 0.3f, 0.4f);
            fprintf(f, "P7\nWIDTH %d\nHEIGHT %d\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n", VRM_W, VRM_H);
            fwrite(panel, 1, sizeof panel, f);
            fclose(f);
        }
    }
    printf(failed ? "winview: %d failed\n" : "winview: all passed\n", failed);
    return failed != 0;
}
