/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * sense_seen.h: what libSceVrTracker2 says about a Sense controller, read from the library itself (its GetResult) and
 * from how Horizon Call of the Mountain reads it. GetResult's word +4 only says that the controller is connected. Where it
 * stands is in +0x1c, the position's quality (+0x20 is the turn's):
 *
 *   9  the headset's cameras see it
 *   6  out of sight, followed by its own motion sensor
 *   3  out of sight for longer than 0.3 s: the position is the last one, only the turn goes on
 *   0  no position at all
 *
 * A controller the cameras haven't seen since the tracker started comes with the position 0, 0, 0 and no turn, or with
 * that pose moved by the room's map (676: both hands in one place, 4.7 m down). Ghost VR took the word at +4 for "tracked"
 * and gave games a hand on the floor (logs of /gvr 560 578 628 650 676). Call of the Mountain throws the position away at
 * quality 0, and so does this once the field has said anything, for the headset too. Firmware 6.50 wasn't seen to fill
 * it: there only the pose of zeros counts.
 * Freestanding C11; tests/core/test_sense_seen.c. */
#ifndef GV_SENSE_SEEN_H
#define GV_SENSE_SEEN_H

#include <stdint.h>

enum { SENSE_Q_NONE = 0, SENSE_Q_HELD = 3, SENSE_Q_FOLLOWED = 6, SENSE_Q_SEEN = 9 };

/* The field has a value of the library's own: from now on its 0 means something. */
static inline int sense_quality_says(int quality)
{
    return quality == SENSE_Q_HELD || quality == SENSE_Q_FOLLOWED || quality == SENSE_Q_SEEN;
}

/* The pose of a controller that was never seen: exactly nowhere, not turned. No hand can hold one like that. */
static inline int sense_never_seen(const float pos[3], const float quat[4])
{
    for (int i = 0; i < 3; i++)
        if (pos[i] > 1e-4f || pos[i] < -1e-4f || quat[i] > 1e-4f || quat[i] < -1e-4f)
            return 0;
    return 1;
}

/* Whether this pose is a place at all. says: some answer of this tracker, for any device, had a quality. */
static inline int sense_has_place(int quality, int says, const float pos[3], const float quat[4])
{
    if (sense_quality_says(quality))
        return 1;
    return !(says && quality == SENSE_Q_NONE) && !sense_never_seen(pos, quat);
}

/* How often and for how long a controller was out of sight, for the log: a hand that stays out after a punch, or behind
 * the player's back, is one whose position was held (Boxing Underdog 681 says so and no log could). */
typedef struct {
    uint64_t since_us;   /* out of sight since (0 = seen) */
    uint32_t times;
    uint64_t total_us, longest_us;
    float at[3];         /* where it was held */
    float last[3];       /* where it was seen last: at quality 0 the answer has no position */
    int known;           /* it was seen before */
} sense_sight;

/* Takes one read. 1: just lost its place; 2: just seen again, *gone_us and *off_m (from where it was held) filled. */
static inline int sense_sight_read(sense_sight *s, int quality, const float pos[3], uint64_t now_us, uint64_t *gone_us,
                                   float *off_m)
{
    if (quality == SENSE_Q_SEEN || quality == SENSE_Q_FOLLOWED)
        s->known = 1;
    if (!s->known)
        return 0;
    const int held = quality == SENSE_Q_HELD || quality == SENSE_Q_NONE;
    if (held && !s->since_us) {
        s->since_us = now_us ? now_us : 1;
        s->times++;
        for (int i = 0; i < 3; i++)
            s->at[i] = quality == SENSE_Q_HELD ? pos[i] : s->last[i];
        return 1;
    }
    for (int i = 0; i < 3 && !held; i++)
        s->last[i] = pos[i];
    if (held || !s->since_us)
        return 0;
    const uint64_t gone = now_us > s->since_us ? now_us - s->since_us : 0;
    float d = 0;
    for (int i = 0; i < 3; i++)
        d += (pos[i] - s->at[i]) * (pos[i] - s->at[i]);
    s->since_us = 0;
    s->total_us += gone;
    if (gone > s->longest_us)
        s->longest_us = gone;
    *gone_us = gone;
    float r = d > 1 ? d : 1; /* sqrt without libm */
    for (int i = 0; i < 12; i++)
        r = 0.5f * (r + d / r);
    *off_m = r;
    return 2;
}

#endif
