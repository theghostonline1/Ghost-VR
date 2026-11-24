/* Astro Bot 1.00's title module (astro*.c): AstroBotVR2's declarations between its pads.c and head.c.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#define RELEASE 1 /* AstroBotVR2's test mode (test.txt) stays out */
#include "vr2.h"
/* AstroBotVR2's test.txt words: never set in Ghost VR (no test mode) */
#define g_test 0u
#define TEST_MARK 0x8u
void head_start(void);             /* once the headset is up: the VrPlayer watch */
void head_ready(void);             /* the headset ready: what the motor has */
void head_worn(void);              /* the headset put on */
void head_tick(u64 now);           /* every read of the game's controller (astro_pads.c) */
void head_off(void);               /* the motor off: the headset taken off, the agent quitting */
void head_watchdog(u64 now);       /* the motor's timed ends and 2 s cap */
void head_watchdog_try(u64 now);   /* the same from vr2.c's loop, never waiting for the lock */
void head_buzz(u32 level, u32 ms); /* the motor at level (0..25) for ms (0: until changed) */
void head_motion(const float w[3]);
int vr_swipe(void);
s32 pads_read(s32 handle, u8 *data, s32 num, s32 n);
int pads_vibration(s32 handle, const u8 *p);
void pads_rumble(u8 out[2]);
void pads_start(void);
void astro_swipe_touch(u8 *d, u64 t);
