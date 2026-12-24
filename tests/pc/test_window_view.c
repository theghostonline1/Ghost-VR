/*
 * The game's window in the headset, PS5XR's half (xr_menu.c with core/winview.h; chat w27, REFramework's menu in RE2
 * Remake), hosted with the null PS VR2: the menu's line only while wineopenxr.dll offers the window, opened from it,
 * the right hand's aim ray as the pointer on the picture, its trigger as the button and its stick as the wheel, the
 * game's controllers held back while it is shown, Circle and the menu's shortcut closing it, and the panel's picture.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "psvr2_null.h"
#include "winview.h"
#include "xr_menu.h"

int32_t menu_window_io(void *io); /* xr_internal.h: the bridge's gvrWindow */

static int failed;
#define CHECK(ok, ...) do { if (ok) break; failed++; printf("FAIL " __VA_ARGS__); printf("\n"); } while (0)

static const psvr2_pose HEAD = {{0, 1.6f, 0}, {0, 0, 0, 1}};
static psvr2_controller game[2]; /* what the game got of the last read */
static float ray[2][6];
static bool aimed[2] = {false, true};
static bool panel_up, redraw;
static uint8_t pic[64 * 36 * 4];

/* wineopenxr.dll's call once a frame: the offer and, now and then, a picture */
static wv_io dll(uint32_t offer, int with_picture)
{
    wv_io io = {sizeof io, offer};
    if (with_picture)
        io.px = pic, io.w = 64, io.h = 36, io.pitch = 64 * 4;
    CHECK(menu_window_io(&io) == 0, "gvrWindow answers");
    return io;
}

/* a frame: the controllers as held (right trigger, right stick y), read by the game, then the frame's step */
static void frame(uint32_t left, uint32_t right, float trigger, float stick_y)
{
    psvr2_controller c[2];
    memset(c, 0, sizeof c);
    for (int side = 0; side < 2; side++) {
        c[side].connected = c[side].tracked = 1, c[side].source = 1, c[side].pose.quat[3] = 1;
        c[side].buttons = side ? right : left;
    }
    c[1].trigger = trigger, c[1].stick[1] = stick_y;
    if (trigger >= 0.5f)
        c[1].buttons |= PSVR2_BTN_TRIGGER;
    menu_controllers(c);
    memcpy(game, c, sizeof game);
    g_null.ahead_us += 11111;
    psvr2_pose pose;
    bool recentre = false;
    menu_aims(ray, aimed);
    panel_up = menu_frame(psvr2_now_us(), &HEAD, &pose, &redraw, &recentre);
}
static void press(uint32_t left, uint32_t right) { frame(left, right, 0, 0), frame(0, 0, 0, 0); }

/* the right hand at the eyes' height, pointing at the panel's (u, v) */
static void point(float u, float v)
{
    const float at[3] = {(u - 0.5f) * VRM_SIZE_M, 1.6f - VRM_BELOW_M + (0.5f - v) * VRM_SIZE_M, -VRM_AWAY_M};
    const float from[3] = {0, 1.6f - VRM_BELOW_M, 0}, n = sqrtf(at[0] * at[0] + (at[1] - from[1]) * (at[1] - from[1]) + at[2] * at[2]);
    memcpy(ray[1], from, sizeof from);
    ray[1][3] = at[0] / n, ray[1][4] = (at[1] - from[1]) / n, ray[1][5] = at[2] / n;
}

int main(void)
{
    for (size_t i = 0; i < sizeof pic; i += 4)
        pic[i] = 200, pic[i + 1] = 30, pic[i + 2] = 60, pic[i + 3] = 255;
    menu_start();
    point(0.5f, 0.5f);
    /* nothing offered: the menu has no line for it, choosing on page More can't show it */
    dll(WV_NONE, 0);
    frame(0, 0, 0, 0);
    CHECK(!menu_window_shown(), "nothing offered, nothing shown");
    /* offered: open the menu (both grips and both sticks), five pages on to More, OK on its first line */
    wv_io io = dll(WV_REFRAMEWORK, 1);
    CHECK(!io.shown && io.u < 0, "offered: not shown yet");
    frame(PSVR2_BTN_GRIP | PSVR2_BTN_STICK, PSVR2_BTN_GRIP | PSVR2_BTN_STICK, 0, 0);
    frame(0, 0, 0, 0);
    CHECK(menu_open(), "the menu opens");
    for (int i = 0; i < 5; i++)
        dll(WV_REFRAMEWORK, 0), press(0, PSVR2_BTN_GRIP);
    dll(WV_REFRAMEWORK, 0);
    press(0, PSVR2_BTN_A);
    io = dll(WV_REFRAMEWORK, 0);
    CHECK(!menu_open() && menu_window_shown() && io.shown, "its line on page More shows the window (menu %d, shown %d)",
          menu_open(), io.shown);
    CHECK(panel_up && redraw, "on the panel, drawn every frame");
    /* the pointer: the picture is 64 x 36, fitted 768 x 432 in the middle of the room above the strip */
    const wv_box b = wv_fit(64, 36);
    point(0.5f, (float)(b.y + b.h / 2) / VRM_H);
    frame(0, 0, 0, 0);
    io = dll(WV_REFRAMEWORK, 0);
    CHECK(fabsf(io.u - 0.5f) < 0.01f && fabsf(io.v - 0.5f) < 0.01f, "pointing at the picture's middle: %g %g", io.u, io.v);
    point(0.25f, (float)(b.y + b.h / 4) / VRM_H);
    frame(0, 0, 0.9f, 0);
    io = dll(WV_REFRAMEWORK, 0);
    CHECK(fabsf(io.u - 0.25f) < 0.01f && fabsf(io.v - 0.25f) < 0.02f && io.button, "a quarter in, trigger pulled: %g %g %u", io.u,
          io.v, io.button);
    CHECK(game[1].trigger == 0 && !(game[1].buttons & PSVR2_BTN_TRIGGER), "the game doesn't get the trigger");
    frame(0, 0, 0, 0.9f);
    io = dll(WV_REFRAMEWORK, 0);
    CHECK(!io.button && io.wheel == 1, "let go, stick up: the wheel a step (%d)", io.wheel);
    CHECK(game[1].stick[1] == 0, "nor the stick");
    point(0.5f, 0.98f);
    frame(0, 0, 0, 0);
    io = dll(WV_REFRAMEWORK, 0);
    CHECK(io.u < 0 && io.v < 0, "on the strip below the picture: off it");
    /* the panel's picture: the window's colour where it was fitted */
    static uint8_t panel[VRM_W * VRM_H * 4];
    window_draw(panel, VRM_W);
    const uint8_t *mid = panel + ((size_t)(b.y + b.h / 2) * VRM_W + 100) * 4;
    CHECK(mid[0] == 200 && mid[1] == 30 && mid[2] == 60, "its picture on the panel: %d %d %d", mid[0], mid[1], mid[2]);
    /* Circle closes it, once let go; the controllers are the game's again */
    frame(0, PSVR2_BTN_B, 0, 0);
    CHECK(menu_window_shown(), "Circle down: still shown");
    frame(0, 0, 0, 0);
    io = dll(WV_REFRAMEWORK, 0);
    CHECK(!menu_window_shown() && !io.shown && !panel_up, "Circle let go: closed");
    frame(0, 0, 0.9f, 0);
    CHECK(game[1].trigger > 0.8f, "the game has its trigger again");
    /* opened again, the menu's shortcut closes it and doesn't open the menu */
    frame(PSVR2_BTN_GRIP | PSVR2_BTN_STICK, PSVR2_BTN_GRIP | PSVR2_BTN_STICK, 0, 0), frame(0, 0, 0, 0);
    dll(WV_REFRAMEWORK, 0);
    press(0, PSVR2_BTN_A);
    dll(WV_REFRAMEWORK, 0);
    CHECK(menu_window_shown() && !menu_open(), "shown again (the menu kept its page and line)");
    frame(PSVR2_BTN_GRIP | PSVR2_BTN_STICK, PSVR2_BTN_GRIP | PSVR2_BTN_STICK, 0, 0);
    frame(0, 0, 0, 0);
    CHECK(!menu_window_shown() && !menu_open(), "the shortcut closes it, the menu stays shut");
    /* the offer gone (the game's VR ended): closed, and no line */
    frame(PSVR2_BTN_GRIP | PSVR2_BTN_STICK, PSVR2_BTN_GRIP | PSVR2_BTN_STICK, 0, 0), frame(0, 0, 0, 0);
    dll(WV_REFRAMEWORK, 0);
    press(0, PSVR2_BTN_A);
    CHECK(menu_window_shown(), "shown once more");
    g_null.ahead_us += 1500000;
    frame(0, 0, 0, 0);
    CHECK(!menu_window_shown(), "no gvrWindow for a second and a half: closed");
    printf(failed ? "window view: %d failed\n" : "window view: all passed\n", failed);
    return failed != 0;
}
