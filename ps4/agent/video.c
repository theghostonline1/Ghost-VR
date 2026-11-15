/* The video decoder's GPU queues (from AstroBotVR2 1.0.4, made general).
 * AvPlayer's Software2 decoder (Videodec2) maps a GPU compute queue (sceGnmMapComputeQueue, through
 * libSceVdecCore) when a video starts. With the PS5 libraries in the game, every new gen1 compute
 * queue is refused (0x80d170ff on all pipes; queues mapped before keep working), so videos never
 * start and stay blue. Two queues are made before the PS5 libraries load, on pipe 2 (Hmd2's queue is
 * pipe 1 queue 0), and lent to whoever asks: AvPlayer (its imports re-pointed at its first Init)
 * and a game that calls Videodec2 itself (its imports hooked).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "vr2.h"
#include "hooks_decl.h"

#define VQ_N 2
#define SYSMODULE_VIDEODEC2 0xcf /* shadPS4 sysmodule_table.h (AvPlayer is 0xa5) */
s32 h_sceSysmoduleLoadModule(u16 id); /* system.c: loads, then has the hooks re-pointed */
static struct {
  u64 handle;
  volatile u32 used;
} g_vq[VQ_N];

/* Videodec2's own call when no queue of ours is free: the game's import (the original behind our
 * hook, which the payload's re-patch fills when the game loads Videodec2 later), else the agent's
 * import (filled by CMD_RESOLVE in video_queues_make). A game that loads Videodec2 after VR started
 * gets no queues of ours and, until then, neither pointer: Virry Safari (222) and ALTDEUS (280,
 * "repatched eD+X2SmxUt4 (was 0x801030660)") both called address 0 here and died 1.5-2 s after
 * LoadModule(0xcf). */
typedef int (*vq_alloc_fn)(const void *, const void *, u64 *);
typedef int (*vq_release_fn)(u64);
#define VQ_NONE ((int)0x80020002) /* nothing to call: as a missing module would answer */

static int vq_alloc(const void *cfg, const void *mem, u64 *out) {
  for (u32 i = 0; i < VQ_N && out; i++)
    if (g_vq[i].handle && !__atomic_exchange_n(&g_vq[i].used, 1, __ATOMIC_ACQ_REL)) {
      *out = g_vq[i].handle;
      LOG("video: decoder queue %u lent", i);
      return 0;
    }
  vq_alloc_fn own = (vq_alloc_fn)orig_sceVideodec2AllocateComputeQueue;
  const char *whose = "the game's import";
  if (!own)
    own = (vq_alloc_fn)sceVideodec2AllocateComputeQueue, whose = "the agent's import";
  int rc = own ? own(cfg, mem, out) : VQ_NONE;
  LOG("video: no free decoder queue (%u made at VR start); the caller's own through %s -> 0x%x",
      (u32)(g_vq[0].handle != 0) + (u32)(g_vq[1].handle != 0), own ? whose : "nothing (no address yet)", rc);
  return rc;
}

static int vq_release(u64 q) {
  for (u32 i = 0; i < VQ_N; i++)
    if (g_vq[i].handle && g_vq[i].handle == q) {
      __atomic_store_n(&g_vq[i].used, 0, __ATOMIC_RELEASE);
      return 0;
    }
  vq_release_fn own = (vq_release_fn)orig_sceVideodec2ReleaseComputeQueue;
  if (!own)
    own = (vq_release_fn)sceVideodec2ReleaseComputeQueue;
  int rc = own ? own(q) : VQ_NONE;
  if (!own) {
    static u32 n;
    LOG_FIRST(n, 4, "video: release of queue 0x%lx with no address to call -> 0x%x", (unsigned long)q, rc);
  }
  return rc;
}

/* vr2.c, before the PS5 libraries load. AvPlayer (which games load at start) loads Videodec2 only
 * when a video starts, too late by then (Rush of Blood: AvPlayer in, Videodec2 not): so a game that
 * has AvPlayer, or calls Videodec2 itself, gets Videodec2 loaded here first. */
void video_queues_make(void) {
  agent_request(CMD_RESOLVE); /* the game loaded Videodec2 after the agent went in */
  int wants = vr2_find_module("libSceAvPlayer.sprx") >= 0 || orig_sceVideodec2AllocateComputeQueue;
  if (!sceVideodec2QueryComputeMemoryInfo && wants && orig_sceSysmoduleLoadModule) {
    s32 rc = h_sceSysmoduleLoadModule(SYSMODULE_VIDEODEC2);
    LOG("video: loaded libSceVideodec2 for the decoder queues -> 0x%x", rc);
    agent_request(CMD_RESOLVE);
  }
  if (!sceVideodec2QueryComputeMemoryInfo || !sceVideodec2AllocateComputeQueue ||
      !sceVideodec2ReleaseComputeQueue) {
    LOG("video: no libSceVideodec2 (%s): no decoder queues", wants ? "it didn't load" : "the game plays no video");
    return;
  }
  /* SceVideodec2ComputeMemoryInfo: size of the struct, memory size, memory */
  u64 mi[3] = {0x18, 0, 0};
  int rc = sceVideodec2QueryComputeMemoryInfo(mi);
  u32 made = 0;
  for (u32 i = 0; rc == 0 && i < VQ_N; i++) {
    void *mem = vr2_dalloc((mi[1] + 0x1fffff) & ~(u64)0x1fffff, 0x200000);
    /* SceVideodec2ComputeConfigInfo: size, u16 pipe, u16 queue, checkMemoryType 0 */
    u64 cfg[2] = {0x10, 2 | ((u64)i << 16)}, mem_info[3] = {0x18, mi[1], (u64)mem};
    rc = mem ? sceVideodec2AllocateComputeQueue(cfg, mem_info, &g_vq[i].handle) : -1;
    made += rc == 0;
  }
  LOG("video: %u decoder queues ready on pipe 2 (%lu KB each, 0x%x)", made,
      (unsigned long)(mi[1] >> 10), rc);
}

static void lend_to_avplayer(void) {
  static volatile u32 done;
  if (!g_vq[0].handle || __atomic_exchange_n(&done, 1, __ATOMIC_ACQ_REL))
    return;
  /* AvPlayer's own Videodec2 imports go to our queues. Through TGOVR, Astro Bot's AvPlayer is in
   * the kernel's module list but not in the game's module calls (10-31: its sceAvPlayerInit at
   * 0x801368d00, in none of the 68 modules seen), so the injector finds it by that address. */
  int m = vr2_find_module("libSceAvPlayer.sprx");
  u64 at = (u64)(orig_sceAvPlayerInit ? orig_sceAvPlayerInit : orig_sceAvPlayerInitEx);
  int a, r;
  if (m >= 0) {
    a = vr2_override(m, "eD+X2SmxUt4", (void *)vq_alloc);   /* sceVideodec2AllocateComputeQueue */
    r = vr2_override(m, "UvtA3FAiF4Y", (void *)vq_release); /* sceVideodec2ReleaseComputeQueue */
  } else {
    a = vr2_override_in(at, "eD+X2SmxUt4", (void *)vq_alloc);
    r = vr2_override_in(at, "UvtA3FAiF4Y", (void *)vq_release);
  }
  LOG("video: AvPlayer (%d, code at 0x%lx) gets the decoder queues (%d %d)", m, (unsigned long)at,
      a, r);
}

void *h_sceAvPlayerInit(void *init) {
  lend_to_avplayer();
  return CALL_ORIG(void *(*)(void *), sceAvPlayerInit, init);
}

s32 h_sceAvPlayerInitEx(const void *init, void *handle) {
  lend_to_avplayer();
  return CALL_ORIG(s32(*)(const void *, void *), sceAvPlayerInitEx, init, handle);
}

s32 h_sceVideodec2AllocateComputeQueue(const void *cfg, const void *mem, u64 *out) {
  return vq_alloc(cfg, mem, out);
}

s32 h_sceVideodec2ReleaseComputeQueue(u64 q) { return vq_release(q); }
