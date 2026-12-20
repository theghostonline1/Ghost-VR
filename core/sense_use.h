/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * sense_use.h: who gets the headset's cameras, the Sense controllers or the player's bare hands. They can't both have
 * them: libSceVrHand takes the light detector's priority and the pictures for itself while it looks for hands, and
 * gives them back while the controllers are in use. It asks libSceVrTracker2 for that on every picture (IB0qcDVu8vU).
 *
 * Below firmware 12.00 that function works from the time since each controller was last touched, held or moved. It
 * answers "in use" for good when no pair is registered, so hand tracking never started in a DualShock 4 game. Ghost VR
 * then answered "not in use" always, and the controllers lost the cameras for good in a game that has both (/gvr 676,
 * PlayStation VR WORLDS on 11.40: hands seen 94 %, both controllers without a place for 9 minutes, their buttons fine).
 * So: the library's own answer while a controller is on, and "not in use" only without one.
 * From 12.00 on the library keeps that apart by itself. Freestanding C11; tests/core/test_sense_use.c. */
#ifndef GV_SENSE_USE_H
#define GV_SENSE_USE_H

#include <stdint.h>

typedef int (*sense_use_fn)(uint32_t *state);

/* on: a Sense controller is registered with the tracker and switched on. */
static inline int sense_use(int on, sense_use_fn library, uint32_t *state)
{
    if (on && library)
        return library(state);
    if (state)
        *state = 0;
    return 0;
}

#endif
