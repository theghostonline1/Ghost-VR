/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * vrset.h: a game's own VR settings, one table for both tracks: the same names, steps and file format for a PS4
 * PS VR game (TGOVR) and a PC, flat or Quest game (PS5XR). The player sets them on the game's page or in the
 * headset; they live in the game's own folder as vr.ini:
 *
 *   /data/ghostvr/games/<TITLE>/vr.ini     a PC, flat or Quest game's tile
 *   /data/tgovr/titles/<TITLEID>/vr.ini    a PS4 game
 *
 * One `key = number` a line, # and ; start a comment. A key that isn't there, or a file that isn't, is the
 * default, and every default is the picture and behaviour Ghost VR had before the setting existed (but `clocks`: the
 * console's higher clocks are on for every PS4 game). Any number
 * inside a key's range works; the app and the menu step through VRSET_CHOICES.
 *
 * vr-trial.txt beside it is the bad-launch guard (vrset_trial_*): settings a game died with right after they
 * came on are left off at its next start, until the player changes one.
 *
 * app/ghost-vr/src/data/vrset.js holds the same table; tests/app/test_vrset.mjs compares the two.
 * Freestanding C11 (the PS4 agent has no libc). */
#ifndef GV_VRSET_H
#define GV_VRSET_H

#include <stddef.h>
#include <stdint.h>

enum { VRSET_PS4 = 1, VRSET_PC = 2, VRSET_BOTH = 3, VRSET_DRIVE = 4 /* the PS4's DRIVECLUB, which has VRSET_PS4's too */ };

/* Where the menu in the headset shows a setting (vrmenu.h): one of its pages, or only the game's page in the app. */
enum { VRP_PICTURE, VRP_COLOUR, VRP_COMFORT, VRP_BUTTONS, VRP_FEEL, VRP_GRAPHICS, VRP_DRIVE, VRP_MORE, VRP_N, VRP_APP = VRP_N };

/* X(id, key, sides, lowest, highest, default, menu page, "name", "value:words|value:words...") The first choice is
 * the default. A name starting with * takes effect at the game's next start. */
#define VRSET_TABLE(X) \
    X(SHARPEN, "sharpen", VRSET_BOTH, 0, 1, 0, VRP_PICTURE, "Sharpen", \
      "0:off|0.25:25%|0.5:50%|0.75:75%|1:100%") \
    X(SMOOTH, "smooth", VRSET_BOTH, 0, 2, 0, VRP_PICTURE, "Smooth edges", \
      "0:off|0.5:light|1:full|2:high quality") \
    X(UPSCALE, "upscale", VRSET_BOTH, 0, 4, 0, VRP_PICTURE, "Upscaling", \
      "0:auto|1:bilinear|2:Catmull-Rom|3:Lanczos|4:FSR 1") \
    X(AREA, "area", VRSET_BOTH, 0, 2, 0, VRP_PICTURE, "Sharp area", \
      "0:whole picture|1:where you look|2:the middle") \
    X(AREASIZE, "areasize", VRSET_BOTH, 5, 45, 20, VRP_PICTURE, "Area size", \
      "20:20°|30:30°|10:10°|15:15°") \
    X(BRIGHTNESS, "brightness", VRSET_BOTH, -50, 50, 0, VRP_COLOUR, "Brightness", \
      "0:normal|10:+10%|20:+20%|30:+30%|-30:-30%|-20:-20%|-10:-10%") \
    X(CONTRAST, "contrast", VRSET_BOTH, -100, 100, 0, VRP_COLOUR, "Contrast", \
      "0:normal|20:+20%|40:+40%|60:+60%|-40:-40%|-20:-20%") \
    X(GAMMA, "gamma", VRSET_BOTH, 0.5, 2, 1, VRP_COLOUR, "Mid tones", \
      "1:normal|1.1:lighter|1.2:lightest|0.8:darkest|0.9:darker") \
    X(SATURATION, "saturation", VRSET_BOTH, -100, 100, 0, VRP_COLOUR, "Saturation", \
      "0:normal|15:+15%|30:+30%|-100:grey|-30:-30%|-15:-15%") \
    X(WARMTH, "warmth", VRSET_BOTH, -100, 100, 0, VRP_COLOUR, "Warmth", \
      "0:normal|25:warm|50:warmer|-50:cooler|-25:cool") \
    X(DARKLIFT, "darklift", VRSET_BOTH, 0, 100, 0, VRP_COLOUR, "Lift dark areas", \
      "0:off|33:light|66:medium|100:strong") \
    X(BLACK, "black", VRSET_BOTH, 0, 5, 0, VRP_COLOUR, "Black level", \
      "0:off|1:1%|2:2%|3:3%") \
    X(HDR, "hdr", VRSET_PS4, 0, 2, 0, VRP_COLOUR, "HDR look", \
      "0:off|1:light|2:strong") \
    X(SCREEN, "screen", VRSET_PS4, 0.5, 2, 1, VRP_PICTURE, "Flat screen", \
      "1:normal|1.3:bigger|1.7:biggest|0.8:smaller") \
    X(HIGHLIGHTS, "highlights", VRSET_PC, 0, 1, 0, VRP_PICTURE, "Highlights", \
      "0:as they are|1:soft") \
    X(DITHER, "dither", VRSET_PC, 0, 1, 0, VRP_PICTURE, "Dither", \
      "0:off|1:on") \
    X(TENBIT, "tenbit", VRSET_PC, 0, 1, 0, VRP_PICTURE, "*Colour depth", \
      "0:8-bit|1:10-bit") \
    X(TURN, "turn", VRSET_BOTH, 0, 2, 0, VRP_COMFORT, "Turning", \
      "0:as it is|1:in steps|2:smooth") \
    X(TURNSTEP, "turnstep", VRSET_BOTH, 5, 180, 30, VRP_COMFORT, "Turn step", \
      "30:30°|45:45°|60:60°|90:90°|15:15°") \
    X(TURNSPEED, "turnspeed", VRSET_BOTH, 10, 360, 90, VRP_COMFORT, "Turn speed", \
      "90:90° a second|120:120° a second|180:180° a second|45:45° a second|60:60° a second") \
    X(TURNBACK, "turnback", VRSET_BOTH, 0, 1, 0, VRP_COMFORT, "Turn round", \
      "0:off|1:stick down") \
    X(BLINDERS, "blinders", VRSET_BOTH, 0, 1, 0, VRP_COMFORT, "Blinders", \
      "0:off|0.35:light|0.6:medium|1:strong") \
    X(HEIGHT, "height", VRSET_BOTH, -100, 100, 0, VRP_COMFORT, "Height", \
      "0:your own|10:+10 cm|20:+20 cm|30:+30 cm|50:+50 cm|-30:-30 cm|-20:-20 cm|-10:-10 cm") \
    X(SEATED, "seated", VRSET_PC, 0, 1, 0, VRP_COMFORT, "Playing seated", \
      "0:as you sit|1:standing height") \
    X(NECK, "neck", VRSET_BOTH, 1, 3, 1, VRP_COMFORT, "Look further", \
      "1:off|1.25:+25%|1.5:+50%|2:twice") \
    X(WEARCENTRE, "wearcentre", VRSET_BOTH, 0, 1, 1, VRP_COMFORT, "Centre when worn", \
      "1:on|0:off") \
    X(HANDS, "hands", VRSET_BOTH, 0, 2, 0, VRP_BUTTONS, "Left-handed", \
      "0:off|1:on|2:on, sticks stay") \
    X(GRIPSTAY, "gripstay", VRSET_BOTH, 0, 1, 0, VRP_BUTTONS, "Grips", \
      "0:hold|1:press on and off") \
    X(AIMSTAY, "aimstay", VRSET_BOTH, 0, 1, 0, VRP_BUTTONS, "Aim (L2)", \
      "0:hold|1:press on and off") \
    X(CROUCH, "crouch", VRSET_BOTH, 0, 2, 0, VRP_BUTTONS, "Crouch", \
      "0:off|1:left stick click|2:right stick click") \
    X(GAMEPAD, "gamepad", VRSET_BOTH, 0, 2, 0, VRP_BUTTONS, "Sense as gamepad", \
      "0:auto|1:on|2:off") \
    X(MOVESTICK, "movestick", VRSET_PS4, 0, 1, 0, VRP_BUTTONS, "Stick on a Move", \
      "0:its other buttons|1:a stick") \
    X(DEADZONE, "deadzone", VRSET_BOTH, 0, 0.6, 0, VRP_BUTTONS, "Stick dead zone", \
      "0:as it is|0.08:small|0.15:medium|0.25:large") \
    X(CURVE, "curve", VRSET_BOTH, -0.5, 0.9, 0, VRP_BUTTONS, "Stick response", \
      "0:as it is|0.4:gentle|0.8:very gentle|-0.4:quick") \
    X(RUMBLE, "rumble", VRSET_BOTH, 0, 2, 1, VRP_FEEL, "Rumble", \
      "1:as it is|1.5:150%|0:off|0.25:25%|0.5:50%|0.75:75%") \
    X(HEADRUMBLE, "headrumble", VRSET_BOTH, 0, 1, 0, VRP_FEEL, "Headset rumble", \
      "0:off|0.4:light|0.7:medium|1:strong") \
    X(TRIGGERS, "triggers", VRSET_BOTH, 0, 4, 0, VRP_FEEL, "Triggers", \
      "0:off|1:light|2:gun|3:bow|4:rumble only") \
    X(FORCE, "force", VRSET_BOTH, 0.1, 1, 0.6, VRP_FEEL, "Trigger force", \
      "0.6:medium|1:strong|0.3:light") \
    X(RUMBLESTOP, "rumblestop", VRSET_BOTH, 0, 60, 0, VRP_FEEL, "Stuck rumble", \
      "0:as it is|3:ends after 3 s|10:ends after 10 s") \
    X(SHADOWS, "shadows", VRSET_BOTH, 0, 5, 0, VRP_GRAPHICS, "Shadows", \
      "0:as they are|1:off|2:low|3:medium|4:high|5:highest") \
    X(SHADOWFAR, "shadowfar", VRSET_BOTH, 0.25, 4, 1, VRP_GRAPHICS, "Shadow distance", \
      "1:as it is|1.5:+50%|2:twice|0.5:half|0.75:75%") \
    X(OCCLUSION, "occlusion", VRSET_BOTH, 0, 3, 0, VRP_GRAPHICS, "Ambient shadows", \
      "0:as they are|1:off|2:light|3:full") \
    X(REFLECTIONS, "reflections", VRSET_BOTH, 0, 4, 0, VRP_GRAPHICS, "Reflections", \
      "0:as they are|1:off|2:low|3:medium|4:high") \
    X(LUMEN, "lumen", VRSET_PC, 0, 2, 0, VRP_APP, "*Lumen light", \
      "0:as it is|1:off|2:off, simple shadows") \
    X(DETAIL, "detail", VRSET_BOTH, 0.25, 4, 1, VRP_GRAPHICS, "Far detail", \
      "1:as it is|1.5:+50%|2:twice|0.6:60%|0.8:80%") \
    X(FILTERING, "filtering", VRSET_PS4, 0, 4, 0, VRP_GRAPHICS, "*Texture filter", \
      "0:as it is|1:4x|2:8x|3:16x|4:16x sharper") \
    X(DRAWN, "drawn", VRSET_PS4, 0, 2, 0, VRP_GRAPHICS, "*Picture size", \
      "0:as it is|1:100%|1.2:120%|1.4:140%|1.7:170%|0.7:70%|0.85:85%") \
    X(BLOOM, "bloom", VRSET_BOTH, 0, 3, 0, VRP_GRAPHICS, "Glow", \
      "0:as it is|1:off|2:light|3:full") \
    X(FOG, "fog", VRSET_BOTH, 0, 2, 0, VRP_GRAPHICS, "Fog, light rays", \
      "0:as they are|1:off|2:light") \
    X(LENS, "lens", VRSET_BOTH, 0, 1, 0, VRP_GRAPHICS, "Lens effects", \
      "0:as they are|1:off") \
    X(CLEANUP, "cleanup", VRSET_BOTH, 0, 10, 0, VRP_GRAPHICS, "Clean-up pauses", \
      "0:as they are|2:every 2 minutes|5:every 5 minutes|10:every 10 minutes") \
    X(RATE, "rate", VRSET_PS4, 0, 120, 0, VRP_MORE, "*Game frames", \
      "0:as they are|90:90 a second|120:120 a second") \
    X(CLOCKS, "clocks", VRSET_PS4, 0, 1, 1, VRP_MORE, "Console speed", \
      "1:higher|0:as it is") \
    X(LATER, "later", VRSET_PS4, 0, 1, 0, VRP_MORE, "Less delay", \
      "0:off|1:on") \
    X(FRAMES, "frames", VRSET_PC, 0, 4, 0, VRP_MORE, "*Frame generation", \
      "0:off|1:auto|2:2x|3:3x|4:4x") \
    X(DOUBLE, "double", VRSET_PS4, 0, 1, 0, VRP_MORE, "*Frame generation", \
      "0:off|1:2x") \
    X(EYES, "eyes", VRSET_PC, 0, 1, 0, VRP_APP, "*Eyes drawn", \
      "0:both together|1:in turns, filled in") \
    X(QUADS, "quads", VRSET_PC, 0, 2, 0, VRP_MORE, "*Quad views", \
      "0:off|1:where you look|2:the middle") \
    X(QUADDETAIL, "quaddetail", VRSET_PC, 0, 2, 0, VRP_MORE, "*Quad detail", \
      "0:balanced|1:faster|2:sharper") \
    X(UPSCALER, "upscaler", VRSET_PC, 0, 5, 0, VRP_MORE, "AI upscaler", \
      "0:best there is|5:QSSR|1:FSR 4|2:FSR 3|3:DLSS|4:light, no AI") \
    X(UPWHERE, "upwhere", VRSET_PC, 0, 2, 0, VRP_MORE, "AI area", \
      "0:where you look|1:the middle|2:whole picture") \
    X(UPPART, "uppart", VRSET_PC, 0, 2, 0, VRP_MORE, "AI area size", \
      "0:balanced|1:smaller|2:bigger") \
    X(QSSR, "qssr", VRSET_PC, 0, 4, 0, VRP_MORE, "*QSSR, any game", \
      "0:off|1:quality|2:balanced|3:fast|4:smooth edges only") \
    X(UPWORK, "upwork", VRSET_PC, 0, 2, 0, VRP_MORE, "*QSSR work", \
      "0:all of it|1:less, faster|2:least, fastest") \
    X(MADEWAY, "madeway", VRSET_BOTH, 0, 1, 0, VRP_MORE, "Made pictures", \
      "0:between two|1:ahead, no delay") \
    X(TURBO, "turbo", VRSET_PC, 0, 1, 0, VRP_MORE, "*Turbo", \
      "0:off|1:on") \
    X(PERF, "perf", VRSET_BOTH, 0, 3, 0, VRP_MORE, "Performance view", \
      "0:off|1:frames a second|2:everything|3:controller turned over") \
    X(COMPARE, "compare", VRSET_BOTH, 0, 1, 0, VRP_PICTURE, "Compare", \
      "0:off|1:right half") \
    X(MENU, "menu", VRSET_BOTH, 0, 1, 1, VRP_APP, "Headset menu", \
      "1:on|0:off") \
    X(FIRSTPERSON, "firstperson", VRSET_PC, 0, 1, 1, VRP_APP, "*First person", \
      "1:on|0:off, third person") \
    X(HORIZON, "horizon", VRSET_DRIVE, 0, 2, 0, VRP_DRIVE, "Lock to horizon", \
      "0:off|1:in the cockpit|2:in every view") \
    X(SHAKE, "shake", VRSET_DRIVE, 0, 1, 0, VRP_DRIVE, "Camera shake", \
      "0:off|0.3:30%|0.6:60%|1:as in the game") \
    X(STEADY, "steady", VRSET_DRIVE, 0, 2, 0, VRP_DRIVE, "Steady head", \
      "0:off|1:light|2:strong") \
    X(SEATAHEAD, "seatahead", VRSET_DRIVE, -60, 60, 0, VRP_DRIVE, "Seat forward", \
      "0:as it is|5:+5 cm|10:+10 cm|15:+15 cm|20:+20 cm|30:+30 cm|-20:-20 cm|-15:-15 cm|-10:-10 cm|-5:-5 cm") \
    X(SEATSIDE, "seatside", VRSET_DRIVE, -40, 40, 0, VRP_DRIVE, "Seat sideways", \
      "0:as it is|3:3 cm right|6:6 cm right|10:10 cm right|-10:10 cm left|-6:6 cm left|-3:3 cm left") \
    X(HUD, "hud", VRSET_DRIVE, 0, 2, 0, VRP_DRIVE, "HUD", \
      "0:floating|1:in the picture|2:off") \
    X(HUDFAR, "hudfar", VRSET_DRIVE, 0.5, 10, 1.4, VRP_DRIVE, "HUD distance", \
      "1.4:1.4 m|2:2 m|3:3 m|5:5 m|0.8:0.8 m|1.1:1.1 m") \
    X(HUDSIZE, "hudsize", VRSET_DRIVE, 0.3, 2.5, 1, VRP_DRIVE, "HUD size", \
      "1:normal|1.2:bigger|1.45:biggest|0.65:smallest|0.8:smaller") \
    X(EYEWAY, "eyeway", VRSET_DRIVE, 0, 2, 0, VRP_DRIVE, "Second eye", \
      "0:from this frame|1:both from the middle|2:from the last frame") \
    X(CARTRIGGERS, "cartriggers", VRSET_DRIVE, 0, 1, 1, VRP_DRIVE, "Car in triggers", \
      "1:on|0.5:light|0:off") \
    X(SENSEWHEEL, "sensewheel", VRSET_DRIVE, 0, 1, 0, VRP_DRIVE, "Sense steering", \
      "0:left stick|1:like a wheel") \
    X(WHEELTURN, "wheelturn", VRSET_DRIVE, 30, 450, 90, VRP_DRIVE, "Full lock at", \
      "90:90°|120:120°|150:150°|45:45°|60:60°") \
    X(WHEELFORCE, "wheelforce", VRSET_DRIVE, 0, 2, 0, VRP_DRIVE, "Wheel forces", \
      "0:the game's own|1:improved|2:off") \
    X(WHEELPOWER, "wheelpower", VRSET_DRIVE, 0, 2, 1, VRP_DRIVE, "Wheel strength", \
      "1:normal|1.3:stronger|1.6:strongest|0.4:lightest|0.7:lighter") \
    X(WHEELWAY, "wheelway", VRSET_DRIVE, 0, 1, 0, VRP_DRIVE, "Force route", \
      "0:automatic|1:over USB") \
    X(NORESET, "noreset", VRSET_DRIVE, 0, 1, 0, VRP_DRIVE, "*Reset timer", \
      "0:as in the game|1:off") \
    X(EXPOSURE, "exposure", VRSET_DRIVE, -3, 9, 0, VRP_GRAPHICS, "Exposure", \
      "0:for the headset|-0.7:darker|0.7:brighter|9:as in the game") \
    X(GLOW, "glow", VRSET_DRIVE, 0, 1, 1, VRP_GRAPHICS, "Glow of lights", \
      "1:as in the game|0.5:half|0:off") \
    X(SURFACES, "surfaces", VRSET_DRIVE, 0, 16, 8, VRP_GRAPHICS, "*Road sharpness", \
      "8:8x|16:16x|0:as in the game|4:4x") \
    X(FARAWAY, "faraway", VRSET_DRIVE, 0, 4, 1, VRP_GRAPHICS, "Things far off", \
      "1:as on a TV|1.5:+50%|2:twice|0:sooner gone") \
    X(DRIVERATE, "driverate", VRSET_DRIVE, 30, 60, 60, VRP_GRAPHICS, "*Frame rate", \
      "60:60 a second|30:30 a second") \
    X(KEEPRATE, "keeprate", VRSET_DRIVE, 0, 1, 1, VRP_GRAPHICS, "Keep the speed", \
      "1:automatic|0:off") \
    X(PROMODE, "promode", VRSET_DRIVE, 0, 2, 0, VRP_APP, "*Console", \
      "0:PS4|1:PS4 Pro|2:Pro, 1440p")

enum {
#define VRSET_ID(id, key, sides, lo, hi, def, page, name, choices) VRSET_##id,
    VRSET_TABLE(VRSET_ID)
#undef VRSET_ID
        VRSET_N
};

typedef struct {
    const char *key;
    int sides;
    float lo, hi, def;
    const char *choices;
    int page;         /* VRP_* */
    const char *name; /* on the menu; * first: from the next start */
} vrset_def;

static const vrset_def vrset_defs[VRSET_N] = {
#define VRSET_ROW(id, key, sides, lo, hi, def, page, name, choices) \
    {key, sides, (float)(lo), (float)(hi), (float)(def), choices, page, name},
    VRSET_TABLE(VRSET_ROW)
#undef VRSET_ROW
};

/* A game of these sides has this setting. DRIVECLUB is a flat game with a fixed step for each frame: what asks a PS VR
 * game for more frames, or moves its events, has nothing to work on there. */
static inline int vrset_has(int side, int id)
{
    return (vrset_defs[id].sides & side) && !((side & VRSET_DRIVE) && (id == VRSET_RATE || id == VRSET_LATER));
}

static inline void vrset_defaults(float v[VRSET_N])
{
    for (int i = 0; i < VRSET_N; i++)
        v[i] = vrset_defs[i].def;
}

/* A plain decimal number at s (sign, digits, a point): where it ends, or 0 when there is none. */
static inline const char *vrset_number(const char *s, const char *end, float *out)
{
    float sign = 1, v = 0, place = 1;
    int digits = 0;
    if (s < end && (*s == '-' || *s == '+'))
        sign = *s++ == '-' ? -1.0f : 1.0f;
    for (; s < end && *s >= '0' && *s <= '9'; s++, digits++)
        v = v * 10 + (float)(*s - '0');
    if (s < end && *s == '.')
        for (s++; s < end && *s >= '0' && *s <= '9'; s++, digits++)
            v += (float)(*s - '0') * (place *= 0.1f);
    if (!digits || v > 1e6f)
        return 0;
    *out = sign * v;
    return s;
}

static inline int vrset_find(const char *key, size_t n)
{
    for (int i = 0; i < VRSET_N; i++) {
        const char *k = vrset_defs[i].key;
        size_t j = 0;
        while (j < n && k[j] && k[j] == key[j])
            j++;
        if (j == n && !k[j])
            return i;
    }
    return -1;
}

static inline float vrset_clamp(int id, float v)
{
    const vrset_def *d = &vrset_defs[id];
    return v < d->lo ? d->lo : v > d->hi ? d->hi : v;
}

static inline int vrset_space(char c) { return c == ' ' || c == '\t' || c == '\r'; }

/* vr.ini's text onto v (the keys it has; the rest of v stays). `side` (VRSET_PS4 or VRSET_PC): keys the other track
 * has only are skipped. Back: how many settings it held. A line that isn't `key = number` is skipped. */
static inline int vrset_parse(const char *text, size_t n, int side, float v[VRSET_N])
{
    int got = 0;
    const char *p = text, *end = text + n;
    if (n >= 3 && (unsigned char)p[0] == 0xef && (unsigned char)p[1] == 0xbb && (unsigned char)p[2] == 0xbf)
        p += 3; /* a byte order mark */
    while (p < end) {
        const char *eol = p;
        while (eol < end && *eol != '\n' && *eol)
            eol++;
        const char *k = p;
        while (k < eol && vrset_space(*k))
            k++;
        const char *eq = k;
        while (eq < eol && *eq != '=')
            eq++;
        if (eq < eol && *k != '#' && *k != ';') {
            const char *ke = eq, *num = eq + 1;
            while (ke > k && vrset_space(ke[-1]))
                ke--;
            while (num < eol && vrset_space(*num))
                num++;
            float x;
            const char *after = vrset_number(num, eol, &x);
            while (after && after < eol && vrset_space(*after))
                after++;
            const int id = vrset_find(k, (size_t)(ke - k));
            if (id >= 0 && after == eol && (vrset_defs[id].sides & side)) {
                v[id] = vrset_clamp(id, x);
                got++;
            }
        }
        if (eol < end && !*eol)
            break;
        p = eol + 1;
    }
    return got;
}

/* -- presets: several settings at once ---------------------------------------------------------------------------
 * One list for the page Comfort, one for Graphics. The first of each is every one of its settings at its default. */
enum { VRSET_PRESET_N = 4, VRSET_PRESET_MAX = 8 };
typedef struct {
    int page, sets, ids[VRSET_PRESET_MAX];
    struct {
        const char *name;
        float v[VRSET_PRESET_MAX];
    } of[VRSET_PRESET_N];
} vrset_preset_list;
/* C(name, turn, turnstep, turnspeed, turnback, blinders)
 * G(name, shadows, shadowfar, occlusion, reflections, detail, bloom, fog, lens) */
#define VRSET_COMFORT_PRESETS(C) \
    C("as it is", 0, 30, 90, 0, 0) \
    C("gentle", 1, 30, 90, 1, 0.6) \
    C("balanced", 1, 45, 90, 1, 0.35) \
    C("free", 2, 30, 120, 1, 0)
#define VRSET_GRAPHICS_PRESETS(G) \
    G("as it is", 0, 1, 0, 0, 1, 0, 0, 0) \
    G("faster", 2, 0.75, 1, 1, 0.8, 2, 2, 1) \
    G("fastest", 1, 0.5, 1, 1, 0.6, 1, 1, 1) \
    G("nicer", 5, 1.5, 3, 4, 1.5, 0, 0, 0)
static const vrset_preset_list vrset_presets[] = {
    {VRP_COMFORT, 5, {VRSET_TURN, VRSET_TURNSTEP, VRSET_TURNSPEED, VRSET_TURNBACK, VRSET_BLINDERS}, {
#define VRSET_PRESET_ROW(name, a, b, c, d, e) {name, {(float)(a), (float)(b), (float)(c), (float)(d), (float)(e)}},
        VRSET_COMFORT_PRESETS(VRSET_PRESET_ROW)
#undef VRSET_PRESET_ROW
    }},
    {VRP_GRAPHICS, 8, {VRSET_SHADOWS, VRSET_SHADOWFAR, VRSET_OCCLUSION, VRSET_REFLECTIONS, VRSET_DETAIL, VRSET_BLOOM, VRSET_FOG, VRSET_LENS}, {
#define VRSET_PRESET_ROW(name, a, b, c, d, e, f, g, h) \
        {name, {(float)(a), (float)(b), (float)(c), (float)(d), (float)(e), (float)(f), (float)(g), (float)(h)}},
        VRSET_GRAPHICS_PRESETS(VRSET_PRESET_ROW)
#undef VRSET_PRESET_ROW
    }},
};

/* a page's presets, or 0 */
static inline const vrset_preset_list *vrset_presets_of(int page)
{
    for (unsigned i = 0; i < sizeof vrset_presets / sizeof vrset_presets[0]; i++)
        if (vrset_presets[i].page == page)
            return &vrset_presets[i];
    return 0;
}

/* the preset these settings are, or -1: the player's own mix */
static inline int vrset_preset(const vrset_preset_list *l, const float v[VRSET_N])
{
    for (int p = 0; p < VRSET_PRESET_N; p++) {
        int same = 1;
        for (int i = 0; i < l->sets; i++)
            same &= v[l->ids[i]] == l->of[p].v[i];
        if (same)
            return p;
    }
    return -1;
}

static inline void vrset_preset_set(const vrset_preset_list *l, float v[VRSET_N], int p)
{
    for (int i = 0; i < l->sets; i++)
        v[l->ids[i]] = l->of[p].v[i];
}

/* One number for the settings that differ from the defaults (0 = none do), to tell a changed file from the one
 * that was tried. Thousandths, so the app's "0.25" and a menu's 0.25f agree. */
static inline uint32_t vrset_hash(const float v[VRSET_N])
{
    uint32_t h = 2166136261u;
    int any = 0;
    for (int i = 0; i < VRSET_N; i++) {
        if (v[i] == vrset_defs[i].def)
            continue;
        any = 1;
        const int32_t t = (int32_t)(v[i] * 1000.0f + (v[i] < 0 ? -0.5f : 0.5f));
        h = (h ^ (uint32_t)(i + 1)) * 16777619u;
        h = (h ^ (uint32_t)t) * 16777619u;
    }
    return any ? (h ? h : 1u) : 0u;
}

/* -- the bad-launch guard ------------------------------------------------------------------------------------
 * vr-trial.txt: the hash of the settings on trial as 8 hex digits, a space and one letter:
 *   t  tried: on, and not yet seen to work
 *   o  ok: the game ran VRSET_PROVEN frames with them
 *   b  bad: the game died before that; off until the player changes a setting (which changes the hash)
 * A run that finds its own hash at `t` is the start after the one that died. The player closing the game within
 * those few seconds looks the same, which costs them one press on the game's page. */
#define VRSET_PROVEN 300 /* frames, as the render-size learner counts them */

static inline size_t vrset_trial_text(char out[16], uint32_t hash, char state)
{
    for (int i = 0; i < 8; i++)
        out[i] = "0123456789abcdef"[(hash >> (28 - 4 * i)) & 15];
    out[8] = ' ', out[9] = state, out[10] = '\n', out[11] = 0;
    return 11;
}

/* What the file says about these settings: 't', 'o', 'b', or 0 when it is about others (or no such file). */
static inline char vrset_trial_state(const char *text, size_t n, uint32_t hash)
{
    if (n < 10 || text[8] != ' ')
        return 0;
    char want[16];
    vrset_trial_text(want, hash, 0);
    for (int i = 0; i < 8; i++)
        if (text[i] != want[i])
            return 0;
    return text[9] == 't' || text[9] == 'o' || text[9] == 'b' ? text[9] : 0;
}

/* At a start: 1 = use the settings, 0 = leave them all at their defaults. *write = the state to write now, or 0. */
static inline int vrset_trial_start(char state, uint32_t hash, char *write)
{
    *write = 0;
    if (!hash || state == 'o')
        return 1;
    if (state == 'b')
        return 0;
    *write = state == 't' ? 'b' : 't';
    return state != 't';
}

/* TGOVR's payload hands the PS4 agent its settings in this (agent symbol g_vrset), at the start and at each change
 * (serial counts them). Each value stands alone, so the agent reads them without a lock. */
typedef struct {
    uint32_t serial, n; /* n = VRSET_N of the payload that wrote it */
    float v[VRSET_N];
} vrset_live;

/* -- the colour controls as look.h wants them ---------------------------------------------------------------- */
typedef struct {
    float gain[3];   /* per channel, on display values */
    float contrast, inv_gamma, lift, black, saturation;
} vrset_look;

/* 1 when any colour control is set */
static inline int vrset_look_of(const float v[VRSET_N], vrset_look *k)
{
    /* brightness is in percent of light; display values are its 1/2.2 power: (1 + b)^(1/2.2) by its series, right
     * to 0.2% over -50..50, so no pow is needed here */
    const float b = v[VRSET_BRIGHTNESS] * 0.01f, a = 1.0f / 2.2f;
    const float gain = 1.0f + a * b * (1.0f + (a - 1.0f) * b * 0.5f * (1.0f + (a - 2.0f) * b / 3.0f *
                       (1.0f + (a - 3.0f) * b * 0.25f * (1.0f + (a - 4.0f) * b * 0.2f))));
    const float w = v[VRSET_WARMTH] * 0.01f;
    /* warm takes blue away, cool takes red, so nothing goes past white */
    k->gain[0] = gain * (w < 0 ? 1.0f + 0.22f * w : 1.0f);
    k->gain[1] = gain * (w < 0 ? 1.0f + 0.05f * w : 1.0f - 0.07f * w);
    k->gain[2] = gain * (w > 0 ? 1.0f - 0.30f * w : 1.0f);
    k->contrast = v[VRSET_CONTRAST] * 0.01f;
    k->inv_gamma = 1.0f / v[VRSET_GAMMA];
    k->lift = v[VRSET_DARKLIFT] * 0.01f;
    k->black = v[VRSET_BLACK] * 0.01f;
    k->saturation = 1.0f + v[VRSET_SATURATION] * 0.01f;
    return v[VRSET_BRIGHTNESS] != 0 || w != 0 || k->contrast != 0 || v[VRSET_GAMMA] != 1.0f || k->lift != 0 ||
           k->black != 0 || k->saturation != 1.0f;
}

#endif
