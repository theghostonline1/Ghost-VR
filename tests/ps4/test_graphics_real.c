// SPDX-License-Identifier: GPL-3.0-or-later
// The Graphics settings against the engines themselves: the agent's own graphics.c and engine.c on dumped PS4 PS VR games
// (decrypted ELFs kept outside git: skipped without them), with what the payload finds in their code (engine_rate.h).
//  - Unreal (Farpoint, Batman, Moss, Tetris Effect): the game's own console manager is made by the game's own code, its
//    own start-up code registers its variables (r.ShadowQuality ... with the types and defaults the engine gives them),
//    and every choice of every setting goes through the game's own FindConsoleVariable, GetFloat and Set.
//  - Unity (Beat Saber): its own QualitySettings functions, on a quality settings object laid out as they read it.
// No game runs: imports answer 0, but for the few that have to work.
// A folder of dumps as the argument: <folder>/<TITLEID>/eboot.bin.
#include <stdarg.h>
#include "agent.h"
#include "vr2.h"
#include <math.h>
#include <setjmp.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ucontext.h>

static int fails, g_seen;
#define EXPECT(cond, ...) do { if (cond) printf("ok   "); else printf("FAIL "), fails++; printf(__VA_ARGS__); printf("\n"); } while (0)
static char g_said[65536];
void agent_log(const char *fmt, ...) {
  va_list ap;
  char line[512];
  va_start(ap, fmt);
  vsnprintf(line, sizeof line, fmt, ap);
  va_end(ap);
  if (strlen(g_said) + strlen(line) + 2 < sizeof g_said)
    strcat(strcat(g_said, line), "\n");
}
static u64 g_clock = 50000000;
static u64 time_stub(void) { return g_clock; }
static int usleep_stub(u32 us) { g_clock += us; return 0; }
static void *self_stub(void) { return (void *)7; }
int (*sceKernelUsleep)(u32) = (int (*)(u32))usleep_stub;
u64 (*sceKernelGetProcessTime)(void) = time_stub;
void *(*scePthreadSelf)(void) = self_stub;
struct vr_state g_vr;
struct agent_header tgovr_hdr;
struct agent_shared g_shared;
struct astro_cfg g_astro;
vrset_live g_vrset;
u64 gen1_refresh_us(void) { return 0; }

#include "engine.c"
#include "graphics.c"
#include "engine_rate.h"
#include "vrmenu.h"
#define EBOOT_TEXT
#include "eboot_map.h"

/* ---------------------------------------------------------------- what the game's code asks of the system */
static u64 w_len(const u16 *a) { u64 n = 0; while (a[n]) n++; return n; }
static int w_case(int c, int to) { return to == 2 && c >= 'a' && c <= 'z' ? c - 32 : to == 1 && c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int w_upper(int c) { return w_case(c, 2); }
static int w_lower(int c) { return w_case(c, 1); }
static void narrow(const u16 *t, char a[64]) {
  int n = 0;
  for (; t[n] && n < 63; n++)
    a[n] = t[n] < 128 ? (char)t[n] : '?';
  a[n] = 0;
}
static double w_double(const u16 *t, const u16 **end) { char a[64], *e; narrow(t, a); double v = strtod(a, &e); if (end) *end = t + (e - a); return v; }
static float w_float(const u16 *t, const u16 **end) { return (float)w_double(t, end); }
static long w_long(const u16 *t, const u16 **end, int base) { char a[64], *e; narrow(t, a); long v = strtol(a, &e, base); if (end) *end = t + (e - a); return v; }
static float w_stof(const u16 *t, const u16 **end, long exp) { (void)exp; return w_float(t, end); }
static double w_stod(const u16 *t, const u16 **end, long exp) { (void)exp; return w_double(t, end); }
static u64 w_stoull(const u16 *t, const u16 **end, int base) { return (u64)w_long(t, end, base); }
static int w_cmp(const u16 *a, const u16 *b) { while (*a && *a == *b) a++, b++; return *a < *b ? -1 : *a > *b; }
static int w_ncmp(const u16 *a, const u16 *b, u64 n) { for (; n && *a && *a == *b; n--) a++, b++; return !n ? 0 : *a < *b ? -1 : *a > *b; }
static u16 *w_cpy(u16 *d, const u16 *s) { memcpy(d, s, 2 * w_len(s) + 2); return d; }
static u16 *w_ncpy(u16 *d, const u16 *s, u64 n) { u64 i = 0; for (; i < n && s[i]; i++) d[i] = s[i]; for (; i < n; i++) d[i] = 0; return d; }
static int once_begin(volatile char *g) { return !*g; }
static void once_end(volatile char *g) { *g = 1; }
static s16 g_case[3][257]; /* the library's own tables: _Getptolower, _Getptoupper, _Getpctype */
static s16 *lower_table(void) { return g_case[0] + 1; }
static s16 *upper_table(void) { return g_case[1] + 1; }
static s16 *kind_table(void) { return g_case[2] + 1; }
static const struct { const char *nid; void *fn; } k_imports[] = {
    {"3GPpjQdAMTw", once_begin}, {"9rAeANT2tyE", once_end}, {"1uJgoVq3bQU", lower_table}, {"rcQCUr0EaRU", upper_table}, {"sUP1hBaouOw", kind_table},
    {"WkkeywLJcgU", w_len}, {"DbEnA+MnVIw", w_case}, {"1uf1SQsj5go", w_upper}, {"J3J1T9fjUik", w_lower}, {"pNtJdE3x49E", w_cmp},
    {"E8wCoUEbfzk", w_ncmp}, {"FM5NPnLqBc8", w_cpy}, {"0nV21JjYCH8", w_ncpy}, {"Q3VBxCXhUHs", memcpy}, {"+P6FRGH4LfA", memmove},
    {"8zTFvBIAIN8", memset}, {"DfivPArhucg", memcmp}, {"j4ViWNHEgww", strlen}, {"Ovb2dSJOAuE", strcmp}, {"7-a7sBHeUQ8", w_double},
    {"7SXNu+0KBYQ", w_float}, {"d3dMyWORw8A", w_long}, {"5AYcEn7aoro", w_stoull}, {"34nH7v2xvNQ", w_long}, {"DAbZ-Vfu6lQ", w_stoull},
    {"GUuiOcxL-r0", w_stof}, {"4nRn+exUJAM", w_stod}, {"JhVR7D4Ax6Y", w_stoull}, {"OmDPJeJXkBM", w_stoull},
};
static char g_names[4096][12];
static int g_nnames, g_asked[4096], g_say_imports;
static u8 *g_thunks;
__attribute__((used)) u64 real_import(u64 i, u64 a, u64 b, u64 c) {
  if (!g_asked[i]++ && g_say_imports)
    printf("     import %s(%#llx, %#llx, %#llx)\n", g_names[i], a, b, c);
  return 0;
}
__attribute__((naked)) static void import_call(void) {
  __asm__("push %rbp; mov %rsp, %rbp; and $-16, %rsp; mov %rdx, %rcx; mov %rsi, %rdx; mov %rdi, %rsi; mov %r11, %rdi; "
          "call _real_import; leave; ret");
}
/* any other: a few bytes that say which one was called; as a variable they are just bytes */
static void *import_of(const char *nid) {
  for (unsigned i = 0; i < sizeof k_imports / sizeof k_imports[0]; i++)
    if (!strncmp(k_imports[i].nid, nid, 11))
      return k_imports[i].fn;
  int i = 0;
  while (i < g_nnames && strncmp(g_names[i], nid, 11))
    i++;
  u8 *t = g_thunks + i * 32;
  if (i == g_nnames && i < 4095) {
    const u64 n = (u64)i, fn = (u64)import_call;
    memcpy(g_names[g_nnames++], nid, 11);
    t[0] = 0x49, t[1] = 0xbb, memcpy(t + 2, &n, 8);             /* mov r11, n */
    t[10] = 0xff, t[11] = 0x25, memset(t + 12, 0, 4), memcpy(t + 16, &fn, 8); /* jmp [rip] */
  }
  return t;
}

/* Unreal's GMalloc */
static void *m_malloc(void *t, u64 n, u32 al) { (void)t, (void)al; return calloc(1, n + 64); }
static void *m_realloc(void *t, void *q, u64 n, u32 al) {
  (void)t, (void)al;
  if (!n)
    return free(q), (void *)0;
  return realloc(q, n + 64);
}
static void m_free(void *t, void *q) { (void)t, free(q); }
static u64 m_zero(void) { return 0; }
static u64 g_malloc_vt[32], *g_malloc_obj = g_malloc_vt;

/* code that can't run outside the game gives up here */
static sigjmp_buf g_out;
static volatile int g_guarded;
static u8 *g_base;
static void fault(int sig, siginfo_t *si, void *u) {
  if (g_say_imports) {
    const u64 at = (u64)((ucontext_t *)u)->uc_mcontext->__ss.__rip - (u64)g_base;
    printf("     signal %d at %#llx, address %p\n", sig, at, si->si_addr);
    u64 *bp = (u64 *)((ucontext_t *)u)->uc_mcontext->__ss.__rbp;
    for (int i = 0; i < 6 && (u64)bp > 0x10000 && !((u64)bp & 7); i++, bp = (u64 *)bp[0])
      printf("       from %#llx\n", bp[1] - (u64)g_base);
  }
  if (g_guarded)
    siglongjmp(g_out, sig);
  _exit(99);
}
static int guarded(void (*fn)(void)) {
  g_guarded = 1;
  const int sig = sigsetjmp(g_out, 1);
  if (!sig)
    fn();
  g_guarded = 0;
  return !sig;
}

static uint8_t g_stack_room[1 << 20];

/* what the payload does at the game's start (main.c engine_find) */
static struct engine_in found_in(const struct es_mem *m) {
  struct engine_in in;
  memset(&in, 0, sizeof in);
  in.size = sizeof in;
  if (!er_ue4_console(m, &in.con))
    memset(&in.con, 0, sizeof in.con);
  er_unity_graphics(m, &in);
  return in;
}

static void fresh(const struct engine_in *in) {
  memset(&g_gx, 0, sizeof g_gx);
  g_engine_in = *in;
  vrset_defaults(g_vrset.v);
  g_vrset.n = VRSET_N;
  g_vr.vr_active = 1, g_vr.frames_in = 1000;
  graphics_boot();
  g_clock += 60000000;
}
static void run(float seconds) {
  for (int i = 0; i < (int)(seconds * 60); i++)
    g_clock += 16667, graphics_tick(1);
}

static void (*g_set_by_code)(u64, const u16 *, u32);
static u64 g_set_var;
static void by_code(void) {
  static const u16 three[] = {'3', 0};
  g_set_by_code(g_set_var, three, 0x08000000);
}

static void unreal_game(const char *id, const char *what, const char *dir, u64 setup, u64 gmalloc, int slot, int realloc_after, u64 blank) {
  char path[512];
  snprintf(path, sizeof path, "%s/%s/eboot.bin", dir, id);
  uint8_t *base = eboot_map(path);
  if (!base)
    return;
  g_seen++, g_base = base;
  struct es_mem m = text_of(path, base);
  struct engine_in in = found_in(&m);
  if (!eboot_relocate(base, path, import_of)) {
    EXPECT(0, "%s: its relocations", what);
    return;
  }
  EXPECT(gx_engine(&in) == GX_UNREAL, "%s: Unreal", what);
  in.con.manager += (u64)base;
  for (int i = 0; i < 32; i++)
    g_malloc_vt[i] = (u64)m_zero;
  for (int i = 0; i < realloc_after; i++) /* (Batman's has a second kind) */
    g_malloc_vt[slot + i] = (u64)m_malloc;
  g_malloc_vt[slot + realloc_after] = (u64)m_realloc, g_malloc_vt[slot + realloc_after + 1] = (u64)m_free;
  eboot_put(base, gmalloc, (u64)&g_malloc_obj, 8);
  if (blank)
    eboot_put(base, blank, (u64)calloc(1, 4096), 8); /* something a part that can't run here would have made */
  const int made = guarded((void (*)(void))(base + setup));
  u64 con = *(u64 *)in.con.manager;
  EXPECT(made && con, "%s: its own console manager, made by its own code", what);
  if (!con)
    return;
  /* the game's own start-up code, as the console runs it: every constructor, in order. Those that need the console give
   * up; the variables are made by the others. */
  const u8 *init = base + 0x20; /* walks .ctors from its end down to the -1 at its start */
  const u64 *ctor = (const u64 *)(init[0x11] == 0x4c ? init + 0x18 + es_i32(init + 0x14) : init + 0x3a + es_i32(init + 0x36));
  int nran = 0, gave_up = 0, there = 0, named = 0;
  for (; *ctor != ~0ull && nran < 60000; ctor--)
    if (*ctor >= (u64)base && *ctor < (u64)base + m.size)
      nran++, gave_up += !guarded((void (*)(void))*ctor);
  g_engine_in = in;
  for (int r = 0; r < GX_UNREAL_N; r++) {
    const u64 s = es_find_string(&m, gx_unreal_rows[r].name, 1), v = cvar_find(gx_unreal_rows[r].name);
    named += s != 0, there += v != 0;
    if (g_say_imports)
      printf("     %-45s %s %g\n", gx_unreal_rows[r].name, v ? "is" : s ? "named, not made" : "no", v ? cvar_is(v) : 0);
  }
  EXPECT(there == named && named >= 25, "%s: %d of the table's %d variables are in it, all made by its start-up code (%d parts, %d gave up)", what,
         there, (int)GX_UNREAL_N, nran, gave_up);

  /* every choice of every setting, through the game's own code */
  float was[GX_UNREAL_N];
  int ok = 1, values = 0, back = 1, both = 1;
  const int density = cvar_find("vr.PixelDensity") != 0;
  for (int r = 0; r < GX_UNREAL_N; r++)
    was[r] = cvar_find(gx_unreal_rows[r].name) ? cvar_is(cvar_find(gx_unreal_rows[r].name)) : 0;
  for (int id = 0; id < VRSET_N; id++) {
    float x;
    const char *w;
    int wn;
    if (!gx_in(GX_UNREAL, id) || !(vrset_defs[id].sides & VRSET_PS4))
      continue;
    for (int c = 1; vrm_choice(&vrset_defs[id], c, &x, &w, &wn); c++) {
      fresh(&in);
      g_vrset.v[id] = x;
      run(1);
      for (int r = 0; r < GX_UNREAL_N; r++) {
        const gx_unreal_row *row = &gx_unreal_rows[r];
        const u64 v = cvar_find(row->name);
        if (!v)
          continue;
        const int skipped = id == VRSET_DRAWN && density && !strcmp(row->name, "r.ScreenPercentage");
        const float to = row->id == id && !skipped ? gx_want(row->how, row->v, x, vrset_defs[id].def, was[r]) : GX_KEEP;
        const float is = cvar_is(v), want = to == GX_KEEP ? was[r] : to;
        values += to != GX_KEEP;
        if (!gx_near(is, want))
          ok = 0, printf("     %s %.*s: %s is %g, not %g\n", vrset_defs[id].key, wn, w, row->name, is, want);
        /* what its render thread reads: the second of the two copies */
        u64 *vt = object_table(v);
        const u64 pi = ((u64(*)(u64))vt[g_engine_in.con.as_int / 8])(v), pf = ((u64(*)(u64))vt[g_engine_in.con.as_float / 8])(v);
        if (pi || pf)
          both &= pf ? gx_near(((float *)pf)[1], want) : ((s32 *)pi)[1] == (s32)want;
      }
      for (int i = 0; i < VRSET_N; i++)
        g_vrset.v[i] = vrset_defs[i].def;
      g_gx.once = 0;
      run(1);
      for (int r = 0; r < GX_UNREAL_N; r++) {
        const u64 v = cvar_find(gx_unreal_rows[r].name);
        back &= !v || gx_near(cvar_is(v), was[r]);
      }
    }
  }
  EXPECT(ok && values >= 60, "%s: every choice of every setting, through its own Set: %d values, all taken, nothing else changed", what, values);
  EXPECT(both, "%s: its render thread's copies too", what);
  EXPECT(back, "%s: and its own values again after each", what);
  fresh(&in);
  g_vrset.v[VRSET_SHADOWS] = 1;
  run(1);
  const u64 shadow = cvar_find("r.ShadowQuality");
  static const u16 three[] = {'3', 0};
  u64 *vt = object_table(shadow);
  /* as its own code sets one (Moss and Tetris Effect then write a line into a log that can't run here) */
  g_set_by_code = (void (*)(u64, const u16 *, u32))vt[in.con.set / 8], g_set_var = shadow;
  guarded(by_code);
  EXPECT(cvar_is(shadow) == 0, "%s: its own code can't put it back", what);
  ((void (*)(u64, const u16 *, u32))vt[in.con.set / 8])(shadow, three, ER_SET_BY_CONSOLE); /* as a level's console command does */
  const int changed = cvar_is(shadow) == 3;
  run(1);
  const int ours = cvar_is(shadow) == 0;
  g_vrset.v[VRSET_SHADOWS] = 0;
  run(1);
  EXPECT(changed && ours && cvar_is(shadow) == 3, "%s: a level that sets it by command: ours again, and back to the level's", what);
}

/* Beat Saber's QualitySettings as its functions read it: the current level at +0x54, levels of 0x88 bytes at +0x38 */
static int g_reapplied;
static void reapply(int mode, int force) { (void)mode, (void)force, g_reapplied++; }
static void unity_game(const char *dir) {
  char path[512];
  snprintf(path, sizeof path, "%s/CUSA12878/eboot.bin", dir);
  uint8_t *base = eboot_map(path);
  if (!base)
    return;
  g_seen++, g_base = base;
  struct es_mem m = text_of(path, base);
  struct engine_in in = found_in(&m);
  int all = 1;
  for (int i = 0; i < GXU_N; i++)
    all &= in.unity_gfx[i].get && in.unity_gfx[i].set, in.unity_gfx[i].get += (u64)base, in.unity_gfx[i].set += (u64)base;
  EXPECT(gx_engine(&in) == GX_UNITY && all && in.unity_limits, "Beat Saber (Unity): all %d functions by name", GXU_N);
  in.unity_limits += (u64)base;
  static u64 vt[64], object[32];
  static u8 levels[2][0x88];
  for (int i = 0; i < 64; i++)
    vt[i] = (u64)m_zero;
  object[0] = (u64)vt, object[7] = (u64)levels;
  eboot_put(base, 0x152aec8, (u64)object, 8);
  eboot_stub(base, 0x43f5b0, (void *)reapply), eboot_stub(base, 0x43f430, (void *)reapply); /* over every texture there is */
#define AT(l, off) (*(s32 *)(levels[l] + (off)))
#define ATF(l, off) (*(float *)(levels[l] + (off)))
  for (int l = 0; l < 2; l++)
    AT(l, 0x2c) = 2, AT(l, 0x30) = 1, AT(l, 0x38) = 2, ATF(l, 0x3c) = 20 + 30 * l, levels[l][0x6e] = 1, ATF(l, 0x70) = 1 + l, AT(l, 0x60) = 1;
  u8 was[2][0x88];
  memcpy(was, levels, sizeof was);
  fresh(&in);
  run(5);
  EXPECT(!memcmp(was, levels, sizeof was) && !g_reapplied, "nothing set: nothing changed");
  g_vrset.v[VRSET_SHADOWS] = 5, g_vrset.v[VRSET_SHADOWFAR] = 2, g_vrset.v[VRSET_DETAIL] = 1.5f, g_vrset.v[VRSET_REFLECTIONS] = 1, g_vrset.v[VRSET_FILTERING] = 3;
  run(1);
  EXPECT(AT(0, 0x2c) == 2 && AT(0, 0x30) == 3 && AT(0, 0x38) == 4 && ATF(0, 0x3c) == 40 && !levels[0][0x6e] && ATF(0, 0x70) == 1.5f && AT(0, 0x60) == 2 &&
             eboot_get(base, 0x14e773c, 4) == 16 && eboot_get(base, 0x14e7740, 4) == 16,
         "the highest shadows, twice as far, more far detail, no live reflections, 16x: in its own settings");
  g_vrset.v[VRSET_SHADOWS] = 1;
  run(1);
  EXPECT(AT(0, 0x2c) == 0 && AT(0, 0x30) == 1 && AT(0, 0x38) == 2, "shadows off: the rest of them its own");
  *(s32 *)((u8 *)object + 0x54) = 1; /* SetQualityLevel */
  run(1);
  EXPECT(AT(1, 0x2c) == 0 && ATF(1, 0x3c) == 100 && ATF(1, 0x70) == 3 && AT(1, 0x60) == 2, "another quality level: ours on top of its values");
  for (int i = 0; i < VRSET_N; i++)
    g_vrset.v[i] = vrset_defs[i].def;
  run(1);
  EXPECT(!memcmp(was[1], levels[1], 0x88) && eboot_get(base, 0x14e773c, 4) == 9 && eboot_get(base, 0x14e7740, 4) == 16, "and its own again, byte for byte, with Unity's own filtering limits");
}

int main(int argc, char **argv) {
  const char *dir = argc > 1 ? argv[1] : "dumps/games";
  g_say_imports = argc > 2;
  setvbuf(stdout, 0, _IOLBF, 0);
  for (int c = 0; c < 256; c++)
    g_case[0][c + 1] = (s16)w_case(c, 1), g_case[1][c + 1] = (s16)w_case(c, 2);
  g_thunks = mmap(0, 4096 * 32, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANON, -1, 0);
  stack_t ss = {.ss_sp = g_stack_room, .ss_size = sizeof g_stack_room};
  struct sigaction sa = {0};
  sigaltstack(&ss, 0);
  sa.sa_sigaction = fault, sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
  sigaction(SIGSEGV, &sa, 0), sigaction(SIGBUS, &sa, 0), sigaction(SIGILL, &sa, 0), sigaction(SIGTRAP, &sa, 0), sigaction(SIGFPE, &sa, 0);
  unreal_game("CUSA04179", "Farpoint (Unreal 4.14)", dir, 0x33d960, 0x479f1c0, 3, 1, 0);
  unreal_game("CUSA05340", "Batman Arkham VR (Unreal 4)", dir, 0xd82750, 0x4146d98, 4, 2, 0);
  unreal_game("CUSA09760", "Moss (Unreal 4.17)", dir, 0x3266b0, 0x4eeba48, 3, 1, 0);
  unreal_game("CUSA13643", "Tetris Effect (Unreal 4.20)", dir, 0x712770, 0x532eb28, 3, 1, 0x54ff620);
  unity_game(dir);
  if (!g_seen)
    printf("skip: test_graphics_real (no dumped games)\n");
  else
    printf("%s: test_graphics_real (%d games)\n", fails ? "FAIL" : "ok", g_seen);
  return fails != 0;
}
