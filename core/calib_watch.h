/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * calib_watch.h: where Blood & Truth keeps the state of its calibration, for the log. Nearly every player who sent a
 * report since 0.9.11 stands before its "look at the square" screen and no button helps (131 212 287 335 596 652 662 664
 * 667 678), and every answer the game gets from Ghost VR reads right. The game runs the calibration in steps:
 *
 *   0  none          1, 2  asked for        3  waits for a head the tracker says it tracks
 *   4  waits until the headset is tracked, then centres the view and goes on
 *
 * and only the game knows which one it stays in. Nothing here changes the game: the addresses come out of the
 * instructions that read them (found in 1.10 and 1.11; 1.00 is compiled another way and is said as such), and
 * ps4/agent/calib.c writes the values into the log.
 * Freestanding C11; tests/core/test_calib_watch.c. */
#ifndef GV_CALIB_WATCH_H
#define GV_CALIB_WATCH_H

#include <stdint.h>

#define CALIB_SPAN 96 /* the longest instruction sequence looked at: pieces of the code overlap by this much */

typedef struct {
    uint64_t tracking; /* u8: the headset is there and tracked */
    uint64_t status;   /* u32: the tracker's answer as the game keeps it (1 not started, 2 calibrating, 3 lost, 4 tracked) */
    uint64_t head;     /* pointer to a pointer to the object that follows the head */
    uint64_t step;     /* u32: the calibration's step */
    uint64_t feed;     /* pointer to the camera picture's scene */
    uint64_t kind;     /* s32: 0 Moves, 1 DualShock 4, 2 Aim, 3 none */
} calib_where;

/* the address an instruction names relative to the one after it: field = its 4 bytes, after = bytes that follow them */
static inline uint64_t calib_rip(const uint8_t *field, uint64_t field_va, unsigned after)
{
    int32_t d;
    __builtin_memcpy(&d, field, 4);
    return field_va + 4 + after + (uint64_t)(int64_t)d;
}

static inline int calib_same(const uint8_t *p, const char *want, unsigned n) { return !__builtin_memcmp(p, want, n); }

/* Looks through one piece of the game's code, va = the address of p[0]. The first n - CALIB_SPAN places are tried, so the
 * next piece starts there. */
static inline void calib_scan(calib_where *w, const uint8_t *p, uint64_t n, uint64_t va)
{
    for (uint64_t i = 0; i + CALIB_SPAN <= n; i++) {
        const uint8_t *q = p + i;
        if (q[0] == 0x48 && q[1] == 0x8b) {
            /* head = *[rip]; if (!head) ...; ...; if (!tracking) no; if (status - 3 > 1) no */
            if (!w->head && q[2] == 0x0d && calib_same(q + 7, "\x48\x85\xc9\x0f\x84", 5) && q[0x45] == 0x80 && q[0x46] == 0x3d &&
                q[0x4b] == 0 && q[0x4c] == 0x74 && q[0x4e] == 0x8b && q[0x4f] == 0x05 &&
                calib_same(q + 0x54, "\x83\xc0\xfd\x83\xf8\x01\x77", 7)) {
                w->head = calib_rip(q + 3, va + i + 3, 0);
                w->tracking = calib_rip(q + 0x47, va + i + 0x47, 1);
                w->status = calib_rip(q + 0x50, va + i + 0x50, 0);
            }
            /* feed = [rip]; if (feed) its picture's entity at +0x360 */
            else if (!w->feed && q[2] == 0x1d && calib_same(q + 7, "\x48\x85\xdb\x0f\x84", 5) &&
                     calib_same(q + 16, "\x48\x8d\xb3\x60\x03\x00\x00", 7))
                w->feed = calib_rip(q + 3, va + i + 3, 0);
        } else if (q[0] == 0x8b) {
            /* if (step == 4) with the head's object in r15 */
            if (!w->step && q[1] == 0x05 && calib_same(q + 6, "\x83\xf8\x04\x0f\x85", 5) && calib_same(q + 15, "\x49\x8b\x7f\x60\xe8", 5))
                w->step = calib_rip(q + 2, va + i + 2, 0);
            /* kind == 1 ? ... : kind != 0 ? ... */
            else if (!w->kind && q[1] == 0x0d && calib_same(q + 6, "\xb0\x01\x83\xf9\x01\x74", 6) && calib_same(q + 13, "\x85\xc9\x0f\x85", 4) &&
                     calib_same(q + 21, "\x80\xbf\x00\x02\x00\x00\x00", 7))
                w->kind = calib_rip(q + 2, va + i + 2, 0);
        }
    }
}

/* enough to say where the calibration stands */
static inline int calib_found(const calib_where *w) { return w->step && w->tracking && w->status && w->head; }

static inline const char *calib_step_says(uint32_t step)
{
    return step == 0 ? "no calibration running" : step <= 2 ? "asked for" : step == 3 ? "waits for a tracked head"
         : step == 4 ? "waits for a tracked headset to centre the view" : "unknown";
}

#endif
