/* What makes moving about easier on the stomach (xr_comfort.h, core/comfort.h; TGOVR's side: ps4/agent/comfort.c). The
 * turning itself is done where poses are counted from (xr_session.c sess_turn), the blinders in the compositor.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "xr_comfort.h"

#include <string.h>

#include "comfort.h"
#include "xr_buttons.h"
#include "xr_set.h"

#define STANDING_EYES_M 1.60f /* a standing player's eyes above the floor */

static comfort C;

void comfort_start(void) { memset(&C, 0, sizeof C); }

void comfort_controllers(psvr2_controller c[2])
{
    const uint64_t now = psvr2_now_us();
    if (c[0].connected)
        cmf_left(&C, CMF_SENSE, c[0].stick, now);
    if (c[1].connected)
        cmf_right(&C, set_values(), CMF_SENSE, c[1].stick, now);
}

bool comfort_pad(ps5xr_pad *p)
{
    const uint64_t now = psvr2_now_us();
    const float l[2] = {((float)p->lx - 128.0f) / 127.0f, (128.0f - (float)p->ly) / 127.0f};
    float r[2] = {((float)p->rx - 128.0f) / 127.0f, (128.0f - (float)p->ry) / 127.0f};
    const float was[2] = {r[0], r[1]};
    cmf_left(&C, CMF_PAD, l, now);
    if (!cmf_right(&C, set_values(), CMF_PAD, r, now))
        return false;
    if (r[0] != was[0])
        p->rx = 0x80;
    if (r[1] != was[1])
        p->ry = 0x80;
    return true;
}

float comfort_turn(uint64_t now_us) { return cmf_turn(&C, set_values(), now_us); }
float comfort_neck(float yaw_deg) { return cmf_neck(set_value(VRSET_NECK), yaw_deg); }
float comfort_low(uint64_t now_us) { return cmf_crouch(&C, buttons_crouched(), now_us); }
float comfort_blind(uint64_t now_us) { return cmf_blind(&C, set_values(), now_us); }

float comfort_lift(bool from_floor, float eye_m)
{
    const float lift = set_value(VRSET_HEIGHT) * 0.01f;
    if (!from_floor || set_value(VRSET_SEATED) == 0)
        return lift;
    return lift + cmf_clamp(STANDING_EYES_M - eye_m, 0, 1.2f);
}
