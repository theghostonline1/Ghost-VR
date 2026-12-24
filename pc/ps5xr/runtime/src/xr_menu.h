/* The settings menu in the headset (core/vrmenu.h) inside PS5XR: what it takes from the controllers before the game
 * gets them, its step and its place in the room each frame. SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "ps5xr_host.h" /* ps5xr_host_pad: the DualSense, from the host */
#include "psvr2.h"
#include "vrmenu.h"

void menu_start(void);                              /* a session's output starts */
void menu_controllers(psvr2_controller c[2]);       /* both hands as read: the menu sees them, the game gets the rest */
/* Once a composed frame; controllers the game hasn't read lately are read here. True while the menu is shown:
 * *pose is then its place (tracker space, facing the player), *redraw whether its picture changed. */
bool menu_frame(uint64_t now_us, const psvr2_pose *head, psvr2_pose *pose, bool *redraw, bool *recentre);
void menu_draw(uint8_t *rgba, int pitch);
bool menu_open(void);
/* The game's window on the panel instead of the menu (core/winview.h): shown; its picture drawn; the hands' aim rays
 * (tracker space: from, along) for this frame, before menu_frame. */
bool menu_window_shown(void);
void window_draw(uint8_t *rgba, int pitch);
void menu_aims(const float ray[2][6], const bool ok[2]);
