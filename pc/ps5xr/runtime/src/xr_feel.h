/* What the player feels (core/haptics.h) inside PS5XR: the game's rumble on its way to the controllers, the headset's
 * motor and the adaptive triggers, as the game's settings say. SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdint.h>

#include "ps5xr_host.h"
#include "psvr2.h"

void feel_start(void);                                  /* a session's output starts */
void feel_stop(void);                                   /* it ends: the motor and the triggers let go */
void feel_hand(int side, float amplitude, float seconds); /* the game's rumble in a hand: on to the controller */
void feel_own_triggers(void);                           /* the game sets trigger effects itself: the triggers are its */
void feel_controllers(const psvr2_controller c[2]);     /* both hands as read */
void feel_pad(ps5xr_pad *p, uint64_t now_us);           /* the host's DualSense, each time it was read */
void feel_frame(uint64_t now_us);                       /* once a composed frame */
void feel_test(void);                                   /* the menu's test */
