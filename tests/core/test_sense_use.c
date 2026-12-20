/* Who gets the headset's cameras (core/sense_use.h): the Sense controllers or bare hands. The library below firmware 12.00
 * is rebuilt here from what its code does (libSceVrTracker2 11.00, the function VrHand asks and the one that keeps its
 * times), with made-up players. /gvr 676: a game with both, its controllers never seen. */
#include <stdio.h>
#include <string.h>

#include "sense_use.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

/* libSceVrTracker2 11.00: for each controller the seconds since a button or sensor was touched, since it was held, and how
 * long it has stood still or far away (only while it is followed). Without two registered ones every time is 0. */
static struct {
    int registered, followed[2];
    float untouched[2], not_held[2], still[2];
} lib;
static void lib_picture(float dt, const int touched[2], const int held[2], const int moving[2])
{
    if (!lib.registered) {
        memset(&lib, 0, sizeof lib);
        return;
    }
    for (int i = 0; i < 2; i++) {
        lib.untouched[i] = touched[i] ? 0 : lib.untouched[i] + dt;
        lib.not_held[i] = held[i] ? 0 : lib.not_held[i] + dt;
        lib.still[i] = lib.followed[i] && !moving[i] ? lib.still[i] + dt : 0;
    }
}
static int lib_in_use(uint32_t *state)
{
    uint32_t use = 0;
    for (int i = 0; i < 2; i++)
        use |= lib.followed[i] ? lib.still[i] <= 3.0f : !(lib.untouched[i] > 1.0f) || !(lib.not_held[i] > 0.5f);
    *state = use;
    return 0;
}

/* VrHand: takes the cameras while nothing is in use; the controllers are followed only while it doesn't have them */
static int hands_have_cameras;
static uint32_t ask(int old, int on)
{
    uint32_t use = 7;
    if (old)
        use = 0; /* 1.0.28 to 1.4.4 below 12.00 */
    else
        sense_use(on, lib_in_use, &use);
    hands_have_cameras = !use;
    for (int i = 0; i < 2; i++)
        lib.followed[i] = lib.registered && !hands_have_cameras;
    return use;
}
static int play(int old, int on, float seconds, int in_hands)
{
    const int t[2] = {in_hands, in_hands};
    int hands = 0, n = 0;
    for (float s = 0; s < seconds; s += 1 / 60.0f, n++) {
        lib_picture(1 / 60.0f, t, t, t);
        ask(old, on);
        hands += hands_have_cameras;
    }
    return hands * 100 / n;
}

int main(void)
{
    uint32_t st;
    /* a DualShock 4 game, no Sense controllers: the library says "in use" for good, Ghost VR doesn't */
    memset(&lib, 0, sizeof lib);
    lib_in_use(&st);
    CHECK(st == 1, "the library alone keeps hands off without a pair");
    CHECK(play(0, 0, 60, 0) == 100, "no controllers: hands all the time");

    /* 676: a pair in the player's hands. The old answer starved it; the new one gives it the cameras */
    memset(&lib, 0, sizeof lib), lib.registered = 1;
    CHECK(play(1, 1, 540, 1) == 100 && !lib.followed[0], "the old answer gives hands the cameras for 9 minutes (the report)");
    memset(&lib, 0, sizeof lib), lib.registered = 1;
    CHECK(play(0, 1, 540, 1) == 0 && lib.followed[0] && lib.followed[1], "the controllers are followed while they are held");
    /* put down for the DualShock 4: hands after 3 s, and the controllers again at the first touch */
    int first = play(0, 1, 2.5f, 0);
    CHECK(first == 0, "not at once: %d%%", first);
    play(0, 1, 2, 0);
    CHECK(play(0, 1, 10, 0) == 100, "put down: hands");
    CHECK(play(0, 1, 5, 1) == 0, "picked up: controllers");
    /* switched off while held: the library's times stop there, so ours has to be the answer */
    CHECK(play(0, 0, 5, 1) == 100, "switched off: hands");

    uint32_t none = 9;
    CHECK(sense_use(1, 0, &none) == 0 && none == 0, "a firmware without the function");
    CHECK(sense_use(0, 0, 0) == 0, "no place for the answer");
    printf(failures ? "sense use: %d failure(s)\n" : "sense use: ok\n", failures);
    return failures != 0;
}
