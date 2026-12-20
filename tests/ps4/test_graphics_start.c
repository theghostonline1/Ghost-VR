// SPDX-License-Identifier: GPL-3.0-or-later
// What the payload does for the Graphics settings before a PS4 PS VR game runs: its own engine_note, engine_find and
// engine_patch (cut out of payload/main.c by run.sh) on dumped games (decrypted ELFs kept outside git: skipped without).
//  - which engine a game has, written for the app, and what goes to the agent
//  - "Picture size" in a Unity game: the game's own calls to SetRenderScale, run through what was patched in
//  - the trial starts with the game for a setting that counts from the start on
// A folder of dumps as the first argument, an empty one for the payload's files as the second.
#include <math.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdlib.h>
#include <sys/types.h>
#include "engine_scan.h"
#include "engine_rate.h"
#include "unity_learn.h"
#include "unity_calls.h"
#define EBOOT_TEXT
#include "eboot_map.h"

static char g_out[256], g_said[16384], g_title[16];
static int fails, g_seen;
#define EXPECT(cond, ...) do { if (cond) printf("ok   "); else printf("FAIL "), fails++; printf(__VA_ARGS__); printf("\n"); } while (0)
static void say(const char *fmt, ...) {
  va_list ap;
  const size_t n = strlen(g_said);
  va_start(ap, fmt);
  vsnprintf(g_said + n, sizeof g_said - n, fmt, ap);
  va_end(ap);
  strncat(g_said, "\n", sizeof g_said - strlen(g_said) - 1);
}
#define EBOOT_BASE 0x400000
#define VRF_SAY(...) say(__VA_ARGS__)
#include "vrset_file.h"
static vrset_file g_set;
static uint64_t g_eboot_end;
static uint8_t *g_game;
static int kernel_proc_copyin(pid_t pid, const void *from, uint64_t to, size_t n) { (void)pid; memcpy(g_game + (to - EBOOT_BASE), from, n); return 0; }
static int kernel_proc_copyout(pid_t pid, uint64_t from, void *to, size_t n) { (void)pid; memcpy(to, g_game + (from - EBOOT_BASE), n); return 0; }
static void find_eboot_text(pid_t pid) { (void)pid; }
static uint64_t mono_ms(void) { return 0; }
static uint32_t g_profile;
static uint32_t profile_for(const char *tid) { (void)tid; return g_profile; }
/* OUT_DIR is a literal in the payload: the parts below join it to their paths */
static const char *out(const char *path) {
  static char full[4][400];
  static int at;
  if (strncmp(path, "/tgovr-test", 11))
    return path;
  at = (at + 1) % 4;
  snprintf(full[at], sizeof full[at], "%s%s", g_out, path + 11);
  return full[at];
}
#define OUT_DIR "/tgovr-test"
#define fopen(path, mode) fopen(out(path), mode)
#define mkdir(path, mode) mkdir(out(path), mode)
#include "graphics_start_src.inc"
#undef fopen
#undef mkdir

static float g_scale;
static void set_render_scale(float s) { g_scale = s; }

static const char *text_in(const char *name) {
  static char path[400], text[64];
  snprintf(path, sizeof path, "%s/titles/%s/%s", g_out, g_title, name);
  FILE *f = fopen(path, "r");
  const size_t n = f ? fread(text, 1, sizeof text - 1, f) : 0;
  text[n] = 0;
  if (f)
    fclose(f);
  return text;
}

/* a start of this game with these settings */
static int start(const char *dumps, const char *id, int set, float v) {
  static pid_t pid;
  char path[512];
  snprintf(path, sizeof path, "%s/%s/eboot.bin", dumps, id);
  g_game = eboot_map(path);
  if (!g_game)
    return 0;
  const struct es_mem m = text_of(path, g_game);
  g_eboot_end = EBOOT_BASE + m.size;
  snprintf(g_title, sizeof g_title, "%s", id);
  g_said[0] = 0;
  char dir[400];
  snprintf(dir, sizeof dir, "%s/titles", g_out), mkdir(dir, 0777);
  snprintf(dir, sizeof dir, "%s/titles/%s", g_out, id), mkdir(dir, 0777);
  vrf_open(&g_set, dir, VRSET_PS4, 0);
  if (set >= 0) {
    float want[VRSET_N];
    vrset_defaults(want);
    want[set] = v;
    vrf_save(&g_set, want);
    vrf_open(&g_set, dir, VRSET_PS4, 0);
  } else {
    char ini[420];
    snprintf(ini, sizeof ini, "%s/vr.ini", dir), remove(ini);
    vrf_open(&g_set, dir, VRSET_PS4, 0);
  }
  engine_patch(++pid);
  return 1;
}

/* the scale Beat Saber's SetRenderScale gets when the game asks for 1.4 */
static float asked(float game) {
  const uint64_t fn = 0x9cf800;
  struct es_mem m = {g_game, 0, g_eboot_end - EBOOT_BASE};
  uint64_t calls[8];
  eboot_stub(g_game, fn, (void *)set_render_scale);
  static uint64_t site; /* one of its calls, wherever it goes now */
  if (!site)
    site = es_calls(&m, fn, calls, 8) ? calls[0] : 0;
  const uint64_t to = site + 5 + (uint64_t)(int64_t)es_i32(g_game + site + 1);
  g_scale = -1;
  ((void (*)(float))(g_game + to))(game);
  return g_scale;
}

int main(int argc, char **argv) {
  const char *dumps = argc > 1 ? argv[1] : "dumps/games";
  snprintf(g_out, sizeof g_out, "%s", argc > 2 ? argv[2] : ".");
  static const struct { const char *id, *what, *engine; int gx; } k[] = {
      {"CUSA04179", "Farpoint", "unreal\n", GX_UNREAL}, {"CUSA13643", "Tetris Effect", "unreal\n", GX_UNREAL},
      {"CUSA12878", "Beat Saber", "unity\n", GX_UNITY}, {"CUSA12392", "Astro Bot", "other\n", GX_NONE}, {"CUSA15089", "Squadrons", "other\n", GX_NONE}};
  for (unsigned i = 0; i < sizeof k / sizeof k[0]; i++)
    if (start(dumps, k[i].id, -1, 0)) {
      g_seen++;
      EXPECT(!strcmp(text_in("engine.txt"), k[i].engine) && gx_engine(&g_engine.in) == k[i].gx && !g_engine.ue4_pct && !g_set.trial,
             "%s: %.*s for the app, nothing on trial", k[i].what, (int)strlen(k[i].engine) - 1, k[i].engine);
      int tracker = 0; /* core/unity_calls.h on a real game: Unity's VR functions by name, none in another engine */
      for (int c = 0; c < g_uc_n; c++)
        tracker |= !strcmp(g_uc[c].name, "Tracker.RegisterTrackedDevice");
      EXPECT(k[i].gx == GX_UNITY ? g_uc_n > 50 && g_uc_n < UC_MAX && tracker : !g_uc_n, "%s: %d of Unity's VR functions by name", k[i].what, g_uc_n);
    }
  /* before anything is patched: where one of Beat Saber's calls is */
  char path[512];
  snprintf(path, sizeof path, "%s/CUSA12878/eboot.bin", dumps);
  g_game = eboot_map(path);
  if (g_game) {
    g_eboot_end = EBOOT_BASE + text_of(path, g_game).size;
    EXPECT(asked(1.4f) == 1.4f, "Beat Saber asks for 1.4 by itself");
    static const struct { float drawn, one, two; const char *what; } s[] = {
        {0, 2.1f, 2.1f, "as it is, in a game seen drawing a texture per eye: 1.5 times, up to 2.1"}, {0.7f, 0.98f, 1.26f, "70%"}, {0.85f, 1.19f, 1.53f, "85%"},
        {1, 1.4f, 1.8f, "100%: its own"}, {1.2f, 1.68f, 2.1f, "120%"}, {1.4f, 1.96f, 2.1f, "140%"}, {1.7f, 2.38f, 2.5f, "170%: up to 2.5"}};
    start(dumps, "CUSA12878", -1, 0);
    EXPECT(asked(1.4f) == 1.4f, "a game not seen drawing in VR yet: its own size (core/unity_learn.h)");
    g_profile = UL_PROFILE_PER_EYE;
    for (unsigned i = 0; i < sizeof s / sizeof s[0]; i++) {
      start(dumps, "CUSA12878", s[i].drawn ? VRSET_DRAWN : -1, s[i].drawn);
      const float one = asked(1.4f), two = asked(1.8f);
      EXPECT(fabsf(one - s[i].one) < 1e-5f && fabsf(two - s[i].two) < 1e-5f && g_engine.unity_raised == (s[i].drawn == 0) && (g_set.trial == 2) == (s[i].drawn != 0),
             "Picture size %s: 1.4 -> %.2f, 1.8 -> %.2f%s", s[i].what, one, two, s[i].drawn ? ", on trial" : "");
    }
    g_profile = UL_PROFILE_PER_EYE | UL_PROFILE_OWN_SIZE;
    start(dumps, "CUSA12878", -1, 0);
    EXPECT(asked(1.4f) == 1.4f, "a game learned to keep its own size: kept");
    start(dumps, "CUSA12878", VRSET_DRAWN, 1.2f);
    EXPECT(fabsf(asked(1.4f) - 1.68f) < 1e-5f, "unless its player asks for another");
    g_profile = 0;
    start(dumps, "CUSA12878", VRSET_SHADOWS, 1);
    EXPECT(g_set.trial == 1, "shadows: on trial only from its first picture in VR");
    start(dumps, "CUSA12878", VRSET_FILTERING, 3);
    EXPECT(g_set.trial == 2 && strlen(text_in("vr-trial.txt")) >= 10 && text_in("vr-trial.txt")[9] == 't', "texture filter: from its start, the mark is written");
    char dir[400];
    snprintf(dir, sizeof dir, "%s/titles/CUSA12878", g_out);
    vrf_open(&g_set, dir, VRSET_PS4, 0);
    EXPECT(g_set.left_off && !g_set.v[VRSET_FILTERING], "the game never got to VR: off at the next start");
  }
  if (start(dumps, "CUSA04179", VRSET_DRAWN, 1.4f)) {
    EXPECT(g_engine.ue4_n && !g_engine.ue4_pct && g_set.trial == 1 && strstr(g_said, "140% of its own"), "Farpoint: its picture size is the agent's, once it is in VR");
  }
  if (!g_seen)
    printf("skip: test_graphics_start (no dumped games)\n");
  else
    printf("%s: test_graphics_start (%d games)\n", fails ? "FAIL" : "ok", g_seen);
  return fails != 0;
}
