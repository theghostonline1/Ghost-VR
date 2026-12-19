/* A game's vr.ini and its bad-launch guard as files (core/vrset_file.h), through the starts, crashes and changes a
 * player makes: cc -Icore -o t tests/core/test_vrset_file.c && ./t <an empty folder>
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char said[2000];
static void hear(const char *f, ...)
{
    va_list a;
    va_start(a, f);
    const size_t n = strlen(said);
    vsnprintf(said + n, sizeof said - n, f, a);
    va_end(a);
}
#define VRF_SAY(...) hear(__VA_ARGS__)
#include "vrset_file.h"

static int failures, checks;
#define CHECK(c, ...) (checks++, (c) ? 0 : (failures++, printf("FAIL line %d: ", __LINE__), printf(__VA_ARGS__), printf("\n")))

static char dir[200];
static void put(const char *text)
{
    char p[260], q[270];
    snprintf(p, sizeof p, "%s/vr.ini", dir);
    snprintf(q, sizeof q, "%s.part", p);
    if (!text) {
        remove(p);
        return;
    }
    FILE *f = fopen(q, "wb");
    fputs(text, f);
    fclose(f);
    rename(q, p);
}
static char letter(void)
{
    char p[260], t[32] = "";
    snprintf(p, sizeof p, "%s/vr-trial.txt", dir);
    FILE *f = fopen(p, "rb");
    const size_t n = f ? fread(t, 1, sizeof t - 1, f) : 0;
    if (f)
        fclose(f);
    return n >= 10 ? t[9] : '-';
}

int main(int argc, char **argv)
{
    vrset_file f;
    float old[VRSET_N];
    snprintf(dir, sizeof dir, "%s", argc > 1 ? argv[1] : ".");
    put(NULL);

    /* no file: every default, nothing written */
    CHECK(!vrf_open(&f, dir, VRSET_PS4, NULL) && f.v[VRSET_SHARPEN] == 0 && !f.trial, "no file");
    vrf_on(&f), vrf_proven(&f), vrf_over(&f, 1);
    CHECK(letter() == '-', "a game without settings leaves a trial file (%c)", letter());
    CHECK(!vrf_open(&f, "", VRSET_PC, NULL) && !vrf_poll(&f) && vrf_save(&f, f.v) != 0, "no folder");
    CHECK(!vrf_open(&f, "/no/such/folder", VRSET_PC, NULL) && !vrf_poll(&f), "a folder that isn't there");

    /* first start with settings: to be tried; the crash before VR isn't theirs */
    put("sharpen = 0.5\nsmooth = 2\n");
    CHECK(vrf_open(&f, dir, VRSET_PS4, NULL) && f.v[VRSET_SHARPEN] == 0.5f && f.v[VRSET_SMOOTH] == 2 && f.trial == 1, "first start");
    CHECK(letter() == '-', "marked before they reached the picture");
    vrf_over(&f, 1);
    CHECK(letter() == '-', "blamed for a crash before they were on");
    /* on, then a crash: off at the next start, and at every one after, until something changes */
    vrf_open(&f, dir, VRSET_PS4, NULL), vrf_on(&f);
    CHECK(letter() == 't', "on trial");
    vrf_over(&f, 1);
    CHECK(letter() == 'b', "a crash on trial");
    said[0] = 0;
    for (int i = 0; i < 2; i++) {
        CHECK(!vrf_open(&f, dir, VRSET_PS4, NULL) && f.left_off && f.v[VRSET_SHARPEN] == 0 && !f.trial, "left off, start %d", i);
        vrf_on(&f), vrf_proven(&f), vrf_over(&f, 0);
        CHECK(letter() == 'b', "start %d forgot it", i);
    }
    CHECK(strstr(said, "left") || strstr(said, "all off"), "nothing said: %s", said);
    /* the player changes one while it runs: in force at once, on trial of their own; then they close the game */
    put("sharpen = 0.25\nsmooth = 2\n");
    CHECK(vrf_poll(&f) && f.v[VRSET_SHARPEN] == 0.25f && f.trial == 1 && !f.left_off, "a change while left off");
    CHECK(!vrf_poll(&f), "the same file twice");
    vrf_on(&f), vrf_over(&f, 0);
    CHECK(letter() == '-', "closed by the player: no blame, not proven");
    /* proven: a crash hours later, or the console's power, changes nothing */
    vrf_open(&f, dir, VRSET_PS4, NULL), vrf_on(&f), vrf_proven(&f);
    CHECK(letter() == 'o', "proven");
    vrf_over(&f, 1);
    CHECK(letter() == 'o' && vrf_open(&f, dir, VRSET_PS4, NULL) && !f.trial, "a later crash");
    /* died with us in it (no vrf_over): the `t` left behind says so */
    put("contrast = 40\n");
    vrf_open(&f, dir, VRSET_PS4, NULL), vrf_on(&f);
    CHECK(letter() == 't', "on trial again");
    CHECK(!vrf_open(&f, dir, VRSET_PS4, NULL) && f.left_off && letter() == 'b', "the start after the one that never ended");
    /* a file rewritten with the same settings is no change; one gone is the defaults */
    put("contrast = 20\n");
    vrf_poll(&f);
    put("# mine\ncontrast=20.0\n");
    CHECK(!vrf_poll(&f) && f.v[VRSET_CONTRAST] == 20, "the same settings written again");
    put(NULL);
    CHECK(vrf_poll(&f) && f.v[VRSET_CONTRAST] == 0 && !f.trial, "the file gone");
    /* on, off before it was proven, on again, all in one run: nothing died */
    put("sharpen = 0.75\n");
    CHECK(vrf_poll(&f) && f.trial == 1, "on");
    vrf_on(&f);
    put("\n");
    CHECK(vrf_poll(&f) && f.v[VRSET_SHARPEN] == 0 && letter() == '-', "off again (%c)", letter());
    put("sharpen = 0.75\n");
    CHECK(vrf_poll(&f) && f.v[VRSET_SHARPEN] == 0.75f && !f.left_off && f.trial == 1, "on again in the same run");
    vrf_on(&f);
    CHECK(letter() == 't', "and on trial");
    vrf_over(&f, 0);

    /* the older files' values count while there is no vr.ini, and no longer once there is one */
    vrset_defaults(old);
    old[VRSET_SHARPEN] = 0.75f;
    CHECK(vrf_open(&f, dir, VRSET_PS4, old) && f.v[VRSET_SHARPEN] == 0.75f, "the old files");
    put("smooth = 1\n");
    CHECK(vrf_poll(&f) && f.v[VRSET_SHARPEN] == 0 && f.v[VRSET_SMOOTH] == 1, "vr.ini instead of them");

    /* written back and read again */
    float v[VRSET_N];
    vrset_defaults(v);
    v[VRSET_GAMMA] = 1.2f, v[VRSET_WARMTH] = -25, v[VRSET_SHARPEN] = 9;
    CHECK(vrf_save(&f, v) == 0 && vrf_poll(&f) && f.v[VRSET_GAMMA] == 1.2f && f.v[VRSET_WARMTH] == -25 &&
              f.v[VRSET_SHARPEN] == 1 && f.v[VRSET_SMOOTH] == 0, "saved and read: %g %g %g", (double)f.v[VRSET_GAMMA],
          (double)f.v[VRSET_WARMTH], (double)f.v[VRSET_SHARPEN]);
    /* what a crash put aside, chosen again in the menu: tried afresh */
    vrf_on(&f), vrf_over(&f, 1);
    CHECK(letter() == 'b' && !vrf_open(&f, dir, VRSET_PS4, NULL) && f.left_off, "put aside");
    CHECK(vrf_save(&f, v) == 0 && letter() != 'b' && vrf_open(&f, dir, VRSET_PS4, NULL) && !f.left_off && f.trial == 1, "kept again: tried afresh");

    /* the button map beside it: none, one, the same again, another, gone */
    vrf_btn b = {0};
    char map[260];
    snprintf(map, sizeof map, "%s/buttons.txt", dir);
    remove(map);
    CHECK(vrf_buttons(&f, &b) == 1 && !btn_changed(&b.map) && vrf_buttons(&f, &b) == 0, "no map: the plain one, once");
    static const struct { const char *text; int news, changed; } maps[] = {
        {"cross = circle\nnonsense\nl1 = l1 stays\n", 1, 2}, {"cross=circle\nl1 = l1 stays\n\n", 0, 2}, {"cross = circle\n", 1, 1}, {NULL, 1, 0}};
    for (unsigned i = 0; i < sizeof maps / sizeof *maps; i++) {
        remove(map);
        if (maps[i].text) {
            FILE *o = fopen(map, "wb");
            fputs(maps[i].text, o);
            fclose(o);
        }
        const int news = vrf_buttons(&f, &b);
        CHECK(news == maps[i].news && btn_changed(&b.map) == maps[i].changed, "map %u: news %d, %d changed", i, news, btn_changed(&b.map));
        CHECK(vrf_buttons(&f, &b) == 0, "map %u read twice", i);
    }
    printf("%s: vr.ini and its guard, %d checks, %d failed\n", failures ? "FAILED" : "ok", checks, failures);
    return failures != 0;
}
