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
 *
 * Since 1.4.5's lines (689, 695, 698) the calibration itself ends (step 0, the head object good, Recalibrate x3) and
 * the players stay on the "look at the square" screen after it. That screen waits on the game's
 * HeadsetPositionInCameraCalibration (1.10 0x1d7c400, 1.11 0x1d7b240): the head is in the square only when the
 * headset's lights in the PS Camera's picture are inside the script's box, and TGOVR gave no lights until
 * vrtracker.c hmd_lights (tests/ps4/test_bt_camera.c). The object logged as "screen" below is the game's
 * GameInterface (1.10: constructor 0x1e10850, kept in 0x2e130d8; its refresh 0x1e0a950): its state 7 is the game
 * playing, and a quick OPTIONS tap there pauses it (state 5) when released less than [+0x30c] (0.75 s) after the
 * game took it pressed, byte [+0x2fd] isn't 0, the game's own setting 0x2e131d1 is 0, 0x1b95710 says yes (at once
 * when its list 0x2e01550..58 is empty), and 0x2d659e0 is 1 (set by the same tap when 0x2a19c74 isn't 0 and the
 * object at 0x2d65030 is missing or has byte +0x120 and u32 +0x11c at 0).
 *
 * Freestanding C11; tests/core/test_calib_watch.c. */
#ifndef GV_CALIB_WATCH_H
#define GV_CALIB_WATCH_H

#include <stdint.h>

#define CALIB_SPAN 144 /* the longest instruction sequence looked at (the screen's refresh, 135 bytes): pieces of the code overlap by this much */

typedef struct {
    uint64_t tracking; /* u8: the headset is there and tracked */
    uint64_t status;   /* u32: the tracker's answer as the game keeps it (1 not started, 2 calibrating, 3 lost, 4 tracked) */
    uint64_t head;     /* pointer to a pointer to the object that follows the head */
    uint64_t step;     /* u32: the calibration's step */
    uint64_t feed;     /* pointer to the camera picture's scene */
    uint64_t kind;     /* s32: 0 Moves, 1 DualShock 4, 2 Aim, 3 none */
    /* the game's GameInterface (vr_game component; read 12-21 from its registered names): its state, and what lets
     * a quick OPTIONS tap pause ("Pause the game"). The calibration screen isn't one of its states: the game's script
     * shows it and goes on at "Calibrate was pressed", which it fires only from a ResetVrPosition (report 702). */
    uint64_t front;    /* pointer to its object: set by the object's constructor, 0 again when it goes */
    uint32_t timer;    /* f32 in the object: seconds since the game took OPTIONS pressed */
    uint32_t window;   /* f32: a release sooner than this is a tap */
    uint32_t screen;   /* u32: its state (1 starting, 2 loading, 7 playing; 5 paused, 8 stopped) */
    uint32_t tap;      /* u8: "Are we allowed to pause the game if playing", set by the game's script */
    uint64_t setting;  /* u8: a tap counts only when this is 0 (the game's own setting, kept once) */
    uint64_t ready;    /* the function asked next: yes at once when its list is empty (calib_ready_list) */
    uint64_t owner;    /* pointer: when there, its byte +busy and u32 +count have to be 0 */
    uint32_t busy, count;
    uint64_t allow;    /* u8: has to be 1 for the tap to set done */
    uint64_t done;     /* u8: the screen moves on only when this is 1 */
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
        } else if (q[0] == 0x48 && q[1] == 0xb8) {
            /* the screen's constructor: rax = 1.0f, 1.0f; ...; [rip] = rbx (the object); [rip] = xmm0 */
            if (!w->front && calib_same(q, "\x48\xb8\x00\x00\x80\x3f\x00\x00\x80\x3f\xc5\xf8\x10\x0d", 14) &&
                calib_same(q + 18, "\x48\x89\x1d", 3) && calib_same(q + 25, "\xc5\xfa\x11\x05", 4))
                w->front = calib_rip(q + 21, va + i + 21, 0);
        } else if (q[0] == 0xc7) {
            /* its refresh: if (pressed(0x3548da47)) timer = 0; if (released(0x4be0efd2)) tap = window > timer && !setting;
             * timer += dt; switch (screen) */
            uint32_t t, t2, s;
            __builtin_memcpy(&t, q + 19, 4), __builtin_memcpy(&t2, q + 57, 4), __builtin_memcpy(&s, q + 131, 4);
            if (!w->screen && calib_same(q, "\xc7\x45\xc0\x47\xda\x48\x35\xe8", 8) && calib_same(q + 12, "\x84\xc0\x74\x0b\x41\xc7\x87", 7) &&
                calib_same(q + 23, "\x00\x00\x00\x00\x48\x8d\x7d\xb8\x31\xf6\xc7\x45\xb8\xd2\xef\xe0\x4b\x45\x31\xed\xe8", 21) &&
                calib_same(q + 48, "\x84\xc0\x74", 3) && calib_same(q + 52, "\xc4\xc1\x7a\x10\x87", 5) && t2 == t &&
                calib_same(q + 61, "\xc4\xc1\x7a\x10\x8f", 5) && calib_same(q + 84, "\xc5\xf8\x2e\xc8\x0f\x97\xc0\x80\x3d", 9) &&
                q[97] == 0 && calib_same(q + 98, "\x41\x0f\x94\xc5", 4) && calib_same(q + 128, "\x41\x8b\x87", 3) && t < 0x10000 && s < 0x10000) {
                w->timer = t, w->screen = s;
                __builtin_memcpy(&w->window, q + 66, 4);
                w->setting = calib_rip(q + 93, va + i + 93, 1);
            }
        } else if (q[0] == 0x45 && q[1] == 0x84) {
            /* after it: if (tap && screen == 7 && [+tap] && ready() && done) screen = 5, with done set on the way */
            if (!w->done && calib_same(q, "\x45\x84\xed\x0f\x84", 5) && calib_same(q + 9, "\x41\x83\xbf", 3) && q[16] == 7 &&
                calib_same(q + 17, "\x0f\x85", 2) && calib_same(q + 23, "\x41\x80\xbf", 3) && q[30] == 0 && calib_same(q + 31, "\x0f\x84", 2) &&
                q[37] == 0xe8 && calib_same(q + 42, "\x84\xc0\x0f\x84", 4) && calib_same(q + 50, "\x48\x8d\x3d", 3) && q[57] == 0xe8 &&
                calib_same(q + 62, "\x48\x8b\x05", 3) && calib_same(q + 69, "\x48\x85\xc0\x74", 4) && calib_same(q + 74, "\x80\xb8", 2) &&
                q[80] == 0 && q[81] == 0x75 && calib_same(q + 83, "\x83\xb8", 2) && q[89] == 0 && q[90] == 0x75 && calib_same(q + 92, "\x80\x3d", 2) &&
                q[98] == 0 && calib_same(q + 99, "\x48\x8b\x05", 3) && q[106] == 0x74 && calib_same(q + 108, "\xc6\x05", 2) && q[114] == 1) {
                __builtin_memcpy(&w->tap, q + 26, 4), __builtin_memcpy(&w->busy, q + 76, 4), __builtin_memcpy(&w->count, q + 85, 4);
                w->ready = calib_rip(q + 38, va + i + 38, 0);
                w->owner = calib_rip(q + 65, va + i + 65, 0);
                w->allow = calib_rip(q + 94, va + i + 94, 1);
                w->done = calib_rip(q + 110, va + i + 110, 1);
            }
        }
    }
}

/* the list the function at w->ready looks through, out of its first CALIB_READY bytes (p, at va): it says yes at once when
 * [begin] == [end] */
#define CALIB_READY 36
static inline int calib_ready_list(const uint8_t *p, uint64_t va, uint64_t *begin, uint64_t *end)
{
    if (!calib_same(p, "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x55\x41\x54\x53\x48\x83\xec", 16) || !calib_same(p + 17, "\x4c\x8b\x3d", 3) ||
        !calib_same(p + 24, "\x48\x8b\x35", 3) || !calib_same(p + 31, "\xb0\x01\x49\x39\xf7", 5))
        return 0;
    *begin = calib_rip(p + 20, va + 20, 0), *end = calib_rip(p + 27, va + 27, 0);
    return 1;
}

/* everything the screen's tap is decided by */
static inline int calib_front_found(const calib_where *w)
{
    return w->front && w->timer && w->window && w->screen && w->tap && w->setting && w->done && w->allow && w->owner && w->ready;
}

/* what the screen and its tap stand at, as read */
typedef struct {
    uint32_t screen;
    uint8_t tap, setting, done, allow;
    uint8_t owner, busy; /* owner: its object is there */
    uint32_t count;
    uint8_t list; /* the ready function's list: 0 empty, 1 not, 2 not read */
} calib_front;

/* whether a quick tap of OPTIONS (under the window) pauses the game in state 7, by its own checks, in their order */
static inline const char *calib_tap_says(const calib_front *f)
{
    if (f->screen != 7)
        return "not this screen";
    if (f->setting)
        return "no, the game's own setting turns it off";
    if (!f->tap)
        return "no, the game doesn't allow a pause now";
    if (!f->done && !(f->allow && (!f->owner || (!f->busy && !f->count))))
        return !f->allow ? "no, the game doesn't allow it yet" : "no, the object it waits for is busy";
    return f->list == 1 ? "only if the game's waiting list empties" : f->list == 2 ? "yes, unless its waiting list holds it" : "yes";
}

/* enough to say where the calibration stands */
static inline int calib_found(const calib_where *w) { return w->step && w->tracking && w->status && w->head; }

static inline const char *calib_step_says(uint32_t step)
{
    return step == 0 ? "no calibration running" : step <= 2 ? "asked for" : step == 3 ? "waits for a tracked head"
         : step == 4 ? "waits for a tracked headset to centre the view" : "unknown";
}

#endif
