/* Where a game's threads block: its sleeps, condition waits, semaphore and event-flag waits are
 * timed per call site (which function, called from where), and the sites with the most time are
 * logged every 10 s while it runs in VR. A frame loop held up by something the PS VR stack used to
 * provide shows as one site with a frame's worth of waiting per frame.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "vr2.h"
#include "hooks_decl.h"

enum { W_USLEEP, W_NANOSLEEP, W_CONDWAIT, W_CONDTIMED, W_PCONDWAIT, W_PCONDTIMED, W_SEMA, W_EFLAG, W_N };
static const char *const k_names[W_N] = {"sceKernelUsleep",         "nanosleep",
                                         "scePthreadCondWait",      "scePthreadCondTimedwait",
                                         "pthread_cond_wait",       "pthread_cond_timedwait",
                                         "sceKernelWaitSema",       "sceKernelWaitEventFlag"};
#define SITES 96
static struct {
  volatile u64 key; /* return address | function << 56 */
  volatile u64 up;  /* the caller's own return address (engines wrap their waits) */
  volatile u64 calls, us, arg;
} g_site[SITES];

static void account(int fn, u64 from, u64 up, u64 us, u64 arg) {
  u64 key = from | ((u64)fn << 56);
  for (int i = 0; i < SITES; i++) {
    u64 k = g_site[i].key;
    if (!k && __atomic_compare_exchange_n(&g_site[i].key, &k, key, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
      g_site[i].up = up;
      k = key;
    }
    if (k == key && g_site[i].up != up)
      continue; /* same wrapper, another caller: its own entry */
    if (k == key) {
      __atomic_fetch_add(&g_site[i].calls, 1, __ATOMIC_RELAXED);
      __atomic_fetch_add(&g_site[i].us, us, __ATOMIC_RELAXED);
      g_site[i].arg = arg;
      return;
    }
  }
}

static void report(u64 now) {
  static volatile u64 last;
  u64 l = last;
  if (!l) {
    last = now;
    return;
  }
  if (now - l < 10000000 || !__atomic_compare_exchange_n(&last, &l, now, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
    return;
  for (int shown = 0; shown < 8; shown++) {
    int best = -1;
    for (int i = 0; i < SITES; i++)
      if (g_site[i].key && g_site[i].us && (best < 0 || g_site[i].us > g_site[best].us))
        best = i;
    if (best < 0 || g_site[best].us < 200000)
      break;
    u64 key = g_site[best].key, from = key & ((1ull << 56) - 1), up = g_site[best].up;
    const char *mod, *umod;
    u64 base = vr2_module_of(from, &mod), ubase = vr2_module_of(up, &umod);
    LOG("block: %s from %s+0x%lx (caller %s+0x%lx): %lu calls, %lu ms (arg 0x%lx)", k_names[key >> 56], mod,
        (unsigned long)(from - base), umod, (unsigned long)(up - ubase), (unsigned long)g_site[best].calls,
        (unsigned long)(g_site[best].us / 1000), (unsigned long)g_site[best].arg);
    g_site[best].us = 0;
    g_site[best].calls = 0;
  }
  for (int i = 0; i < SITES; i++)
    g_site[i].us = g_site[i].calls = 0;
}

/* Waits still going on. The totals above count a call as it ends, so a thread held on a wait that
 * never returns isn't in them, and they stop when the game leaves VR: Squadrons ended its
 * reprojection, called nothing more and its Heartbeat thread crashed (report 33), with no line on
 * where its threads were. Every wait is noted as it starts, VR or not, and waitprof_stalls() lists
 * the long ones when the game stops handing over frames (vr2.c). */
#define FLY 128
static struct {
  volatile u64 thread; /* scePthreadSelf; 0 = a free slot */
  u64 since, from, up, arg;
  u32 fn;
} g_fly[FLY];
static volatile u32 g_fly_full;

int waitprof_enter(int fn, u64 from, u64 up, u64 arg) {
  u64 self = (u64)scePthreadSelf(), at = now_us();
  for (u32 k = 0, i = (u32)(self >> 6) % FLY; k < FLY; k++, i = (i + 1) % FLY) {
    u64 free = 0;
    if (g_fly[i].thread == 0 &&
        __atomic_compare_exchange_n(&g_fly[i].thread, &free, self, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
      g_fly[i].since = at, g_fly[i].from = from, g_fly[i].up = up, g_fly[i].arg = arg, g_fly[i].fn = (u32)fn;
      return (int)i;
    }
  }
  __atomic_fetch_add(&g_fly_full, 1, __ATOMIC_RELAXED);
  return -1;
}

void waitprof_leave(int slot) {
  if (slot >= 0)
    __atomic_store_n(&g_fly[slot].thread, 0, __ATOMIC_RELEASE);
}

/* Every wait going on for at least min_us: which thread, in what, called from where, for how long. */
void waitprof_stalls(u64 min_us, const char *why) {
  u64 now = now_us();
  u32 n = 0;
  LOG("stall: %s; the game's threads waiting %lu ms or more:", why, (unsigned long)(min_us / 1000));
  for (int i = 0; i < FLY; i++) {
    u64 thread = g_fly[i].thread, since = g_fly[i].since;
    if (!thread || since > now || now - since < min_us)
      continue;
    char name[32] = {0};
    if (scePthreadGetname((void *)thread, name) != 0)
      name[0] = '?';
    name[31] = 0;
    const char *mod, *umod;
    u64 from = g_fly[i].from, up = g_fly[i].up, base = vr2_module_of(from, &mod), ubase = vr2_module_of(up, &umod);
    LOG("stall:   %s waits in %s from %s+0x%lx (caller %s+0x%lx) for %lu ms (arg 0x%lx)", name,
        g_fly[i].fn < W_N ? k_names[g_fly[i].fn] : g_fly[i].arg == (u64)g_vr.flip_eq ? "sceKernelWaitEqueue [flip]"
                                                                                  : "sceKernelWaitEqueue",
        mod, (unsigned long)(from - base), umod,
        (unsigned long)(up - ubase), (unsigned long)((now - since) / 1000), (unsigned long)g_fly[i].arg);
    n++;
  }
  LOG("stall: %u waiting%s", n, g_fly_full ? " (some waits weren't noted: the table was full)" : "");
  flip_trace_report();
}

typedef s64 (*fn6)(u64, u64, u64, u64, u64, u64);
#define TIMED(fn, name, argexpr)                                                                    \
  s64 h_##name(u64 a, u64 b, u64 c, u64 d, u64 e, u64 f) {                                          \
    u64 t0 = now_us();                                                                              \
    u64 *fp = (u64 *)__builtin_frame_address(0), *cf = (u64 *)fp[0];                                \
    u64 up = cf && !((u64)cf & 7) && (u64)cf - (u64)fp < 0x100000 ? cf[1] : 0;                      \
    int slot = waitprof_enter(fn, (u64)__builtin_return_address(0), up, (u64)(argexpr));            \
    s64 rc = ((fn6)orig_##name)(a, b, c, d, e, f);                                                  \
    waitprof_leave(slot);                                                                           \
    if (g_vr.vr_active) {                                                                           \
      u64 t1 = now_us();                                                                            \
      account(fn, (u64)__builtin_return_address(0), up, t1 - t0, (u64)(argexpr));                   \
      report(t1);                                                                                   \
    }                                                                                               \
    return rc;                                                                                      \
  }
TIMED(W_USLEEP, sceKernelUsleep, a)
TIMED(W_NANOSLEEP, nanosleep, a ? ((u64 *)a)[0] * 1000000 + ((u64 *)a)[1] / 1000 : 0)
TIMED(W_CONDWAIT, scePthreadCondWait, a)
TIMED(W_CONDTIMED, scePthreadCondTimedwait, c)
TIMED(W_PCONDWAIT, pthread_cond_wait, a)
TIMED(W_PCONDTIMED, pthread_cond_timedwait, a)
TIMED(W_SEMA, sceKernelWaitSema, c ? *(u32 *)c : 0)
TIMED(W_EFLAG, sceKernelWaitEventFlag, b)
