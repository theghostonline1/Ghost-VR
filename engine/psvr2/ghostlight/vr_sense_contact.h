#pragma once
#include <stdint.h>
#include <math.h>
#include <string.h>

/* Visual inputs only. Never combine touch bits with the button mask. */
typedef struct {
    uint32_t touches;
    uint8_t trigger;    /* travel, 0..255 */
    uint8_t analog;     /* this controller has reported analog movement */
    uint8_t suppressed; /* unavailable or captured by system UI */
    uint16_t idle_ms;   /* stationary in tracker space, independent of head movement */
} vr_sense_contact;

/* Same per-controller report as PS5XR. Either trigger byte can carry the
 * travel on a single Sense handle. Remember capability independently of
 * the animation, even while the model is hidden or the trigger returns to 0. */
static inline vr_sense_contact vr_sense_decode(const uint8_t state[0x68], int read_ok, uint32_t buttons,
                                               uint8_t *analog_seen)
{
    vr_sense_contact out = {0, 0, 0, 0, 0};
    if (!read_ok || !(state[0x40] & 1u) || (buttons & 0x80000000u)) {
        if (read_ok && !(state[0x40] & 1u)) *analog_seen = 0;
        out.suppressed = 1;
        return out;
    }
    memcpy(&out.touches, state + 0x0c, sizeof out.touches);
    out.trigger = state[8] > state[9] ? state[8] : state[9];
    if (out.trigger > 10) *analog_seen = 1; /* ignore idle noise when detecting capability */
    out.analog = *analog_seen;
    return out;
}

typedef struct {
    float position[3], rotation[4];
    uint64_t active_us;
} vr_sense_activity;

/* Compare to the last meaningful movement, not the preceding frame. This
 * rejects resting jitter without hiding a controller during a slow reach. */
static inline uint16_t vr_sense_idle(vr_sense_activity *activity, const float p[3], const float q[4],
                                      int using_controls, uint64_t now)
{
    float distance2=0, dot=0, norm=0, prior=0;
    for (int i=0;i<3;i++) {
        const float delta=p[i]-activity->position[i];
        distance2+=delta*delta;
    }
    for (int i=0;i<4;i++) {
        dot+=q[i]*activity->rotation[i];
        norm+=q[i]*q[i];
        prior+=activity->rotation[i]*activity->rotation[i];
    }
    // A six-millimetre move or 1.5 degrees. q and -q represent the same pose.
    if (!activity->active_us || now<activity->active_us || using_controls ||
        distance2>.006f*.006f || dot*dot < .99982866f*norm*prior) {
        memcpy(activity->position,p,sizeof activity->position);
        memcpy(activity->rotation,q,sizeof activity->rotation);
        activity->active_us=now;
    }
    const uint64_t ms=(now-activity->active_us)/1000;
    return (uint16_t)(ms>65535 ? 65535 : ms);
}

static inline float vr_sense_fade(uint16_t ms)
{
    return ms<=2000 ? 1.f : ms>=2200 ? 0.f : (2200-ms)/200.f;
}
