/* What each button does in this game (core/buttons.h) inside PS5XR: the player's map and settings on the controllers,
 * between the menu in the headset and comfort. SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "ps5xr_host.h"
#include "psvr2.h"

void buttons_start(void);                                    /* a session's output starts */
void buttons_controllers(psvr2_controller c[2], bool menu);  /* both hands; menu: it has them, nothing stays on */
bool buttons_pad(ps5xr_pad *p, bool menu);                   /* the host's DualSense; true = changed */
int buttons_side(int side);                                  /* the hand the game's `side` is: swapped or not */
void buttons_controller(int side, uint64_t time_us, psvr2_controller *c); /* where the game's hand is */
bool buttons_crouched(void);
