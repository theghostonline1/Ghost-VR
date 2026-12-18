// SPDX-License-Identifier: GPL-3.0-or-later
// Blood & Truth 1.11's own switch to VR (eboot 0xfb9670, GVR_BT_111: its decrypted eboot, kept outside the repo)
// against TGOVR's device capability and output mode hooks (system.c, extracted by run.sh; -DPREV: 1.2.0's).
// On a PS5 the game takes 90 Hz. 1.2.0 said 120 Hz only: the game asks for "any" refresh at the PS VR size, the system
// answers 0x80290016 twice and the game drops VR (reports 90 and 596, the same lines). Now it finds 90 Hz (code 0x23).
// At 120 Hz (a PS4 Pro's rate, report 212) nothing changes.
#include <setjmp.h>
#include <stdarg.h>
#include "eboot_map.h"
typedef uint8_t u8;
typedef uint32_t u32;
typedef int32_t s32;
typedef uint64_t u64;
static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)
static char g_log[8192];
static void LOG(const char *fmt, ...) {
  va_list ap; va_start(ap, fmt);
  size_t n = strlen(g_log); vsnprintf(g_log + n, sizeof g_log - n, fmt, ap); va_end(ap);
  strncat(g_log, "\n", sizeof g_log - strlen(g_log) - 1);
}
#define LOG_FIRST(counter, n, ...) do { if ((counter) < (n)) { (counter)++; LOG(__VA_ARGS__); } } while (0)
#define CALL_ORIG(type, name, ...) (((type)orig_##name)(__VA_ARGS__))
static struct { s32 vr_mode_vo; u8 refresh_code; } g_vr;
static void vbl_follow_vr(s32 vo, int vr) { (void)vo; (void)vr; }
static int refused;
/* the system without a PS VR: no VR bits, and the PS VR size with "any" refresh is turned away, as 90 and 596 logged */
static s32 real_caps(s32 h, u64 *info) { (void)h; *info = 0; return 0; }
static s32 real_configure(s32 h, u32 a1, const void *mode, const void *opt) {
  const u8 *m = mode;
  (void)h; (void)a1; (void)opt;
  if (m[8] == 0xff && *(const u32 *)(m + 16) == 0xc1ffffffu) { refused++; return (s32)0x80290016; }
  return 0;
}
static void *orig_sceVideoOutGetDeviceCapabilityInfo_ = (void *)real_caps;
static void *orig_sceVideoOutConfigureOutputMode_ = (void *)real_configure;
#include "vrmode_src.inc"

static jmp_buf done;
static int clock_calls;
static u64 ok(void) { return 0; }
static u64 clock_stub(void) { if (++clock_calls == 2) longjmp(done, 1); return 0; } /* read before and after the mode is set */
static void mode_any(u8 *m, u64 size) { memset(m, 0xff, size); memset(m, 0, 4); m[0] = (u8)size; }
static u64 guard = 0x1122334455667788ull;

static void switch_to_vr(u8 *e, int rate, u8 *game) {
  memset(game, 0, 0x2000);
  game[0x0d] = 1;                        /* VR wanted */
  *(s32 *)(game + 0x10) = rate;          /* what the boot code chose from sceKernelIsProspero */
  *(s32 *)(game + 0x1950) = 0x4e100100;  /* its video port */
  memset(&g_vr, 0, sizeof g_vr);
  refused = 0, clock_calls = 0, g_log[0] = 0;
  if (!setjmp(done))
    ((void (*)(u8 *, int))(e + 0xfb9670))(game, 1);
}

int main(void) {
  u8 *e = eboot_map(getenv("GVR_BT_111"));
  if (!e) { printf("bt_vrmode: skipped (GVR_BT_111: Blood & Truth 1.11's decrypted eboot)\n"); return 0; }
  static u64 *gp = &guard;
  eboot_put(e, 0x2988f80, (u64)gp, 8); /* __stack_chk_guard */
  const struct { u64 at; void *fn; } stubs[] = {
    {0x2141400, ok}, {0x2141550, ok}, {0x2141480, ok}, {0x2141520, ok}, /* flips, the wait, the old buffers */
    {0x21414e0, h_sceVideoOutGetDeviceCapabilityInfo_}, {0x21414a0, mode_any},
    {0x21414f0, h_sceVideoOutConfigureOutputMode_}, {0x2142aa0, clock_stub}};
  for (unsigned i = 0; i < sizeof stubs / sizeof *stubs; i++)
    eboot_stub(e, stubs[i].at, stubs[i].fn);
  static u8 game[0x2000];
  switch_to_vr(e, 90, game);
  printf("90 Hz:\n%s", g_log);
#ifdef PREV
  int same = refused == 2 && game[0x0d] == 0 && g_vr.refresh_code == 0;
  printf("%s: 1.2.0 refuses Blood & Truth's 90 Hz twice (0x80290016) and the game drops VR (90, 596)\n",
         same ? "reproduced" : "NOT reproduced");
  return !same;
#else
  EXPECT("90 Hz (a PS5): its VR mode is taken, code 0x23", g_vr.refresh_code == 0x23 && g_vr.vr_mode_vo == 0x4e100100);
  EXPECT("90 Hz: nothing refused, the game stays in VR", refused == 0 && game[0x0d] == 1);
  switch_to_vr(e, 120, game);
  EXPECT("120 Hz (212): as before, code 0x0d, the game stays in VR", g_vr.refresh_code == 0x0d && refused == 0 && game[0x0d] == 1);
  printf("%s: Blood & Truth's switch to VR, %d failures\n", fails ? "FAIL" : "PASS", fails);
  return fails != 0;
#endif
}
