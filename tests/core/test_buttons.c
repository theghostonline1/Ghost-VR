// SPDX-License-Identifier: GPL-3.0-or-later
// What each button does in a game (core/buttons.h): buttons.txt read, the second set, buttons that stay on, swapped
// hands, crouching, the sticks, and nothing at all touched while nothing is set.
#include "buttons.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

static int fails, oks;
#define EXPECT(what, cond) do { if (cond) oks++; else fails++, printf("FAIL %s\n", what); } while (0)

static float v[VRSET_N];
static btn_map m;
static btn_state s;
static void map(const char *text) { btn_parse(&m, text, strlen(text)); }
static void fresh(const char *text) { vrset_defaults(v), map(text), memset(&s, 0, sizeof s); }
#define B(n) (btn_defs[BTN_##n].bit)

static btn_pad in; /* what the player holds */
static btn_pad look(int kind)
{
    btn_pad p = in;
    btn_step(&s, &m, v, kind, &p);
    return p;
}
static btn_pad press(int kind, uint32_t held) { in = (btn_pad){.held = held}; return look(kind); }

static void reading(void)
{
    fresh("");
    EXPECT("an empty file: as it comes", !m.any && m.shift == BTN_OFF && !m.dpad && !m.stays);
    map("# mine\n cross = circle\r\nL3=OFF\n\nl1 = l1 stays\nfoo = cross\ncross\nsquare = \ntriangle = circle circle\n");
    EXPECT("names in any case, comments and lines it doesn't know", m.to[0][BTN_CROSS] == BTN_CIRCLE && m.to[0][BTN_L3] == BTN_OFF && m.stays == BTN_BIT(BTN_L1) &&
           m.to[0][BTN_SQUARE] == BTN_SQUARE && m.to[0][BTN_TRIANGLE] == BTN_TRIANGLE && m.any);
    map("l1 = l1\ncircle = circle");
    EXPECT("only what it was anyway: still as it comes", !m.any);
    map("shift = l3\nshift+cross = options\ncircle = square\nshift + stick = dpad");
    EXPECT("a second set: its own, and the plain one's where it says nothing", m.shift == BTN_L3 && m.dpad && m.to[1][BTN_CROSS] == BTN_OPTIONS &&
           m.to[0][BTN_CROSS] == BTN_CROSS && m.to[1][BTN_CIRCLE] == BTN_SQUARE);
    map("shift+cross = options\nshift+stick = dpad");
    EXPECT("a second set nothing switches to isn't there", !m.any && !m.dpad && m.to[1][BTN_CROSS] == BTN_CROSS);
    map("shift = l1\nl1 = l1 stays");
    EXPECT("the button that switches doesn't stay on", m.stays == 0 && m.any);
    map("cross = circle\ncross = square\nl11 = cross\nleft = right # the other way\n");
    EXPECT("the last line counts, l11 isn't l1", m.to[0][BTN_CROSS] == BTN_SQUARE && m.to[0][BTN_L1] == BTN_L1 && m.to[0][BTN_LEFT] == BTN_RIGHT);
    char all[BTN_N * 24];
    size_t n = 0;
    for (int i = 0; i < BTN_N; i++)
        n += (size_t)snprintf(all + n, sizeof all - n, "%s = %s\n", btn_defs[i].name, btn_defs[(i + 1) % BTN_N].name);
    map(all);
    int ok = 1;
    for (int i = 0; i < BTN_N; i++)
        ok &= m.to[0][i] == (i + 1) % BTN_N;
    EXPECT("every name reads back", ok);
    ok = 1;
    for (int i = 0; i < BTN_N; i++)
        ok &= btn_defs[btn_defs[i].other].other == i;
    EXPECT("the other hand's other hand is this one", ok);
    /* anything at all: no crash, every target a button */
    unsigned seed = 7;
    for (int k = 0; k < 20000; k++) {
        static const char bits[] = "cros=lif tab+1234\n#touchpad shift stick";
        char junk[80];
        for (size_t i = 0; i < sizeof junk; i++)
            junk[i] = bits[(seed = seed * 1103515245u + 12345u) >> 16 & 31];
        btn_parse(&m, junk, sizeof junk);
        for (int i = 0; i < BTN_N; i++)
            ok &= m.to[0][i] <= BTN_OFF && m.to[1][i] <= BTN_OFF;
    }
    EXPECT("rubbish gives a map that works", ok);
}

static void plain(void)
{
    fresh("");
    in = (btn_pad){0x80104c0fu, {0.3f, 0, 0.11f, 1}, {{0.02f, -0.7f}, {1, 0.1f}}};
    btn_pad p = in;
    EXPECT("nothing set: not a bit touched", !btn_step(&s, &m, v, BTN_SENSE, &p) && !memcmp(&p, &in, sizeof p));
    fresh("cross = circle");
    p = look(BTN_SENSE);
    EXPECT("what the map doesn't name goes through, half pulled triggers too", p.held == (0x80000000u | B(CREATE) | B(L3) | B(R3) | B(OPTIONS) | B(L1) | B(R1) | B(CIRCLE) | B(TOUCH)) &&
           p.pull[0] == 0.3f && p.pull[2] == 0.11f && p.pull[3] == 1 && !memcmp(p.stick, in.stick, sizeof p.stick));
}

static void mapped(void)
{
    fresh("cross = circle\nl3 = off\nr2 = cross\nsquare = l2\nl1 = r1\n");
    EXPECT("cross is circle", press(BTN_PAD, B(CROSS)).held == B(CIRCLE));
    EXPECT("circle too", press(BTN_PAD, B(CIRCLE)).held == B(CIRCLE));
    EXPECT("off is nothing", press(BTN_PAD, B(L3)).held == 0);
    btn_pad p = press(BTN_PAD, B(SQUARE));
    EXPECT("a button as a trigger: all the way", p.held == B(L2) && p.pull[2] == 1 && p.pull[3] == 0);
    in = (btn_pad){.held = B(R2), .pull = {0, 0, 0, 0.2f}};
    p = look(BTN_PAD);
    EXPECT("a trigger as a button: not at a light pull", p.held == 0 && p.pull[3] == 0);
    in.pull[3] = 0.6f;
    EXPECT("but past half way", look(BTN_PAD).held == B(CROSS));
    in.pull[3] = 0.4f;
    EXPECT("and on until a third", look(BTN_PAD).held == B(CROSS));
    in.pull[3] = 0.3f;
    EXPECT("then off", look(BTN_PAD).held == 0);
    in = (btn_pad){.held = B(L1), .pull = {0.4f, 0.1f, 0, 0}};
    p = look(BTN_SENSE);
    EXPECT("a grip as the other grip: as far as it is pulled", p.pull[1] == 0.4f && p.pull[0] == 0);
}

static void second(void)
{
    fresh("shift = l3\nshift+cross = options\nshift+stick = dpad\nr1 = r1 stays\nshift+r1 = touchpad");
    EXPECT("the button that switches does nothing itself", press(BTN_SENSE, B(L3)).held == 0);
    EXPECT("held, cross is options", press(BTN_SENSE, B(L3) | B(CROSS)).held == B(OPTIONS));
    EXPECT("cross stays options until it is let go", press(BTN_SENSE, B(CROSS)).held == B(OPTIONS));
    press(BTN_SENSE, 0);
    EXPECT("then it is cross", press(BTN_SENSE, B(CROSS)).held == B(CROSS));
    EXPECT("and stays cross when the other comes down", press(BTN_SENSE, B(CROSS) | B(L3)).held == B(CROSS));
    in = (btn_pad){.held = B(L3), .stick = {{0.7f, 0.6f}, {0.1f, 0}}};
    btn_pad p = look(BTN_SENSE);
    EXPECT("the left stick is the D-pad, the right one stays", p.held == (B(RIGHT) | B(UP)) && p.stick[0][0] == 0 && p.stick[0][1] == 0 && p.stick[1][0] == 0.1f);
    in.held = 0;
    p = look(BTN_SENSE);
    EXPECT("a stick again without it", p.held == 0 && p.stick[0][0] == 0.7f);
    press(BTN_SENSE, 0), press(BTN_SENSE, B(L3));
    press(BTN_SENSE, B(L3) | B(R1));
    EXPECT("switched on with the second set: stays that", press(BTN_SENSE, 0).held == B(TOUCH));
    press(BTN_SENSE, B(R1));
    EXPECT("off with the next press", press(BTN_SENSE, 0).held == 0);
    press(BTN_SENSE, B(R1));
    EXPECT("on again, plainly", press(BTN_SENSE, 0).held == B(R1));
}

static void staying(void)
{
    fresh("");
    v[VRSET_GRIPSTAY] = 1;
    in = (btn_pad){.held = B(L1), .pull = {0.9f, 0, 0, 0}};
    btn_pad p = look(BTN_SENSE);
    EXPECT("a grip pressed: closed all the way", (p.held & B(L1)) && p.pull[0] == 1);
    for (int i = 0; i < 50; i++)
        p = look(BTN_SENSE);
    EXPECT("read many times: still one press", p.pull[0] == 1);
    in = (btn_pad){0};
    EXPECT("let go: stays closed", look(BTN_SENSE).pull[0] == 1 && (look(BTN_SENSE).held & B(L1)));
    in.pull[0] = 0.9f;
    EXPECT("the next press opens it", look(BTN_SENSE).pull[0] == 0);
    in.pull[0] = 0;
    EXPECT("and it is open", look(BTN_SENSE).pull[0] == 0 && !look(BTN_SENSE).held);
    EXPECT("the right one is its own", press(BTN_SENSE, B(R1)).held == B(R1) && press(BTN_SENSE, 0).held == B(R1));
    btn_rest(&s);
    EXPECT("after the menu nothing stays on", press(BTN_SENSE, 0).held == 0);
    in = (btn_pad){.held = B(R1)};
    btn_rest(&s), look(BTN_SENSE);
    EXPECT("and what was held there isn't a press", look(BTN_SENSE).held == 0 && press(BTN_SENSE, 0).held == 0);
    memset(&s, 0, sizeof s);
    EXPECT("the DualSense's L1 is no grip", press(BTN_PAD, B(L1)).held == B(L1) && press(BTN_PAD, 0).held == 0);
    v[VRSET_GRIPSTAY] = 0, v[VRSET_AIMSTAY] = 1;
    in = (btn_pad){.held = B(L2), .pull = {0, 0, 0.1f, 0}};
    look(BTN_PAD);
    in.pull[2] = 0.7f, look(BTN_PAD);
    in = (btn_pad){0};
    p = look(BTN_PAD);
    EXPECT("L2 to aim stays", p.held == B(L2) && p.pull[2] == 1);
    v[VRSET_AIMSTAY] = 0;
    EXPECT("until the setting goes", look(BTN_PAD).held == 0 && look(BTN_PAD).pull[2] == 0);
}

static void hands(void)
{
    fresh("");
    v[VRSET_HANDS] = 1;
    in = (btn_pad){.held = B(SQUARE) | B(L1) | B(R3) | B(OPTIONS), .pull = {0.6f, 0, 0.3f, 1}, .stick = {{0.5f, 0}, {0, -1}}};
    btn_pad p = look(BTN_SENSE);
    EXPECT("every button of the one hand is the other's", p.held == (B(CROSS) | B(R1) | B(L3) | B(CREATE)) && p.pull[1] == 0.6f && p.pull[3] == 0.3f && p.pull[2] == 1 && p.pull[0] == 0);
    EXPECT("the sticks too", p.stick[0][1] == -1 && p.stick[1][0] == 0.5f);
    EXPECT("and the controllers themselves", btn_side(v, 0) == 1 && btn_side(v, 1) == 0);
    v[VRSET_HANDS] = 2;
    p = look(BTN_SENSE);
    EXPECT("or the sticks stay, with their clicks", p.held == (B(CROSS) | B(R1) | B(R3) | B(CREATE)) && p.stick[0][0] == 0.5f && p.stick[1][1] == -1);
    v[VRSET_HANDS] = 1;
    p = look(BTN_PAD);
    EXPECT("a DualSense: sticks and shoulders only", p.held == (B(SQUARE) | B(R1) | B(L3) | B(OPTIONS)) && p.pull[3] == 0.3f && p.stick[1][0] == 0.5f);
    v[VRSET_HANDS] = 0;
    EXPECT("as they are: each its own", btn_side(v, 0) == 0 && btn_side(v, 1) == 1);
    fresh("square = circle\n");
    v[VRSET_HANDS] = 1;
    EXPECT("a map says what it is in the game, then the hands swap", press(BTN_SENSE, B(SQUARE)).held == B(TRIANGLE) && btn_does(&m, v, BTN_SENSE, BTN_SQUARE, 0) == BTN_TRIANGLE);
}

static void crouching(void)
{
    fresh("");
    v[VRSET_CROUCH] = BTN_CROUCH_L3;
    EXPECT("the click crouches and isn't the game's", press(BTN_SENSE, B(L3)).held == 0 && s.crouched);
    press(BTN_SENSE, 0);
    EXPECT("down until the next click", s.crouched && press(BTN_SENSE, B(L3) | B(CROSS)).held == B(CROSS) && !s.crouched);
    press(BTN_SENSE, 0), press(BTN_SENSE, B(L3));
    v[VRSET_CROUCH] = BTN_CROUCH_R3;
    EXPECT("another button now: standing", press(BTN_SENSE, B(L3)).held == B(L3) && !s.crouched);
    press(BTN_SENSE, B(R3));
    EXPECT("which crouches", s.crouched);
    btn_rest(&s);
    press(BTN_SENSE, 0);
    EXPECT("the menu in between: still down", s.crouched);
    v[VRSET_CROUCH] = 0;
    press(BTN_SENSE, 0);
    EXPECT("switched off: standing", !s.crouched);
    EXPECT("the guide: a button that crouches does nothing in the game", (v[VRSET_CROUCH] = 1, btn_does(&m, v, BTN_PAD, BTN_L3, 0)) == BTN_OFF);
}

static void sticks(void)
{
    fresh("");
    v[VRSET_DEADZONE] = 0.15f;
    float worst = 0;
    int ok = 1;
    for (int d = 0; d < 360; d += 7)
        for (int k = 0; k <= 100; k++) {
            const double a = d * M_PI / 180, r = k / 100.0, want = r <= 0.15 ? 0 : (r - 0.15) / 0.85;
            in = (btn_pad){.stick = {{0, 0}, {(float)(r * cos(a)), (float)(r * sin(a))}}};
            const btn_pad p = look(BTN_SENSE);
            worst = fmaxf(worst, (float)fabs(hypot(p.stick[1][0], p.stick[1][1]) - want));
            if (want > 0.01)
                ok &= fabs(atan2(p.stick[1][1], p.stick[1][0]) - atan2(sin(a), cos(a))) < 1e-3 || fabs(fabs(atan2(p.stick[1][1], p.stick[1][0])) - M_PI) < 1e-3;
        }
    EXPECT("a dead zone all round, from there up to the rim, the same direction", worst < 1e-4f && ok);
    v[VRSET_DEADZONE] = 0;
    for (int c = -5; c <= 9; c++) {
        v[VRSET_CURVE] = (float)c / 10;
        float last = -1;
        for (int k = 0; k <= 100; k++) {
            in = (btn_pad){.stick = {{0, (float)k / 100}, {0, 0}}};
            const float y = look(BTN_PAD).stick[0][1];
            ok &= y >= last - 1e-6f && y <= 1.0001f && (c != 0 || y == (float)k / 100);
            last = y;
        }
        ok &= fabsf(last - 1) < 1e-4f;
    }
    EXPECT("every curve rises from nothing to all the way", ok);
    v[VRSET_CURVE] = 0.8f;
    in.stick[0][1] = 0.5f;
    EXPECT("gentle: a half push is less than a quarter", look(BTN_PAD).stick[0][1] < 0.25f);
    in = (btn_pad){.stick = {{1, 1}, {0, 0}}};
    const btn_pad p = look(BTN_PAD);
    EXPECT("past the rim (a square stick): the rim", fabsf(hypotf(p.stick[0][0], p.stick[0][1]) - 1) < 1e-4f);
}

int main(void)
{
    reading(), plain(), mapped(), second(), staying(), hands(), crouching(), sticks();
    printf("test_buttons: %d ok, %d failed\n", oks, fails);
    return fails != 0;
}
