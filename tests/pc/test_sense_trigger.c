/* PS5XR's Sense trigger value and click (psvr2.c sense_trigger, extracted by tests/run.sh): the pad's trigger bit
 * sets on a light pull and was read as a full press (Beat Saber 403: songs picked before the trigger is pulled). */
#include <stdint.h>
#include <stdio.h>

#include "sense_trigger.inc"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

int main(void)
{
    uint8_t seen = 0, click = 0;
    /* a light pull: the bit sets at 0.12 */
    float v = sense_trigger(0.12f, 1, &seen, &click);
    CHECK(v < 0.2f && !click, "light pull with the bit set: value %.2f click %d (want the analog value, no click)", v, click);
    v = sense_trigger(0.50f, 1, &seen, &click);
    CHECK(!click, "half pull: no click yet (%.2f)", v);
    v = sense_trigger(0.60f, 1, &seen, &click);
    CHECK(click && v > 0.59f, "past 0.55: click");
    v = sense_trigger(0.45f, 1, &seen, &click);
    CHECK(click, "back to 0.45: still clicked (lets go at 0.40)");
    v = sense_trigger(0.30f, 1, &seen, &click);
    CHECK(!click && v < 0.31f, "0.30: let go");
    /* a trigger whose analog channel never moves: the bit is the press */
    uint8_t seen2 = 0, click2 = 0;
    v = sense_trigger(0.0f, 1, &seen2, &click2);
    CHECK(v == 1.0f && click2, "no analog, bit set: full press (%.2f, click %d)", v, click2);
    v = sense_trigger(0.0f, 0, &seen2, &click2);
    CHECK(v == 0.0f && !click2, "no analog, bit clear: released");
    printf(failures ? "sense trigger: %d failure(s)\n" : "sense trigger: ok (a light pull is a light pull)\n", failures);
    return failures != 0;
}
