/* PS VR2 from inside the PS4 game: loads the PS5 VR stack (AgcDriver, Agc, Hmd2, VrTracker2), reads
 * the head pose from VrTracker2, and hands every frame the game renders for PS VR to Hmd2's
 * reprojection.
 *
 * VR mode follows the game: on (at the rate of the VR output mode it asked for, 120 or 90 Hz) once
 * it hands over frames, off again when it stops (its 2D screens then show in the system's
 * cinematic mode). At 120 Hz a game drawing 60 fps is shown at half rate, each frame twice.
 * The game's eye textures go to Hmd2 as they are when they are a small fixed set of plain eye
 * pictures; anything else (more textures, overlays, WideNear, 2D VR) is composed into eye buffers
 * of our own first (compose.c).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "vr2.h"
#include "gvr_stats.h"
#include "hooks_decl.h"
#include "dmem_learn.h"
#include "sense_seen.h"

#define VR_QUEUE_FULL ((int)0x8A72001A)
#define VR_MODE_120HZ 0x2000full
#define VR_MODE_90HZ 0x2000cull

struct layer_set {
  void *layers;
  u32 count, pad;
};
struct vo_buffer {
  void *data, *metadata, *r0, *r1;
};

static int g_hmd = -1;
int vr2_hmd_handle(void) { return g_hmd; }
static int g_vh = -1;
static volatile u32 g_half_rate;

int vr2_half_rate(void) { return g_half_rate; }

/* ---------------------------------------------------------------- helpers */
/* -> the import slots pointed (0: the module doesn't import it), -1 when the injector didn't answer */
int vr2_override(int handle, const char *nid, void *fn) {
  if (handle < 0)
    return -1;
  u64 slots = (u64)-1;
  return agent_call(CMD_OVERRIDE, (u64)handle, (u64)nid, (u64)fn, 0, 3000, 0, &slots) == 0 ? (int)(s64)slots : -1;
}

/* The same for the module whose code holds addr, found by the injector in the kernel's list */
int vr2_override_in(u64 addr, const char *nid, void *fn) {
  u64 slots = (u64)-1;
  return agent_call(CMD_OVERRIDE, ~0ull, (u64)nid, (u64)fn, addr, 3000, 0, &slots) == 0 ? (int)(s64)slots : -1;
}

void vr2_notify(const char *msg) {
  agent_call(CMD_NOTIFY, (u64)msg, 0, 0, 0, 3000, 4, 0);
}

struct mod_info {
  u64 size;
  char name[256];
  struct {
    u64 addr;
    u32 size;
    s32 prot;
  } seg[4];
  u32 nseg;
  u8 rest[0x160 - 0x14c];
};

/* The process's module handles: 0..1999 in order (sceKernelGetModuleInfo turns away the unused
 * ones), then any handle sceKernelGetModuleList adds past them. GetModuleList alone lists fewer:
 * libScePad and the PS5 VideoOut went missing and Hmd2 failed to start (10-31); the scan alone
 * missed Astro Bot's AvPlayer (68 modules, none of them AvPlayer). */
#define SCAN_HANDLES 2000
static u32 module_handles(int *h, u32 max) {
  static int listed[256];
  u32 k = 0;
  for (int i = 0; i < SCAN_HANDLES && k < max; i++)
    h[k++] = i;
  size_t n = 0;
  if (sceKernelGetModuleList && sceKernelGetModuleList(listed, 256, &n) == 0)
    for (size_t i = 0; i < n && i < 256 && k < max; i++)
      if (listed[i] < 0 || listed[i] >= SCAN_HANDLES)
        h[k++] = listed[i];
  return k;
}

static struct mod_info *module_info(int h) {
  static struct mod_info mi;
  memset(&mi, 0, sizeof mi);
  mi.size = sizeof mi;
  return sceKernelGetModuleInfo(h, &mi) == 0 ? &mi : 0;
}

int vr2_find_module(const char *name) {
  static int h[SCAN_HANDLES + 256];
  size_t n = strlen(name) + 1;
  u32 k = module_handles(h, SCAN_HANDLES + 256);
  for (u32 i = 0; i < k; i++) {
    struct mod_info *mi = module_info(h[i]);
    if (mi && !memcmp(mi->name, name, n))
      return h[i];
  }
  return -1;
}

/* Every loaded module whose name contains part, to the log (after a lookup that missed) */
void vr2_log_modules(const char *part) {
  static int h[SCAN_HANDLES + 256];
  size_t n = strlen(part);
  u32 k = module_handles(h, SCAN_HANDLES + 256), seen = 0;
  for (u32 i = 0; i < k; i++) {
    struct mod_info *mi = module_info(h[i]);
    if (!mi)
      continue;
    seen++;
    for (const char *p = mi->name; *p; p++)
      if (!memcmp(p, part, n)) {
        LOG("vr2: module 0x%x is %s", h[i], mi->name);
        break;
      }
  }
  LOG("vr2: %u modules looked at for \"%s\"", seen, part);
}

/* The loaded module that holds addr: its name and base (0 if none). */
u64 vr2_module_of(u64 addr, const char **name) {
  static int h[SCAN_HANDLES + 256];
  u32 k = module_handles(h, SCAN_HANDLES + 256);
  for (u32 i = 0; i < k; i++) {
    struct mod_info *mi = module_info(h[i]);
    if (!mi)
      continue;
    for (u32 s = 0; s < mi->nseg && s < 4; s++)
      if (addr >= mi->seg[s].addr && addr < mi->seg[s].addr + mi->seg[s].size) {
        *name = mi->name;
        return mi->seg[0].addr;
      }
  }
  *name = "?";
  return 0;
}

u64 vr2_module_base(int handle) {
  static struct mod_info mi;
  memset(&mi, 0, sizeof mi);
  mi.size = sizeof mi;
  return handle >= 0 && sceKernelGetModuleInfo(handle, &mi) == 0 ? mi.seg[0].addr : 0;
}

static size_t told_of(size_t real);
static void dmem_enter(void);
static void dmem_leave(void);

/* CPU and GPU readable and writable direct memory of one memory type. Above what the game was told when there is
 * room (the hand tracking hold, the rest of the PS VR2 hold): a page in the game's own range is the game's to use
 * as it likes, allocated by us or not (see dmem_shut). */
/* own: only in the place outside what the game was told of, never in its range */
static void *dalloc_where(size_t size, size_t align, int type, int own) {
  size = (size + 0xffff) & ~(size_t)0xffff;
  if (align < 0x10000)
    align = 0x10000;
  s64 off = 0, total = (s64)sceKernelGetDirectMemorySize(), told = (s64)told_of((size_t)total);
  void *va = 0;
  dmem_enter();
  int rc = told < total ? sceKernelAllocateDirectMemory(told, total, size, align, type, &off) : -1;
  if (rc != 0 && !own)
    rc = sceKernelAllocateDirectMemory(0, total, size, align, type, &off);
  dmem_leave();
  if (rc != 0 || sceKernelMapDirectMemory(&va, size, 0x33, 0, off, align) != 0)
    return 0;
  memset(va, 0, size);
  return va;
}
void *vr2_dalloc_type(size_t size, size_t align, int type) { return dalloc_where(size, align, type, 0); }
void *vr2_dalloc_own(size_t size, size_t align, int type) { return dalloc_where(size, align, type, 1); }

/* A PS4 game may size its pools to all the direct memory it has, and the PS VR2 buffers then find
 * none (Squadrons). When the agent comes in before the game's first memory call it takes its share
 * at the top: the game is told that much less (GetDirectMemorySize). Our buffers are taken from
 * the reserve's top down, and when one of the game's own allocations would fail the unused bottom
 * of the reserve goes back 32 MB at a time until it fits (WipEout: a fixed 4736 MB block), so the
 * game never runs short. */
#define RESERVE_SIZE 0x14000000ul /* eye buffers, headset work and display, tracker, TV mirror */
#define RESERVE_HIDE 0x2000000ul  /* kept free below it for the PS VR2 libraries' own allocations */
#define RESERVE_STEP 0x2000000ul
#define RESERVE_NEED 0xe000000ul  /* the least the reserve keeps: ~191 MB in use with compose (10-19) */
static struct {
  u8 *va;
  s64 phys;      /* the reserve is phys..phys+size, mapped at va */
  size_t size, used, total, given;
  int hidden; /* above the game's size: the game is told its size as it is */
  s64 spare, spare_end; /* hidden: the rest of that segment, for what the game can't fit */
  s64 keep;             /* hidden: RESERVE_HIDE at the top of its range, freed as VR starts */
  int took_back;        /* hidden: that hold came off the top of the game's own block (take_back) */
  s64 hand_keep;        /* HAND_HOLD below it while hand tracking is on (vr2_hand_memory) */
  s64 libs;             /* hidden: where the hold was, once it is the PS VR2 libraries' (still not the game's) */
  int hand_used;        /* the same for the hand tracking hold: VrHand's memory is in it */
  int hand_had;         /* there was a hand tracking hold: VrHand's memory is that or none */
} g_res;
/* Hand tracking's work memory comes from the game's own direct memory (hand.c game_dalloc), and a game
 * that takes all of it left none (Moss #147, Statik #138: "no direct memory for hand tracking (62 MB)",
 * the controller stayed at its place). With hand tracking on, the payload keeps this much more out of
 * the game's free-memory answers (payload HOLD_HANDS) and it is held here until VrHand starts. */
/* VrHand's work memory and its 2 MB shader pool, rounded up: 64 MB for the 60 MB the 10.x-13.x builds take,
 * 84 MB for the 80 MB 9.x's 7.6 MB build asks for (core/fw hand_work, written into the header) */
#define HAND_HOLD (vr2_hand_work() + 0x400000ul)

/* Some games have all their direct memory set aside, allocated but not yet mapped, before any of
 * their code runs. Squadrons sizes its use of it from the size it is told, so the top of that block
 * can be taken back; Tetris Effect uses all of it (GPU page fault), so this is only done for titles
 * known to allow it (PROFILE_TAKE_BACK). 0 when the top `len` of such a block came back. */
static int take_back(size_t total, size_t len) {
  s64 q[3], top = (s64)(total - len);
  if (!(vr_profile() & PROFILE_TAKE_BACK) || total <= len || sceKernelDirectMemoryQuery(top, 0, q, sizeof q) != 0 ||
      q[0] > top || q[1] != (s64)total || sceKernelReleaseDirectMemory(top, len) != 0)
    return -1;
  LOG("mem: %lu MB taken back from the top of a block allocated before the game started (0x%lx-0x%lx)",
      len >> 20, q[0], q[1]);
  return 0;
}

/* A PS4 game's direct memory container on this system holds 512 MB more than the size the game is
 * told: the segment the kernel sets up for SISR. It follows the game's memory physically but has
 * offsets of its own, so a game of 0x144e00000 has it at 0x4144e00000 (launch log: "SISR DMEM starts
 * from"). Nothing allocates it, and a process in the container can, by asking for those offsets.
 * The reserve is the top of it, beyond anything the game allocates or sizes, so the game keeps its
 * whole size. The PS VR2 graphics driver still looks for free memory in the game's own range as it
 * starts, so RESERVE_HIDE is held at the top of that range until then, and anything the game then
 * can't fit there comes from the rest of the segment: to the game, a block like any other. */
#define HIDDEN_DMEM 0x20000000ul
#define HIDDEN_BASE 0x4000000000l
static int reserve_hidden(size_t total, size_t size) {
  s64 q[3], base = HIDDEN_BASE + (s64)total, top, at, phys = 0;
  void *va = 0;
  /* Where the kernel said the segment starts (payload kernel_sisr_say), when it said: WipEout 236 (8.40)
   * and EVEREST 266 (13.20) got 0x80020023 at the computed place with nothing in use there. */
  if (tgovr_hdr.sisr == 1 && tgovr_hdr.sisr_base && (s64)tgovr_hdr.sisr_base != base) {
    LOG("mem: the kernel put this game's SISR segment at 0x%lx, not 0x%lx", (s64)tgovr_hdr.sisr_base, base);
    base = (s64)tgovr_hdr.sisr_base;
  } else if (tgovr_hdr.sisr == 2) {
    LOG("mem: the kernel set up no SISR segment that it said for this game (looked for at 0x%lx)", base);
  }
  top = base + (s64)HIDDEN_DMEM, at = base;
  for (int i = 0; i < 8 && sceKernelDirectMemoryQuery(at, 1, q, sizeof q) == 0 && q[1] > at &&
                  q[0] < top; i++) {
    LOG("mem: in the extra segment: in use 0x%lx-0x%lx (%lu MB), type %ld", q[0], q[1],
        (q[1] - q[0]) >> 20, q[2]);
    at = q[1];
  }
  int rc = sceKernelAllocateDirectMemory(top - (s64)size, top, size, 0x200000, 0, &phys);
  int mrc = rc == 0 ? sceKernelMapDirectMemory(&va, size, 0x33, 0, phys, 0x200000) : -1;
  LOG("mem: %lu MB in the extra segment of the game's %lu MB: allocate -> 0x%x at 0x%lx, map -> 0x%x",
      size >> 20, total >> 20, rc, phys, mrc);
  if (rc != 0 || mrc != 0) {
    if (rc == 0)
      sceKernelReleaseDirectMemory(phys, size);
    /* what the kernel calls free in the segment: none (no segment there) or less than the reserve */
    s64 fs = 0;
    size_t fsz = 0;
    int arc = sceKernelAvailableDirectMemorySize(base, top, 0x200000, &fs, &fsz);
    LOG("mem: free in 0x%lx-0x%lx: -> 0x%x, %lu MB at 0x%lx", base, top, arc, arc == 0 ? fsz >> 20 : 0,
        arc == 0 ? fs : 0);
    return -1;
  }
  g_res.va = va, g_res.phys = phys, g_res.size = size, g_res.total = total, g_res.hidden = 1;
  g_res.spare = base, g_res.spare_end = phys;
  s64 keep = 0; /* the top (the payload's narrowed questions keep it free), else anywhere */
  int krc = sceKernelAllocateDirectMemory((s64)(total - RESERVE_HIDE), (s64)total, RESERVE_HIDE,
                                          0x200000, 0, &keep);
  if (krc != 0)
    krc = sceKernelAllocateDirectMemory(0, (s64)total, RESERVE_HIDE, 0x200000, 0, &keep);
  /* Nothing free in the game's range (Squadrons: all 5608 MB set aside before it ran, so the PS VR2
   * libraries found 8 MB): the hold comes off that block's top, and the game is told that much less. */
  if (krc != 0 && take_back(total, RESERVE_HIDE) == 0) {
    krc = sceKernelAllocateDirectMemory((s64)(total - RESERVE_HIDE), (s64)total, RESERVE_HIDE, 0x200000, 0,
                                        &keep);
    g_res.took_back = krc == 0;
  }
  g_res.keep = krc == 0 ? keep : 0;
  LOG("mem: %lu MB direct memory, %lu MB reserved at 0x%lx, mapped at 0x%lx, %lu MB spare; %lu MB "
      "held for the PS VR2 libraries -> 0x%x at 0x%lx", total >> 20, size >> 20, phys, (u64)va,
      (g_res.spare_end - g_res.spare) >> 20, RESERVE_HIDE >> 20, krc, krc == 0 ? keep : 0);
  if (tgovr_hdr.hands && total > RESERVE_HIDE + HAND_HOLD) {
    s64 hk = 0;
    int hrc = sceKernelAllocateDirectMemory((s64)(total - RESERVE_HIDE - HAND_HOLD), (s64)(total - RESERVE_HIDE),
                                            HAND_HOLD, 0x10000, 0, &hk);
    g_res.hand_keep = hrc == 0 ? hk : 0, g_res.hand_had = hrc == 0;
    LOG("mem: hand tracking is on: %lu MB held for it -> 0x%x at 0x%lx", HAND_HOLD >> 20, hrc, hrc == 0 ? hk : 0);
  }
  return 0;
}

void vr2_reserve(void) {
  size_t total = sceKernelGetDirectMemorySize(), size = RESERVE_SIZE;
  s64 phys = 0, fs = 0;
  size_t free_sz = 0;
  void *va = 0;
  if (vr_profile() & PROFILE_NO_RESERVE) {
    LOG("mem: %lu MB direct memory, no reserve (profile)", total >> 20);
    return;
  }
  if (reserve_hidden(total, size) == 0)
    return;
  sceKernelAvailableDirectMemorySize(0, (s64)total, 0x10000, &fs, &free_sz);
  /* A block set aside before the game ran gives the reserve its top (take_back). */
  s64 q[3];
  if (free_sz < size)
    take_back(total, size + RESERVE_HIDE);
  if (total < size + RESERVE_HIDE ||
      sceKernelAllocateDirectMemory((s64)(total - size), (s64)total, size, 0x200000, 0, &phys) != 0 ||
      phys != (s64)(total - size) || sceKernelMapDirectMemory(&va, size, 0x33, 0, phys, 0x200000) != 0) {
    if (phys)
      sceKernelReleaseDirectMemory(phys, size);
    LOG("mem: %lu MB direct memory, largest free %lu MB: no room for a reserve", total >> 20,
        free_sz >> 20);
    s64 at = 0; /* start, end, memory type */
    for (int i = 0; i < 12 && sceKernelDirectMemoryQuery(at, 1, q, sizeof q) == 0 && q[1] > at; i++) {
      LOG("mem: in use 0x%lx-0x%lx (%lu MB), type %ld", q[0], q[1], (q[1] - q[0]) >> 20, q[2]);
      at = q[1];
    }
    return;
  }
  g_res.va = va, g_res.phys = phys, g_res.size = size, g_res.total = total;
  LOG("mem: %lu MB direct memory, largest free %lu MB; %lu MB reserved at 0x%lx, mapped at 0x%lx",
      total >> 20, free_sz >> 20, size >> 20, phys, (u64)va);
}

/* the size the game is told: up to the room kept free below the reserve */
static size_t reserve_reported(void) { return (size_t)g_res.phys - RESERVE_HIDE; }

static void *reserve_take(size_t size, size_t align) {
  if (!g_res.va || g_res.used + size > g_res.size)
    return 0;
  size_t at = (g_res.size - g_res.used - size) & ~(align - 1);
  g_res.used = g_res.size - at;
  memset(g_res.va + at, 0, size);
  return g_res.va + at;
}

/* Memory we could do without, from the spare above the game's range: only while SPARE_LEAVE of it stays free for what the
 * game can't fit (31 reports: 192 MB spare in each as VR started). 0: not enough, and nothing else is tried. */
#define SPARE_LEAVE 0x6000000ul
void *vr2_spare_take(size_t size) {
  s64 fs = 0, off = 0;
  size_t free_sz = 0;
  void *va = 0;
  size = (size + 0xffff) & ~(size_t)0xffff;
  if (!g_res.hidden || g_res.spare_end - g_res.spare < (s64)(size + SPARE_LEAVE) ||
      sceKernelAvailableDirectMemorySize(g_res.spare, g_res.spare_end, 0x10000, &fs, &free_sz) != 0 || free_sz < size + SPARE_LEAVE)
    return 0;
  if (sceKernelAllocateDirectMemory(g_res.spare_end - (s64)size, g_res.spare_end, size, 0x10000, 0, &off) != 0)
    return 0;
  if (sceKernelMapDirectMemory(&va, size, 0x33, 0, off, 0x10000) != 0) {
    sceKernelReleaseDirectMemory(off, size);
    return 0;
  }
  memset(va, 0, size);
  return va;
}

/* hands the next RESERVE_STEP of the reserve's unused bottom back; 1 when there was some */
static int reserve_give_step(void) {
  size_t unused = (g_res.size - g_res.used) & ~(size_t)0x1fffff, k = RESERVE_STEP;
  if (!g_res.va || !unused)
    return 0;
  if (k > unused)
    k = unused;
  sceKernelMunmap(g_res.va, k);
  sceKernelReleaseDirectMemory(g_res.phys, k);
  g_res.va += k, g_res.phys += (s64)k, g_res.size -= k, g_res.given += k;
  if (g_res.size == 0)
    g_res.va = 0;
  return 1;
}

/* A game's own allocation has to work on the first try, at its full size: WipEout's heap grows by
 * one direct block, and when that fails it looks for a size that fits, then hands the block to
 * libc free() and aborts (a heap error), a path that never runs on a stock system (11-01). So in
 * the extra segment the spare below the reserve grows into the reserve's unused bottom, step by
 * step down to RESERVE_NEED, and as a last resort the hold goes back to the game (the PS VR2 side
 * then finds too little and leaves the game alone). */
static int spare_grow(void) {
  if (g_res.size < RESERVE_NEED + RESERVE_STEP || !reserve_give_step())
    return 0;
  g_res.spare_end = g_res.phys;
  return 1;
}

static int keep_give(void) {
  if (!g_res.keep)
    return 0;
  LOG("mem: the %lu MB held for the PS VR2 libraries goes to the game -> 0x%x", RESERVE_HIDE >> 20,
      sceKernelReleaseDirectMemory(g_res.keep, RESERVE_HIDE));
  g_res.keep = 0;
  return 1;
}

/* The hand tracking hold, the last thing the game can get back: RE7 EU 484 asked for all of its told memory
 * in one block (3723264 KB), the PS VR2 hold came back and the block still didn't fit beside the 64 MB hand
 * hold, then the game wrote into memory it never got (SIGSEGV in libc's memset). Hand tracking stays off for
 * the run (its start then finds no memory), and VrHand's queue is the game's (system.c). */
static int hand_give(void) {
  if (!g_res.hand_keep)
    return 0;
  LOG("mem: the %lu MB held for hand tracking goes to the game (it needs the whole range): hand tracking is "
      "off for this run -> 0x%x", HAND_HOLD >> 20, sceKernelReleaseDirectMemory(g_res.hand_keep, HAND_HOLD));
  g_res.hand_keep = 0;
  g_cq_hands_off = 1;
  return 1;
}

/* A request that fails as invalid fails on any console, and no room makes it work: RESIDENT EVIL 7 (report 326) asked
 * for 0 KB (0x80020016, EINVAL), and the room-making below gave 96 MB of the reserve to the spare and the PS VR2 hold
 * to the game for it; the game then took that room and PS VR2 found 4 MB ("no room for PS VR2, the game is left
 * alone"). RE7 375 and DiRT Rally 84/85 made the same kind of request. */
#define DMEM_EINVAL ((int)0x80020016)
static int dmem_room_helps(int rc, size_t len) { return len != 0 && rc != DMEM_EINVAL; }

/* The size a game is told for its direct memory: what it can get. With the reserve in the extra segment the
 * PS VR2 hold (and the hand tracking hold) sit at the top of the game's own range until VR starts, memory a
 * PS4 never took from a game: PS VR's libraries had system memory of their own. Told the whole range, RE7
 * (484, 485, 460) sized its last block from it and either crashed beside the holds or took the PS VR2 hold
 * and left 4 MB ("no room for PS VR2"). So the holds are left out of the size, as long as they are held, and
 * for good once the PS VR2 libraries and VrHand have their memory in them. */
static size_t told_of(size_t real) {
  if (g_res.size && !g_res.hidden && real > g_res.size + RESERVE_HIDE)
    return reserve_reported();
  if (g_res.hidden) {
    size_t held = (g_res.keep || g_res.libs ? RESERVE_HIDE : 0) + (g_res.hand_keep || g_res.hand_used ? HAND_HOLD : 0);
    return real > held ? real - held : real;
  }
  return real;
}

/* Blood & Truth takes all the direct memory it is told of as its own: page by page from the bottom, and to change a
 * page's memory type it releases the page and asks for that same page again. It looks at neither the result nor the
 * address it got, and maps the page (1.10 eboot 0xf54200, 0xf543c0).
 * libSceAgcDriver takes 2 MB (type 12) in its start routine, before any import of its can be taken over (9.20 and
 * 10.40, sce_agc_initialize_internal_memory), looking from address 0 up: the first free 2 MB of the game's range, right
 * above the pages the game uses so far, not the hold freed for it. In it are the driver's own GPU packets and the
 * memory it lends to Agc (sceAgcDriverGetReservedDmemForAgc), whose packets Hmd2 copies into its buffers. The game
 * then got to those pages: "in its own range 0xb8a00000-0xb8a10000 failed ... in use there 0xb8a00000-0xb8c00000
 * (2048 KB, type 12)" in 317, 335, 342, 479, 491 and 530, then Hmd2 buffers with the game's floats in them and GPU
 * stops (60, 132, 171, 193, 225, 407 stopped the same way on builds without that line).
 * So while that library starts, everything free in the game's range is taken and the hold is all it finds. The
 * game's own requests wait for that (a few ms): a page it released just before is free again when its request goes
 * through. */
static volatile int g_dmem_shut, g_dmem_in; /* shut: the game's requests wait; in: those inside the kernel now */
#define DMEM_WAIT_MAX 5000 /* x 100 us at least (about 1 ms each on the console): never longer than 5 s */

static void dmem_enter(void) {
  for (u32 k = 0;; k++) {
    __atomic_fetch_add(&g_dmem_in, 1, __ATOMIC_SEQ_CST);
    if (!__atomic_load_n(&g_dmem_shut, __ATOMIC_SEQ_CST) || k >= DMEM_WAIT_MAX)
      return;
    __atomic_fetch_sub(&g_dmem_in, 1, __ATOMIC_SEQ_CST);
    sceKernelUsleep(100);
  }
}
static void dmem_leave(void) { __atomic_fetch_sub(&g_dmem_in, 1, __ATOMIC_SEQ_CST); }

#define FILL_MAX 2048
static struct {
  s64 at;
  size_t len;
} g_fill[FILL_MAX];
static u32 g_nfill;

/* takes what is free in a..b, the largest area first, down to 64 KB */
static void fill_range(s64 a, s64 b) {
  while (g_nfill < FILL_MAX && a < b) {
    s64 at = 0, got = 0;
    size_t len = 0;
    if (sceKernelAvailableDirectMemorySize(a, b, 0x10000, &at, &len) != 0)
      return;
    len &= ~(size_t)0xffff;
    if (!len || sceKernelAllocateDirectMemory(at, at + (s64)len, len, 0x10000, 0, &got) != 0)
      return;
    g_fill[g_nfill].at = got, g_fill[g_nfill++].len = len;
  }
}

/* the place kept for the PS VR2 libraries outside what the game was told (0: the game has it) */
static s64 libs_place(void) {
  return g_res.hidden ? g_res.libs : g_res.size && reserve_reported() < (size_t)g_res.phys ? (s64)reserve_reported() : 0;
}

/* 1 when the game's range is shut and only the place above is free; dmem_open() ends it */
static int dmem_shut(const char *lib) {
  s64 at = libs_place(), room = 0;
  size_t len = 0;
  if (!at || sceKernelAvailableDirectMemorySize(at, at + (s64)RESERVE_HIDE, 0x200000, &room, &len) != 0 || len < 0x200000) {
    LOG("mem: %s starts with no place of its own free (0x%lx, %lu KB): its memory comes from the game's range", lib, at,
        len >> 10);
    return 0;
  }
  __atomic_store_n(&g_dmem_shut, 1, __ATOMIC_SEQ_CST);
  for (u32 k = 0; k < 1000 && __atomic_load_n(&g_dmem_in, __ATOMIC_SEQ_CST); k++)
    sceKernelUsleep(100);
  g_nfill = 0;
  fill_range(0, at);
  fill_range(at + (s64)RESERVE_HIDE, (s64)sceKernelGetDirectMemorySize());
  return 1;
}

static void dmem_open(const char *lib) {
  size_t sum = 0;
  for (u32 i = 0; i < g_nfill; i++) {
    sum += g_fill[i].len;
    sceKernelReleaseDirectMemory(g_fill[i].at, g_fill[i].len);
  }
  __atomic_store_n(&g_dmem_shut, 0, __ATOMIC_SEQ_CST);
  /* what the library took, where: nothing in the place kept for it means it went to the game's range after all */
  s64 at = libs_place(), end = at + (s64)RESERVE_HIDE, q[3], first = 0;
  size_t took = 0;
  for (int i = 0; i < 64 && at < end && sceKernelDirectMemoryQuery(at, 1, q, sizeof q) == 0 && q[0] < end && q[1] > at; i++) {
    first = first ? first : q[0];
    took += (size_t)(q[1] - q[0]), at = q[1];
  }
  LOG("mem: %s started with the game's free memory held back (%u areas, %lu MB%s): %lu KB taken in the place kept for "
      "the PS VR2 libraries, from 0x%lx", lib, g_nfill, sum >> 20, g_nfill == FILL_MAX ? ", more left" : "", took >> 10, first);
}

/* A range narrower than the game's memory is a slot the game picked: Skyrim VR (report 265) asks for
 * 2 MB at 0x200000-0x400000, then each next 2 MB, and lays its heap out by those offsets. A block
 * from the extra segment (0x4155c00000 there) breaks that layout; it died 0.65 s later in libkernel
 * (rip 0x80003a7ca, as 211 on 0.9.15). Such a request keeps the kernel's own answer, and the log
 * names what holds the slot, the part no report has shown yet. */
static int game_slot(s64 start, s64 end) {
  size_t told = told_of(CALL_REAL(size_t(*)(void), sceKernelGetDirectMemorySize));
  return start > 0 || (end > 0 && (size_t)end < told);
}

/* 1 when the slot is in the PS VR2 hold (the game then gets the hold back, as keep_give's last resort) */
static int log_slot_holder(const char *what, s64 start, s64 end, size_t len, int rc) {
  static u32 n;
  s64 q[3] = {0, 0, -1};
  int qrc = sceKernelDirectMemoryQuery ? sceKernelDirectMemoryQuery(start, 1, q, sizeof q) : -1;
  int in = qrc == 0 && q[0] < end && q[1] > start;
  LOG_FIRST(n, 12, "mem: the game's %s of %lu KB in its own range 0x%lx-0x%lx failed (0x%x), no block from elsewhere: "
            "%s 0x%lx-0x%lx (%lu KB, type %ld)%s", what, len >> 10, start, end, rc,
            in ? "in use there" : "next in use", qrc == 0 ? q[0] : 0, qrc == 0 ? q[1] : 0,
            qrc == 0 ? (unsigned long)((q[1] - q[0]) >> 10) : 0, q[2],
            in && g_res.keep && q[0] <= g_res.keep && q[1] > g_res.keep ? " = the PS VR2 hold"
            : in && g_res.hand_keep && q[0] <= g_res.hand_keep && q[1] > g_res.hand_keep ? " = the hand tracking hold" : "");
  return in && g_res.keep && g_res.keep < end && g_res.keep + (s64)RESERVE_HIDE > start;
}

size_t h_sceKernelGetDirectMemorySize(void) {
  size_t real = CALL_REAL(size_t(*)(void), sceKernelGetDirectMemorySize), told = told_of(real);
  static u32 nq;
  if (nq < 4) {
    const char *mod;
    u64 from = (u64)__builtin_return_address(0), base = vr2_module_of(from, &mod);
    LOG_FIRST(nq, 4, "mem: the game asks for its direct memory size (from %s+0x%lx): told %lu MB of %lu", mod,
              (unsigned long)(from - base), (unsigned long)(told >> 20), (unsigned long)(real >> 20));
  }
  return told;
}

/* What the spare below the reserve can become (spare_grow stops at RESERVE_NEED) */
static size_t spare_room(void) {
  size_t grow = g_res.size > RESERVE_NEED ? (g_res.size - RESERVE_NEED) & ~(RESERVE_STEP - 1) : 0;
  return (size_t)(g_res.spare_end - g_res.spare) + grow;
}

/* PROFILE_DMEM_FIRST (core/dmem_learn.h): a request over the game's whole range tries the extra segment first when
 * it can fit there, so the game's fixed blocks leave room for the holds in its own range (RE7 524/526). 0 when it
 * went there. */
static int dmem_first(s64 start, s64 end, size_t len, size_t align, int type, s64 *phys) {
  typedef int (*fn)(s64, s64, size_t, size_t, int, s64 *);
  if (!(vr_profile() & PROFILE_DMEM_FIRST) || !g_res.hidden || !dmem_room_helps(0, len) || game_slot(start, end) ||
      len > spare_room())
    return -1;
  size_t given0 = g_res.given;
  int rc;
  do
    rc = CALL_ORIG(fn, sceKernelAllocateDirectMemory, g_res.spare, g_res.spare_end, len, align, type, phys);
  while (rc != 0 && spare_grow());
  static u32 n;
  LOG_FIRST(n, 16, "mem: the game's %lu KB allocation (0x%lx-0x%lx, type %d) goes to the extra segment first "
            "(profile: its blocks fill its range; %lu MB of the reserve added to it, %lu MB left) -> 0x%x at 0x%lx",
            len >> 10, start, end, type, (g_res.given - given0) >> 20, g_res.size >> 20, rc, rc == 0 && phys ? *phys : 0);
  return rc == 0 ? 0 : -1;
}

/* A request that ended at the size the game was told ends at the size it is told now (the holds went back): RE7
 * 526 asked 0x0-0x13e000000 told 5088 MB, and its block only fits up to 0x13fc00000. */
static s64 told_now(s64 end, s64 *told, size_t real) {
  s64 was = *told;
  *told = (s64)told_of(real);
  return end == was ? *told : end;
}

static int game_allocate(s64 start, s64 end, size_t len, size_t align, int type, s64 *phys) {
  typedef int (*fn)(s64, s64, size_t, size_t, int, s64 *);
  if (g_res.size && dmem_first(start, end, len, align, type, phys) == 0)
    return 0;
  int rc = CALL_ORIG(fn, sceKernelAllocateDirectMemory, start, end, len, align, type, phys);
  static u32 nalloc;
  LOG_FIRST(nalloc, 48, "mem: game alloc %lu KB (0x%lx-0x%lx, align 0x%lx, type %d) -> 0x%x at 0x%lx",
            len >> 10, start, end, align, type, rc, rc == 0 && phys ? *phys : 0);
  if (rc == 0 || !g_res.size || !dmem_room_helps(rc, len))
    return rc;
  if (g_res.hidden && game_slot(start, end)) {
    if (log_slot_holder("allocation", start, end, len, rc) && keep_give())
      rc = CALL_ORIG(fn, sceKernelAllocateDirectMemory, start, end, len, align, type, phys);
    return rc;
  }
  if (g_res.hidden) {
    size_t given0 = g_res.given;
    do
      rc = CALL_ORIG(fn, sceKernelAllocateDirectMemory, g_res.spare, g_res.spare_end, len, align,
                     type, phys);
    while (rc != 0 && spare_grow());
    /* KB and the memory type (Blood & Truth #60 on 12.02 spilled dozens of 64 KB blocks, logged as
     * "0 MB", just before its GPU stopped: which kind of memory went there is the question) */
    static u32 nspill;
    static size_t spilled;
    spilled += rc == 0 ? len : 0;
    LOG_FIRST(nspill, 32, "mem: the game's %lu KB allocation (0x%lx-0x%lx, type %d, align 0x%lx) goes to the extra segment "
              "(%lu MB of the reserve added to it, %lu MB left, %lu KB there in all) -> 0x%x at 0x%lx", len >> 10, start, end,
              type, align,
              (g_res.given - given0) >> 20, g_res.size >> 20, spilled >> 10, rc, rc == 0 && phys ? *phys : 0);
    int gave = 0;
    size_t real = CALL_REAL(size_t(*)(void), sceKernelGetDirectMemorySize);
    s64 told = (s64)told_of(real);
    if (rc != 0 && keep_give()) {
      gave = 1;
      end = told_now(end, &told, real);
      rc = CALL_ORIG(fn, sceKernelAllocateDirectMemory, start, end, len, align, type, phys);
    }
    if (rc != 0 && hand_give()) {
      gave = 1;
      end = told_now(end, &told, real);
      rc = CALL_ORIG(fn, sceKernelAllocateDirectMemory, start, end, len, align, type, phys);
    }
    if (gave)
      LOG("mem: the game's %lu KB allocation (to 0x%lx) with the holds given back -> 0x%x at 0x%lx", len >> 10, end,
          rc, rc == 0 && phys ? *phys : 0);
    /* The game's own blocks need the whole range: the payload's learner (core/dmem_learn.h) moves the next start's
     * blocks that fit to the extra segment first. Not again once the profile says so. */
    if (gave && rc == 0 && !(vr_profile() & PROFILE_DMEM_FIRST))
      LOG(DL_MARK ": its next start puts its blocks in the extra segment first");
    return rc;
  }
  size_t given0 = g_res.given;
  while (rc != 0) {
    s64 told = g_res.size ? (s64)reserve_reported() : 0;
    if (!reserve_give_step())
      break;
    if (end == told) /* the size it was told: now a step more */
      end = g_res.size ? (s64)reserve_reported() : (s64)g_res.total;
    rc = CALL_ORIG(fn, sceKernelAllocateDirectMemory, start, end, len, align, type, phys);
  }
  LOG("mem: the game's %lu MB allocation needed %lu MB of the reserve back -> 0x%x (%lu MB left, "
      "%lu in use)", len >> 20, (g_res.given - given0) >> 20, rc, g_res.size >> 20, g_res.used >> 20);
  return rc;
}

int h_sceKernelAllocateDirectMemory(s64 start, s64 end, size_t len, size_t align, int type,
                                    s64 *phys) {
  dmem_enter();
  int rc = game_allocate(start, end, len, align, type, phys);
  dmem_leave();
  return rc;
}

/* A memory pool takes its direct memory here (sceKernelMemoryPoolExpand: search start and end,
 * length, alignment, physical address out). Tetris Effect (UE4) has all 5376 MB of its direct
 * memory in use at its entry point without having asked for its size (10-31): its pool is the
 * likely taker, so the payload traps this too and the reserve is set aside before it. Like an
 * allocation, a pool that can't fit beside the reserve gets the reserve back step by step. */
static int game_pool_expand(s64 start, s64 end, size_t len, size_t align, s64 *phys) {
  typedef int (*fn)(s64, s64, size_t, size_t, s64 *);
  int rc = CALL_ORIG(fn, sceKernelMemoryPoolExpand, start, end, len, align, phys);
  static u32 n;
  LOG_FIRST(n, 16, "mem: game pool expand %lu MB (0x%lx-0x%lx, align 0x%lx) -> 0x%x at 0x%lx",
            len >> 20, start, end, align, rc, rc == 0 && phys ? *phys : 0);
  if (rc == 0 || !g_res.size || !dmem_room_helps(rc, len))
    return rc;
  if (g_res.hidden && game_slot(start, end)) {
    if (log_slot_holder("pool", start, end, len, rc) && keep_give())
      rc = CALL_ORIG(fn, sceKernelMemoryPoolExpand, start, end, len, align, phys);
    return rc;
  }
  if (g_res.hidden) {
    size_t given0 = g_res.given;
    do
      rc = CALL_ORIG(fn, sceKernelMemoryPoolExpand, g_res.spare, g_res.spare_end, len, align, phys);
    while (rc != 0 && spare_grow());
    LOG("mem: the game's %lu MB pool goes to the extra segment (%lu MB of the reserve added to it, "
        "%lu MB left) -> 0x%x at 0x%lx", len >> 20, (g_res.given - given0) >> 20, g_res.size >> 20,
        rc, rc == 0 && phys ? *phys : 0);
    size_t real = CALL_REAL(size_t(*)(void), sceKernelGetDirectMemorySize);
    s64 told = (s64)told_of(real);
    if (rc != 0 && keep_give()) {
      end = told_now(end, &told, real);
      rc = CALL_ORIG(fn, sceKernelMemoryPoolExpand, start, end, len, align, phys);
    }
    return rc;
  }
  size_t given0 = g_res.given;
  while (rc != 0 && reserve_give_step())
    rc = CALL_ORIG(fn, sceKernelMemoryPoolExpand, start, end, len, align, phys);
  LOG("mem: the game's %lu MB pool needed %lu MB of the reserve back -> 0x%x (%lu MB left)",
      len >> 20, (g_res.given - given0) >> 20, rc, g_res.size >> 20);
  return rc;
}

int h_sceKernelMemoryPoolExpand(s64 start, s64 end, size_t len, size_t align, s64 *phys) {
  dmem_enter();
  int rc = game_pool_expand(start, end, len, align, phys);
  dmem_leave();
  return rc;
}

/* length, alignment, type, physical address out: no range to look in. Only so that it waits like the others. */
int h_sceKernelAllocateMainDirectMemory(size_t len, size_t align, int type, s64 *phys) {
  dmem_enter();
  int rc = CALL_ORIG(int(*)(size_t, size_t, int, s64 *), sceKernelAllocateMainDirectMemory, len, align, type, phys);
  dmem_leave();
  return rc;
}

/* A7, Tetris Effect: which call of its allocator's start fails once the reserve is in (it aborts on
 * any of them). They only log. The question the agent went in on is not seen here: it is made
 * again from inside libkernel. */
int h_sceKernelAvailableDirectMemorySize(s64 start, s64 end, size_t align, s64 *phys, size_t *size) {
  typedef int (*fn)(s64, s64, size_t, s64 *, size_t *);
  dmem_enter();
  int rc = CALL_ORIG(fn, sceKernelAvailableDirectMemorySize, start, end, align, phys, size);
  dmem_leave();
  static u32 n;
  LOG_FIRST(n, 16, "mem: game asks what is available (0x%lx-0x%lx, align 0x%lx) -> 0x%x: %lu MB at 0x%lx",
            start, end, align, rc, rc == 0 && size ? *size >> 20 : 0, rc == 0 && phys ? *phys : 0);
  return rc;
}

int h_sceKernelMemoryPoolReserve(void *addr, size_t len, size_t align, int flags, void **out) {
  typedef int (*fn)(void *, size_t, size_t, int, void **);
  int rc = CALL_ORIG(fn, sceKernelMemoryPoolReserve, addr, len, align, flags, out);
  static u32 n;
  LOG_FIRST(n, 16, "mem: game pool reserve %lu MB at 0x%lx (align 0x%lx, flags 0x%x) -> 0x%x at 0x%lx",
            len >> 20, (u64)addr, align, flags, rc, rc == 0 && out ? (u64)*out : 0);
  return rc;
}

int vr2_has_reserve(void) { return g_res.va != 0; }

size_t vr2_room(void) {
  if (g_res.va)
    return g_res.size - g_res.used;
  s64 fs = 0;
  size_t free_sz = 0;
  sceKernelAvailableDirectMemorySize(0, (s64)sceKernelGetDirectMemorySize(), 0x10000, &fs, &free_sz);
  return free_sz;
}

/* ... from the reserve, else of the first type that is available */
void *vr2_dalloc(size_t size, size_t align) {
  static const int types[] = {0, 3, 10, 12};
  size = (size + 0xffff) & ~(size_t)0xffff;
  if (align < 0x10000)
    align = 0x10000;
  void *va = reserve_take(size, align);
  if (va)
    return va;
  for (unsigned t = 0; t < sizeof types / sizeof types[0]; t++) {
    va = vr2_dalloc_type(size, align, types[t]);
    if (va)
      return va;
  }
  /* flexible memory with GPU access, where the system allows it for a PS4 process */
  size_t flex = 0;
  sceKernelAvailableFlexibleMemorySize(&flex);
  va = 0;
  int frc = flex >= size ? sceKernelMapFlexibleMemory(&va, size, 0x33, 0) : -1;
  static u32 nflex;
  LOG_FIRST(nflex, 8, "vr2: flexible memory: %lu MB free, GPU map of 0x%lx -> 0x%x", flex >> 20,
            size, frc);
  if (frc == 0 && va) {
    memset(va, 0, size);
    return va;
  }
  s64 fs = 0;
  size_t free_sz = 0;
  sceKernelAvailableDirectMemorySize(0, (s64)sceKernelGetDirectMemorySize(), 0x10000, &fs, &free_sz);
  LOG("vr2: out of direct memory (0x%lx bytes; reserve %lu of %lu MB used, largest free %lu KB)",
      size, g_res.used >> 20, g_res.size >> 20, free_sz >> 10);
  return 0;
}

/* ---------------------------------------------------------------- texture descriptors */
u64 tsharp_base(const u32 *t) { return ((u64)t[0] | ((u64)(t[1] & 0xff) << 32)) << 8; }
u32 tsharp_width(const u32 *t) { return (t[2] & 0x3fff) + 1; }
u32 tsharp_height(const u32 *t) { return ((t[2] >> 14) & 0x3fff) + 1; }

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

/* Which pixels of a layer's texture show which field of view, from its uv mapping
 * (u = tan * scale + offset, x right and y down). If the mapping fits the field of view the game
 * was given (sceHmdGetFieldOfView), the window is the part of the texture that covers it (less
 * than the whole texture under dynamic resolution); otherwise the game chose its own and the window
 * is the whole texture (or this eye's half of a shared one). */
/* The texture rows and columns an eye's view covers, and that view's tangents. A negative uv scale
 * is a flipped texture (Unity draws its eyes upside down: scale_y < 0); the window is then the
 * same pixels and the tangents come from both of its edges. */
void vr_eye_window(const struct vr_layer *l, int eye, struct eye_window *o) {
  const u32 *t = l->tsharp[eye];
  u32 W = tsharp_width(t), H = tsharp_height(t);
  const struct hmd_eye_uv *uv = &l->uv[eye];
  float sx = uv->scale_x, ox = uv->offset_x, sy = uv->scale_y, oy = uv->offset_y;
  if (sx == 0 || sy == 0) {
    sx = sx == 0 ? 1 : sx, sy = sy == 0 ? 1 : sy;
    static u32 n;
    LOG_FIRST(n, 2, "vr2: unexpected uv scale %f %f", uv->scale_x, uv->scale_y);
  }
  const struct hmd_fov *f = vr_title_fov();
  float L = eye ? f->tan_in : f->tan_out, R = eye ? f->tan_out : f->tan_in;
  float ua = ox - L * sx, ub = ox + R * sx, va = oy - f->tan_top * sy, vb = oy + f->tan_bottom * sy;
  float u0 = ua < ub ? ua : ub, u1 = ua < ub ? ub : ua, v0 = va < vb ? va : vb, v1 = va < vb ? vb : va;
  int shared = !memcmp(l->tsharp[0], l->tsharp[1], 32);
  float lo = 0.0f, hi = 1.0f;
  if (shared) /* side by side: this eye's half holds its centre (u at tan 0) */
    lo = ox < 0.5f ? 0.0f : 0.5f, hi = lo + 0.5f;
  const float slack = 0.02f;
  if (!(u0 >= lo - slack && u1 <= hi + slack && v0 >= -slack && v1 <= 1 + slack && u1 > u0)) {
    u0 = lo, u1 = hi, v0 = 0.0f, v1 = 1.0f;
  }
  u0 = clampf(u0, lo, hi), u1 = clampf(u1, lo, hi), v0 = clampf(v0, 0, 1), v1 = clampf(v1, 0, 1);
  u32 x0 = (u32)(u0 * (float)W + 0.5f), x1 = (u32)(u1 * (float)W + 0.5f);
  u32 y0 = (u32)(v0 * (float)H + 0.5f), y1 = (u32)(v1 * (float)H + 0.5f);
  if (x1 <= x0)
    x1 = x0 + 1;
  if (y1 <= y0)
    y1 = y0 + 1;
  o->x = x0, o->y = y0, o->w = x1 - x0, o->h = y1 - y0;
  /* the window's edges in tangents (x right, y down), from the pixels it really covers */
  float tx0 = ((float)x0 / (float)W - ox) / sx, tx1 = ((float)x1 / (float)W - ox) / sx;
  float ty0 = ((float)y0 / (float)H - oy) / sy, ty1 = ((float)y1 / (float)H - oy) / sy;
  o->left = -(tx0 < tx1 ? tx0 : tx1), o->right = tx0 < tx1 ? tx1 : tx0;
  o->up = -(ty0 < ty1 ? ty0 : ty1), o->down = ty0 < ty1 ? ty1 : ty0;
}

/* ---------------------------------------------------------------- the PS5 libraries */
/* They are PS5-only (ELF ABI version 2); the payload built version-3 fake-signed copies from this
 * console's firmware. The injector copies each into the game's sandbox right before it loads and
 * deletes it after (the sandbox has room for about 1.5 MB). */
static int load_stack(void) {
  static const char *const names[NLIBS] = {"libSceAgcDriver.sprx", "libSceAgc.sprx",
                                           "libSceHmd2.sprx", "libSceVrTracker2.sprx"};
  int h[NLIBS] = {-1, -1, -1, -1}, ok = 1;
  char path[64];
  for (int i = 0; i < NLIBS && ok; i++) {
    agent_call(CMD_STAGE, (u64)i, 0, 0, 0, 3000, 4, 0);
    agent_snprintf(path, sizeof path, "/tgovr/%s", names[i]);
    int res = 0, shut = i == LIB_AGCDRIVER && dmem_shut(names[i]);
    h[i] = sceKernelLoadStartModule(path, 0, 0, 0, 0, &res);
    if (shut)
      dmem_open(names[i]);
    LOG("vr2: load %s -> 0x%x (start 0x%x)", names[i], h[i], res);
    ok = h[i] >= 0;
    agent_call(CMD_STAGE, (u64)i, 1, 0, 0, 3000, 4, 0);
  }
  u64 a[4];
  for (int i = 0; i < 4; i++)
    a[i] = i < NLIBS && h[i] >= 0 ? (u64)h[i] : 0;
  agent_call(CMD_STUB, a[0], a[1], a[2], a[3], 3000, 4, 0);
  if (!ok)
    return -1;
  ps5compat_install(h);
  gen1_install(h);
  agent_request(CMD_RESOLVE);
  return sceHmd2Initialize && sceHmd2ReprojectionSetParam && sceVrTracker2GetResult &&
                 sceVideoOutRegisterBuffers2
             ? 0
             : -1;
}

/* PS VR2's field of view (out, in, top, bottom tangents of the left eye): compose's eye pictures
 * cover it */
static float g_hmd2_fov[4];

static int open_hmd(void) {
  u8 init[16] = {0};
  int rc = sceHmd2Initialize(init);
  float fov[16];
  memset(fov, 0, sizeof fov);
  int frc = sceHmd2GetFieldOfViewWithoutHandle(fov);
  memcpy(g_hmd2_fov, fov, sizeof g_hmd2_fov);
  LOG("vr2: PS VR2 field of view -> 0x%x: out %f in %f top %f bottom %f", frc, fov[0], fov[1], fov[2], fov[3]);
  if (g_vr.user_id < 0) {
    s32 u = -1;
    if (sceUserServiceGetInitialUser(&u) == 0)
      g_vr.user_id = u;
  }
  g_hmd = sceHmd2Open(g_vr.user_id, 0, 0, 0);
  u8 info[64];
  memset(info, 0, sizeof info);
  sceHmd2GetDeviceInformation(info);
  LOG("vr2: Hmd2Initialize 0x%x, Hmd2Open 0x%x (status %u, worn %u, lens separation %u)", rc,
      g_hmd, *(u32 *)info, info[20], info[21]);
  /* The lenses are set to the player's eye distance, which the game should draw its eyes apart
   * by. Games ask once, before PS VR2 is up, so it is kept for the next start. */
  if (info[21] >= 50 && info[21] <= 80 && (u32)(g_vr.ipd * 1000.0f + 0.5f) != info[21]) {
    agent_call(CMD_SAVE_IPD, (u64)info[21] * 1000, 0, 0, 0, 3000, 4, 0);
    LOG("vr2: eye distance %u mm kept for the next start (this one draws at %f mm)", info[21],
        g_vr.ipd * 1000.0f);
  }
  return g_hmd < 0 ? -1 : 0;
}

/* VR mode only switches on once PS VR2 is ready (Hmd2 status 0). Switched while the headset is
 * off (status 2), the system puts its own "turn on PS VR2" screen over the game. The game runs on
 * meanwhile. A status other than "off" that never turns ready gets 20 s. */
static void wait_headset_ready(void) {
  u8 info[64];
  u32 last_st = ~0u, last_worn = ~0u;
  for (u32 i = 0; g_shared.cmd != CMD_QUIT; i++) {
    memset(info, 0, sizeof info);
    int rc = sceHmd2GetDeviceInformation(info);
    u32 st = *(u32 *)info;
    if (rc == 0 && st == 0) {
      if (i)
        LOG("vr2: headset ready after %u s", i / 2);
      return;
    }
    if (i == 0)
      LOG("vr2: headset not ready (status %u, rc 0x%x): VR mode waits for it", st, rc);
    /* Status 2 for a whole run (Iron Man 221: 2 minutes, Deracine 197/200, Battlefront 198) said
     * nothing more after the first line: each change, and every 30 s still waiting, with worn and the
     * first device bytes, so a headset that was on and worn shows apart from one left asleep. */
    if (i && (st != last_st || info[20] != last_worn || i % 60 == 0))
      LOG("vr2: headset still not ready after %u s: status %u, worn %u, rc 0x%x, info %02x%02x%02x%02x "
          "%02x%02x%02x%02x %02x%02x%02x%02x", i / 2, st, info[20], rc, info[4], info[5], info[6], info[7],
          info[8], info[9], info[10], info[11], info[20], info[21], info[22], info[23]);
    last_st = st, last_worn = info[20];
    if (i == 2)
      vr2_notify("TGOVR: turn on your PS VR2. The game goes to the headset as soon as it's on.");
    if (st != 2 && i >= 40) {
      LOG("vr2: headset status %u for 20 s, switching anyway", st);
      return;
    }
    sceKernelUsleep(500000);
  }
}

/* ---------------------------------------------------------------- output */
static int reproj_init(void) {
  struct size_align wb = sceHmd2ReprojectionQueryBufferSizeAlign();
  struct size_align db = sceHmd2ReprojectionQueryDisplayBufferSizeAlign();
  void *work = vr2_dalloc(wb.size, wb.align), *disp = vr2_dalloc(db.size, db.align);
  if (!work || !disp)
    return -1;
  u8 rp[72];
  memset(rp, 0, sizeof rp);
  *(void **)(rp + 0x00) = work;
  *(void **)(rp + 0x08) = disp;
  /* the reprojection thread gets the game's own PS VR reprojection priority and CPUs (a PS4
   * process may not use the cores a PS5 app would name) */
  *(u32 *)(rp + 0x10) = g_vr.reproj_prio > 0 ? (u32)g_vr.reproj_prio : 256;
  *(s32 *)(rp + 0x14) = g_vr.reproj_affinity ? (s32)g_vr.reproj_affinity : 0x30;
  *(u32 *)(rp + 0x18) = 1;
  /* No positional reprojection here: CotM sets mode 2, but with a PS4 game's layer (no foveation
   * tables, the translated shader) mode 2 turned the right eye red and the left black with white
   * flashes (headset, 10-31). Rotation-only, as before. */
  int rc = sceHmd2ReprojectionInitialize(rp, 0);
  LOG("vr2: ReprojectionInitialize -> 0x%x (headset buffers at %p, %lu bytes)", rc, disp, (unsigned long)db.size);
  if (rc != 0 || gen1_upload_shader() != 0)
    return -1;
  ps5compat_allow_vr_layout();
  return 0;
}

static volatile u32 g_vr_mode; /* 0 off, else the Hmd2 mode */

static int vr_mode_on(void) {
  u64 mode = rate_hz() == 90 ? VR_MODE_90HZ : VR_MODE_120HZ;
  if (g_vr_mode == mode)
    return 0;
  wait_headset_ready();
  int rc = -1;
  for (int tries = 0; tries < 30 && g_shared.cmd != CMD_QUIT; tries++) {
    rc = sceHmd2ReprojectionEnableVrMode(mode);
    if (rc == 0)
      break;
    LOG("vr2: EnableVrMode -> 0x%x, retrying", rc);
    sceKernelUsleep(2000000);
  }
  if (rc != 0)
    return -1;
  g_vr_mode = (u32)mode;
  g_vr.refresh_hz = mode == VR_MODE_90HZ ? 90 : 120;
  if (g_vh < 0)
    g_vh = sceVideoOutOpen(0xff, 32, 0, 0);
  LOG("vr2: VR mode on, %u Hz, VR port 0x%x", g_vr.refresh_hz, g_vh);
  astro_vr_ready(); /* Astro Bot 1.00's extras: the motor and the triggers (astro.c) */
  return g_vh < 0 ? -1 : 0;
}

static void vr_mode_off(void) {
  if (!g_vr_mode)
    return;
  int rc = sceHmd2ReprojectionDisableVrMode();
  LOG("vr2: VR mode off (game left VR) -> 0x%x", rc);
  g_vr_mode = 0;
}

/* ---------------------------------------------------------------- tracking */
static volatile int g_tracker_ok;

static int tracker_init(void) {
  u32 qparam[8] = {0x20, 0}, qout[8] = {0};
  if (sceVrTracker2QueryMemory(qparam, qout) != 0)
    return -1;
  void *twork = vr2_dalloc(qout[1], qout[2] > 0x10000 ? qout[2] : 0x10000);
  if (!twork)
    return -1;
  const u64 mask = 0x30; /* CPUs 4 and 5, which a PS4 process may use */
  u8 ip[0x48];
  memset(ip, 0, sizeof ip);
  *(u32 *)(ip + 0x00) = 0x48;
  *(s32 *)(ip + 0x08) = 700;
  *(s32 *)(ip + 0x0c) = 700;
  *(u64 *)(ip + 0x10) = mask;
  *(u64 *)(ip + 0x18) = mask;
  *(void **)(ip + 0x20) = twork;
  *(u32 *)(ip + 0x28) = qout[1];
  *(u32 *)(ip + 0x2c) = qout[2];
  int rc = sceVrTracker2Initialize(ip);
  int rc2 = rc == 0 ? sceVrTracker2RegisterDevice(0, g_hmd) : -1;
  LOG("vr2: VrTracker2 0x%x, headset 0x%x", rc, rc2);
  if (rc != 0 || rc2 != 0)
    return -1;
  g_tracker_ok = 1;
  return 0;
}

/* VrTracker2 on a stack of the agent's own. The game's tracker, reprojection and Move calls come
 * on its threads, and some have little stack left: L.A. Noire (227/228, 13.42) died in its
 * SubmitThread with a write at 0x7eeceade8 and rsp 0x7eeceade0, the stack's end, inside
 * sceVrTracker2GetResult under vr2_head_pose <- vr_get_pose <- h_sceHmdReprojectionStart2dVr. So the
 * call runs here on 512 KB, one caller at a time, with its request and result buffer here too, and
 * the first `n` bytes of the result are copied out. tests/ps4/test_agent_stack.c runs it from a
 * thread with too little stack. */
static u8 g_tstack[0x80000] __attribute__((aligned(64)));
static u8 g_tgp[0x20] __attribute__((aligned(16)));
static u8 g_tres[0x400] __attribute__((aligned(16)));
static volatile u32 g_tlock;

__attribute__((noinline)) int vr2_on_agent_stack(int (*fn)(const void *, void *), const void *a, void *b,
                                                  void *stack_top) {
  int rc;
  __asm__ volatile("mov %%rsp, %%rbx\n\t"
                   "mov %[top], %%rsp\n\t"
                   "call *%[fn]\n\t"
                   "mov %%rbx, %%rsp"
                   : "=&a"(rc), "+D"(a), "+S"(b)
                   : [top] "r"(stack_top), [fn] "r"(fn)
                   : "rbx", "rcx", "rdx", "r8", "r9", "r10", "r11", "memory", "cc", "xmm0", "xmm1", "xmm2",
                     "xmm3", "xmm4", "xmm5", "xmm6", "xmm7", "xmm8", "xmm9", "xmm10", "xmm11", "xmm12", "xmm13",
                     "xmm14", "xmm15");
  return rc;
}

static volatile u32 g_tracker_says;
int vr2_tracker_says(void) { return (int)g_tracker_says; }

int vr2_tracker_result(const void *gp, void *out, size_t n) {
  if (!sceVrTracker2GetResult)
    return -1;
  if (n > sizeof g_tres)
    n = sizeof g_tres;
  while (__atomic_exchange_n(&g_tlock, 1, __ATOMIC_ACQUIRE))
    sceKernelUsleep(20);
  memcpy(g_tgp, gp, sizeof g_tgp);
  int rc = vr2_on_agent_stack((int (*)(const void *, void *))sceVrTracker2GetResult, g_tgp, g_tres,
                              g_tstack + sizeof g_tstack);
  if (rc == 0) {
    memcpy(out, g_tres, n);
    if (sense_quality_says(*(const s32 *)(g_tres + 0x1c)))
      g_tracker_says = 1;
  }
  __atomic_store_n(&g_tlock, 0, __ATOMIC_RELEASE);
  return rc;
}

/* Head pose in VrTracker2 space at `time` (process time, us; 0 = now). Called by the game's
 * tracker hooks (vr.c) on game threads. */
static volatile u32 g_tracking_live;
int vr2_tracking_live(void) { return g_tracking_live; }

int vr2_head_pose(u64 time, float pos[3], float quat[4]) {
  if (!g_tracker_ok)
    return 0;
  u8 gp[0x20], res[0xa0] __attribute__((aligned(16)));
  memset(gp, 0, sizeof gp);
  *(u32 *)(gp + 0x00) = 0x20;
  *(s32 *)(gp + 0x04) = g_hmd;
  /* no further ahead than Horizon Call of the Mountain asks: now + 24 ms (research/03 sec. 9) */
  u64 limit = now_us() + 24000;
  *(u64 *)(gp + 0x10) = time > limit ? limit : time;
  /* FGO VR (report 355): 48573 tracker reads with the headset worn, no "head tracking live" in 2 minutes,
   * and nothing said why: the game got the fixed pose and could only look ahead. After 5 s without it,
   * once: how many answers failed (and the last code), how many stood still, and the last pose. */
  static u64 asked_from;
  static u32 asks, fails, still, told;
  static int last_rc;
  if (!asked_from)
    asked_from = now_us();
  asks++;
  int rc = vr2_tracker_result(gp, res, sizeof res);
  if (rc != 0) {
    fails++, last_rc = rc;
    if (!told && now_us() - asked_from > 5000000) {
      told = 1;
      LOG("vr2: head tracking not live after 5 s: %u of %u answers failed (last 0x%x), %u stood still", fails, asks,
          (u32)last_rc, still);
    }
    return 0;
  }
  /* Right after registration the tracker answers with fixed default poses, not the head; a
   * tracked head changes on every sample: wait for 8 changing samples in a row. */
  static float prev[7];
  static volatile u32 changes, live;
  if (!live) {
    float now[7];
    memcpy(now, res + 0x60, 12);
    memcpy(now + 3, res + 0x70, 16);
    float d = 0;
    for (int i = 0; i < 7; i++)
      d += (now[i] - prev[i]) * (now[i] - prev[i]);
    memcpy(prev, now, sizeof prev);
    changes = d > 1e-12f ? changes + 1 : 0;
    still += d <= 1e-12f;
    if (changes < 8) {
      if (!told && now_us() - asked_from > 5000000) {
        told = 1;
        LOG("vr2: head tracking not live after 5 s: %u of %u answers failed (last 0x%x), %u stood still; last pose "
            "%f %f %f q %f %f %f %f", fails, asks, (u32)last_rc, still, now[0], now[1], now[2], now[3], now[4],
            now[5], now[6]);
      }
      return 0;
    }
    live = 1;
    g_tracking_live = 1;
    LOG("vr2: head tracking live");
  }
  memcpy(pos, res + 0x60, 12);
  memcpy(quat, res + 0x70, 16);
  return 1;
}

/* ---------------------------------------------------------------- the VR port's buffers */
/* VideoOut takes a VR port's buffers in one registration per set (one at a time is refused,
 * 0x8029000a): the game's eye texture pairs are collected first and registered together (set 0);
 * the composed buffers, if a game needs them, are a set of their own (set 1). */
#define MAX_DIRECT 4
#define NCOPY 3 /* the third only with made pictures */
#define COPY_FIRST 8 /* the composed buffers' indexes on the VR port */
static u8 g_layers[MAX_DIRECT + NCOPY][2][0x130] __attribute__((aligned(16)));
static struct layer_set g_sets[MAX_DIRECT + NCOPY];
static struct {
  u64 base[MAX_DIRECT][2];
  u32 tsharp[MAX_DIRECT][2][8];
  u32 n, frames, registered, failed, too_many;
} g_direct;
static struct {
  struct compose_target t[NCOPY];
  u32 ready, failed, n;
  u64 sent[NCOPY]; /* the frame each went out as last */
} g_copy;
static int submit_frame(u64 frame, int b, const struct vr_frame *f, const struct eye_window w[2], u32 tw[2], u32 th[2],
                        int world_locked);
#include "made_out.h"
/* PS VR's lens view as Hmd2 layer 1 of the composed buffers. Hmd2 gives an overlay layer (param
 * +0x9c = 1) no render pose and leaves it out of reprojection (libSceHmd2 0xb1b1: pose, time and
 * frame zeroed; 0xc978 / 0xcb38 skip the reprojection maths when the layer's flag at 0xaf0 is 0),
 * so the rim stays fixed in the view, as PS VR's lens pass drew it after reprojection. Call of the
 * Mountain sends a second layer the same way (priority 0, two eye textures, research/03 sec. 9). */
static struct {
  u32 tsharp[2][8], size;
  float tan;
  int on;
} g_lens;

/* tables: compose's warp (eye, across/down gfx10 T#s), or 0. A layer entry carries them as Call of
 * the Mountain's do (libSceHmd2 sub_1bba0 / sub_1e980, research/06 section 3): +0x44 fsrEn, then per
 * eye 0x60 bytes from +0x48: the across table, the down table, 32 unused bytes. */
static int register_many(int set, u32 start, u32 n, u32 slot0, const u32 (*tl)[8],
                         const u32 (*tr)[8], u32 w, u32 h, const u32 (*mask)[8],
                         const u32 (*tables)[2][8]) {
  struct vo_buffer bufs[MAX_DIRECT];
  memset(bufs, 0, sizeof bufs);
  for (u32 i = 0; i < n; i++) {
    u8 *l = g_layers[slot0 + i][0];
    memset(g_layers[slot0 + i], 0, sizeof g_layers[0]);
    *(u32 *)l = 0x10;
    memcpy(l + 0x04, tl[i], 32);
    memcpy(l + 0x24, tr[i], 32);
    if (tables) {
      l[0x44] = 1;
      for (int e = 0; e < 2; e++)
        for (int a = 0; a < 2; a++)
          memcpy(l + 0x48 + e * 0x60 + a * 0x20, tables[e][a], 32);
    }
    if (mask) {
      u8 *m = g_layers[slot0 + i][1];
      *(u32 *)m = 0x10;
      memcpy(m + 0x04, mask[0], 32);
      memcpy(m + 0x24, mask[1], 32);
    }
    g_sets[slot0 + i].layers = l;
    g_sets[slot0 + i].count = mask ? 2 : 1;
    bufs[i].data = &g_sets[slot0 + i];
  }
  u8 attr[80];
  memset(attr, 0, sizeof attr);
  sceVideoOutSetBufferAttribute2(attr, 0x8000000000000000ull, 0, w, h, 0, 0, 0);
  int rc = sceVideoOutRegisterBuffers2(g_vh, set, (s32)start, bufs, (s32)n, attr, 0x10, 0);
  LOG("vr2: VR port set %d: %u buffers from %u, %ux%u%s -> 0x%x (reserve: %lu of %lu MB used)", set, n,
      start, w, h, tables ? " with the warp tables" : "", rc, g_res.used >> 20, g_res.size >> 20);
  return rc;
}

/* the game's eye texture pairs, as they come (plain Start frames only) */
/* a frame that is just the game's eye pair: Start, or StartMultilayer with one eye-pair layer
 * (Beat Saber) */
/* A frame Hmd2 can take as it is: one eye layer, each eye in a texture of its own. Eyes side by
 * side in one texture (Farpoint: 1920x1080, 960 each) are copied apart: Hmd2 samples past an eye's
 * window as it reprojects, and there it read the other eye (a strip of it at the edge on turns). */
static int plain_pair(const struct vr_frame *f) {
  const struct hmd_eye_uv *uv = f->layer[0].uv;
  return f->nlayers == 1 && f->layer[0].kind == LAYER_EYES &&
         (f->source == SRC_START || f->source == SRC_MULTILAYER) && uv[0].scale_x > 0 &&
         uv[0].scale_y > 0 && uv[1].scale_x > 0 && uv[1].scale_y > 0 && /* a flipped one is copied */
         tsharp_base(f->layer[0].tsharp[0]) != tsharp_base(f->layer[0].tsharp[1]) &&
         (vr_profile() & PROFILE_DIRECT); /* otherwise composed (compose.c) */
}

static void note_pair(const struct vr_frame *f) {
  if (g_direct.registered || !plain_pair(f))
    return;
  const struct vr_layer *l = &f->layer[0];
  if (tsharp_width(l->tsharp[0]) < 64)
    return;
  g_direct.frames++;
  u64 b0 = tsharp_base(l->tsharp[0]), b1 = tsharp_base(l->tsharp[1]);
  for (u32 i = 0; i < g_direct.n; i++)
    if (g_direct.base[i][0] == b0 && g_direct.base[i][1] == b1)
      return;
  if (g_direct.n >= MAX_DIRECT) {
    g_direct.too_many = 1;
    return;
  }
  u32 i = g_direct.n++;
  g_direct.base[i][0] = b0, g_direct.base[i][1] = b1;
  memcpy(g_direct.tsharp[i][0], l->tsharp[0], 32);
  memcpy(g_direct.tsharp[i][1], l->tsharp[1], 32);
}

/* Registers the pairs once enough frames have shown them all (60). 0 = ready, -1 = not yet,
 * -2 = this game can't go the direct way. */
static int direct_ready(void) {
  if (g_direct.registered)
    return 0;
  if (g_direct.failed || g_direct.too_many || (vr_profile() & PROFILE_FORCE_COPY))
    return -2;
  static u32 calls;
  if (g_direct.n == 0 && ++calls > 180)
    return -2; /* its frames are never a plain eye pair: they get copied */
  if (g_direct.n == 0 || g_direct.frames < 60)
    return -1;
  for (u32 i = 0; i < g_direct.n; i++) {
    gen1_note_game_tsharp(g_direct.tsharp[i][0]);
    gen1_note_game_tsharp(g_direct.tsharp[i][1]);
  }
  const u32 *t = g_direct.tsharp[0][0];
  u32 tl[MAX_DIRECT][8], tr[MAX_DIRECT][8];
  for (u32 i = 0; i < g_direct.n; i++) {
    memcpy(tl[i], g_direct.tsharp[i][0], 32);
    memcpy(tr[i], g_direct.tsharp[i][1], 32);
  }
  if (register_many(0, 0, g_direct.n, 0, (const u32(*)[8])tl, (const u32(*)[8])tr,
                    tsharp_width(t), tsharp_height(t), 0, 0) != 0) {
    g_direct.failed = 1;
    return -2;
  }
  g_direct.registered = 1;
  LOG("vr2: the game's %u eye texture pairs go to the headset as they are", g_direct.n);
  return 0;
}

/* the VR port buffer of a frame drawn into a registered pair, or -1 */
static int direct_index(const struct vr_frame *f) {
  if (!g_direct.registered || !plain_pair(f))
    return -1;
  const struct vr_layer *l = &f->layer[0];
  u64 b0 = tsharp_base(l->tsharp[0]), b1 = tsharp_base(l->tsharp[1]);
  for (u32 i = 0; i < g_direct.n; i++)
    if (g_direct.base[i][0] == b0 && g_direct.base[i][1] == b1)
      return (int)i;
  static u32 n;
  LOG_FIRST(n, 4, "vr2: a frame in an eye texture not registered (0x%lx): composed", b0);
  return -1;
}

static int copy_ready(const struct vr_frame *f) {
  (void)f;
  if (g_copy.ready)
    return 0;
  if (g_copy.failed)
    return -1;
  /* sized for PS VR2's panel and field of view (compose.c), not the game's pictures */
  u32 tl[NCOPY][8], tr[NCOPY][8], tables[2][2][8];
  int pictures = setting(VRSET_DOUBLE) != 0;
  g_copy.n = pictures ? NCOPY : 2;
  int made = compose_init(g_hmd2_fov, g_copy.t, g_copy.n);
  if (made == -2) {
    LOG("made pictures: the game leaves too little memory: off");
    pictures = 0, g_copy.n = 2, made = compose_init(g_hmd2_fov, g_copy.t, 2);
  }
  if (made != 0) {
    g_copy.failed = 1; /* no memory: don't try on every frame */
    return -1;
  }
  u32 w = g_copy.t[0].w, h = g_copy.t[0].h;
  g_made.on = pictures && made_init(w, h) == 0;
  /* One on show, one waiting for its refresh, one to draw into: with two, a frame can't be composed before the one before
   * is taken, and a game as fast as the headset (Blood & Truth, 644) has no time left for that (in_turn, made_out.h). */
  if (g_copy.n == 2 && compose_another(&g_copy.t[2]) == 0)
    g_copy.n = NCOPY;
  for (u32 i = 0; i < g_copy.n; i++) {
    memcpy(tl[i], g_copy.t[i].tsharp[0], 32);
    memcpy(tr[i], g_copy.t[i].tsharp[1], 32);
  }
  const u32(*tab)[2][8] = compose_hmd2_tables(tables) ? (const u32(*)[2][8])tables : 0;
  int set = g_direct.registered ? 1 : 0;
  g_lens.on = compose_lens_mask(g_lens.tsharp, &g_lens.size, &g_lens.tan) == 0;
  if (g_lens.on && register_many(set, COPY_FIRST, g_copy.n, MAX_DIRECT, (const u32(*)[8])tl,
                                 (const u32(*)[8])tr, w, h, (const u32(*)[8])g_lens.tsharp, tab) != 0) {
    LOG("vr2: no lens view layer: composed buffers with one layer");
    g_lens.on = 0;
  }
  if (!g_lens.on && register_many(set, COPY_FIRST, g_copy.n, MAX_DIRECT, (const u32(*)[8])tl,
                                  (const u32(*)[8])tr, w, h, 0, tab) != 0) {
    g_copy.failed = 1;
    return -1;
  }
  g_copy.ready = 1;
  return 0;
}

/* ---------------------------------------------------------------- the frame loop */
static void watch_headset(u64 now) {
  static u64 next_mount, settle_at;
  static int mounted = -1;
  if (now >= next_mount) {
    u8 info[64];
    memset(info, 0, sizeof info);
    next_mount = now + 500000;
    static u32 last_status = ~0u;
    int irc = sceHmd2GetDeviceInformation(info);
    if (*(u32 *)info != last_status) {
      LOG("vr2: headset status %u (rc 0x%x, worn %u)", *(u32 *)info, irc, info[20]);
      last_status = *(u32 *)info;
    }
    /* a console run's stand-in headset reads as worn (core/standin.h); the sensor itself still counts for the eye
     * tracker (gaze.c) */
    if (irc == 0)
      g_vr.hmd_off_real = !info[20];
    const int worn = standin_worn(!g_vr.hmd_off_real); /* the last sensor reading when this one failed */
    standin_tick();
    if (irc == 0 && worn != mounted) {
      LOG("vr2: headset %s", mounted < 0 ? (worn ? "on" : "off")
                                         : (worn ? "put on" : "taken off"));
      settle_at = mounted == 0 && worn && !standin_on() && setting(VRSET_WEARCENTRE) != 0 ? now + 2000000 : 0;
      mounted = worn;
      g_vr.hmd_off = !mounted; /* the game pauses (system.c) */
      feel_worn(mounted);
      astro_worn(mounted); /* Astro Bot 1.00's extras: the motor off with the headset (astro_head.c) */
    }
  }
  astro_tick(now);
  feel_tick(now);
  /* PS VR2's attachment sensor: once the headset has been on for 2 s (strap done), the seat is
   * where the player is. */
  if (settle_at && now >= settle_at) {
    settle_at = 0;
    vr_request_recenter("headset put on");
  }
}

/* 60 fps at 120 Hz: half rate. Decided from the game's frame rate over the last second. */
static void pace(u64 now) {
  static u64 since;
  static u32 frames0, applied = ~0u;
  if (!since) {
    since = now, frames0 = g_vr.frames_in;
    return;
  }
  if (now - since < 1000000 && applied != ~0u)
    return;
  u32 fps = (u32)((u64)(g_vr.frames_in - frames0) * 1000000 / (now - since + 1));
  since = now, frames0 = g_vr.frames_in;
  u32 half = g_vr.refresh_hz == 120 && fps < 85;
  g_half_rate = half; /* what the game is told */
  u32 n = g_made.on && !g_made.off && !made_off() && setting(VRSET_DOUBLE) != 0 ? made_refreshes(g_vr.refresh_hz, fps) : 0;
  if (n != g_made.n) {
    LOG("vr2: made pictures: %s (%u fps at %u Hz)", n ? "one for each of the game's frames" : "none", fps, g_vr.refresh_hz);
    g_made.n = n;
  }
  half = half && !n; /* every refresh, or every second one, gets a picture of its own then */
  if (half != applied) {
    int rc = sceHmd2ReprojectionSetRenderConfig(half, 0, 0);
    LOG("vr2: the game draws %u fps at %u Hz: %s rate (0x%x)", fps, g_vr.refresh_hz,
        half ? "half" : "full", rc);
    applied = half;
  }
}

/* the game's frame label: written on the GPU when its rendering is done (if it writes it there) */
/* The game's label turns nonzero when its GPU has drawn the frame; Hmd2 shouldn't sample the eyes
 * before. The wait is capped by the clock (a 100 us sleep lasts about 1 ms here, so 200 of them were
 * 200 ms: Farpoint, whose labels aren't written by then, ran at 5 fps). A game whose labels never
 * come in time isn't waited on after 30 misses in a row. */
static void wait_label(const struct vr_frame *f) {
  static u32 misses, off;
  /* Once not waited on: does a frame's label turn nonzero after it was used (it was drawn later than it went to
   * the headset, a torn or old picture), or never? 17 titles stopped the wait, Mortal Blitz (report 301: "screen
   * tearing and ghosting") among them, with nothing saying which. Every 10 s while frames go without waiting. */
  static volatile u64 *prev;
  static u32 used, late, ever;
  static u64 since;
  if (off && prev) {
    used++;
    if (*prev)
      late++, ever = 1;
  }
  prev = f->label && !f->label_at_start ? f->label : 0;
  if (off && used && now_us() - since >= 10000000) {
    static u32 said;
    if (said++ < 12)
      LOG("vr2: %u frames went to the headset unwaited in 10 s; %u of them had their label written afterwards%s", used,
          late, ever ? "" : " (none ever: the game doesn't write it per frame)");
    used = late = 0, since = now_us();
  }
  if (!f->label || f->label_at_start || off)
    return;
  u64 t0 = now_us();
  while (!*f->label && now_us() - t0 < 12000)
    vr2_nap(100);
  if (*f->label) {
    misses = 0;
    return;
  }
  if (++misses >= 30) {
    off = 1, since = now_us();
    LOG("vr2: the game's frame labels aren't written within 12 ms (30 in a row): frames go without waiting");
  }
}

/* For the stats line: frames handed to Hmd2, Hmd2 errors, queue-full waits (1 ms each). */
static struct {
  u32 handed, err, qfull;
} g_stat;
volatile u32 g_frames_again_pct;

/* Every 10 s, the stats line both tracks log (core/gvr_stats.h): refreshes and which frames they
 * showed come from the flips (gen1.c). In half-rate mode every frame is meant to be shown twice,
 * so one repeat per shown frame is the design, not counted. */
/* Psychonauts 214 ("it bounces when moving head", 60 frames a second, pacing clean): how far each frame's
 * render pose was from the head when the frame went to Hmd2, and how old it was. Hmd2 reprojects from that
 * pose, so a frame drawn at an old or a wrong pose is the picture moving against the head. */
/* And how far apart in place, with the mean of the gaps: a game that hands back the pose it drew from counted from
 * its own origin rather than the one it read shows it as a steady gap there (SUPERHOT VR 710 711: no line said
 * whether its hub's origin was in the poses it handed back; only the angle was compared). */
static struct {
  u32 n;
  float sum_deg, max_deg, sum_cm, max_cm, sum_d[3];
  u64 sum_age, max_age;
} g_pose_err;

static void pose_err_add(const float pos[3], const float rot[4], u64 render_time) {
  float hp[3], hq[4];
  if (!vr2_head_pose(0, hp, hq))
    return;
  float dp[3] = {pos[0] - hp[0], pos[1] - hp[1], pos[2] - hp[2]};
  float cm = __builtin_sqrtf(dp[0] * dp[0] + dp[1] * dp[1] + dp[2] * dp[2]) * 100.0f;
  g_pose_err.sum_cm += cm;
  if (cm > g_pose_err.max_cm)
    g_pose_err.max_cm = cm;
  for (int i = 0; i < 3; i++)
    g_pose_err.sum_d[i] += dp[i];
  float d = rot[0] * hq[0] + rot[1] * hq[1] + rot[2] * hq[2] + rot[3] * hq[3];
  if (d < 0)
    d = -d;
  if (d > 1)
    d = 1;
  /* 2 acos(d) in degrees, without libm: 2 sqrt(2 (1 - d)) for the small angles this is about (sqrtss) */
  float x = 2.0f * (1.0f - d);
  float deg = 2.0f * __builtin_sqrtf(x > 0 ? x : 0) * 57.2957795f;
  u64 now = now_us(), age = render_time && now > render_time ? now - render_time : 0;
  g_pose_err.n++;
  g_pose_err.sum_deg += deg;
  if (deg > g_pose_err.max_deg)
    g_pose_err.max_deg = deg;
  g_pose_err.sum_age += age;
  if (age > g_pose_err.max_age)
    g_pose_err.max_age = age;
}

static void stats_line(u64 now) {
  static u64 t0;
  static u32 r0, s0, a0, h0, e0, q0;
  if (t0 && now - t0 < 10000000)
    return;
  u32 r, s, a;
  gen1_flip_counts(&r, &s, &a);
  if (t0) {
    u32 shown = s - s0, again = a - a0, handed = g_stat.handed - h0;
    if (g_half_rate && !g_made.n)
      again = again > shown ? again - shown : 0;
    gvr_stats st;
    gvr_stats_init(&st);
    st.window_ms = (now - t0) / 1000;
    st.refresh_hz = g_vr.refresh_hz;
    st.refreshes = r - r0;
    st.handed = handed;
    st.again = again;
    g_frames_again_pct = st.refreshes ? again * 100 / st.refreshes : 0;
    st.never = handed > shown ? handed - shown : 0;
    st.qfull = g_stat.qfull - q0;
    st.err = g_stat.err - e0;
    char line[192];
    gvr_stats_format(line, sizeof line, &st);
    LOG("%s", line);
    if (g_pose_err.n) {
      LOG("vr2: frames' render poses against the head as they went to Hmd2: %u frames, %u.%u deg apart on "
          "average, %u.%u at most; %lu ms old on average, %lu at most; %u cm apart on average, %u at most, "
          "mean gap %f %f %f", g_pose_err.n,
          (u32)(g_pose_err.sum_deg / g_pose_err.n), (u32)(g_pose_err.sum_deg * 10 / g_pose_err.n) % 10,
          (u32)g_pose_err.max_deg, (u32)(g_pose_err.max_deg * 10) % 10,
          (unsigned long)(g_pose_err.sum_age / g_pose_err.n / 1000), (unsigned long)(g_pose_err.max_age / 1000),
          (u32)(g_pose_err.sum_cm / g_pose_err.n), (u32)g_pose_err.max_cm, g_pose_err.sum_d[0] / g_pose_err.n,
          g_pose_err.sum_d[1] / g_pose_err.n, g_pose_err.sum_d[2] / g_pose_err.n);
      memset(&g_pose_err, 0, sizeof g_pose_err);
    }
  }
  t0 = now, r0 = r, s0 = s, a0 = a, h0 = g_stat.handed, e0 = g_stat.err, q0 = g_stat.qfull;
}

/* Where the VR thread is and since when, for the vblank thread when the headset's refreshes stop: Déraciné
 * (459, 486, 380) froze 9 s after its TV mirror started with `vblank: on the clock` and no "no frame from the
 * game" line, so this thread was stuck inside a call, and the log couldn't say which. */
volatile const char *g_vr_at = "starting";
volatile u64 g_vr_at_us;
#define VR_AT(what) (g_vr_at = (what), g_vr_at_us = sceKernelGetProcessTime())

void vr2_say_where(const char *why) {
  u64 have = 0, want = 0, now = sceKernelGetProcessTime();
  gen1_label(&have, &want);
  LOG("vr2: %s: the VR thread is in %s for %lu ms; Hmd2's queue label 0x%lx, waited for 0x%lx", why,
      (const char *)g_vr_at, g_vr_at_us && now > g_vr_at_us ? (unsigned long)((now - g_vr_at_us) / 1000) : 0ul,
      (unsigned long)have, (unsigned long)want);
}

static int submit_frame(u64 frame, int b, const struct vr_frame *f, const struct eye_window w[2],
                        u32 tw[2], u32 th[2], int world_locked) {
  static u8 lps[2][0x148] __attribute__((aligned(16)));
  u8 *lp = lps[0];
  int lens = g_lens.on && b >= COPY_FIRST;
  struct {
    void *layers;
    s32 count, pad;
    void *ext;
  } param = {lps, lens ? 2 : 1, 0, 0};
  VR_AT("sceHmd2ReprojectionBeginFrame");
  int rc = sceHmd2ReprojectionBeginFrame(frame);
  for (int tries = 0; rc == VR_QUEUE_FULL && tries < 40; tries++) {
    g_stat.qfull++;
    sceKernelUsleep(1000);
    rc = sceHmd2ReprojectionBeginFrame(frame);
  }
  float pos[3], rot[4];
  if (world_locked) {
    /* a 2D VR screen stands still in front of the seat (the player's head when seated) */
    static const struct pose seat = {{0.0f, 0.0f, 1.5f}, {0.0f, 0.0f, 0.0f, 1.0f}};
    vr_game_to_tracker(&seat, pos, rot);
  } else {
    vr_game_to_tracker(&f->render_pose, pos, rot);
    pose_err_add(pos, rot, f->render_time);
  }
  /* Hmd2's layer type 0x10, as Horizon Call of the Mountain fills it */
  memset(lp, 0, 0x148);
  u32 *u = (u32 *)lp;
  u[0x00 / 4] = 0x10;
  u[0x08 / 4] = tw[0], u[0x0c / 4] = th[0], u[0x10 / 4] = tw[1], u[0x14 / 4] = th[1];
  /* sampler: Call of the Mountain's base layer S# (clamp to edge, bilinear): what reprojection
   * reveals past a picture's edge repeats that edge, as in Call of the Mountain */
  u[0x18 / 4] = 0x92, u[0x1c / 4] = 0x00fff000, u[0x20 / 4] = 0x05500000;
  u[0x28 / 4] = w[0].w, u[0x2c / 4] = w[0].h, u[0x30 / 4] = w[0].x, u[0x34 / 4] = w[0].y;
  u[0x38 / 4] = w[1].w, u[0x3c / 4] = w[1].h, u[0x40 / 4] = w[1].x, u[0x44 / 4] = w[1].y;
  float fl[4] = {w[0].left, w[0].right, w[0].up, w[0].down};
  float fr[4] = {w[1].left, w[1].right, w[1].up, w[1].down};
  memcpy(lp + 0x48, fl, 16);
  memcpy(lp + 0x58, fr, 16);
  memcpy(lp + 0x68, pos, 12);
  memcpy(lp + 0x74, rot, 16);
  *(u64 *)(lp + 0x88) = world_locked ? now_us() : f->render_time;
  *(u64 *)(lp + 0x90) = frame;
  u[0x98 / 4] = 100;
  u[0xa0 / 4] = w[0].w, u[0xa4 / 4] = w[0].h, u[0xa8 / 4] = w[1].w, u[0xac / 4] = w[1].h;
  if (lens) {
    /* layer 1: PS VR's lens view, an overlay (priority 0, +0x9c = 1) over PS VR2's whole view */
    u8 *m = lps[1];
    memcpy(m, lp, 0x148);
    u32 *o = (u32 *)m, n = g_lens.size;
    o[0x04 / 4] = 1;
    o[0x08 / 4] = o[0x0c / 4] = o[0x10 / 4] = o[0x14 / 4] = n;
    o[0x28 / 4] = o[0x2c / 4] = n, o[0x30 / 4] = o[0x34 / 4] = 0;
    o[0x38 / 4] = o[0x3c / 4] = n, o[0x40 / 4] = o[0x44 / 4] = 0;
    float t[4] = {g_lens.tan, g_lens.tan, g_lens.tan, g_lens.tan};
    memcpy(m + 0x48, t, 16);
    memcpy(m + 0x58, t, 16);
    o[0x98 / 4] = 0;
    m[0x9c] = 1;
    o[0xa0 / 4] = o[0xa4 / 4] = o[0xa8 / 4] = o[0xac / 4] = n;
  }
  VR_AT("sceHmd2ReprojectionSetParam");
  int r1 = sceHmd2ReprojectionSetParam((u32)b, frame, &param, 0);
  if (r1 && lens) {
    LOG("vr2: frame %lu: Hmd2 refused the lens view layer (0x%x): pictures go without", frame, r1);
    g_lens.on = 0;
    param.count = 1;
    r1 = sceHmd2ReprojectionSetParam((u32)b, frame, &param, 0);
  }
  VR_AT("sceVideoOutSubmitFlip");
  int r2 = sceVideoOutSubmitFlip(g_vh, b, 2, (s64)frame);
  VR_AT("the wait for the game's next frame");
  static u32 errors;
  if ((rc || r1 || r2) && errors++ < 20)
    LOG("vr2: frame %lu: begin 0x%x, set 0x%x, flip 0x%x", frame, rc, r1, r2);
  if (r1 || r2)
    g_stat.err++;
  else
    g_stat.handed++;
  if (frame < 3 || frame % 7200 == 0)
    LOG("vr2: frame %lu buffer %d: L %ux%u+%u+%u fov %f %f %f %f, R %ux%u+%u+%u", frame, b, w[0].w,
        w[0].h, w[0].x, w[0].y, w[0].left, w[0].right, w[0].up, w[0].down, w[1].w, w[1].h,
        w[1].x, w[1].y);
  return rc || r1 || r2 ? -1 : 0;
}

/* A UE4 game's r.ScreenPercentage, kept at least at the injector's ue4_pct (research/06 5b): its PS
 * VR plugin sizes the eye pictures as the viewport times it / 100 every frame, through the value
 * whose address its statics keep (filled once the plugin first asks; payload engine_patch found
 * them). The game's own value is kept if higher, and a value the game sets later is raised again. */
static void keep_render_size(u64 now) {
  static u64 next;
  static float wrote;
  static u32 logged;
  if (!tgovr_hdr.ue4_pct || now < next)
    return;
  next = now + 500000;
  for (int i = 0; i < 4; i++) {
    u64 st = tgovr_hdr.ue4_value[i];
    if (!st)
      continue;
    float *p = *(float *volatile *)st;
    if (!p || ((u64)p & 3) || (u64)p < 0x100000)
      continue;
    float v = p[0], want = (float)tgovr_hdr.ue4_pct;
    if (v == wrote)
      return;
    if (!(v >= 30.0f && v <= 300.0f))
      continue;
    if (v >= want) {
      if (logged++ < 4)
        LOG("render size: the game's r.ScreenPercentage %d is already at least %d", (int)v, (int)want);
      wrote = v;
      return;
    }
    p[0] = want, p[1] = want;
    wrote = want;
    if (logged++ < 8)
      LOG("render size: r.ScreenPercentage %d (the game's) -> %d (value at %p, static 0x%lx)", (int)v, (int)want,
          (void *)p, st);
    return;
  }
}

/* the size of the game's eye pictures, logged as it changes (a raised render size shows here) */
static void note_eye_size(const struct vr_frame *f) {
  static u32 w0, h0, n;
  u32 w = tsharp_width(f->layer[0].tsharp[0]), h = tsharp_height(f->layer[0].tsharp[0]);
  if (w < 64 || (w == w0 && h == h0))
    return;
  if (n++ < 12)
    LOG("vr2: the game's eye pictures are %ux%u (layer 0, %s texture)", w, h,
        !memcmp(f->layer[0].tsharp[0], f->layer[0].tsharp[1], 32) ? "one shared" : "a");
  w0 = w, h0 = h;
}

static void game_loop(void) {
  u64 stall_again = 0;
  u32 last = g_vr.frame_w;
  LOG("vr2: game frames -> headset");
  sense_vr_thread_polls();
  while (g_shared.cmd != CMD_QUIT) {
    u64 now = now_us();
    watch_headset(now);
    sense_poll();
    if (g_vr_mode)
      stats_line(now);
    static u64 audio_at;
    if (!audio_at)
      audio_at = now + 10000000;
    else if (now >= audio_at && audio_at != 1) {
      audio_at = 1;
      hooks_log_audio();
    }
    /* the game left VR: the system's cinematic mode shows its 2D picture again. A game that ends
     * its reprojection to start another one (between its 2D and 3D phases, Squadrons) gets 3 s
     * to send a frame again, and one that pauses its frames while it loads 10 s, so the headset
     * doesn't drop out of VR mode in between (it shows the last frame, as PS VR did). */
    u64 lf = g_vr.last_frame_us, t = now_us(); /* now may be older than the game's last frame */
    /* An earlier look, once per stop: Déraciné (380) froze 2 s after a position reset and the player closed
     * it 8.5 s later, before the 10 s list below; whether the headset still refreshes tells a game that
     * stopped from a GPU that did (its refreshes stopped there: "vblank: on the clock"). */
    static u64 early_for, seen_lf;
    static u32 refreshes_at_lf;
    if (lf != seen_lf) { /* the game's newest frame: the headset's refresh count then */
      seen_lf = lf;
      refreshes_at_lf = gen1_refreshes();
    }
    /* Not only in VR mode: No Heroes Allowed (450) handed its frames from 2.8 s before PS VR2 came up, then not
     * one more, and hung; VR mode waits for a frame here, so neither list ran and nothing said where it was. */
    if (g_vr.vr_active && lf && t > lf && t - lf > 4000000u && early_for != lf) {
      early_for = lf;
      u32 since = gen1_refreshes() - refreshes_at_lf; /* ~360-480 in 4 s while the headset refreshes */
      LOG("vr2: no frame from the game for 4 s%s; the headset refreshed %u times since (%s)",
          g_vr_mode ? "" : " (none since PS VR2 started)", since,
          since > 100 ? "it still runs: the game stopped" : "it stopped too: the GPU or the headset's output");
      waitprof_stalls(500000, "no frame from the game for 4 s");
    }
    if (g_vr_mode && t > lf && t - lf > (g_vr.vr_active ? 10000000u : 3000000u)) {
      /* where the game's threads are when its frames stop, and again if it stays silent: a game
       * that died here (Squadrons' first menu, report 33) left nothing else to go on */
      waitprof_stalls(1000000, g_vr.vr_active ? "no frame from the game for 10 s"
                                              : "no frame for 3 s since the game ended its reprojection");
      stall_again = lf;
      vr_mode_off();
    }
    if (stall_again && stall_again == lf && t > lf && t - lf > 15000000u) {
      waitprof_stalls(1000000, "still no frame from the game after 15 s");
      stall_again = 0;
    }
    keep_render_size(now);
    u32 w = g_vr.frame_w;
    made_send(0);
    if (w == last) {
      sceKernelUsleep(1000);
      continue;
    }
    last = w;
    struct vr_frame f = g_vr.frame[w & 3];
    note_eye_size(&f);
    note_pair(&f);
    if (!g_vr_mode && vr_mode_on() != 0) {
      sceKernelUsleep(100000);
      continue;
    }
    VR_AT("pacing");
    if (g_vr_mode)
      pace(now);
    if (tsharp_width(f.layer[0].tsharp[0]) < 64)
      continue; /* a 1x1 black "paused" picture: the headset keeps the last frame */
    VR_AT("the wait for the game's GPU work (its frame label)");
    wait_label(&f);
    perf_frame(w, f.handed_us);
    menu_frame(&f); /* the settings menu in the headset: a change shows in this frame */
    VR_AT("the eye pictures' filter");
    { /* the eye pictures' filter (sharpen, FXAA: the game's page; filter.c), the part of them drawn */
      u32 vw = 0, vh = 0;
      for (int e = 0; e < 2; e++) {
        const struct hmd_eye_uv *uv = &f.layer[0].uv[e];
        float u1 = uv->offset_x + uv->scale_x, v1 = uv->offset_y + uv->scale_y;
        u32 w = (u32)(u1 * (float)tsharp_width(f.layer[0].tsharp[e]) + 0.999f);
        u32 h = (u32)(v1 * (float)tsharp_height(f.layer[0].tsharp[e]) + 0.999f);
        vw = w > vw ? w : vw, vh = h > vh ? h : vh;
      }
      filter_frame(&f, vw, vh);
    }
    struct eye_window win[2];
    u32 tw[2], th[2];
    int dr = direct_ready();
    if (dr == -1)
      continue; /* still seeing which eye textures the game uses */
    int b = dr == 0 && !compose_wanted() ? direct_index(&f) : -1;
    if (b < 0 && dr == 0 && copy_ready(&f) != 0)
      b = direct_index(&f); /* only a setting asked for the compositor, and it has no memory: as without it */
    if (b >= 0 && menu_showing())
      menu_give_up("the game leaves no memory for the composed pictures");
    if (b >= 0) {
      for (int e = 0; e < 2; e++) {
        vr_eye_window(&f.layer[0], e, &win[e]);
        tw[e] = tsharp_width(f.layer[0].tsharp[e]), th[e] = tsharp_height(f.layer[0].tsharp[e]);
      }
    } else {
      if (copy_ready(&f) != 0) {
        static u32 n;
        LOG_FIRST(n, 2, "vr2: no buffers to compose into: frame dropped");
        continue;
      }
      const int pair = next_pair();
      struct compose_target *t = &g_copy.t[pair];
      if (!gen1_queue_ready()) {
        /* Hmd2 sets its GPU queue up (which composing runs on) at its first frame: the first
         * frames go out blank (a game whose frames are all copied, Beat Saber) */
        compose_windows(&f, t, win);
        static u32 nb;
        LOG_FIRST(nb, 1, "vr2: no GPU queue yet: a blank frame first");
      } else {
        VR_AT("compose");
        if (compose_frame(&f, t, win) != 0)
          continue;
      }
      made_frame(COPY_FIRST + pair, &f, win);
      rate_frame(f.render_time, !g_made.n);
      continue;
    }
    made_send(1), g_made.have = g_made.plan.on = 0; /* the game's own pictures go out as they are */
    submit_frame(++g_frame, b, &f, win, tw, th, f.layer[0].kind == LAYER_SCREEN);
    rate_frame(f.render_time, 1);
  }
  vr_mode_off();
  LOG("vr2: %lu frames, %u of them made", g_frame, g_made.made);
}

static void *vr2_thread(void *arg) {
  (void)arg;
  ps5compat_mark_thread();
  if (!g_gcn.dwords) {
    LOG("vr2: no GCN reprojection shader (the payload could not build it)");
    return 0;
  }
  /* The PS VR2 graphics driver needs some free direct memory of its own as it starts; without it
   * it faults and takes the game down (Moss before the reserve, Tetris Effect). Such a game is
   * left as it is. */
  if (g_res.keep) {
    LOG("mem: %lu MB freed for the PS VR2 libraries -> 0x%x", RESERVE_HIDE >> 20,
        sceKernelReleaseDirectMemory(g_res.keep, RESERVE_HIDE));
    g_res.libs = g_res.keep, g_res.keep = 0;
  }
  /* The hand tracking hold stays until VrHand starts or the game needs the memory (hand_give). It used to go back to the
   * game here when no light-bar controller was in use yet. PlayStation VR WORLDS registers its DualShock 4 ten seconds
   * after VR starts: VrHand's 60 MB then came out of the game's range, which the game takes page by page without a look at
   * the answers, as Blood & Truth does. It wrote over VrHand's heap and the library ended the game (663, 665:
   * sceLibcMspaceFree's abort under sceVrHandInitialize). */
  s64 fs = 0;
  size_t free_sz = 0;
  sceKernelAvailableDirectMemorySize(0, (s64)sceKernelGetDirectMemorySize(), 0x10000, &fs, &free_sz);
  if ((!g_res.size || g_res.hidden) && free_sz < 0x800000) {
    LOG("vr2: the game leaves %lu KB of direct memory: no room for PS VR2, the game is left alone",
        free_sz >> 10);
    vr2_notify("TGOVR: this game uses all of its memory, so there is no room for PS VR2 yet.");
    return 0;
  }
  video_queues_make(); /* before the PS5 libraries: see video.c */
  cq_spares_make();    /* the same for queues games map later: system.c */
  if (load_stack() != 0 || open_hmd() != 0) {
    LOG("vr2: the PS VR2 libraries could not be started");
    vr2_notify("TGOVR: the PS VR2 libraries didn't load in the game. Is kstuff loaded?");
    return 0;
  }
  if (tracker_init() != 0)
    LOG("vr2: no head tracking");
  ps5compat_pad();
  if (reproj_init() != 0) {
    LOG("vr2: the headset output could not be started");
    return 0;
  }
  mirror_start();
  game_loop();
  return 0;
}

static volatile u32 g_started;

void vr2_start(void) {
  if (__atomic_exchange_n(&g_started, 1, __ATOMIC_ACQ_REL))
    return;
  u8 attr[64], thr[16];
  scePthreadAttrInit(attr);
  scePthreadAttrSetstacksize(attr, 512 * 1024);
  int rc = scePthreadCreate(thr, attr, vr2_thread, 0, "TGOVR");
  scePthreadAttrDestroy(attr);
  if (rc)
    LOG("agent: VR thread -> 0x%x", rc);
}

/* The game set up its PS VR reprojection. PS VR2 comes up once its frames flow (agent_tick). */
void vr2_preload(void) {}

/* hand.c: just before VrHand asks for its memory, the hold is freed for it. 1 = freed, it is vr2_dalloc_own's; 0 = there
 * was one and the game has it (hand_give): no hand tracking in this run, the game uses its range as its own; -1 = there
 * never was one (no reserve outside the game's range): from the game's memory, as before. */
int vr2_hand_memory(void) {
  if (!g_res.hand_keep)
    return g_res.hand_had ? 0 : -1;
  int rc = sceKernelReleaseDirectMemory(g_res.hand_keep, HAND_HOLD);
  LOG("mem: the %lu MB held for hand tracking freed for it -> 0x%x", HAND_HOLD >> 20, rc);
  g_res.hand_keep = 0, g_res.hand_used = rc == 0;
  return rc == 0;
}
