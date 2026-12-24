/* What each button does in this game (core/buttons.h) inside PS5XR: the player's map and settings on the controllers,
 * between the menu in the headset and comfort. SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "ps5xr_host.h"
#include "psvr2.h"

void buttons_start(const char *game);                        /* a session's output starts; the name the game gave */
void buttons_read(void);                                     /* the game reads the hands itself */
void buttons_controllers(psvr2_controller c[2], bool menu);  /* both hands; menu: it has them, nothing stays on */
bool buttons_pad(ps5xr_pad *p, bool menu);                   /* the host's DualSense; true = changed */
bool buttons_add_sense(ps5xr_pad *p, bool menu);             /* the Sense pair as this gamepad; true = changed */
bool buttons_as_pad(void);                                   /* it is one now */
void buttons_tell_pad(const ps5xr_pad *in, const ps5xr_pad *out, bool menu); /* a sample as it came and as the game got it */
int buttons_side(int side);                                  /* the hand the game's `side` is: swapped or not */
void buttons_controller(int side, uint64_t time_us, psvr2_controller *c); /* where the game's hand is */
bool buttons_crouched(void);
