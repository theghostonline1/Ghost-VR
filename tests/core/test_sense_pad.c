/* The Sense pair as a gamepad (core/sense_pad.h): the D-pad on a menu button and the other stick, the menu buttons by
 * themselves, and which games it is for. */
#include "sense_pad.h"
#include <assert.h>
#include <stdio.h>

static spad s;
static float st[2][2];
static uint64_t t = 1000;
static uint32_t step(uint32_t held, float lx, float ly, float rx, float ry, unsigned ms)
{
    t += ms * 1000u;
    st[0][0] = lx, st[0][1] = ly, st[1][0] = rx, st[1][1] = ry;
    return spad_step(&s, held, st, t);
}

int main(void)
{
    /* everything else goes straight through */
    assert(step(0x4000 | 0x400 | 0x2, 0.5f, -1, 0.25f, 1, 10) == (0x4000 | 0x400 | 0x2) && st[0][1] == -1 && st[1][0] == 0.25f);
    /* a press of Create or Options comes as one, when it is let go, and lasts longer than a frame at 30 a second */
    for (int i = 0; i < 2; i++) {
        const uint32_t b = i ? SPAD_OPTIONS : SPAD_CREATE;
        assert(step(b, 0, 0, 0, 0, 10) == 0 && step(b, 0, 0, 0, 0, 100) == 0);
        assert(step(0, 0, 0, 0, 0, 10) == b && step(0, 0, 0, 0, 0, 40) == b && step(0, 0, 0, 0, 0, 40) == 0);
        /* held for longer: the game sees it held, the stick stays a stick */
        assert(step(b, 0, 0, 0, 0, 10) == 0 && step(b, 0, 0, 0, 0, 601) == b && step(b, 1, 0, 1, 0, 10) == b && st[0][0] == 1 && st[1][0] == 1);
        assert(step(0, 0, 0, 0, 0, 10) == 0);
    }
    /* Create and the right stick, all four ways and a corner; the left stick keeps walking */
    assert(step(SPAD_CREATE, 0, 1, 0, 0, 10) == 0 && st[0][1] == 1);
    assert(step(SPAD_CREATE, 0, 1, 0, 1, 10) == SPAD_UP && st[0][1] == 1 && st[1][1] == 0);
    assert(step(SPAD_CREATE, 0, 1, 0, 0.4f, 10) == SPAD_UP && step(SPAD_CREATE, 0, 1, 0, 0.3f, 10) == 0 && st[1][1] == 0);
    assert(step(SPAD_CREATE, 0, 1, 0, -0.6f, 10) == SPAD_DOWN && step(SPAD_CREATE, 0, 1, -0.6f, 0, 10) == SPAD_LEFT);
    assert(step(SPAD_CREATE | 0x8000, 0, 1, 0.7f, 0.7f, 900) == (SPAD_RIGHT | SPAD_UP | 0x8000)); /* long after: still the D-pad */
    assert(step(0, 0, 0, 0, 0, 10) == 0); /* it was used: no Create after it */
    /* Options and the left stick */
    assert(step(SPAD_OPTIONS, -1, 0, 0.5f, 0, 10) == SPAD_LEFT && st[0][0] == 0 && st[1][0] == 0.5f);
    assert(step(0, -1, 0, 0, 0, 10) == 0 && st[0][0] == -1);
    /* the menu took them in between: nothing comes later */
    assert(step(SPAD_CREATE, 0, 0, 0, 0, 10) == 0);
    spad_rest(&s);
    assert(step(0, 0, 0, 0, 0, 10) == 0);
    /* REFramework's games: the ones without motion controls, by the name it gives the runtime */
    assert(spad_flat_game("dmc5") && spad_flat_game("mhwilds") && spad_flat_game("onimusha_wots") && spad_flat_game("sf6"));
    assert(!spad_flat_game("re2") && !spad_flat_game("re8") && !spad_flat_game("re4") && !spad_flat_game("re9") && !spad_flat_game("dmc") &&
           !spad_flat_game("dmc5x") && !spad_flat_game("") && !spad_flat_game("unknown") && !spad_flat_game("Half-Life: Alyx"));
    puts("the Sense pair as a gamepad: ok");
    return 0;
}
