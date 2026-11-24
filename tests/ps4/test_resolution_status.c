// SPDX-License-Identifier: GPL-3.0-or-later
// TGOVR's sceVideoOutGetResolutionStatus (system.c, extracted by run.sh) on a 4K TV: in VR mode the game gets
// what PS VR's processor unit takes, 1920x1080 at the VR rate. Space Junkies (report 177) asks after setting VR
// mode and doubles its output size when the height is over 1080 (eboot 0x602625: cmp $0x439, then shl of its
// width and height); with the TV's 3840x2160 its GPU set-up failed and it asserted.
#include <stdio.h>
#include <string.h>
typedef unsigned int u32;
typedef int s32;
typedef unsigned long long u64;
static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)
#define LOG_FIRST(counter, n, ...) do { if ((counter)++ < (n)) { printf(__VA_ARGS__); printf("\n"); } } while (0)
#define CALL_ORIG(type, name, ...) (((type)orig_##name)(__VA_ARGS__))
static struct { s32 vr_mode_vo; u64 refresh_code; } g_vr;
/* the console on a 4K TV at 59.94 Hz */
static s32 tv(s32 h, u32 *st) { memset(st, 0, 40); st[0] = st[2] = 3840, st[1] = st[3] = 2160; *(u64 *)(st + 4) = 3; return 0; }
static void *orig_sceVideoOutGetResolutionStatus = (void *)tv;
#include "resolution_src.inc"
/* Space Junkies' rule */
static int doubles(s32 rc, const u32 *st) { return rc == 0 && st[1] >= 0x439; }

int main(void) {
  u32 st[10];
  s32 rc = h_sceVideoOutGetResolutionStatus(0x4e100100, st);
  EXPECT("before VR mode: the TV as it is", rc == 0 && st[0] == 3840 && st[1] == 2160 && *(u64 *)(st + 4) == 3);
  g_vr.vr_mode_vo = 0x4e100100, g_vr.refresh_code = 0xd;
  rc = h_sceVideoOutGetResolutionStatus(0x4e100100, st);
  EXPECT("VR mode: 1920x1080, pane too", st[0] == 1920 && st[1] == 1080 && st[2] == 1920 && st[3] == 1080);
  EXPECT("VR mode: the VR rate (119.88 Hz)", *(u64 *)(st + 4) == 0xd);
  EXPECT("Space Junkies no longer doubles its output size", !doubles(rc, st));
  rc = h_sceVideoOutGetResolutionStatus(0x4e100200, st);
  EXPECT("another port: the TV as it is", st[0] == 3840 && *(u64 *)(st + 4) == 3);
  printf("%s: test_resolution_status\n", fails ? "FAIL" : "ok");
  return fails != 0;
}
