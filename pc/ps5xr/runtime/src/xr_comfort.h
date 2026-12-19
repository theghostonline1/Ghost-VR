/* Turning, blinders and height (core/comfort.h) inside PS5XR: the player's sticks on their way to the game, and what
 * they ask for each frame. SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "ps5xr_host.h"
#include "psvr2.h"

void comfort_start(void);                          /* a session's output starts */
void comfort_controllers(psvr2_controller c[2]);   /* both hands, after the menu: the turning stick's part is taken */
bool comfort_pad(ps5xr_pad *p);                    /* the host's DualSense, after the menu; true = part of it taken */
float comfort_turn(uint64_t now_us);               /* once a frame: degrees the player turns now, to the left positive */
float comfort_neck(float yaw_deg);                 /* what a head turned this far from straight ahead turns further */
float comfort_blind(uint64_t now_us);              /* once a composed frame: the blinders, 0 open .. 1 closed */
float comfort_lift(bool from_floor, float eye_m);  /* metres the game sees the head higher; eye_m: its height sitting */
float comfort_low(uint64_t now_us);                /* once a frame: metres lower while the player crouches with a button */
