// SPDX-License-Identifier: GPL-3.0-or-later
// TGOVR's sceVideoOutConfigureOutputMode hook (system.c, extracted by run.sh) on GT Sport's own sequence (report 427,
// agent.log): HDR TV mode before VR (kept SDR), 119.88 Hz VR mode (pretended, vblank to the VR refresh), hmd Close,
// then its HDR TV mode again. That last call has to put the port back to 2D: before, it returned at "kept SDR for VR"
// with the vblank event still on the VR refresh, and the 2D game ran at twice its speed.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
typedef unsigned char u8;
typedef unsigned int u32;
typedef int s32;
static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)
static char g_log[4096];
static void LOG(const char *fmt, ...) {
  va_list ap; va_start(ap, fmt);
  size_t n = strlen(g_log); vsnprintf(g_log + n, sizeof g_log - n, fmt, ap); va_end(ap);
  strncat(g_log, "\n", sizeof g_log - strlen(g_log) - 1);
}
#define CALL_ORIG(type, name, ...) (((type)orig_##name)(__VA_ARGS__))
static struct { s32 vr_mode_vo; u8 refresh_code; } g_vr;
static int follow_vr, follow_tv, real_calls;
static void vbl_follow_vr(s32 vo, int vr) { (void)vo; if (vr) follow_vr++; else follow_tv++; }
static s32 real_configure(s32 h, u32 a1, const void *mode, const void *opt) { (void)h; (void)a1; (void)mode; (void)opt; real_calls++; return 0; }
static void *orig_sceVideoOutConfigureOutputMode_ = (void *)real_configure;
#include "output_mode_src.inc"

/* SceVideoOutMode bytes: [6] colorimetry, [8] refresh code (0x0d = 119.88 Hz VR) */
static void mode(u8 *m, u8 colorimetry, u8 refresh) { memset(m, 0, 32); m[6] = colorimetry; m[8] = refresh; }

int main(void) {
  const s32 port = 0x4e100100;
  u8 m[32];
  mode(m, 0x0c, 0x03);
  h_sceVideoOutConfigureOutputMode_(port, 0, m, 0);
  EXPECT("before VR: HDR TV mode kept SDR, nothing about VR", g_vr.vr_mode_vo == 0 && follow_tv == 0 && real_calls == 0);
  mode(m, 0x00, 0x0d);
  h_sceVideoOutConfigureOutputMode_(port, 0, m, 0);
  EXPECT("VR mode: pretended, vblank to the VR refresh", g_vr.vr_mode_vo == port && follow_vr == 1 && real_calls == 0);
  mode(m, 0x0c, 0x03);
  g_log[0] = 0;
  h_sceVideoOutConfigureOutputMode_(port, 0, m, 0);
  EXPECT("427: its HDR TV mode after VR puts the port back to 2D", g_vr.vr_mode_vo == 0 && follow_tv == 1);
  EXPECT("  ...still kept SDR, and the log says both", real_calls == 0 && strstr(g_log, "kept SDR") && strstr(g_log, "back to 2D"));
  mode(m, 0x00, 0x0d);
  h_sceVideoOutConfigureOutputMode_(port, 0, m, 0);
  EXPECT("its second VR session (20:33:11) moves the vblank again", g_vr.vr_mode_vo == port && follow_vr == 2);
  mode(m, 0x00, 0x03);
  h_sceVideoOutConfigureOutputMode_(port, 0, m, 0);
  EXPECT("an SDR TV mode after VR: passed through, back to 2D as before", real_calls == 1 && g_vr.vr_mode_vo == 0 && follow_tv == 2);
  mode(m, 0x0c, 0x03);
  h_sceVideoOutConfigureOutputMode_(0x4e100200, 0, m, 0);
  EXPECT("another port's HDR mode while not in VR: nothing moves", follow_tv == 2);
  printf(fails ? "%d FAILED\n" : "output_mode: all passed\n", fails);
  return fails != 0;
}
