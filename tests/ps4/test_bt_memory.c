// SPDX-License-Identifier: GPL-3.0-or-later
// Blood & Truth's memory while PS VR2 starts, as report 530 had it (5668 MB, hand tracking on, told 5572 MB). Three real
// pieces of code on one simulated physical memory (a sparse file, so two owners of a page really write over each other):
//   the game's page allocator      GVR_BT_110, 1.10's decrypted eboot: 0xf54200 take pages, 0xf545e0 give one back
//   Sony's libSceAgcDriver start   GVR_AGCDRIVER_1040, 10.40's library: 0x4d0 takes its 2 MB, 0x6cd0 fills in GPU packets
//   TGOVR                          vr2.c, extracted by run.sh: the reserve, the game's hooks, loading the libraries
// Both files stay outside the repo. -DPREV (1.2.0's vr2.c) must show the report's own line and the packets overwritten by
// the game; the current code must keep them apart, also with game threads taking and giving pages as the library starts.
#include <pthread.h>
#include <stdarg.h>
#include "eboot_map.h"
typedef uint8_t u8;
typedef uint32_t u32;
typedef int32_t s32;
typedef long s64;
typedef unsigned long u64;
static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)

/* ---- physical memory: 64 KB pages, the game's range and the extra segment after it ---- */
#define PG 0x10000l
#define TOTAL 0x162400000l              /* 5668 MB */
#define SEG 0x416e400000l               /* 320 MB of it asked for, 512 MB there */
#define NPG (TOTAL / PG)
#define NSEG (0x20000000l / PG)
enum { FREE, SYSTEM, TGOVR, GAME, LIB };
static const char *const who_name[] = {"free", "the system", "TGOVR", "the game", "AgcDriver"};
static struct page { u8 who, type; u32 block; } g_page[NPG + NSEG];
static u32 g_block;
static pthread_mutex_t g_k = PTHREAD_MUTEX_INITIALIZER;
static __thread int t_who = TGOVR;
static int g_slow; /* us in each kernel call, to let the threads meet */
static struct page *page_at(s64 a) { return a < TOTAL ? &g_page[a / PG] : &g_page[NPG + (a - SEG) / PG]; }
static int range_ok(s64 a, s64 b) { return (a >= 0 && b <= TOTAL) || (a >= SEG && b <= SEG + NSEG * PG); }
static int is_free(s64 a, s64 b) {
  for (; a < b; a += PG) if (page_at(a)->who) return 0;
  return 1;
}
static void kwait(void) { if (g_slow) usleep((useconds_t)g_slow); }
static int k_alloc(s64 start, s64 end, size_t len, size_t align, int type, s64 *phys) {
  kwait();
  if (!len || len % 0x4000) return (int)0x80020016;
  if (align < (size_t)PG) align = PG;
  pthread_mutex_lock(&g_k);
  for (s64 a = (start + (s64)align - 1) & ~((s64)align - 1); a + (s64)len <= end; a += (s64)align) {
    if (a >= TOTAL && a < SEG) a = SEG;
    if (!range_ok(a, a + (s64)len) || !is_free(a, a + (s64)len)) continue;
    g_block++;
    for (s64 p = a; p < a + (s64)len; p += PG) *page_at(p) = (struct page){(u8)t_who, (u8)type, g_block};
    pthread_mutex_unlock(&g_k);
    *phys = a;
    return 0;
  }
  pthread_mutex_unlock(&g_k);
  return (int)0x80020023;
}
static int k_release(s64 a, size_t len) {
  pthread_mutex_lock(&g_k);
  for (s64 p = a; p < a + (s64)len; p += PG) page_at(p)->who = FREE;
  pthread_mutex_unlock(&g_k);
  kwait();
  return 0;
}
static int k_query(s64 at, int flags, void *info, size_t size) {
  s64 *q = info, a = at & ~(PG - 1), e = at < TOTAL ? TOTAL : SEG + NSEG * PG;
  (void)flags; (void)size;
  while (a < e && !page_at(a)->who) a += PG;
  if (a >= e) return (int)0x80020023;
  struct page k = *page_at(a);
  s64 lo = a, hi = a;
  while (lo > 0 && lo != SEG && page_at(lo - PG)->who && page_at(lo - PG)->block == k.block) lo -= PG;
  while (hi < e && page_at(hi)->who && page_at(hi)->block == k.block) hi += PG;
  q[0] = lo, q[1] = hi, q[2] = k.type;
  return 0;
}
static int k_available(s64 s, s64 e, size_t al, s64 *at, size_t *len) {
  s64 best = 0, where = 0;
  if (e > TOTAL) e = TOTAL;
  if (al < (size_t)PG) al = PG;
  pthread_mutex_lock(&g_k);
  for (s64 a = s & ~(PG - 1); a < e;) {
    s64 b = a;
    while (b < e && !g_page[b / PG].who) b += PG;
    s64 up = (a + (s64)al - 1) & ~((s64)al - 1);
    if (b - up > best) best = b - up, where = up;
    a = b + PG;
  }
  pthread_mutex_unlock(&g_k);
  *at = where, *len = (size_t)best;
  return best ? 0 : (int)0x80020023;
}
static size_t k_size(void) { return TOTAL; }

/* ---- what TGOVR's code calls ---- */
static void *orig_sceKernelGetDirectMemorySize = k_size, *orig_sceKernelAllocateDirectMemory = k_alloc,
            *orig_sceKernelAvailableDirectMemorySize = k_available;
static int pool_expand(s64 s, s64 e, size_t len, size_t align, s64 *phys) { return k_alloc(s, e, len, align, 0, phys); }
static void *orig_sceKernelMemoryPoolExpand = pool_expand;
static int main_alloc(size_t len, size_t align, int type, s64 *phys) { return k_alloc(0, TOTAL, len, align, type, phys); }
static void *orig_sceKernelAllocateMainDirectMemory = main_alloc;
#define CALL_ORIG(type, name, ...) (((type)orig_##name)(__VA_ARGS__))
#define CALL_REAL CALL_ORIG /* hooks_decl.h: the same, or the agent's own import when the game has none */
#define sceKernelGetDirectMemorySize k_size
#define sceKernelReleaseDirectMemory k_release
#define sceKernelDirectMemoryQuery k_query
#define sceKernelAvailableDirectMemorySize k_available
#define sceKernelUsleep(us) usleep(us)
static int sceKernelAllocateDirectMemory(s64 s, s64 e, size_t l, size_t al, int t, s64 *p) {
  int was = t_who; /* TGOVR's own requests, on whichever thread */
  t_who = TGOVR;
  int rc = k_alloc(s, e, l, al, t, p);
  t_who = was;
  return rc;
}
static s64 g_mapped; /* the last block TGOVR mapped */
static int sceKernelMapDirectMemory(void **va, size_t len, int prot, int flags, s64 phys, size_t align) {
  g_mapped = phys;
  *va = mmap(0, len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1, 0);
  return *va == MAP_FAILED;
}
static int sceKernelMunmap(void *va, size_t len) { return munmap(va, len); }
static char g_log[1 << 18];
static pthread_mutex_t g_lm = PTHREAD_MUTEX_INITIALIZER;
static void LOG(const char *fmt, ...) {
  va_list ap;
  pthread_mutex_lock(&g_lm);
  size_t n = strlen(g_log);
  va_start(ap, fmt); vsnprintf(g_log + n, sizeof g_log - n - 1, fmt, ap); va_end(ap);
  strcat(g_log, "\n");
  pthread_mutex_unlock(&g_lm);
}
#define LOG_FIRST(counter, n, ...) do { if ((counter) < (n)) { (counter)++; LOG(__VA_ARGS__); } } while (0)
#define PROFILE_NO_RESERVE 0x1
#define PROFILE_TAKE_BACK 0x2
#define PROFILE_DMEM_FIRST 0x4
static u32 vr_profile(void) { return 0; }
static struct { int hands; u32 sisr; u64 sisr_base; u32 hand_work; } tgovr_hdr = {1};
static unsigned long vr2_hand_work(void) { return 0x3c00000ul; }
static u64 vr2_module_of(u64 from, const char **mod) { *mod = "eboot.bin"; return 0; }
volatile int g_cq_hands_off;
#include "../../core/dmem_learn.h"
static size_t told_of(size_t real);
#include "bt_memory.inc" /* vr2.c: RESERVE_SIZE to the last of the direct memory hooks */

/* the rest of vr2.c's start, its own lines: the hold freed, the libraries loaded */
enum { LIB_AGCDRIVER, LIB_AGC, LIB_HMD2, LIB_VRTRACKER2, NLIBS };
enum { CMD_STAGE };
static const char *const names[NLIBS] = {"libSceAgcDriver.sprx", "libSceAgc.sprx", "libSceHmd2.sprx", "libSceVrTracker2.sprx"};
static void agent_call(int c, u64 a, u64 b, u64 d, u64 e, int ms, int n, void *o) {}
#define agent_snprintf snprintf
static int sceKernelLoadStartModule(const char *path, size_t n, const void *a, u32 f, const void *o, int *res);
static void start_libraries(void) {
#include "bt_start.inc"
  int h[NLIBS] = {-1, -1, -1, -1}, ok = 1;
  char path[64];
#include "bt_load.inc"
}

/* ---- libSceAgcDriver 10.40 ---- */
static u8 *g_drv, *g_drv_mem;
static s64 g_drv_phys;
static int g_file;
static int drv_alloc(s64 s, s64 e, size_t l, size_t al, int t, s64 *p) {
  int was = t_who;
  t_who = LIB;
  int rc = k_alloc(s, e, l, al, t, p);
  t_who = was, g_drv_phys = *p;
  return rc;
}
static int drv_map(void **va, size_t len, int prot, int flags, s64 phys, size_t align, const char *name) {
  *va = g_drv_mem = mmap(0, len, PROT_READ | PROT_WRITE, MAP_SHARED, g_file, phys);
  return *va == MAP_FAILED;
}
static int sceKernelLoadStartModule(const char *path, size_t n, const void *a, u32 f, const void *o, int *res) {
  if (!strstr(path, "AgcDriver"))
    return 0x41; /* they take no direct memory as they start */
  kwait();
  *res = ((int (*)(void))(g_drv + 0x4d0))();
  if (*res == 0)
    for (int i = 2; i <= 4; i++) /* its packets, in its regions 2, 3 and 4 */
      ((void (*)(void *, u64, int))(g_drv + 0x6cd0))(((void *(*)(int))(g_drv + 0x660))(i), 0, 0);
  kwait();
  return 0x40;
}

/* ---- Blood & Truth 1.10 ---- */
struct map_entry { u64 va, phys, len; u32 prot, op; };
static u8 *g_game, *g_va;
static int g_touch; /* pages are mapped for real from here on (the first 3 GB are only counted) */
static pthread_mutex_t g_gm = PTHREAD_MUTEX_INITIALIZER;
static int gm_lock(void *m) { return pthread_mutex_lock(&g_gm); }
static int gm_unlock(void *m) { return pthread_mutex_unlock(&g_gm); }
static u32 g_refused; /* game requests for a page that failed: it maps the page anyway */
static int game_alloc(s64 s, s64 e, size_t l, size_t al, int t, s64 *p) {
  int was = t_who;
  t_who = GAME;
  int rc = h_sceKernelAllocateDirectMemory(s, e, l, al, t, p);
  t_who = was;
  if (rc) __atomic_fetch_add(&g_refused, 1, __ATOMIC_SEQ_CST);
  return rc;
}
static int game_map(struct map_entry *e, int n, int *done) {
  for (int i = 0; i < n && g_touch; i++)
    if (mmap((void *)e[i].va, e[i].len, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, g_file, (off_t)e[i].phys) == MAP_FAILED)
      return -1;
  return 0;
}
static int game_unmap(void *va, size_t len) {
  return g_touch ? mmap(va, len, PROT_NONE, MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0) == MAP_FAILED : 0;
}
static u64 guard = 0x1122334455667788ull;
static u32 take_pages(void *va, u32 n, u32 kind) { return ((u32 (*)(void *, u32, u32, u32))(g_game + 0xf54200))(va, n, kind, 0); }
static void give_page(void *va, u32 first) { ((void (*)(void *, u32))(g_game + 0xf545e0))(va, first); }

static int game_load(void) {
  g_game = eboot_map(getenv("GVR_BT_110")), g_drv = eboot_map(getenv("GVR_AGCDRIVER_1040"));
  if (!g_game || !g_drv)
    return 0;
  static u64 *gp = &guard;
  eboot_put(g_game, 0x2988f80, (u64)gp, 8);
  eboot_stub(g_game, 0x21416d0, gm_lock), eboot_stub(g_game, 0x21416c0, gm_unlock);
  eboot_stub(g_game, 0x2142110, k_release), eboot_stub(g_game, 0x2142120, game_alloc);
  eboot_stub(g_game, 0x2142130, game_map), eboot_stub(g_game, 0x2142140, game_unmap);
  eboot_stub(g_drv, 0xba80, k_size), eboot_stub(g_drv, 0xba90, drv_alloc), eboot_stub(g_drv, 0xbaa0, drv_map);
  eboot_stub(g_drv, 0xbab0, memset);
  char tmp[] = "/tmp/bt-memory-XXXXXX";
  g_file = mkstemp(tmp);
  unlink(tmp);
  return g_file >= 0 && ftruncate(g_file, TOTAL) == 0;
}

#if defined(PREV) || defined(LATE)
#define OLD_HOLD
#define own_dalloc(size, type) vr2_dalloc_type(size, PG, type)
#else
#define own_dalloc(size, type) vr2_dalloc_own(size, PG, type)
#endif
static int g_late; /* the game registers its DualShock 4 only after VR started */
/* the game up to the moment PS VR2 starts: its allocator's start (0x10367b0), then pages up to phys `upto` */
static void game_start(s64 upto) {
  static u64 *table;
  memset(g_page, 0, sizeof g_page), g_block = 0, g_log[0] = 0, g_refused = 0, g_touch = 0, g_slow = 0;
  { __typeof__(g_res) zero = {0}; g_res = zero; }
  g_page[0] = (struct page){SYSTEM, 0, 0};
  vr2_reserve();
#ifdef OLD_HOLD
  g_hand_wanted = !g_late; /* 1.4.1 and before: a controller registered before VR kept the hold */
#endif
  size_t told = h_sceKernelGetDirectMemorySize(), len = 0;
  s64 base = 0, got;
  h_sceKernelAvailableDirectMemorySize(0, (s64)told, PG, &base, &len);
  for (s64 a = (s64)told - 0x4000000; a < (s64)told; a += PG)
    game_alloc(a, a + PG, PG, PG, 0, &got);
  free(table);
  table = calloc(told >> 16, 8);
  eboot_put(g_game, 0x2bd2ad8, (u64)base, 8), eboot_put(g_game, 0x2bd2ae0, (u64)table, 8);
  eboot_put(g_game, 0x2bd2ae8, 0, 4), eboot_put(g_game, 0x2bd2aec, 0xffffffff, 4), eboot_put(g_game, 0x2bd2af0, 0xffffffff, 4);
  eboot_put(g_game, 0x2c2cb00, told >> 16, 8), eboot_put(g_game, 0x2c2cb10, told >> 16, 8), eboot_put(g_game, 0x2c2cb20, 0x2800, 8);
  eboot_put(g_game, 0x2c2cb08, 0, 8), eboot_put(g_game, 0x2c2cb18, 0, 8), eboot_put(g_game, 0x2c2cb28, 0, 8);
  for (u32 left = (u32)((upto - base) / PG); left;) {
    u32 n = left > 1024 ? 1024 : left;
    take_pages(g_va, n, 0);
    left -= n;
  }
}

/* pages the game has in use that the console gave to someone else */
static u32 shared_pages(int *with) {
  u32 n = 0, fresh = (u32)eboot_get(g_game, 0x2bd2ae8, 4), *t = (u32 *)eboot_get(g_game, 0x2bd2ae0, 8);
  s64 base = (s64)eboot_get(g_game, 0x2bd2ad8, 8);
  for (u32 i = 0; i < fresh; i++)
    if ((t[2 * i + 1] & 0x80000000u) && page_at(base + i * PG)->who != GAME)
      n++, *with = page_at(base + i * PG)->who;
  return n;
}
static int packets_ok(void) {
  for (int i = 2; i <= 4; i++) {
    u32 want[0x48 / 4], *p = ((u32 *(*)(int))(g_drv + 0x660))(i);
    ((void (*)(void *, u64, int))(g_drv + 0x6cd0))(want, 0, 0);
    if (memcmp(want, p, sizeof want)) {
      printf("     AgcDriver's packet %d is %08x %08x %08x, it wrote %08x %08x %08x\n", i, p[0], p[1], p[2], want[0], want[1], want[2]);
      return 0;
    }
  }
  return 1;
}
static void print_lines(const char *with) {
  for (char *l = g_log, *e; (e = strchr(l, '\n')); l = e + 1) {
    *e = 0;
    if (strstr(l, with)) { printf("     %s\n", l); *e = '\n'; return; }
    *e = '\n';
  }
}

/* game threads that free a page and take one of the other kind (a release and a request for the same page), and grow */
static volatile int g_stop;
static u32 g_turns;
static void *game_thread(void *arg) {
  u8 *va = g_va + 0x8000000 + (long)arg * 0x2000000;
  u32 kinds[2] = {0, 0x40}, page[16];
  for (int i = 0; i < 16; i++) page[i] = take_pages(va + i * PG, 1, kinds[i & 1]);
  for (u32 k = 0; !g_stop; k++) {
    int i = (int)(k % 16);
    give_page(va + i * PG, page[i]);
    page[i] = take_pages(va + i * PG, 1, kinds[(k / 16 + i) & 1]);
    *(volatile u32 *)(va + i * PG) = 0x3f800000;
    if (k % 8 == 0 && k < 2048) {
      take_pages(va + (16 + k / 8) * PG, 1, 0);
      *(volatile u32 *)(va + (16 + k / 8) * PG) = 0x3f800000;
    }
    __atomic_fetch_add(&g_turns, 1, __ATOMIC_SEQ_CST);
  }
  return 0;
}

int main(void) {
  if (!game_load()) {
    printf("bt_memory: skipped (GVR_BT_110: Blood & Truth 1.10's decrypted eboot, GVR_AGCDRIVER_1040: 10.40's library)\n");
    return 0;
  }
  g_va = mmap(0, 0x20000000, PROT_NONE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1, 0);
  int with = 0;
  game_start(0xb8a00000); /* as far as the game had got in 530 */
  start_libraries();
  printf("AgcDriver's 2 MB: 0x%lx (the place kept for it: 0x160400000)\n", g_drv_phys);
  g_touch = 1;
  int before = packets_ok();
  take_pages(g_va, 64, 0); /* the next 4 MB the game uses */
  for (u32 i = 0; i < 64 * PG / 4; i++) ((float *)g_va)[i] = 1.0f;
  u32 shared = shared_pages(&with);
  int after = packets_ok();
#ifdef LATE
  /* PlayStation VR WORLDS 663, 665: VrHand's start ten seconds after VR's, then the game goes on taking pages */
  g_late = 1;
  game_start(0xb8a00000);
  start_libraries();
  g_touch = 1;
  vr2_hand_memory();
  own_dalloc(0x3c00000, 0);
  s64 work = g_mapped;
  take_pages(g_va, 64, 0);
  shared = shared_pages(&with);
  print_lines("goes to the game (no light-bar controller)");
  int same = work < 0x15c400000 && shared == 64 && with == TGOVR && strstr(g_log, "in its own range 0xb8a00000-0xb8a10000 failed (0x80020023)") &&
             strstr(g_log, "(61440 KB, type 0)");
  printf("%s: 1.4.1 puts VrHand's 60 MB at 0x%lx in the game's next pages, %u of the game's next 64 pages are VrHand's too (665's line)\n",
         same ? "reproduced" : "NOT reproduced", work, shared);
  return !same;
#elif defined(PREV)
  print_lines("no block from elsewhere");
  int same = g_drv_phys == 0xb8a00000 && before && !after && shared == 32 &&
             strstr(g_log, "in its own range 0xb8a00000-0xb8a10000 failed (0x80020023), no block from elsewhere: in use there "
                           "0xb8a00000-0xb8c00000 (2048 KB, type 12)");
  printf("%s: 1.2.0 puts AgcDriver's 2 MB in the game's next pages and the game writes over its GPU packets (%u pages with two "
         "owners; 530's line)\n", same ? "reproduced" : "NOT reproduced", shared);
  return !same;
#else
  print_lines("held back");
  EXPECT("AgcDriver's memory is in the place kept for it", g_drv_phys >= 0x160400000 && g_drv_phys + 0x200000 <= TOTAL);
  EXPECT("the game's next 4 MB: none refused, no page with two owners", g_refused == 0 && shared == 0);
  EXPECT("AgcDriver's packets are as it wrote them", before && after);
  EXPECT("the game is told the same size after the start as before (5572 MB)", h_sceKernelGetDirectMemorySize() == 0x15c400000);
  EXPECT("the hand tracking hold is there for VrHand, and only once", vr2_hand_memory() == 1 && vr2_hand_memory() == 0);
  EXPECT("hand tracking's memory goes in its own place too",
         vr2_dalloc_own(0x3c00000, 0x200000, 12) && g_mapped >= 0x15c400000 && g_mapped + 0x3c00000 <= 0x160400000);
  EXPECT("and the game is still told 5572 MB", h_sceKernelGetDirectMemorySize() == 0x15c400000);
  /* the game uses every page it was told of */
  g_touch = 0;
  u32 all = (u32)((0x158400000 - 0x10000) / PG), fresh = (u32)eboot_get(g_game, 0x2bd2ae8, 4);
  while (fresh < all) { u32 n = all - fresh > 1024 ? 1024 : all - fresh; take_pages(g_va, n, 0); fresh += n; }
  EXPECT("the game fills its memory to the end: none refused, no page with two owners", g_refused == 0 && shared_pages(&with) == 0);

  u32 bad = 0, refused = 0, in_range = 0, held = 0;
  for (int round = 0; round < 40; round++) {
    game_start(0xb8a00000);
    g_touch = 1, g_slow = 5 + round % 7 * 20, g_stop = 0;
    pthread_t t[4];
    for (long i = 0; i < 4; i++) pthread_create(&t[i], 0, game_thread, (void *)i);
    usleep(2000 + round * 137);
    start_libraries();
    usleep(2000);
    g_stop = 1;
    for (int i = 0; i < 4; i++) pthread_join(t[i], 0);
    bad += shared_pages(&with) + !packets_ok(), refused += g_refused, in_range += g_drv_phys < 0x160400000;
    for (s64 p = 0; p < 0x15c400000; p += PG) held += page_at(p)->who == TGOVR;
  }
  printf("     40 starts with 4 game threads, %u pages given back and taken again\n", g_turns);
  EXPECT("threads: AgcDriver always in its place", in_range == 0);
  EXPECT("threads: none refused, no page with two owners, the packets whole", refused == 0 && bad == 0);
  EXPECT("threads: everything held back was given back", held == 0);

  /* PlayStation VR WORLDS 663, 665: the DualShock 4 comes into use ten seconds after VR started, while the game takes pages */
  game_start(0xb8a00000);
  start_libraries();
  g_touch = 1;
  take_pages(g_va, 256, 0);
  EXPECT("a controller that comes late: the hold is still there", vr2_hand_memory() == 1);
  void *hand_work = vr2_dalloc_own(0x3c00000, PG, 0);
  s64 where = g_mapped;
  void *pool = vr2_dalloc_own(0x200000, PG, 0);
  EXPECT("a controller that comes late: VrHand's 60 MB and its pool outside what the game was told of",
         hand_work && pool && where >= 0x158400000 && g_mapped >= 0x158400000);
  g_touch = 0;
  for (fresh = (u32)eboot_get(g_game, 0x2bd2ae8, 4); fresh < all;) { u32 n = all - fresh > 1024 ? 1024 : all - fresh; take_pages(g_va, n, 0); fresh += n; }
  EXPECT("a controller that comes late: the game fills its memory, none refused, no page with two owners", g_refused == 0 && shared_pages(&with) == 0);
  /* the game needed the hold first: no hand tracking, and nothing out of its range */
  game_start(0xb8a00000);
  start_libraries();
  hand_give();
  EXPECT("the game has the hold: no hand tracking in its range", vr2_hand_memory() == 0 && g_cq_hands_off == 1);
  g_cq_hands_off = 0;

  /* no place left for the library (a game that took the hold): as before, and nothing is shut */
  game_start(0x10000000);
  g_res.keep = 0, g_log[0] = 0;
  start_libraries();
  EXPECT("no place kept: the library still starts, from the game's range", g_drv_phys == 0x10000000 && strstr(g_log, "no place of its own"));
  printf("%s: Blood & Truth's memory with PS VR2 starting, %d failures\n", fails ? "FAIL" : "PASS", fails);
  return fails != 0;
#endif
}
