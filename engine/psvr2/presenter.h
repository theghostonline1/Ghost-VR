/* SPDX-License-Identifier: GPL-3.0-or-later
 * Native application display policy, called only on the headset worker. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bool start, stop, headset;
} gv_handoff;

void gv_presenter_reset(void);
gv_handoff gv_presenter_tick(uint64_t now,int worn,bool active,bool stereo,bool system,bool automatic);
void gv_presenter_started(uint64_t now,bool ok);
void gv_presenter_stopped(void);

#ifdef __cplusplus
}
#endif
