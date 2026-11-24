/* SPDX-License-Identifier: MIT
 * The tracker relocalising, told from the head's own samples (xr_session.c sess_recenter_checks). PS VR2's tracker
 * starts in a provisional frame and moves to its map frame later ("[SceVrTracker2] ResetLocalCoordinate at MapLatch
 * and 6DoF"): LOCAL placed before that stays in the old frame and the game's forward comes out turned (Ghost Town
 * 387 "camera starts to the right": LOCAL at yaw -107, then the reset; Space Channel 5 366 "displayed behind me":
 * at 177, then the reset). A jump no head makes within 100 ms is that, as TGOVR's re-seat on the PS4 side
 * (ps4/agent/vr.c vr_get_pose: Rush VR's 'tracker jumped (0.6399 m, cos 1.0000): re-seat'). Its own header so
 * tests/pc/test_relocalise.c checks it. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define XR_JUMP_WITHIN_US 100000u /* consecutive samples closer than this */
#define XR_JUMP_METRES 0.25f      /* 2.5 m/s over 100 ms, 15 m/s between 60 Hz frames */
#define XR_JUMP_COS_HALF 0.966f   /* |q0.q1| below this: more than 30 degrees */

static inline bool xr_tracker_jumped(const float p0[3], const float q0[4], const float p1[3], const float q1[4],
                                     uint64_t dt_us, float *metres, float *cos_half)
{
    const float dx = p1[0] - p0[0], dy = p1[1] - p0[1], dz = p1[2] - p0[2];
    float dot = q0[0] * q1[0] + q0[1] * q1[1] + q0[2] * q1[2] + q0[3] * q1[3];
    if (dot < 0)
        dot = -dot;
    const float d2 = dx * dx + dy * dy + dz * dz;
    if (metres)
        *metres = __builtin_sqrtf(d2);
    if (cos_half)
        *cos_half = dot;
    return dt_us < XR_JUMP_WITHIN_US && (d2 > XR_JUMP_METRES * XR_JUMP_METRES || dot < XR_JUMP_COS_HALF);
}
