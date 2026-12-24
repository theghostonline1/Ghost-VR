/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * The settings menu in the headset (core/vrmenu.h): the shortcut on both kinds of controller and what the game gets of
 * it, every line and page, live changes, keep, undo, no answer, reset. With a folder: its pictures as .pam. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "vrmenu.h"

static int failed;
#define CHECK(ok, ...) do { if (ok) break; failed++; printf("FAIL " __VA_ARGS__); printf("\n"); } while (0)

static vrmenu M;
static float now_v[VRSET_N];
static uint64_t t_us = 1000000;

/* what a side does with a step's answer */
static uint32_t step(uint32_t held)
{
    t_us += 11111;
    const uint32_t ev = vrmenu_step(&M, held, now_v, t_us);
    if (ev & (VRM_EV_SET | VRM_EV_KEEP))
        memcpy(now_v, M.v, sizeof now_v);
    return ev;
}
static uint32_t press(uint32_t b) { const uint32_t ev = step(b); return ev | step(0); }
static int row_of(int page, int id) /* where a line is on its page */
{
    int line[VRM_LINES];
    const int n = vrm_lines(&M, page, line);
    for (int i = 0; i < n; i++)
        if (line[i] == id)
            return i;
    return 0;
}

static void picture(const char *dir, const char *name)
{
    static uint8_t px[VRM_W * VRM_H * 4];
    char path[600];
    vrmenu_draw(&M, px, VRM_W);
    if (!dir)
        return;
    snprintf(path, sizeof path, "%s/%s.pam", dir, name);
    FILE *f = fopen(path, "wb");
    fprintf(f, "P7\nWIDTH %d\nHEIGHT %d\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n", VRM_W, VRM_H);
    fwrite(px, 1, sizeof px, f);
    fclose(f);
}

/* the panel's place, and where an eye sees it, against a ray walked in the room */
static void places(void)
{
    vrm_place p = {{0}, 0, 1};
    CHECK(fabsf(vrm_rsqrt(0.37f) - 1 / sqrtf(0.37f)) < 2e-6f && fabsf(vrm_rsqrt(1) - 1) < 1e-6f, "1 / sqrt");
    for (int n = 0; n < 4000; n++) {
        const double yaw = rand() % 6283 / 1000.0, pitch = (rand() % 1600 - 800) / 1000.0, roll = (rand() % 800 - 400) / 1000.0;
        const double a[3] = {yaw / 2, pitch / 2, roll / 2}, s[3] = {sin(a[0]), sin(a[1]), sin(a[2])}, c[3] = {cos(a[0]), cos(a[1]), cos(a[2])};
        /* turned about up, then up or down, then tilted */
        const float q[4] = {(float)(c[0] * s[1] * c[2] + s[0] * c[1] * s[2]), (float)(s[0] * c[1] * c[2] - c[0] * s[1] * s[2]),
                            (float)(c[0] * c[1] * s[2] - s[0] * s[1] * c[2]), (float)(c[0] * c[1] * c[2] + s[0] * s[1] * s[2])};
        const float head[3] = {(float)(rand() % 3000 - 1500) / 1000, (float)(rand() % 2000) / 1000, (float)(rand() % 3000 - 1500) / 1000};
        const float level[4] = {0, (float)s[0], 0, (float)c[0]};
        vrm_put(&p, head, level, 1);
        const double ahead[3] = {-sin(yaw), 0, -cos(yaw)}, side[3] = {cos(yaw), 0, -sin(yaw)};
        for (int k = 0; k < 3; k++)
            CHECK(fabs(p.pos[k] - (head[k] + VRM_AWAY_M * ahead[k] - (k == 1 ? VRM_BELOW_M : 0))) < 1e-5, "in front of the player (%d)", n);
        vrm_place up = p;
        CHECK(!vrm_put(&up, head, level, 0) && !memcmp(&up, &p, sizeof p), "stays where it is");
        /* the same turn with the head down or up is the same place */
        const float nod[4] = {(float)(c[0] * s[1]), (float)(s[0] * c[1]), (float)(-s[0] * s[1]), (float)(c[0] * c[1])};
        vrm_put(&up, head, nod, 1);
        CHECK(fabsf(up.pos[0] - p.pos[0]) < 1e-4f && fabsf(up.pos[2] - p.pos[2]) < 1e-4f && up.pos[1] == p.pos[1], "looking up or down: upright in front");
        /* an eye anywhere near, turned any way: a random spot of the panel seen at its own u, v */
        const float eye[3] = {head[0] + (float)(rand() % 600 - 300) / 1000, head[1] + (float)(rand() % 400 - 200) / 1000, head[2] + (float)(rand() % 600 - 300) / 1000};
        float row[3][4];
        vrm_rows(&p, eye, q, row);
        const double u = rand() % 1001 / 1000.0, v = rand() % 1001 / 1000.0;
        double d[3], view[3];
        for (int k = 0; k < 3; k++)
            d[k] = p.pos[k] + side[k] * (u - 0.5) * VRM_SIZE_M + (k == 1 ? (0.5 - v) * VRM_SIZE_M : 0) - eye[k];
        const double back[4] = {-q[0], -q[1], -q[2], q[3]}, t[3] = {2 * (back[1] * d[2] - back[2] * d[1]), 2 * (back[2] * d[0] - back[0] * d[2]), 2 * (back[0] * d[1] - back[1] * d[0])};
        view[0] = d[0] + back[3] * t[0] + back[1] * t[2] - back[2] * t[1];
        view[1] = d[1] + back[3] * t[1] + back[2] * t[0] - back[0] * t[2];
        view[2] = d[2] + back[3] * t[2] + back[0] * t[1] - back[1] * t[0];
        if (view[2] > -0.2)
            continue; /* behind this eye */
        const double tx = view[0] / -view[2], ty = -view[1] / -view[2];
        const double w = row[2][0] * tx + row[2][1] * ty + row[2][2];
        const double gu = (row[0][0] * tx + row[0][1] * ty + row[0][2]) / w, gv = (row[1][0] * tx + row[1][1] * ty + row[1][2]) / w;
        CHECK(w > 0 && fabs(gu - u) < 2e-4 && fabs(gv - v) < 2e-4, "seen at %f %f, not %f %f (w %f)", gu, gv, u, v, w);
        /* from behind: nothing */
        const float rear[3] = {(float)(p.pos[0] + ahead[0] * 0.5), p.pos[1], (float)(p.pos[2] + ahead[2] * 0.5)};
        vrm_rows(&p, rear, q, row);
        CHECK(row[2][0] == 0 && row[2][1] == 0 && row[2][2] == 0, "nothing from behind");
    }
    const float o[3] = {0, 1.6f, 0}, ahead[4] = {0, 0, 0, 1}, some[4] = {0, sinf(0.4f), 0, cosf(0.4f)}, much[4] = {0, sinf(0.6f), 0, cosf(0.6f)}, far[3] = {0, 1.6f, 1.2f};
    vrm_put(&p, o, ahead, 1);
    CHECK(!vrm_put(&p, o, some, 0) && vrm_put(&p, o, much, 0), "follows past 55 degrees");
    vrm_put(&p, o, ahead, 1);
    CHECK(vrm_put(&p, far, ahead, 0), "and 2 m away");
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : NULL;
    for (int side = VRSET_PS4; side <= VRSET_PC; side++) {
        vrmenu_init(&M, side);
        M.upscaler = 1; /* every line there can be */
        M.engine = side == VRSET_PS4 ? GX_UNREAL : GX_NONE;
        vrset_defaults(now_v);
        CHECK(step(0) == 0 && !M.open, "closed at first");
        CHECK(step(VRM_OK) == 0 && step(0) == 0, "a button alone does nothing");
        CHECK(step(VRM_TOGGLE) == VRM_EV_OPEN && M.open, "the shortcut opens it");
        CHECK(step(VRM_TOGGLE) == 0 && step(VRM_PREV | VRM_NEXT) == 0 && M.page == 0, "its own buttons say nothing until let go");
        step(0);
        /* every page, every line, every choice comes round again */
        int seen = 0;
        for (int page = 0; page < VRM_PAGES; page++) {
            int line[VRM_LINES];
            const int n = vrm_lines(&M, page, line);
            if (page == VRP_GRAPHICS && side == VRSET_PC) { /* PS5XR can't reach a PC game's engine: the app's page does */
                CHECK(!n, "a game whose engine it doesn't know has no such page");
                continue;
            }
            CHECK(M.page == page && n > 0, "page %d has lines", page);
            for (int i = 0; i < n; i++) {
                CHECK(M.sel[page] == i && i >= M.top[page] && i < M.top[page] + VRM_ROWS, "line %d of page %d is on the panel", i, page);
                if (line[i] < VRSET_N) {
                    const vrset_def *d = &vrset_defs[line[i]];
                    int steps = 0;
                    do {
                        CHECK(press(VRM_RIGHT) & VRM_EV_SET, "%s: right changes it", d->key);
                        CHECK(now_v[line[i]] >= d->lo && now_v[line[i]] <= d->hi, "%s in its range", d->key);
                        steps++;
                    } while (now_v[line[i]] != d->def && steps < 20);
                    CHECK(steps > 1 && steps < 20, "%s: round in %d", d->key, steps);
                    press(VRM_LEFT);
                    press(VRM_RIGHT);
                    CHECK(now_v[line[i]] == d->def, "%s: left and right again", d->key);
                    seen++;
                }
                press(VRM_DOWN);
            }
            CHECK(M.sel[page] == 0, "down from the last line goes to the first");
            press(VRM_NEXT);
        }
        CHECK(M.page == 0, "the pages go round");
        int want = 0;
        for (int i = 0; i < VRSET_N; i++)
            want += (vrset_defs[i].sides & side) && vrset_defs[i].page != VRP_APP && (side == VRSET_PS4 || vrset_defs[i].page != VRP_GRAPHICS);
        CHECK(seen == want, "side %d shows its %d settings (%d)", side, want, seen);
        CHECK(press(VRM_BACK) == VRM_EV_CLOSE && !M.open, "nothing changed: it closes without a question");

        if (side == VRSET_PS4) { /* the page Graphics: what the engine has, and its presets */
            int line[VRM_LINES];
            press(VRM_TOGGLE);
            M.page = VRP_GRAPHICS, M.sel[VRP_GRAPHICS] = 0;
            press(VRM_RIGHT);
            CHECK(now_v[VRSET_SHADOWS] == 2 && now_v[VRSET_SHADOWFAR] == 0.75f && now_v[VRSET_OCCLUSION] == 1 && now_v[VRSET_LENS] == 1 && now_v[VRSET_TURN] == 0,
                  "the first preset: faster, nothing of another page");
            press(VRM_DOWN), press(VRM_RIGHT);
            picture(dir, "ps4-graphics");
            CHECK(now_v[VRSET_SHADOWS] == 3 && vrset_preset(vrset_presets_of(VRP_GRAPHICS), now_v) == -1, "one changed: the player's own");
            press(VRM_UP), press(VRM_RIGHT);
            CHECK(now_v[VRSET_SHADOWS] == 0 && now_v[VRSET_SHADOWFAR] == 1, "from a mix the next is as it is");
            M.engine = GX_UNITY;
            const int n = vrm_lines(&M, VRP_GRAPHICS, line);
            CHECK(n == 7 && row_of(VRP_GRAPHICS, VRSET_BLOOM) == 0 && row_of(VRP_GRAPHICS, VRSET_DETAIL) > 0, "Unity: its own five, the picture size and the presets (%d)", n);
            M.dirty = 1;
            picture(dir, "ps4-graphics-unity");
            M.engine = GX_UNREAL;
            M.page = 0;
            CHECK(press(VRM_BACK) == VRM_EV_CLOSE, "closed again");
        }

        /* the guide: what each button does, over the page Buttons; its own keys don't change a setting */
        btn_map map;
        const char txt[] = "cross = circle\nl1 = l1 stays\nshift = r3\nshift+triangle = touchpad\ntouchpad = triangle\n";
        btn_parse(&map, txt, sizeof txt - 1);
        press(VRM_TOGGLE);
        M.page = VRP_BUTTONS, M.sel[VRP_BUTTONS] = vrm_lines(&M, VRP_BUTTONS, (int[VRM_LINES]){0}) - 1;
        vrm_buttons(&M, &map, BTN_SENSE);
        CHECK(M.dirty, "a map that came in is drawn");
        picture(dir, "buttons");
        CHECK(press(VRM_OK) == 0 && M.guide && M.open, "the guide opens");
        picture(dir, "guide");
        CHECK(press(VRM_RIGHT) == 0 && press(VRM_NEXT) == 0 && M.guide && M.page == VRP_BUTTONS, "it has nothing to change");
        CHECK(press(VRM_BACK) == 0 && !M.guide && M.open && M.page == VRP_BUTTONS, "back to the page");
        press(VRM_OK), press(VRM_TOGGLE);
        CHECK(!M.open, "the shortcut closes it all");
        press(VRM_TOGGLE);
        CHECK(M.open && !M.guide, "and it opens without it");
        vrm_buttons(&M, 0, BTN_SENSE);
        M.page = 0;
        CHECK(press(VRM_BACK) == VRM_EV_CLOSE, "closed again");
        /* keep */
        press(VRM_TOGGLE);
        press(VRM_RIGHT);
        picture(dir, side == VRSET_PC ? "pc" : "ps4");
        press(VRM_NEXT);
        press(VRM_DOWN);
        press(VRM_OK);
        picture(dir, side == VRSET_PC ? "pc-colour" : "ps4-colour");
        press(VRM_NEXT);
        picture(dir, side == VRSET_PC ? "pc-more" : "ps4-more");
        CHECK(press(VRM_BACK) == 0 && M.open && M.asking, "a change: the question");
        picture(dir, side == VRSET_PC ? "pc-ask" : "ps4-ask");
        CHECK(press(VRM_LEFT | VRM_UP) == 0 && M.asking, "arrows don't answer");
        CHECK(press(VRM_OK) == (VRM_EV_KEEP | VRM_EV_CLOSE) && now_v[VRSET_SHARPEN] == 0.25f && now_v[VRSET_CONTRAST] == 20, "kept");
        /* undo, by the button and by time */
        for (int how = 0; how < 2; how++) {
            press(VRM_TOGGLE);
            M.page = 0, M.sel[0] = 0;
            press(VRM_RIGHT);
            CHECK(now_v[VRSET_SHARPEN] == 0.5f, "live at once");
            press(VRM_TOGGLE);
            CHECK(M.asking, "the shortcut closes it too");
            if (!how) {
                CHECK(press(VRM_BACK) == (VRM_EV_SET | VRM_EV_CLOSE), "undone");
            } else {
                uint32_t ev = 0;
                int frames = 0;
                while (!ev && frames < 3000)
                    ev = step(0), frames++;
                CHECK(ev == (VRM_EV_SET | VRM_EV_CLOSE) && frames > 14 * 90 && frames < 16 * 90, "no answer: undone after %d frames", frames);
            }
            CHECK(now_v[VRSET_SHARPEN] == 0.25f && !M.open, "as it was");
        }
        /* held: it repeats */
        press(VRM_TOGGLE);
        M.page = 0, M.sel[0] = 0;
        int moved = 0;
        for (int i = 0; i < 90; i++) {
            const int was = M.sel[0];
            step(VRM_DOWN);
            moved += M.sel[0] != was;
        }
        step(0);
        CHECK(moved >= 4 && moved <= 6, "a second of down: %d lines", moved);
        /* reset */
        M.page = VRP_MORE, M.sel[VRP_MORE] = row_of(VRP_MORE, VRM_ACT_RESET);
        CHECK(press(VRM_OK) & VRM_EV_SET, "reset all");
        CHECK(!vrset_hash(now_v), "everything at its default");
        M.page = VRP_FEEL, M.sel[VRP_FEEL] = vrm_lines(&M, VRP_FEEL, (int[VRM_LINES]){0}) - 1;
        CHECK(press(VRM_OK) == VRM_EV_TEST && M.open && vrm_same(now_v, M.v), "the rumble test");
        CHECK(press(VRM_RIGHT) == 0, "only with OK");
        M.page = VRP_MORE, M.sel[VRP_MORE] = row_of(VRP_MORE, VRM_ACT_RECENTRE);
        CHECK(press(VRM_OK) == VRM_EV_RECENTRE && M.open, "centre the view");
        M.sel[VRP_MORE] = row_of(VRP_MORE, VRM_ACT_CLOSE);
        press(VRM_OK);
        CHECK(M.asking, "Close asks as well");
        press(VRM_OK);
        CHECK(!M.open && !vrset_hash(now_v), "kept empty");
        /* a value of the player's own */
        now_v[VRSET_BRIGHTNESS] = 12;
        press(VRM_TOGGLE);
        M.page = VRP_COLOUR, M.sel[VRP_COLOUR] = 0;
        picture(dir, "own");
        press(VRM_RIGHT);
        CHECK(now_v[VRSET_BRIGHTNESS] == 10, "to the nearest first: %g", (double)now_v[VRSET_BRIGHTNESS]);
        press(VRM_BACK), press(VRM_BACK);
        CHECK(now_v[VRSET_BRIGHTNESS] == 12, "undone to the player's own");
    }

    /* the guide's widest lines fit beside the button's name, whatever the map says */
    for (int from = 0; from < BTN_N; from++)
        for (int to = 0; to <= BTN_N; to++)
            for (int to2 = 0; to2 <= BTN_N; to2++) {
                const char *one = to == BTN_OFF ? "Nothing" : btn_defs[to].label, *two = to2 == BTN_OFF ? "Nothing" : btn_defs[to2].label;
                const int name = vrm_text_width(&vrm_small, btn_defs[from].label, vrm_len(btn_defs[from].label));
                const int both = vrm_text_width(&vrm_small, one, vrm_len(one)) + 18 + vrm_text_width(&vrm_small, two, vrm_len(two));
                const int alone = vrm_text_width(&vrm_small, one, vrm_len(one)) + 10 + vrm_text_width(&vrm_small, "stays", 5);
                CHECK(name + 10 + (to == to2 ? alone : both) <= VRM_W / 2 - 64, "%s: %s / %s fits (%d)", btn_defs[from].label, one, two, name + (to == to2 ? alone : both));
            }

    /* a DualSense: what the game gets */
    vrmenu_init(&M, VRSET_PC);
    vrset_defaults(now_v);
    uint32_t hidden = 0, b = VRM_PAD_L1 | VRM_PAD_R1;
#define ALL (VRM_PAD_L1 | VRM_PAD_R1 | VRM_PAD_TOUCH)
#define PAD(x) (b = (x), vrm_pass(&M, &hidden, b, vrm_pad_takes(b), t_us))
    CHECK(PAD(VRM_PAD_L1 | VRM_PAD_R1 | VRM_PAD_TOUCH) == ALL, "a game that shows no pictures yet keeps all of it");
    PAD(0), step(0);
    CHECK(PAD(VRM_PAD_TOUCH) == VRM_PAD_TOUCH && PAD(0) == 0, "the touchpad alone is the game's");
    CHECK(PAD(VRM_PAD_L1 | VRM_PAD_R1) == (VRM_PAD_L1 | VRM_PAD_R1), "so are L1 and R1");
    CHECK(PAD(VRM_PAD_L1 | VRM_PAD_R1 | VRM_PAD_TOUCH) == (VRM_PAD_L1 | VRM_PAD_R1), "the click with both isn't");
    CHECK(vrm_from_pad(b, 0, 0) == VRM_TOGGLE, "it's the shortcut");
    step(VRM_TOGGLE);
    CHECK(PAD(b) == 0 && PAD(VRM_PAD_CROSS) == 0, "open: the game gets nothing");
    step(0);
    step(vrm_from_pad(VRM_PAD_CIRCLE, 0, 0));
    CHECK(!M.open && PAD(VRM_PAD_CIRCLE) == 0 && PAD(VRM_PAD_CIRCLE | VRM_PAD_L1) == VRM_PAD_L1, "the circle that closed it isn't the game's");
    CHECK(PAD(VRM_PAD_L1) == VRM_PAD_L1 && PAD(VRM_PAD_CIRCLE) == VRM_PAD_CIRCLE, "the next one is");
    CHECK(vrm_from_pad(VRM_PAD_DOWN, 0, 0) == VRM_DOWN && vrm_from_pad(0, 0, 0.9f) == VRM_UP && vrm_from_pad(0, -0.9f, 0.5f) == VRM_LEFT &&
          vrm_from_pad(0, 0.4f, 0.4f) == 0, "d-pad and stick");
    /* the Sense pair */
    const float still[2] = {0, 0}, down[2] = {0.1f, -0.8f};
    const uint32_t l = VRM_PAD_L1 | VRM_PAD_L3, r = VRM_PAD_R1 | VRM_PAD_R3;
    CHECK(vrm_from_sense(l, r, still, still) == VRM_TOGGLE && vrm_sense_takes(l, r) == (VRM_PAD_L3 | VRM_PAD_R3), "both grips, both sticks");
    CHECK(vrm_from_sense(l, VRM_PAD_R1, still, still) != VRM_TOGGLE && !vrm_sense_takes(l, VRM_PAD_R1), "running with both hands on a rifle stays the game's");
    CHECK(vrm_from_sense(0, 0, still, down) == VRM_DOWN && vrm_from_sense(0, 0, down, still) == VRM_DOWN, "either stick");
    CHECK(vrm_from_sense(0, VRM_PAD_CROSS, still, still) == VRM_OK && vrm_from_sense(VRM_PAD_TRIANGLE, 0, still, still) == VRM_BACK, "either hand's buttons");
    /* a game that stops sending pictures with the menu open gets its controllers back; they are the menu's again after */
    vrmenu_init(&M, VRSET_PS4);
    step(0), step(VRM_TOGGLE), step(0);
    CHECK(M.open && PAD(VRM_PAD_CROSS) == 0, "open");
    PAD(0);
    t_us += 2000000;
    CHECK(PAD(0) == 0 && PAD(VRM_PAD_CROSS) == VRM_PAD_CROSS, "no pictures for 2 s: the game's");
    step(0);
    CHECK(M.open && PAD(VRM_PAD_CROSS) == 0, "pictures again: the menu's");
    press(VRM_BACK);
    /* the upscaler's settings have lines only in a game whose own upscaler runs on ours */
    vrmenu_init(&M, VRSET_PC);
    int line[VRM_LINES], with = 0;
    for (int on = 0; on < 2; on++) {
        M.upscaler = on;
        const int n = vrm_lines(&M, VRP_MORE, line);
        for (int i = 0; i < n; i++)
            with += line[i] == VRSET_UPSCALER || line[i] == VRSET_UPWHERE || line[i] == VRSET_UPPART;
        CHECK(with == 3 * on && n < VRM_LINES && line[n - 1] == VRM_ACT_CLOSE, "upscaler %d: %d lines of it, %d in all", on, with, n);
    }
    /* the game's window (winview.h, chat w27): a line only when wineopenxr.dll offers it, first on the page More; it
     * closes the menu as Close does (a change asked about first) and says so */
    for (int kind = 0; kind <= 2; kind++) {
        vrmenu_init(&M, VRSET_PC);
        M.window = kind;
        const int n = vrm_lines(&M, VRP_MORE, line);
        int at = -1;
        for (int i = 0; i < n; i++)
            if (line[i] == VRM_ACT_WINDOW)
                at = i;
        CHECK(kind ? at == 0 && line[1] == VRM_ACT_RECENTRE : at < 0, "window %d: its line at %d", kind, at);
    }
    memset(now_v, 0, sizeof now_v), vrset_defaults(now_v), now_v[VRSET_MENU] = 1;
    vrmenu_init(&M, VRSET_PC);
    M.window = 2;
    press(VRM_TOGGLE);
    M.page = VRP_MORE, M.sel[VRP_MORE] = row_of(VRP_MORE, VRM_ACT_WINDOW);
    picture(dir, "window_line");
    {
        const uint32_t ev = press(VRM_OK);
        CHECK(ev == (VRM_EV_WINDOW | VRM_EV_CLOSE) && !M.open, "the window's line closes the menu: %#x", ev);
    }
    press(VRM_TOGGLE);
    M.page = VRP_COLOUR, M.sel[VRP_COLOUR] = 0;
    press(VRM_RIGHT);
    M.page = VRP_MORE, M.sel[VRP_MORE] = row_of(VRP_MORE, VRM_ACT_WINDOW);
    CHECK(press(VRM_OK) == VRM_EV_WINDOW && M.open && M.asking, "after a change it asks first");
    press(VRM_BACK);
    CHECK(!M.open, "undone and closed");
    memset(now_v, 0, sizeof now_v), vrset_defaults(now_v), now_v[VRSET_MENU] = 1;
    vrmenu_init(&M, VRSET_PS4);
    /* switched off for this game: no shortcut, nothing held back */
    now_v[VRSET_MENU] = 0;
    PAD(0), step(0);
    CHECK(step(VRM_TOGGLE) == 0 && !M.open && PAD(VRM_PAD_L1 | VRM_PAD_R1 | VRM_PAD_TOUCH) == ALL, "off: the shortcut is the game's");
    now_v[VRSET_MENU] = 1;
    places();
    printf(failed ? "vrmenu: %d failed\n" : "vrmenu: all passed\n", failed);
    return failed != 0;
}
