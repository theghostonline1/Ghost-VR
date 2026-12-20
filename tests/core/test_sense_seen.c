/* What libSceVrTracker2 says about a Sense controller (core/sense_seen.h). The rows are players' logs: a controller the
 * cameras haven't seen yet (/gvr 560 578 628 650, given to the game as a hand on the floor until 1.4.4), hands in use, and
 * a controller lying out of sight in 576, whose position stays to the millimetre while its turn drifts. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "sense_seen.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

int main(void)
{
    const float none_p[3] = {0, 0, 0}, none_q[4] = {0, 0, 0, 1};
    CHECK(sense_never_seen(none_p, none_q), "650 at 7595 s: 0, 0, 0 and no turn is no pose");
    const float p576[3] = {0.138f, 1.054f, -0.104f}, q576[4] = {-0.045f, -0.624f, 0.768f, -0.139f};
    CHECK(!sense_never_seen(p576, q576), "576: a controller put down has a place");
    const float turned[4] = {0.1f, 0, 0, 0.995f};
    CHECK(!sense_never_seen(none_p, turned), "a controller that passes the middle of the floor turned is a hand");
    const float near_floor[3] = {0.002f, 0, 0};
    CHECK(!sense_never_seen(near_floor, none_q), "so is one 2 mm beside it");

    /* 676: the same pose moved by the room's map. The headset's own answers show that the field is filled */
    const float p676[3] = {0.3016f, -4.6948f, 2.3087f}, q676[4] = {0.0f, 0.9936f, 0.0f, 0.1132f};
    CHECK(!sense_never_seen(p676, q676), "its numbers don't show it");
    CHECK(!sense_has_place(SENSE_Q_NONE, 1, p676, q676), "676: no place, by the quality");
    CHECK(sense_has_place(SENSE_Q_HELD, 1, p576, q576) && sense_has_place(SENSE_Q_SEEN, 0, none_p, none_q), "held and seen are places");
    CHECK(sense_has_place(0, 0, p576, q576), "a firmware without the field: hands stay hands");
    CHECK(!sense_has_place(0, 0, none_p, none_q), "and nowhere stays nowhere");
    CHECK(!sense_quality_says(0) && !sense_quality_says(-1) && !sense_quality_says(0x3f800000), "only the library's own values count");

    /* a firmware that never gives a quality: nothing is ever said to be lost */
    sense_sight s;
    uint64_t gone = 0;
    float off = -1;
    memset(&s, 0, sizeof s);
    for (int i = 0; i < 100; i++)
        CHECK(sense_sight_read(&s, 0, p576, 1000000 + i * 11000, &gone, &off) == 0 && !s.times, "no quality, no verdict");

    /* a punch: seen going out, lost for 0.9 s with the last position, seen again at the chin */
    memset(&s, 0, sizeof s);
    const float out[3] = {0.20f, 1.45f, -0.75f}, chin[3] = {0.12f, 1.50f, -0.15f};
    uint64_t t = 5000000;
    for (int i = 0; i < 20; i++, t += 11111)
        CHECK(sense_sight_read(&s, SENSE_Q_SEEN, out, t, &gone, &off) == 0, "seen");
    CHECK(sense_sight_read(&s, SENSE_Q_FOLLOWED, out, t, &gone, &off) == 0 && !s.times, "followed by its motion sensor is not lost");
    const uint64_t lost = t += 11111;
    CHECK(sense_sight_read(&s, SENSE_Q_HELD, out, t, &gone, &off) == 1 && s.times == 1, "held: lost");
    CHECK(s.at[2] == out[2], "held where it was");
    for (int i = 0; i < 80; i++)
        CHECK(sense_sight_read(&s, i % 3 ? SENSE_Q_HELD : SENSE_Q_NONE, out, t += 11111, &gone, &off) == 0 && s.times == 1, "still the same time");
    CHECK(sense_sight_read(&s, SENSE_Q_SEEN, chin, t += 11111, &gone, &off) == 2, "seen again");
    CHECK(gone == t - lost && s.total_us == gone && s.longest_us == gone, "for %.2f s", (double)gone / 1e6);
    CHECK(fabsf(off - 0.6073f) < 0.002f, "the hand stood %.3f m from where it was", (double)off);
    CHECK(sense_sight_read(&s, SENSE_Q_SEEN, chin, t += 11111, &gone, &off) == 0 && !s.since_us, "and goes on");
    /* seen again in the same place */
    sense_sight_read(&s, SENSE_Q_HELD, chin, t += 11111, &gone, &off);
    CHECK(sense_sight_read(&s, SENSE_Q_SEEN, chin, t += 11111, &gone, &off) == 2 && off < 0.001f && s.times == 2, "0 m away: %.4f", (double)off);
    /* lost at once, with the answer's position gone: it was lost where it was seen last */
    sense_sight_read(&s, SENSE_Q_NONE, none_p, t += 11111, &gone, &off);
    CHECK(s.at[1] == chin[1] && sense_sight_read(&s, SENSE_Q_SEEN, chin, t += 11111, &gone, &off) == 2 && off < 0.001f, "from where it was seen last");
    printf(failures ? "sense seen: %d failure(s)\n" : "sense seen: ok\n", failures);
    return failures != 0;
}
