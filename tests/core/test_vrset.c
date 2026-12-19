/* core/vrset.h (the per-game VR settings: table, file, bad-launch guard) and core/look.h (the colour maths).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "look.h"
#include "vrset.h"

static int failures, checks;
#define CHECK(c, ...)                                                                                                  \
    do {                                                                                                               \
        checks++;                                                                                                      \
        if (!(c)) {                                                                                                    \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                                \
            printf(__VA_ARGS__);                                                                                       \
            printf("\n");                                                                                              \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

static int parse(const char *t, int side, float v[VRSET_N])
{
    vrset_defaults(v);
    return vrset_parse(t, strlen(t), side, v);
}

static float tone(float v, const vrset_look *k, int ch)
{
    return look_tone(v, k->gain[ch], k->contrast, k->inv_gamma, k->lift, k->black);
}

static double lin(double c) { return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4); }

int main(void)
{
    float v[VRSET_N], d[VRSET_N];
    vrset_defaults(d);
    /* the table: the first choice is the default, every choice parses, is in range and has words */
    for (int i = 0; i < VRSET_N; i++) {
        const vrset_def *s = &vrset_defs[i];
        CHECK(vrset_find(s->key, strlen(s->key)) == i, "%s found as %d", s->key, vrset_find(s->key, strlen(s->key)));
        const char *c = s->choices, *end = c + strlen(c);
        int n = 0;
        while (c < end) {
            float x = -1e9f;
            const char *after = vrset_number(c, end, &x);
            CHECK(after && *after == ':' && after[1] && after[1] != '|', "%s choice %d", s->key, n);
            CHECK(vrset_clamp(i, x) == x, "%s choice %g out of range", s->key, (double)x);
            if (!n)
                CHECK(x == s->def, "%s: first choice %g, default %g", s->key, (double)x, (double)s->def);
            n++;
            while (c < end && *c != '|')
                c++;
            c++;
        }
        CHECK(n >= 2, "%s: %d choices", s->key, n);
    }
    /* the file */
    CHECK(parse("", VRSET_PC, v) == 0 && !memcmp(v, d, sizeof v), "empty file");
    CHECK(parse("sharpen = 0.5\nsmooth=2\n", VRSET_PC, v) == 2 && v[VRSET_SHARPEN] == 0.5f && v[VRSET_SMOOTH] == 2, "two keys");
    CHECK(parse("\xef\xbb\xbf  sharpen\t=  0.75 \r\n# gamma = 2\n; black = 3\nnonsense\n=4\nwarmth = -50", VRSET_PC, v) == 2 &&
              v[VRSET_SHARPEN] == 0.75f && v[VRSET_WARMTH] == -50 && v[VRSET_GAMMA] == 1 && v[VRSET_BLACK] == 0,
          "bom, spaces, comments, CRLF, no last newline");
    CHECK(parse("sharpen = 9\nbrightness = -900\nsharpened = 1\nsharp = 1\n", VRSET_PC, v) == 2 && v[VRSET_SHARPEN] == 1 &&
              v[VRSET_BRIGHTNESS] == -50, "clamped, other keys skipped");
    CHECK(parse("sharpen = on\ngamma = 1.1x\nsmooth = \n", VRSET_PC, v) == 0 && !memcmp(v, d, sizeof v), "not numbers");
    CHECK(parse("dither = 1\ntenbit = 1\nblack = 2\n", VRSET_PS4, v) == 1 && v[VRSET_DITHER] == 0 && v[VRSET_BLACK] == 2,
          "a PC key on the PS4 side");
    const char cut[] = "sharpen = 1\0smooth = 1\n"; /* a file cut by a zero: nothing after it */
    vrset_defaults(v);
    CHECK(vrset_parse(cut, sizeof cut - 1, VRSET_PC, v) == 1 && v[VRSET_SMOOTH] == 0, "zero byte");
    /* the hash: 0 for the defaults, the same for the same settings, another for others */
    CHECK(vrset_hash(d) == 0, "defaults hash");
    parse("sharpen = 0.25\ngamma = 1.1\n", VRSET_PC, v);
    const uint32_t h = vrset_hash(v);
    v[VRSET_SHARPEN] = 0.25f, v[VRSET_GAMMA] = 1.1f;
    CHECK(h && vrset_hash(v) == h, "menu's numbers against the file's");
    v[VRSET_SHARPEN] = 0.5f;
    CHECK(vrset_hash(v) != h, "another setting");
    parse("gamma = 1.1\nsharpen = 0.25\ngamma = 1\n", VRSET_PC, v);
    CHECK(vrset_hash(v) != h, "gamma back at its default");
    /* the guard, over four launches: dies, off, changed, proven */
    char file[16] = "", w;
    size_t n = 0;
    CHECK(vrset_trial_start(vrset_trial_state(file, n, h), h, &w) == 1 && w == 't', "first launch");
    n = vrset_trial_text(file, h, w);
    CHECK(vrset_trial_start(vrset_trial_state(file, n, h), h, &w) == 0 && w == 'b', "after it died");
    n = vrset_trial_text(file, h, w);
    CHECK(vrset_trial_start(vrset_trial_state(file, n, h), h, &w) == 0 && !w, "stays off");
    CHECK(vrset_trial_start(vrset_trial_state(file, n, h + 1), h + 1, &w) == 1 && w == 't', "another setting gets its try");
    n = vrset_trial_text(file, h + 1, 'o');
    CHECK(vrset_trial_start(vrset_trial_state(file, n, h + 1), h + 1, &w) == 1 && !w, "proven");
    CHECK(vrset_trial_start(0, 0, &w) == 1 && !w, "defaults need no trial");
    CHECK(vrset_trial_state("zz", 2, h) == 0 && vrset_trial_state("0123456789ab", 12, h) == 0, "a broken file");
    /* the colour maths */
    vrset_look k;
    CHECK(vrset_look_of(d, &k) == 0, "defaults set no colour");
    for (int i = 0; i <= 255; i++) {
        const float x = (float)i / 255.0f;
        CHECK(fabsf(tone(x, &k, 0) - x) < 1e-6f, "identity at %d: %g", i, (double)tone(x, &k, 0));
    }
    /* every choice of every colour control: in range, never falling as the input rises, black and white where they were */
    for (int id = VRSET_BRIGHTNESS; id <= VRSET_BLACK; id++) {
        const char *c = vrset_defs[id].choices, *end = c + strlen(c);
        while (c < end) {
            vrset_defaults(v);
            vrset_number(c, end, &v[id]);
            const int on = vrset_look_of(v, &k);
            CHECK(on == (v[id] != vrset_defs[id].def), "%s %g on=%d", vrset_defs[id].key, (double)v[id], on);
            for (int ch = 0; ch < 3; ch++) {
                float before = -1;
                for (int i = 0; i <= 1023; i++) {
                    const float y = tone((float)i / 1023.0f, &k, ch);
                    CHECK(y >= 0 && y <= 1 && y >= before, "%s %g falls at %d", vrset_defs[id].key, (double)v[id], i);
                    before = y;
                }
                CHECK(id == VRSET_BLACK || tone(0, &k, ch) == 0, "%s lifts black", vrset_defs[id].key);
                if (id != VRSET_BRIGHTNESS && id != VRSET_WARMTH)
                    CHECK(fabsf(before - 1) < 1e-6f, "%s moves white to %g", vrset_defs[id].key, (double)before);
            }
            while (c < end && *c != '|')
                c++;
            c++;
        }
    }
    /* brightness is light: +20% is 1.2 times the light of a mid grey */
    for (int b = -50; b <= 50; b += 10) {
        vrset_defaults(v);
        v[VRSET_BRIGHTNESS] = (float)b;
        vrset_look_of(v, &k);
        CHECK(fabs((double)k.gain[1] - pow(1 + b / 100.0, 1 / 2.2)) < 0.002, "brightness %d: gain %g", b, (double)k.gain[1]);
        const double light = lin((double)tone(0.5f, &k, 1)) / lin(0.5);
        CHECK(fabs(light - (1 + b / 100.0)) < 0.03, "brightness %d: %.3f times the light", b, light);
    }
    CHECK(look_sat(0.8f, 0.5f, 0) == 0.5f && look_sat(0.8f, 0.5f, 1) == 0.8f, "saturation");
    /* the knee: unchanged under it, rising, below 1 */
    CHECK(look_knee(0.5f, 0.8f) == 0.5f && look_knee(3, 1) == 3, "knee off");
    float before = 0;
    for (int i = 0; i < 2000; i++) {
        const float y = look_knee((float)i * 0.01f, 0.8f);
        CHECK(y >= before && y < 1, "knee at %g: %g", i * 0.01, (double)y);
        before = y;
    }
    CHECK(fabsf((look_knee(0.801f, 0.8f) - 0.8f) / 0.001f - 1) < 0.02f, "knee's slope");
    double sum = 0, most = 0;
    for (int y = 0; y < 256; y++)
        for (int x = 0; x < 256; x++) {
            const double q = (double)look_noise((float)x, (float)y);
            sum += q, most = fmax(most, fabs(q));
        }
    CHECK(fabs(sum / 65536) < 0.01 && most <= 0.5, "dither: mean %g most %g", sum / 65536, most);
    printf("vrset: %s (%d settings, %d checks)\n", failures ? "FAILED" : "ok", VRSET_N, checks);
    return failures != 0;
}
