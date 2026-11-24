/* Astro Bot Rescue Mission 1.00's title module, the agent's half (the injector's: payload/astrobot.c). From
 * AstroBotVR2 (theghostonline/AstroBotVR2: main 1.1.11 with pull request 24 by mtp), as Ghost VR's own extras
 * for that one game, from its page in the app:
 *  - astro_pads.c: the DualSense's adaptive triggers by the gadget in hand, the triggers on the touchpad,
 *    the gadgets' trigger moments, and the R1/L2 swipes (AstroQuest's gestures);
 *  - astro_head.c: the PS VR2 headset's motor on what happens to the player's head;
 *  - astro_aniso.c: anisotropic filtering of the game's textures.
 * Nothing here acts unless the injector found Astro Bot 1.00 with the extras on (g_astro.on), so every other
 * game, and every other copy of Astro Bot, runs on TGOVR as it did.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "astro.h"

/* written by the injector (astrobot.c astro_settings, by this symbol's name) before the agent starts */
__attribute__((used)) struct astro_cfg g_astro;

s32 astro_pad_read(s32 handle, u8 *data, s32 num, s32 n) {
  if (!g_astro.on)
    return n;
  n = pads_read(handle, data, num, n);
  u64 now = sceKernelGetProcessTime();
  for (s32 i = 0; data && i < n; i++)
    astro_swipe_touch(data + (u64)i * 0x78, now);
  return n;
}

int astro_pad_vibration(s32 handle, const u8 *p) {
  if (!g_astro.on)
    return 0;
  pads_vibration(handle, p);
  return 0; /* the game's rumble still goes to the DualSense as it is */
}

void astro_head_pose(const float w[3], u64 now) {
  (void)now;
  if (g_astro.on)
    head_motion(w);
}

void astro_worn(int worn) {
  if (!g_astro.on)
    return;
  if (worn)
    head_worn();
  else
    head_off();
}

void astro_vr_ready(void) {
  static volatile u32 once;
  if (!g_astro.on || __atomic_exchange_n(&once, 1, __ATOMIC_ACQ_REL))
    return;
  LOG("astro: Astro Bot 1.00 with AstroBotVR2's extras (pads 0x%x)", g_astro.pads);
  head_ready();
  pads_start();
}

void astro_tick(u64 now) {
  if (g_astro.on)
    head_watchdog_try(now);
}
