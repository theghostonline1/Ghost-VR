/* The game's own VR settings (core/vrset.h) inside PS5XR: read from its tile's folder, looked at again while it
 * runs, and left off after a launch that died with them. SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "buttons.h"
#include "vrset.h"

void set_start(void);                  /* at the output's start (again at a new session's) */
float set_early(int id);               /* one of them before that, for what a game asks at its very start */
bool set_poll(uint64_t now_us);        /* each frame; true when the settings in force changed */
void set_frame(void);                  /* a frame went to the headset: VRSET_PROVEN of them prove the settings */
void set_stop(void);                   /* the session ended: settings still on trial didn't kill the game */
const float *set_values(void);         /* VRSET_N values in force */
float set_value(int id);               /* one of them; its default before set_start */
const btn_map *set_buttons(void);      /* the player's button map for this game (buttons.txt beside vr.ini) */
void set_try(const float *v);          /* the menu's values, live but not written; NULL = the file's again */
int set_save(const float v[VRSET_N]);  /* the menu's change kept: in force and written to vr.ini; 0 = written */
