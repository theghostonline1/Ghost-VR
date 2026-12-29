#pragma once
#include <stdint.h>
#include <string.h>

#define VR_CONTINUOUS_POSE_US 150000 /* maximum gap in a continuous run of frame poses */

/* The IMU can supply a steady old heading for the first two seconds
 * of headset output. Tracker registration and TV frames do not count. */
#define VR_WEAR_OUTPUT_US 2200000
#define VR_WEAR_STEADY_US 200000

/* q and -q represent the same orientation. The poses have already been
 * validated, but need not have identical norms. */
static inline int vr_pose_agrees(const float a[4], const float b[4], float min_cos_sq)
{
    float dot = 0, aa = 0, bb = 0;
    for (int i = 0; i < 4; ++i) {
        dot += a[i] * b[i];
        aa += a[i] * a[i];
        bb += b[i] * b[i];
    }
    return dot * dot >= min_cos_sq * aa * bb;
}

typedef struct VrStereoStability {
    uint64_t since, last;
    float head[4], left[4], right[4];
} VrStereoStability;

/* A missed/untracked pose or a long gap breaks the run. Stability is relative
 * to the new tracker, never to the saved front or an older raw heading. */
static inline int vr_stereo_stable(VrStereoStability *s, uint64_t now, uint64_t needed,
                                   const float *head, const float *left, const float *right)
{
    if (!head || !left || !right) {
        s->since = s->last = 0;
        return 0;
    }
    const float tolerance = .99809735f; /* cos²(5 degrees / 2) */
    if (!s->since || now - s->last > VR_CONTINUOUS_POSE_US ||
        !vr_pose_agrees(s->head, head, tolerance) || !vr_pose_agrees(s->left, left, tolerance) ||
        !vr_pose_agrees(s->right, right, tolerance)) {
        memcpy(s->head, head, sizeof s->head);
        memcpy(s->left, left, sizeof s->left);
        memcpy(s->right, right, sizeof s->right);
        s->since = now;
    }
    s->last = now;
    return now - s->since >= needed;
}

/* One owner across the library, stream preparation and playback. All times
 * are process microseconds. A request survives until a real pose is applied. */
typedef struct VrWearCenter {
    int centred, visible;
    uint64_t polled, absent_since, visible_since, stable_since, last_pose;
    uint64_t first_output, last_output, prediction;
    float anchor[4];
} VrWearCenter;

static inline void vr_wear_interrupt(VrWearCenter *s)
{
    s->first_output = s->last_output = s->prediction = 0;
    s->visible = 0;
    s->visible_since = s->stable_since = s->last_pose = 0;
}

/* Apply a fresh system-status result without pretending there was a fresh
 * wear reading or updating polled. Unknown/obstructed status invalidates
 * visibility immediately; failed reads and generic overlays preserve an
 * established front, while confirmed Sony takeover re-arms it once unless
 * an internal tracker transition defers that re-arm. Unobstructed status
 * never restores visibility by itself. */
static inline void vr_wear_status(VrWearCenter *s, int valid, int overlay,
                                  int vr_screen, int internal)
{
    if (!valid) {
        vr_wear_interrupt(s);
        return;
    }
    if (!internal && vr_screen)
        s->centred = 0;
    if (internal || overlay || vr_screen)
        vr_wear_interrupt(s);
}

/* The PS5 moved its zero point under a front that was already placed (vr_pose_gap.h). Asked again from the start, on
 * the placement screen. */
static inline void vr_wear_moved(VrWearCenter *s)
{
    s->centred = 0;
    vr_wear_interrupt(s);
}

/* A generic overlay only delays placement. Sony's VR screen / play-area
 * boundary takes ownership of the view: returning from it needs a new origin,
 * even when the wear sensor never changed. Unknown is not a removal. */
static inline void vr_wear_observe(VrWearCenter *s, uint64_t now, int valid, int worn,
                                   int overlay, int vr_screen, int internal)
{
    if (now - s->polled > 350000) {
        vr_wear_interrupt(s);
        /* Two confirmed off readings can straddle a suspended render loop. */
        if (!valid || worn || internal) s->absent_since = 0;
    }
    s->polled = now;
    /* A valid VR takeover can arrive while the wear read is unavailable. */
    if (!internal && vr_screen)
        s->centred = 0;
    if (internal || !valid) {
        vr_wear_interrupt(s);
        s->absent_since = 0;
        return;
    }
    if (!worn) {
        if (!s->absent_since)
            s->absent_since = now;
        /* Ignore brief sensor dropouts. The player's separate 2 s
         * auto-pause threshold is deliberately independent of this. */
        if (now - s->absent_since >= 600000)
            s->centred = 0;
        vr_wear_interrupt(s);
        return;
    }
    s->absent_since = 0;
    if (overlay || vr_screen) {
        vr_wear_interrupt(s);
        return;
    }
    if (!s->visible)
        s->visible_since = now;
    s->visible = 1;
}

/* Only the compositor submission callback may start this clock. Ignore
 * failed transfers and predictions reserved before the display returned.
 * A stalled display delays a pending request, never re-arms a settled one. */
static inline void vr_wear_output(VrWearCenter *s, uint64_t now, uint64_t predicted, int accepted)
{
    if (s->centred || !s->visible || !accepted || !predicted ||
        predicted <= s->prediction || now - s->polled > 250000) return;
    if (!s->first_output || now - s->last_output > VR_CONTINUOUS_POSE_US) {
        s->first_output = now;
        s->stable_since = s->last_pose = 0;
    }
    s->last_output = now;
    s->prediction = predicted;
}

static inline int vr_wear_output_ready(const VrWearCenter *s, uint64_t now, uint64_t predicted)
{
    return s->first_output && now - s->first_output >= VR_WEAR_OUTPUT_US &&
           now - s->last_output <= VR_CONTINUOUS_POSE_US && predicted > s->prediction;
}

/* Only pass a pose validated for this frame, including both eyes. A held
 * fallback pose during tracking loss must not start or finish the timer. */
static inline int vr_wear_ready(VrWearCenter *s, uint64_t now, uint64_t predicted, const float *q)
{
    if (!s->visible || s->centred || !q || now - s->polled > 250000 ||
        !vr_wear_output_ready(s, now, predicted)) {
        s->stable_since = s->last_pose = 0;
        return 0;
    }
    /* cos²(3 degrees / 2). q and -q represent the same orientation. */
    if (!s->stable_since || now - s->last_pose > VR_CONTINUOUS_POSE_US ||
        !vr_pose_agrees(s->anchor, q, .99931477f)) {
        memcpy(s->anchor, q, sizeof s->anchor);
        s->stable_since = now;
    }
    s->last_pose = now;
    return now - s->stable_since >= VR_WEAR_STEADY_US;
}

static inline void vr_wear_applied(VrWearCenter *s)
{
    s->centred = 1;
    s->last_pose = s->stable_since = 0;
}
