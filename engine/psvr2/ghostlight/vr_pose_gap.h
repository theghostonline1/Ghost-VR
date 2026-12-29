#pragma once
#include <math.h>
#include <stdint.h>
#include <stdio.h>

/* What the log says about head poses that were not there, so a report of a
 * view that moved shows its cause. Pure: no clock, no tracker. */
enum { VR_POSE_STARTING, VR_POSE_REFUSED, VR_POSE_UNTRACKED, VR_POSE_INVALID, VR_POSE_REASONS };

#define VR_GAP_LONG_US   100000    /* told by itself ... */
#define VR_GAP_LINE_US  1000000    /* ... at most once a second */
#define VR_GAP_SUM_US  10000000    /* the short ones together */

typedef struct VrPoseGap {
    unsigned missed[VR_POSE_REASONS];      /* in this gap */
    unsigned short_gaps, total[VR_POSE_REASONS];
    uint64_t said, sum_since;
} VrPoseGap;

static inline void vr_pose_gap_miss(VrPoseGap *g, int why)
{
    if (why >= 0 && why < VR_POSE_REASONS) ++g->missed[why];
}

/* The PS5 starts with a provisional heading and moves its zero point once it knows the room, one to four seconds after
 * the headset went on ("ResetLocalCoordinate at MapLatch and 6DoF"): a front from before that is 140 to 150 degrees
 * off. Told from two poses in a row, at a speed no head reaches: 30 degrees or 25 cm between two frames. Poses further
 * apart say nothing, the head may have gone there. */
#define VR_MOVED_WITHIN_US 150000
#define VR_MOVED_DEG       30.f
#define VR_MOVED_DEG_S     1200.f
#define VR_MOVED_M         .25f
#define VR_MOVED_M_S       6.f

static inline float vr_pose_turned(const float a[4], const float b[4])
{
    float dot = 0, aa = 0, bb = 0;
    for (int i = 0; i < 4; ++i) dot += a[i] * b[i], aa += a[i] * a[i], bb += b[i] * b[i];
    dot = fabsf(dot) / sqrtf(aa * bb);
    return 2.f * acosf(dot > 1.f ? 1.f : dot) * 57.29578f;
}

static inline float vr_pose_shifted(const float a[3], const float b[3])
{
    const float x = b[0] - a[0], y = b[1] - a[1], z = b[2] - a[2];
    return sqrtf(x * x + y * y + z * z);
}

static inline int vr_tracker_moved(uint64_t us, float turned, float shifted)
{
    const float s = (float)us * 1e-6f;
    return us <= VR_MOVED_WITHIN_US && ((turned > VR_MOVED_DEG && turned > VR_MOVED_DEG_S * s) ||
                                        (shifted > VR_MOVED_M && shifted > VR_MOVED_M_S * s));
}

/* At every good pose. `last` is when the one before it came, `turned` and `shifted` how far the head is from it.
 * 1: `line` says it. */
static inline int vr_pose_gap_line(VrPoseGap *g, uint64_t now, uint64_t last, float turned, float shifted, char *line,
                                   size_t size)
{
    unsigned n = 0, missed[VR_POSE_REASONS];
    for (int i = 0; i < VR_POSE_REASONS; ++i) {
        missed[i] = g->missed[i];
        n += missed[i];
        g->total[i] += missed[i];
        g->missed[i] = 0;
    }
    const uint64_t gap = last && now > last ? now - last : 0;
    if (gap >= VR_GAP_LONG_US) {
        if (g->said && now - g->said < VR_GAP_LINE_US) return 0;
        g->said = now;
        snprintf(line, size, "%s for %u ms (refused %u, untracked %u, invalid %u), head turned %.1f deg and moved %.2f m, "
                 "front kept", n ? "no head pose" : "no frame", (unsigned)(gap / 1000), missed[VR_POSE_REFUSED],
                 missed[VR_POSE_UNTRACKED], missed[VR_POSE_INVALID], (double)turned, (double)shifted);
        return 1;
    }
    if (n) ++g->short_gaps;
    if (!g->sum_since) g->sum_since = now;
    if (now - g->sum_since < VR_GAP_SUM_US) return 0;
    const unsigned gaps = g->short_gaps;
    if (gaps)
        snprintf(line, size, "%u short gaps in the head pose in %u s (refused %u, untracked %u, invalid %u), front kept", gaps,
                 (unsigned)((now - g->sum_since) / 1000000), g->total[VR_POSE_REFUSED], g->total[VR_POSE_UNTRACKED],
                 g->total[VR_POSE_INVALID]);
    g->short_gaps = 0;
    for (int i = 0; i < VR_POSE_REASONS; ++i) g->total[i] = 0;
    g->sum_since = now;
    return gaps != 0;
}
