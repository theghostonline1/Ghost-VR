// SPDX-License-Identifier: GPL-3.0-or-later
// The payload's way into a game before its entry point (main.c inject_at_entry and its traps, extracted by run.sh) on a
// simulated PS5 that starts games as the reports' logs have it: libkernel binds the imports once more, the game's own
// malloc asks for its direct memory and makes its pool, and then
//  - a newer Unreal game (Densha de GO 175 310 586, Wraith 522, Kill It With Fire 509) signs in its crash handler, which
//    never returns while the game is traced: libkernel asks mdbg_service(12) again and again, each answered EINTR;
//  - an older one (Creed, CUSA15302) goes on to its entry point.
// Built twice: OLD is 1.4.1's main.c, where the first kind never gets the agent.
#include <errno.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>

static int fails, checks;
#define EXPECT(what, cond) do { checks++; if (!(cond)) { printf("FAIL %s (line %d)\n", what, __LINE__); fails++; } } while (0)
static char g_log[1 << 16];
static void say(const char *f, ...) {
  va_list ap;
  size_t n = strlen(g_log);
  va_start(ap, f), vsnprintf(g_log + n, sizeof g_log - n - 2, f, ap), va_end(ap), strcat(g_log, "\n");
}
struct reg { uint64_t r_rax, r_rsi, r_rdx, r_rbp, r_rip; };
typedef int lwpid_t;
static pid_t pt_tid;

/* -- the game's process ---------------------------------------------------------------------------------------- */
#define ENTRY 0x3d513f0ull
enum { GET_SIZE, AVAILABLE, EXPAND, HANDLER, NSLOT };
static struct import_slot { char nid[12]; uint64_t slot; int module; } g_tab[NSLOT] = {
    {"pO96TwzOm5E", 0x6000000}, {"C0f7TJcbfac", 0x6000008}, {"qCSfqDILlns", 0x6000010}, {"8zLSfEfW5AU", 0x6000018}};
static struct import_slot *g_slots = g_tab;
static int g_nslots = NSLOT;
static uint64_t g_unresolved = 0x7ff000000ull;
static const uint64_t k_real[NSLOT] = {0x8000178b0, 0x800019b50, 0x80001a800, 0x800012b80};
#define DMEM_AVAILABLE 0xc0208016u
#define DMEM_POOL_EXPAND 0xc020a801u
#define SYS_IOCTL 54
static struct {
  int newer, late;      /* signs its handler in before the entry point; we came after the second binding */
  int at;               /* where in its start it is */
  uint64_t slot[NSLOT]; /* the import table in its memory */
  uint8_t entry;        /* the byte at its entry point */
  struct reg r;
  uint64_t pool[4], question[2];
  int running, traced, pending, gone;
  unsigned loops;
} G;
static uint64_t g_ms; /* the clock */
static uint64_t mono_ms(void) { return g_ms; }
static int sim_usleep(unsigned us) { static unsigned left; left += us < 1000 ? 1000 : us; g_ms += left / 1000, left %= 1000; return 0; }
#define usleep sim_usleep

/* the next stop of the game: a system call's entry (traced), a signal, or none while it loops untraced */
static int stop_at(int sig, uint64_t rip) { G.r.r_rip = rip; return sig; }
static int call(int k, int next) { /* through the import table: a trap there faults */
  if (G.slot[k] < 0x100000000ull)
    return stop_at(SIGSEGV, G.slot[k]);
  G.at = next;
  return 0;
}
static int sys(uint32_t req, void *arg, int next) {
  G.at = next;
  if (!G.traced)
    return 0;
  g_ms += 2; /* what a traced call costs */
  G.r.r_rax = req ? SYS_IOCTL : 0x249, G.r.r_rsi = req, G.r.r_rdx = (uint64_t)arg;
  return stop_at(SIGTRAP, 0x800000b50);
}
static int run(void) {
  for (int s = 0;;) {
    switch (G.at) {
    case 0: s = sys(0, 0, 1); break; /* libkernel's own */
    case 1: s = sys(0, 0, 2); memcpy(G.slot, k_real, sizeof k_real); break; /* binds every import again */
    case 2: s = call(GET_SIZE, 3); break;
    case 3: s = call(AVAILABLE, 4); break;
    case 4: s = sys(DMEM_AVAILABLE, G.question, 5); break;
    case 5: s = call(EXPAND, 6); break;
    case 6: G.pool[0] = 0x145ff0000; s = sys(DMEM_POOL_EXPAND, G.pool, G.newer ? 7 : 9); break;
    case 7: s = call(HANDLER, 8); break;
    case 8: /* mdbg_service(12) until it isn't EINTR; the console closes a game that hasn't started in 43 s */
      if (G.traced)
        G.loops++, s = sys(0, 0, 8);
      else
        return 0;
      break;
    case 9:
      if (G.entry == 0xcc)
        return G.at = 10, stop_at(SIGTRAP, ENTRY + 1);
      G.at = 10;
      break;
    default: return 0;
    }
    if (s)
      return s;
    if (g_ms > 43000)
      return G.gone = 1, 0;
  }
}
static int go(int traced) { G.running = 1, G.traced = traced, G.pending = run(); return 0; }
static int pt_to_sce(pid_t pid, int sig) { return go(1); }
static int pt_continue(pid_t pid, int sig) { return go(0); }
static pid_t sim_waitpid(pid_t pid, int *st, int how) {
  if (G.gone || (G.running && !G.pending && g_ms > 43000))
    return errno = ECHILD, G.gone = 1, -1;
  if (!G.running || !G.pending)
    return 0;
  *st = G.pending << 8 | 0x7f, G.pending = 0, G.running = 0;
  return pid;
}
#define waitpid sim_waitpid
#define kill(pid, sig) 0
static pid_t pt_event_lwp(pid_t pid) { return 101; }
static int pt_getregs(pid_t pid, struct reg *r) { *r = G.r; return 0; }
static int pt_setregs(pid_t pid, const struct reg *r) { G.r = *r; return 0; }
static int pt_lwps(pid_t pid, lwpid_t *out, int max) { out[0] = 101; return 1; }
static int pt_copyout(pid_t pid, uint64_t a, void *b, size_t n) {
  if (a == ENTRY && n == 1) return *(uint8_t *)b = G.entry, 0;
  for (int k = 0; k < NSLOT; k++)
    if (a == g_tab[k].slot && n == 8) return memcpy(b, &G.slot[k], 8), 0;
  if (a == (uint64_t)G.pool) return memcpy(b, G.pool, n), 0;
  return memset(b, 0, n), 0;
}
static int pt_copyin(pid_t pid, const void *b, uint64_t a, size_t n) {
  if (a == ENTRY && n == 1) return G.entry = *(const uint8_t *)b, 0;
  for (int k = 0; k < NSLOT; k++)
    if (a == g_tab[k].slot && n == 8) return memcpy(&G.slot[k], b, 8), 0;
  return -1;
}

/* -- the rest of the payload ------------------------------------------------------------------------------------ */
#define OUT_DIR "/nonexistent"
static uint64_t eboot_entry(void) { return ENTRY; }
static int slots_bound(pid_t pid) { return 1; }
static int read_game_imports(pid_t pid) { return 0; }
static void log_big_maps(pid_t pid) {}
static void find_eboot_text(pid_t pid) {}
static uint64_t g_hold;
#define HOLD_TOP 0x2000000ull
#define HOLD_HANDS 0x4000000ull
static int asks_available_dmem(const struct reg *r) { return r->r_rax == SYS_IOCTL && (uint32_t)r->r_rsi == DMEM_AVAILABLE; }
static int g_narrowed;
static void narrow_question(pid_t pid, const struct reg *r) { g_narrowed++; }
static int g_loaded; /* where the game was when the agent went in */
static int load_agent(pid_t pid) { g_loaded = G.at + 1; return 0; }
#include "entry_handler_src.inc"

static int start(int newer, int late) {
  memset(&G, 0, sizeof G), g_ms = 0, g_log[0] = 0, g_loaded = g_narrowed = 0, pt_tid = 0, g_nmt = 0;
  G.newer = newer, G.late = late, G.entry = 0x55, G.at = late ? 2 : 0;
  memcpy(G.slot, k_real, sizeof k_real); /* the kernel has bound them once */
  return inject_at_entry(137, 5000);
}
static int clean(void) { return G.entry == 0x55 && !memcmp(G.slot, k_real, sizeof k_real); }

int main(void) {
  int rc = start(0, 0);
  EXPECT("an older Unreal game (Creed): in at the entry point, its question narrowed", rc == 0 && g_loaded == 11 && g_narrowed == 1 && G.r.r_rip == ENTRY);
  EXPECT("nothing of ours left in its memory", clean());
  EXPECT("in well under a second", g_ms < 1000);

  rc = start(1, 0);
  printf("a newer Unreal game (Densha de GO): %s after %llu ms, %u calls in its handler's loop\n", rc == 0 ? "the agent is in" : "the agent never got in", (unsigned long long)g_ms, G.loops);
#ifdef OLD
  EXPECT("1.4.1: never in, the console closes it", rc != 0 && !g_loaded && g_ms > 40000);
#else
  EXPECT("in at the call that signs its crash handler in, its question narrowed", rc == 0 && g_loaded == 8 && g_narrowed == 1 && strstr(g_log, "signs in the game's crash handler"));
  EXPECT("which then goes on to the real one, untraced by us", G.r.r_rip == k_real[HANDLER] && G.loops == 0);
  EXPECT("nothing of ours left in its memory", clean());
  EXPECT("in well under a second", g_ms < 1000);
#endif

  /* attached after the second binding (Creed 486): the first memory call is the place, for both */
  for (int newer = 0; newer < 2; newer++) {
    rc = start(newer, 1);
    EXPECT("attached late: in at the first memory call, as before", rc == 0 && g_loaded == 3 && G.r.r_rip == k_real[GET_SIZE] && clean());
  }
  if (fails)
    return printf("%stest_entry_handler: %d of %d FAILED\n", g_log, fails, checks), 1;
  return printf("test_entry_handler: %d ok\n", checks), 0;
}
