/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 * Ghost VR as a room on PS VR2 (Settings > In the headset > VR view; Twilight Loft is the first room) is a choice made
 * for a whole start of the app: a room needs a bigger picture, more memory and the PS VR2 libraries, and somebody who
 * stays on the TV should have none of that.
 *
 * The choice is a digit and the room's name in a file in the app's own storage. The allocator asks for it before main(),
 * long before the app may see /data, and /download0 is there from the first instruction. No file: the app starts for the
 * TV.
 *
 * The digit counts the starts that never got as far as the menu. The app sets it back to 0 once the menu is up; after
 * two in a row the next start is one for the TV, so a console a room can't start on still opens Ghost VR. */
#pragma once
#ifdef __cplusplus
extern "C" {
#endif

#define GV_LOFT_FILE "/download0/vr-view"
enum { GV_LOFT_WIDTH=2880, GV_LOFT_HEIGHT=1620, GV_LOFT_TRIES=2, GV_ROOM_NAME=32 };

/* The digit in the file at `path`; -1 without one, GV_LOFT_TRIES when it holds anything else. */
int gv_loft_count(const char *path);
/* Writes it, or removes the file for a count below 0. `room` is the name that goes with it, NULL keeps the one that is
 * there. 0 when that worked. */
int gv_loft_set(const char *path, int count, const char *room);
/* Whether this can be a room's name: a to z, 0 to 9 and -, at most 31. data/loft/<name>.bin is the room. */
int gv_loft_named(const char *room);

/* Whether this start is one for the loft. Decided once; safe inside malloc. */
int gv_loft_wanted(void);
/* The memory for it wasn't there: this start is one for the TV after all. */
void gv_loft_refuse(void);
/* As gv_loft_wanted, for whoever could ask before the allocator had to decide. */
int gv_loft_started(void);
/* main() counts this start. */
void gv_loft_begin(void);
/* The room this start is for, "" on a start for the TV or when the file names none. */
const char *gv_loft_room(void);

#ifdef __cplusplus
}
#endif
