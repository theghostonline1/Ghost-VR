// SPDX-License-Identifier: GPL-3.0-or-later
// TGOVR's direct memory hooks (vr2.c, the reserve through sceKernelMemoryPoolExpand, extracted by run.sh)
// on a simulated direct memory set up as Skyrim VR's start was (report 265, 13.20, 5468 MB): the game
// asks for 2 MB at exactly 0x200000-0x400000 and that slot is already in use. 0.9.17's code (built with
// -DOLD from 2379bb1) answered with a block from the extra segment, 0x4155c00000, outside the range the
// game asked for (the console logged exactly that, then the game died). Now a slot keeps the kernel's
// answer and the log names the holder; a slot in TGOVR's own PS VR2 hold gets the hold back; a request
// for the whole range still goes to the extra segment as before.
// RESIDENT EVIL 7 as 524 (01.00) and 526 (01.11) logged it on a 5120 MB container: fixed blocks that fill the range
// (core/dmem_learn.h). 1.0.18's code (-DR1018, from adc83e1) fails the last block beside the PS VR2 hold, as 526
// did; now that block fits, the learner's line is logged, and with the learned profile the game's first block goes
// to the extra segment, so the last one fits below the holds and PS VR2 keeps its 32 MB.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
typedef unsigned char u8;
typedef unsigned int u32;
typedef int s32;
typedef long s64;
typedef unsigned long u64;

static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)

/* ---- direct memory: the game's range and the SISR segment after it (offset 0x4000000000 + size) ---- */
static size_t g_total = 0x155c00000ul; /* 5468 MB as Skyrim VR 265; RE7 524/526: 5120 MB */
#define TOTAL g_total
#define EBUSY_ (int)0x80020023
static struct blk { s64 a, b; int type; } g_used[256];
static int g_n;
static s64 g_seg = 0x4000000000l + 0x155c00000l; /* where the kernel put the SISR segment (0: none) */
static int seg_ok(s64 a, s64 b) {
  return (a >= 0 && b <= (s64)TOTAL) || (g_seg && a >= g_seg && b <= g_seg + 0x20000000l);
}
static int busy(s64 a, s64 b) {
  for (int i = 0; i < g_n; i++)
    if (g_used[i].a < b && g_used[i].b > a) return 1;
  return 0;
}
static int sim_alloc(s64 start, s64 end, size_t len, size_t align, int type, s64 *phys) {
  if (!len) return (int)0x80020016; /* as the console: an empty request is invalid */
  if (!align) align = 0x4000;
  for (s64 a = (start + (s64)align - 1) & ~((s64)align - 1); a + (s64)len <= end; a += (s64)align)
    if (seg_ok(a, a + (s64)len) && !busy(a, a + (s64)len)) {
      g_used[g_n++] = (struct blk){a, a + (s64)len, type};
      *phys = a;
      return 0;
    }
  return EBUSY_;
}
/* as the kernel: any part of a block can go back (the reserve gives its bottom back 32 MB at a time) */
static int sim_release(s64 a, size_t len) {
  s64 b = a + (s64)len;
  for (int i = 0; i < g_n; i++)
    if (g_used[i].a <= a && g_used[i].b >= b) {
      struct blk k = g_used[i];
      g_used[i] = g_used[--g_n];
      if (k.a < a) g_used[g_n++] = (struct blk){k.a, a, k.type};
      if (b < k.b) g_used[g_n++] = (struct blk){b, k.b, k.type};
      return 0;
    }
  return -1;
}
static int sim_query(s64 at, int flags, void *info, size_t size) {
  s64 *q = info, best = -1;
  for (int i = 0; i < g_n; i++)
    if (g_used[i].b > at && (best < 0 || g_used[i].a < g_used[best].a)) best = i;
  if (best < 0) return EBUSY_;
  q[0] = g_used[best].a, q[1] = g_used[best].b, q[2] = g_used[best].type;
  return 0;
}
static size_t orig_sceKernelGetDirectMemorySize_f(void) { return TOTAL; }
static void *orig_sceKernelGetDirectMemorySize = orig_sceKernelGetDirectMemorySize_f;
static void *orig_sceKernelAllocateDirectMemory = sim_alloc;
static int pool_expand(s64 s, s64 e, size_t len, size_t align, s64 *phys) { return sim_alloc(s, e, len, align, 0, phys); }
static void *orig_sceKernelMemoryPoolExpand = pool_expand;
#define CALL_ORIG(type, name, ...) (((type)orig_##name)(__VA_ARGS__))
#define CALL_REAL CALL_ORIG /* hooks_decl.h: the same, or the agent's own import when the game has none */
static size_t sceKernelGetDirectMemorySize(void) { return TOTAL; }
static int sceKernelAllocateDirectMemory(s64 s, s64 e, size_t l, size_t al, int t, s64 *p) { return sim_alloc(s, e, l, al, t, p); }
static int sceKernelReleaseDirectMemory(s64 a, size_t l) { return sim_release(a, l); }
static int (*sceKernelDirectMemoryQuery)(s64, int, void *, size_t) = sim_query;
static int sceKernelMapDirectMemory(void **va, size_t len, int prot, int flags, s64 phys, size_t align) {
  static char space[1]; *va = space; return 0;
}
static int sceKernelMunmap(void *va, size_t len) { return 0; }
static int sceKernelAvailableDirectMemorySize(s64 s, s64 e, size_t al, s64 *p, size_t *sz) {
  *p = 0, *sz = TOTAL;
  if (s < 0x4000000000l) return 0;
  *sz = 0; /* in the extra segment: the largest free block */
  for (s64 at = s; at < e;) {
    s64 next = e, after = e;
    for (int i = 0; i < g_n; i++)
      if (g_used[i].b > at && g_used[i].a < next) next = g_used[i].a > at ? g_used[i].a : at, after = g_used[i].b;
    if ((size_t)(next - at) > *sz) *sz = (size_t)(next - at), *p = at;
    at = next == e ? e : after;
  }
  return *sz ? 0 : EBUSY_;
}
static int main_alloc(size_t len, size_t align, int type, s64 *phys) { return sim_alloc(0, (s64)TOTAL, len, align, type, phys); }
static void *orig_sceKernelAllocateMainDirectMemory = main_alloc;
static int sceKernelUsleep(u32 us) { return 0; }
#define memset(p, v, n) ((void)0) /* the simulated mapping holds no bytes */

static char g_log[8192];
static void LOG(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  size_t n = strlen(g_log);
  vsnprintf(g_log + n, sizeof g_log - n, fmt, ap);
  va_end(ap);
  strncat(g_log, "\n", sizeof g_log - strlen(g_log) - 1);
}
#define LOG_FIRST(counter, n, ...) do { if ((counter) < (n)) { (counter)++; LOG(__VA_ARGS__); } } while (0)
#define PROFILE_NO_RESERVE 0x1
#define PROFILE_TAKE_BACK 0x2
#define PROFILE_DMEM_FIRST 0x4
static u32 g_profile;
static u32 vr_profile(void) { return g_profile; }
static struct { int hands; u32 sisr; u64 sisr_base; u32 hand_work; } tgovr_hdr = {1};
static unsigned long vr2_hand_work(void) { return tgovr_hdr.hand_work ? tgovr_hdr.hand_work : 0x3c00000ul; }
static u64 vr2_module_of(u64 from, const char **mod) { *mod = "eboot.bin"; return 0; }

volatile int g_cq_hands_off; /* system.c's: VrHand's queue is the game's */
#include "../../core/dmem_learn.h"
#ifdef OLD
#include "dmem_old.inc"
#elif defined(PREV)
#include "dmem_prev.inc"
#elif defined(R1018)
#include "dmem_1018.inc"
#else
#include "dmem_new.inc"
#endif

static void setup(void) {
  g_n = 0, g_log[0] = 0;
  { __typeof__(g_res) zero = {0}; g_res = zero; } /* memset is a no-op here (the mapping has no bytes) */
  g_used[g_n++] = (struct blk){0x0, 0x400000, 0}; /* the slot's holder: in use before the game's first ask */
  vr2_reserve();
}

/* RESIDENT EVIL 7 (484 EU with hand tracking on, 485/460 US without): it asks its size, takes three blocks,
 * then asks for everything it was told is left but ~7 MB, in one block over its whole range. rc of that block;
 * *keep_out = the PS VR2 hold still held after it. */
static int re7(int hands, int *keep_out, size_t *told_out) {
  tgovr_hdr.hands = hands;
  setup();
  size_t told = h_sceKernelGetDirectMemorySize(), used = 0x400000; /* the slot holder setup() put at 0 */
  s64 phys = 0;
  static const size_t blocks[] = {257088ul << 10, 399360ul << 10, 856064ul << 10};
  for (int i = 0; i < 3; i++) {
    h_sceKernelAllocateDirectMemory(0, (s64)told, blocks[i], 0x200000, 3, &phys);
    used += blocks[i];
  }
  size_t big = (told - used - 0x700000) & ~(size_t)0x1fffff;
  g_log[0] = 0;
  int rc = h_sceKernelAllocateDirectMemory(0, (s64)told, big, 0x200000, 3, &phys);
  *keep_out = g_res.keep != 0;
  *told_out = told;
  tgovr_hdr.hands = 1;
  return rc;
}

/* RE7 on a 5120 MB container as its logs show it: 0x0-0x200000 in use before it asks, four size questions, three
 * type 0 blocks over 0x0-told, an empty one (EINVAL), then the type 3 block of a fixed size. v100: 524's sizes,
 * else 526's. The rc of the last block; *first = where the first block went, *last = where the last one did. */
static int re7_logged(int v100, int hands, u32 profile, s64 *first, s64 *last) {
  static const size_t b111[] = {257088ul << 10, 399360ul << 10, 856064ul << 10, 3723264ul << 10};
  static const size_t b100[] = {257088ul << 10, 392192ul << 10, 861840ul << 10, 3727360ul << 10};
  const size_t *b = v100 ? b100 : b111;
  g_total = 0x140000000ul, g_seg = 0x4000000000l + (s64)g_total;
  tgovr_hdr.hands = hands, g_profile = profile, g_cq_hands_off = 0;
  g_n = 0, g_log[0] = 0;
  { __typeof__(g_res) zero = {0}; g_res = zero; }
  g_used[g_n++] = (struct blk){0x0, 0x200000, 0};
  vr2_reserve();
  size_t told = 0;
  for (int i = 0; i < 4; i++)
    told = h_sceKernelGetDirectMemorySize();
  s64 phys = 0;
  *first = 0, *last = 0;
  for (int i = 0; i < 3; i++) {
    h_sceKernelAllocateDirectMemory(0, (s64)told, b[i], 0x200000, 0, &phys);
    if (i == 0)
      *first = phys;
  }
  h_sceKernelAllocateDirectMemory(0, (s64)told, 0, 0x200000, 0, &phys);
  phys = 0;
  int rc = h_sceKernelAllocateDirectMemory(0, (s64)told, b[3], 0x200000, 3, &phys);
  *last = rc == 0 ? phys : 0;
  return rc;
}
static void restore_skyrim(void) {
  g_total = 0x155c00000ul, g_seg = 0x4000000000l + (s64)g_total, g_profile = 0, tgovr_hdr.hands = 1;
}

int main(void) {
#ifdef R1018
  {
    s64 first, last;
    int rc = re7_logged(0, 0, 0, &first, &last);
    int ok = rc == (int)0x80020023 && strstr(g_log, "with the holds given back -> 0x80020023");
    printf("%s: 1.0.18 fails RE7 01.11's 3723264 KB block with the PS VR2 hold given back (526: 0x%x)\n",
           ok ? "reproduced" : "NOT reproduced", rc);
    return ok ? 0 : 1;
  }
#endif
#ifdef PREV
  {
    int keep = 0;
    size_t told = 0;
    int rc484 = re7(1, &keep, &told);
    int ok484 = rc484 != 0;
    int rc485 = re7(0, &keep, &told);
    int ok485 = rc485 == 0 && !keep;
    printf("%s: 1.0.15 told RE7 %lu MB; with hands its last block fails (0x%x, 484), without it takes the PS VR2 "
           "hold (485/460)\n", ok484 && ok485 ? "reproduced" : "NOT reproduced", told >> 20, rc484);
    return ok484 && ok485 ? 0 : 1;
  }
#endif
  setup();
  EXPECT("reserve at the extra segment's top, as 265 logged", g_res.hidden && g_res.phys == 0x4161c00000l);
  EXPECT("PS VR2 hold at 0x153c00000, hand hold at 0x14fc00000", g_res.keep == 0x153c00000l && g_res.hand_keep == 0x14fc00000l);
#ifndef OLD
  /* 9.x's libSceVrHand asks for 80 MB of work (core/fw hand_work): the hand hold grows to 84 MB below the PS VR2 one */
  tgovr_hdr.hand_work = 0x5000000;
  setup();
  EXPECT("9.x: hand hold of 84 MB at 0x14e800000", g_res.keep == 0x153c00000l && g_res.hand_keep == 0x14e800000l);
  tgovr_hdr.hand_work = 0;
  setup();
#endif
  s64 phys = 0;
  g_log[0] = 0;
  int rc = h_sceKernelAllocateDirectMemory(0x200000, 0x400000, 0x200000, 0x200000, 0, &phys);
  printf("slot 0x200000: rc 0x%x phys 0x%lx\n%s", rc, phys, g_log);
#ifdef OLD
  EXPECT("0.9.17: the slot is answered from the extra segment at 0x4155c00000 (265's line)", rc == 0 && phys == 0x4155c00000l);
  printf("%s: dmem slot (0.9.17 reproduces 265) %d failures\n", fails ? "FAIL" : "PASS", fails);
  return fails != 0;
#else
  EXPECT("a slot keeps the kernel's answer", rc == EBUSY_);
  EXPECT("nothing handed outside the range", !(phys && (phys < 0x200000 || phys >= 0x400000)));
  EXPECT("the log names the holder", strstr(g_log, "in use there 0x0-0x400000 (4096 KB, type 0)") != 0);
  rc = h_sceKernelAllocateDirectMemory(0x400000, 0x600000, 0x200000, 0x200000, 0, &phys);
  EXPECT("the next free slot works", rc == 0 && phys == 0x400000);

  /* a slot inside TGOVR's own PS VR2 hold: the hold goes back and the game gets its slot */
  g_log[0] = 0;
  rc = h_sceKernelAllocateDirectMemory(0x154000000l, 0x154010000l, 0x10000, 0x10000, 3, &phys);
  printf("slot in the hold: rc 0x%x phys 0x%lx\n%s", rc, phys, g_log);
  EXPECT("slot in the PS VR2 hold: named, hold given back, slot allocated",
         rc == 0 && phys == 0x154000000l && g_res.keep == 0 && strstr(g_log, "= the PS VR2 hold"));

  /* an invalid request (RE7 326: 0 KB, 0x80020016): the console's answer, the reserve and the PS VR2 hold kept */
  setup();
  {
    size_t given = g_res.given;
    s64 keep = g_res.keep;
    g_log[0] = 0;
    rc = h_sceKernelAllocateDirectMemory(0, (s64)TOTAL, 0, 0x200000, 0, &phys);
    EXPECT("0 KB: EINVAL as the console says, no reserve given, the PS VR2 hold kept",
           rc == (int)0x80020016 && g_res.given == given && g_res.keep == keep && keep != 0);
  }

  /* the whole range, nothing left in it: the extra segment, as before */
  setup();
  g_used[g_n++] = (struct blk){0x400000, 0x14fc00000l, 0}; /* the game's memory is all in use */
  g_log[0] = 0;
  rc = h_sceKernelAllocateDirectMemory(0, (s64)TOTAL, 0x10000, 0x10000, 3, &phys);
  printf("whole range: rc 0x%x phys 0x%lx\n%s", rc, phys, g_log);
  EXPECT("a whole-range request still spills to the extra segment", rc == 0 && phys >= 0x4155c00000l && phys < 0x4161c00000l);
  EXPECT("the spill line carries the asked range", strstr(g_log, "allocation (0x0-0x155c00000, type 3") != 0);

  /* WipEout 236 / EVEREST 266: nothing where the segment was computed to be. The kernel's launch line says where
   * it is (payload kernel_sisr_say): the reserve goes there, the game keeps its whole size. */
  g_seg = 0x4200000000l;
  tgovr_hdr.sisr = 1, tgovr_hdr.sisr_base = (u64)g_seg;
  setup();
  printf("segment elsewhere:\n%s", g_log);
  EXPECT("the kernel's SISR start is used", g_res.hidden && g_res.phys == g_seg + 0x20000000l - 0x14000000l &&
         strstr(g_log, "SISR segment at 0x4200000000, not 0x4155c00000"));
  /* the same without the kernel's line: the computed place fails, the log says what is free there */
  tgovr_hdr.sisr = 0, tgovr_hdr.sisr_base = 0;
  setup();
  printf("segment elsewhere, unread:\n%s", g_log);
  EXPECT("unread: no hidden reserve, the free memory at the computed place logged",
         !g_res.hidden && strstr(g_log, "mem: free in 0x4155c00000-0x4175c00000: -> 0x"));
  /* no segment, and the kernel said none: logged as such */
  g_seg = 0;
  tgovr_hdr.sisr = 2;
  setup();
  EXPECT("no segment said: logged", !g_res.hidden && strstr(g_log, "no SISR segment that it said"));
  /* the kernel's line agrees with the computed place: as before, no extra line */
  g_seg = 0x4000000000l + (s64)TOTAL;
  tgovr_hdr.sisr = 1, tgovr_hdr.sisr_base = (u64)g_seg;
  setup();
  EXPECT("same place: reserve as 265 logged, no SISR line", g_res.phys == 0x4161c00000l && !strstr(g_log, "SISR"));
  tgovr_hdr.sisr = 0, tgovr_hdr.sisr_base = 0;

  /* RE7 484/485/460: told what it can get, its last block fits beside the holds and PS VR2 keeps its hold */
  {
    int keep = 0;
    size_t told = 0;
    int rc = re7(1, &keep, &told);
    EXPECT("RE7 with hand tracking (484): told the range minus both holds",
           told == TOTAL - RESERVE_HIDE - HAND_HOLD);
    EXPECT("RE7 with hand tracking (484): its last block fits, the PS VR2 hold stays", rc == 0 && keep);
    rc = re7(0, &keep, &told);
    EXPECT("RE7 without hand tracking (485/460): told the range minus the PS VR2 hold", told == TOTAL - RESERVE_HIDE);
    EXPECT("RE7 without hand tracking (485/460): its last block fits, the PS VR2 hold stays", rc == 0 && keep);
  }
  /* a whole-range block that still can't fit: both holds go back, the hand hold last, and hand tracking is off */
  setup();
  {
    s64 phys = 0;
    g_cq_hands_off = 0;
    g_used[g_n++] = (struct blk){0x400000, 0x100000000l, 0}; /* the game's memory below 4 GB in use */
    g_log[0] = 0;
    int rc = h_sceKernelAllocateDirectMemory(0, (s64)TOTAL, 0x155c00000l - 0x100000000l - 0x200000l, 0x200000, 3, &phys);
    printf("whole range with the holds:\n%s", g_log);
    EXPECT("both holds given back for a whole-range block, then it fits", rc == 0 && !g_res.keep && !g_res.hand_keep);
    EXPECT("hand tracking off for the run, its queue the game's", g_cq_hands_off == 1 && strstr(g_log, "hand tracking is off"));
    EXPECT("the retry's result is logged", strstr(g_log, "with the holds given back -> 0x0") != 0);
  }

  /* RE7 526 (01.11, hands off) and 524 (01.00, hands on), first start: the holds go back, the told size with
   * them, and the last block fits; the learner's line is in the log */
  {
    s64 first, last;
    int rc = re7_logged(0, 0, 0, &first, &last);
    printf("RE7 526, first start:\n%s", g_log);
    EXPECT("RE7 526: told 5088 MB as logged", strstr(g_log, "told 5088 MB of 5120") != 0);
    EXPECT("RE7 526: its 3723264 KB block fits once the hold is back (0x5c800000)", rc == 0 && last == 0x5c800000l);
    EXPECT("RE7 526: the learner's line is logged", strstr(g_log, DL_MARK) != 0);
    rc = re7_logged(1, 1, 0, &first, &last);
    EXPECT("RE7 524 with hands: both holds back, the 3727360 KB block fits to the top", rc == 0 &&
           last == 0x5c800000l && last + (s64)(3727360ul << 10) == 0x140000000l && strstr(g_log, DL_MARK));
    /* the next start with the learned profile: the first block goes to the extra segment, the last fits below the
     * holds, and the PS VR2 hold is still held with room under it */
    rc = re7_logged(0, 0, DL_PROFILE_DMEM_FIRST == 0x400000u ? PROFILE_DMEM_FIRST : 0, &first, &last);
    printf("RE7 526, next start:\n%s", g_log);
    EXPECT("RE7 526 learned: its first block in the extra segment", first >= g_seg && first < g_seg + 0x20000000l);
    EXPECT("RE7 526 learned: its last block fits in its own range below the PS VR2 hold",
           rc == 0 && last > 0 && last + (s64)(3723264ul << 10) + 0x800000 <= g_res.keep && g_res.keep != 0);
    EXPECT("RE7 526 learned: no learner line again, the reserve keeps at least RESERVE_NEED",
           !strstr(g_log, DL_MARK) && g_res.size >= RESERVE_NEED);
    rc = re7_logged(1, 1, PROFILE_DMEM_FIRST, &first, &last);
    EXPECT("RE7 524 learned, hands on: both holds kept, the last block below them",
           rc == 0 && g_res.keep && g_res.hand_keep && last + (s64)(3727360ul << 10) <= g_res.hand_keep &&
           first >= g_seg);
    /* a block bigger than the spare can become doesn't try it first (the game's range answers, as without the
     * profile) */
    g_log[0] = 0;
    s64 phys = 0;
    rc = h_sceKernelAllocateDirectMemory(0, (s64)h_sceKernelGetDirectMemorySize(), 300ul << 20, 0x200000, 0, &phys);
    EXPECT("learned: a 300 MB block doesn't try the extra segment first", !strstr(g_log, "extra segment first") &&
           strstr(g_log, "game alloc 307200 KB"));
    /* a slot of the game's own choosing never moves (Skyrim VR 265), with the profile too */
    rc = h_sceKernelAllocateDirectMemory(0x200000, 0x400000, 0x200000, 0x200000, 0, &phys);
    EXPECT("learned: a slot keeps the kernel's answer", rc == EBUSY_);
    restore_skyrim();
  }

#ifdef NEW /* vr2_spare_take is 1.4.1's */
  { /* a third pair of eye pictures (2 x 2624x2728) from the spare above the game's range (Blood & Truth 644) */
    setup();
    const s64 spare = g_res.spare, top = g_res.spare_end;
    const size_t pair = (size_t)2624 * 2728 * 8, used = g_res.used;
    int n = g_n;
    EXPECT("a third pair: taken from the spare", vr2_spare_take(pair) != 0 && g_n == n + 1 && g_used[n].a >= spare && g_used[n].b <= top);
    EXPECT("a third pair: at its top, and the reserve is as it was", g_used[n].b == top && g_res.used == used);
    s64 at = 0;
    EXPECT("a third pair: 128 MB the game can't fit still go there",
           sim_alloc(0x400000, (s64)TOTAL, (size_t)(TOTAL - 0x400000 - RESERVE_HIDE - 0x4000000), 0x10000, 0, &at) == 0 &&
               h_sceKernelAllocateDirectMemory(0, (s64)TOTAL, 0x8000000, 0x10000, 0, &at) == 0 && at >= spare && at < top);
    n = g_n;
    EXPECT("a third pair: not when the game has taken the spare", vr2_spare_take(pair) == 0 && g_n == n);
    const s64 seg = g_seg;
    g_seg = 0, setup(), n = g_n;
    EXPECT("a third pair: none without the extra segment", vr2_spare_take(pair) == 0 && g_n == n);
    g_seg = seg;
  }
#endif
  printf("%s: dmem slot %d failures\n", fails ? "FAIL" : "PASS", fails);
  return fails != 0;
#endif
}
