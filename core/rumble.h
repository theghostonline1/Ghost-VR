/* The rumble strength the player chose for the Sense controllers (Ghost VR Settings > In the headset >
 * Rumble in games): /data/ghostvr/rumble.txt holds a percent, 100 or no file is the game's own strength and
 * 0 is off. TGOVR (PS4 games: the payload reads it into the agent header, sense.c scales) and PS5XR (PC games:
 * psvr2.c reads it at its first rumble) scale every vibration by it.
 * Why a setting and not a fixed scale: Horizon Call of the Mountain sends its 0..1 force feedback x 255.0 to
 * scePadSetVibration in vibration mode 2 (AdvancedVibrationMode off), a straight byte, as TGOVR and PS5XR do.
 * So Beat Saber PS4's Move motor 216 reaches the Sense as 216; its player found that "a lil too strong" next
 * to the PS VR2 version (report 405), which picks its own lower values. How strong is the player's call.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#ifndef RUMBLE_FILE /* a host test points it elsewhere */
#define RUMBLE_FILE "/data/ghostvr/rumble.txt"
#endif

/* the file's text -> percent 0..100 (100 when it holds no number) */
static inline int rumble_pct_parse(const char *text) {
  int v = 0, digits = 0;
  while (text && (*text == ' ' || *text == '\t'))
    text++;
  for (; text && *text >= '0' && *text <= '9' && digits < 4; text++, digits++)
    v = v * 10 + (*text - '0');
  if (!digits)
    return 100;
  return v > 100 ? 100 : v;
}

/* TGOVR's agent header keeps it as 1 + percent so that 0 (a header from before the setting) is full strength */
static inline unsigned rumble_hdr_value(int pct) { return 1u + (unsigned)(pct < 0 ? 0 : pct > 100 ? 100 : pct); }
static inline float rumble_factor(unsigned hdr_value) {
  return hdr_value == 0 || hdr_value > 101 ? 1.0f : (float)(hdr_value - 1) / 100.0f;
}
