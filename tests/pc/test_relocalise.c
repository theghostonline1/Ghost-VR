/* SPDX-License-Identifier: MIT
 * PS5XR tells the tracker's relocalising from the head's samples (pc/ps5xr/runtime/src/xr_jump.h) and places LOCAL
 * again (Ghost Town 387, Space Channel 5 366: LOCAL placed, then "ResetLocalCoordinate at MapLatch and 6DoF", and
 * the view came out turned). A jump counts; a head turning or moving as heads do never does. */
#include <math.h>
#include <stdio.h>
#include "xr_jump.h"

static int failures;
#define CHECK(c, what) do { if (!(c)) { printf("FAIL %s\n", what); failures++; } } while (0)

static void yaw_q(float deg, float q[4])
{
    const float h = deg * 3.14159265f / 360.0f;
    q[0] = 0, q[1] = sinf(h), q[2] = 0, q[3] = cosf(h);
}

int main(void)
{
    float p0[3] = {0.0f, 1.6f, 0.0f}, p1[3], q0[4], q1[4], m, c;
    /* Rush VR on TGOVR: 0.64 m, cos 1.0, between two samples 23 ms apart */
    yaw_q(10, q0), yaw_q(10, q1);
    p1[0] = 0.64f, p1[1] = 1.6f, p1[2] = 0.0f;
    CHECK(xr_tracker_jumped(p0, q0, p1, q1, 23000, &m, &c) && fabsf(m - 0.64f) < 0.01f, "0.64 m in 23 ms is a jump");
    /* a turned frame: the same head 70 degrees round between frames */
    yaw_q(-107, q0), yaw_q(-37, q1);
    CHECK(xr_tracker_jumped(p0, q0, p0, q1, 16700, NULL, NULL), "70 degrees between frames is a jump");
    /* a fast head turn, 400 deg/s: 6.7 degrees in a 60 Hz frame */
    yaw_q(0, q0), yaw_q(6.7f, q1);
    CHECK(!xr_tracker_jumped(p0, q0, p0, q1, 16700, NULL, NULL), "a fast head turn is no jump");
    /* the same turn sampled after a 90 ms hitch: 36 degrees */
    yaw_q(0, q0), yaw_q(25.0f, q1);
    CHECK(!xr_tracker_jumped(p0, q0, p0, q1, 90000, NULL, NULL), "25 degrees over a 90 ms hitch is no jump");
    /* leaning 20 cm in a frame is fast but under the bar; samples further apart than 100 ms never count */
    p1[0] = 0.2f, p1[1] = 1.6f, p1[2] = 0;
    yaw_q(0, q0), yaw_q(0, q1);
    CHECK(!xr_tracker_jumped(p0, q0, p1, q1, 16700, NULL, NULL), "20 cm in a frame is no jump");
    p1[0] = 1.0f;
    CHECK(!xr_tracker_jumped(p0, q0, p1, q1, 150000, NULL, NULL), "samples 150 ms apart never count");
    /* the quaternion's sign doesn't matter */
    yaw_q(5, q0), yaw_q(5, q1);
    for (int i = 0; i < 4; i++) q1[i] = -q1[i];
    CHECK(!xr_tracker_jumped(p0, q0, p0, q1, 16700, NULL, &c) && c > 0.999f, "q and -q are the same turn");
    printf(failures ? "relocalise: %d failure(s)\n" : "relocalise: ok (a tracker jump places LOCAL again, a head never does)\n", failures);
    return failures != 0;
}
