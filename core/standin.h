/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * standin.h: the stand-in headset for console runs. A run (tools/console/gvr_view.py) puts the headset on a desk and
 * writes STANDIN_FILE; while that file says so, Ghost VR's games see the headset as worn, take a head and controller
 * input from the run, and open a debug port that hands out a picture of both eyes:
 *
 *   PS4 games (TGOVR): the payload reads the file, serves STANDIN_PORT_PS4 and copies standin_in into the agent
 *   PC, flat and Quest games (PS5XR): psvr2.c reads the file, xr_debug.c serves its own port (9330)
 *
 * The file holds `until=<unix seconds>`: past that time, or with no file, nothing here does anything, so a run that dies
 * leaves the console as it was within the hour. The real sensor is still read and kept apart (the eye tracker only
 * starts on a real head, and the run's gate takes a real "worn" for the player in the headset: hands off).
 * Never in the app or the manual: it is for the console runs only.
 * Freestanding C11 (the PS4 agent has no libc). */
#ifndef GV_STANDIN_H
#define GV_STANDIN_H

#include <stdint.h>

#ifndef STANDIN_FILE /* a host test points it elsewhere */
#define STANDIN_FILE "/data/ghostvr/debug/standin"
#endif
#ifndef STANDIN_PORT_PS4
#define STANDIN_PORT_PS4 9331
#endif
#define STANDIN_MAX_S (6 * 3600) /* an `until` further ahead than this is a broken clock or file: off */

/* The file's text at unix time `now`: 1 while it says until=<t> with now < t <= now + STANDIN_MAX_S. */
static inline int standin_text_live(const char *text, long long now) {
    if (!text)
        return 0;
    const char *k = "until=";
    for (const char *p = text; *p; p++) {
        int i = 0;
        while (k[i] && p[i] == k[i])
            i++;
        if (k[i])
            continue;
        const char *d = p + i;
        long long t = 0;
        int digits = 0;
        for (; *d >= '0' && *d <= '9' && digits < 12; d++, digits++)
            t = t * 10 + (*d - '0');
        return digits > 0 && now < t && t <= now + STANDIN_MAX_S;
    }
    return 0;
}

/* What TGOVR's payload hands the agent (agent global g_standin), changed as a whole with serial bumped last. */
typedef struct {
    volatile uint32_t serial;
    uint32_t on;           /* the headset reads as worn */
    uint32_t head_on;      /* head_rot instead of the tracker's head */
    float head_rot[4];     /* x y z w, relative to the seat's forward (yaw 0 = where the seat looks) */
    uint32_t hand_on[2];   /* left, right: the inputs below instead of that Sense controller's */
    uint32_t buttons[2];   /* libScePad bits (core/vrmenu.h VRM_PAD_*) */
    uint32_t trigger[2];   /* 0..255 */
    float stick[2][2];     /* x right, y up, -1..1 */
    uint32_t shot_ask;     /* bumped for one picture of both eyes */
} standin_in;

/* What the agent tells the payload (agent global g_standin_out), refreshed twice a second and after each shot. */
typedef struct {
    volatile uint32_t serial;
    uint32_t real_worn;    /* the attachment sensor itself */
    uint32_t worn;         /* what the game is told */
    uint32_t vr_active, tracking_live;
    uint32_t frames;       /* frames the game has handed over */
    float head_pos[3], head_rot[4]; /* tracker space, the last read */
    uint32_t shot_done;    /* == standin_in.shot_ask once the picture is at shot_at */
    int32_t shot_err;      /* 0, or why there is none: STANDIN_SHOT_* */
    uint32_t shot_w, shot_h, shot_pitch; /* pixels; 4 bytes each: B G R A (A8R8G8B8, sRGB-encoded) */
    uint32_t pad0;
    uint64_t shot_at;      /* its address in the game */
} standin_out;

enum { STANDIN_SHOT_OK = 0, STANDIN_SHOT_NO_FRAME = 1, STANDIN_SHOT_GPU = 2, STANDIN_SHOT_NO_MEMORY = 3,
       STANDIN_SHOT_FLAT = 4 /* a 2D picture: one eye's worth, both halves the same */ };

/* The stand-in head's rotation from degrees: yaw left +, pitch up +, roll; q = yaw(y) pitch(x) roll(z), x y z w.
 * The half-angle sines and cosines come in (the agent has no libm: the payload or a host test works them out). */
static inline void standin_head_quat(float sy, float cy, float sp, float cp, float sr, float cr, float q[4]) {
    /* yaw about +y, then pitch about +x, then roll about +z (z towards the player) */
    const float yq[4] = {0, sy, 0, cy}, pq[4] = {sp, 0, 0, cp}, rq[4] = {0, 0, sr, cr};
    float t[4];
    t[0] = yq[3] * pq[0] + yq[0] * pq[3] + yq[1] * pq[2] - yq[2] * pq[1];
    t[1] = yq[3] * pq[1] - yq[0] * pq[2] + yq[1] * pq[3] + yq[2] * pq[0];
    t[2] = yq[3] * pq[2] + yq[0] * pq[1] - yq[1] * pq[0] + yq[2] * pq[3];
    t[3] = yq[3] * pq[3] - yq[0] * pq[0] - yq[1] * pq[1] - yq[2] * pq[2];
    q[0] = t[3] * rq[0] + t[0] * rq[3] + t[1] * rq[2] - t[2] * rq[1];
    q[1] = t[3] * rq[1] - t[0] * rq[2] + t[1] * rq[3] + t[2] * rq[0];
    q[2] = t[3] * rq[2] + t[0] * rq[1] - t[1] * rq[0] + t[2] * rq[3];
    q[3] = t[3] * rq[3] - t[0] * rq[0] - t[1] * rq[1] - t[2] * rq[2];
}

#endif
