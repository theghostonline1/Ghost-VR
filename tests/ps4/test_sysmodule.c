// SPDX-License-Identifier: GPL-3.0-or-later
// TGOVR's sysmodule hooks on the host (system.c's sceSysmoduleLoadModule/UnloadModule/IsLoaded,
// extracted by run.sh into sysmodule_src.inc) over a stand-in module table. Replays Unity 5's VR
// start in SUPERHOT 1.08, Job Simulator and VR Karts (reports 112, 127, 114): the setup dialog
// module 0xeb is loaded, unloaded after the dialog, and loaded again for the second dialog the
// game opens when its VR device is rebuilt; libSceHmd (0xd4) goes the same way. Every load that
// brings a module in binds the game's imports to it, so it needs the injector's re-patch: before
// 0.9.10 only the first load of an id got one and the reloaded dialog was the console's own.
#include <stdarg.h>
#include "agent.h"
#include "vr.h"
#include <stdio.h>
#include <string.h>

static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)

void agent_log(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  printf("  log: ");
  vprintf(fmt, ap);
  printf("\n");
  va_end(ap);
}
struct agent_shared g_shared;
static int g_repatches;
static int usleep_(u32 us) {
  (void)us;
  if (g_shared.repatch) { g_shared.repatch = 0; g_repatches++; } /* the injector re-points the slots */
  return 0;
}
int (*sceKernelUsleep)(u32) = usleep_;

/* the console's module table: a reference count per id, as libSceSysmodule keeps */
static int g_refs[0x10000];
static s32 real_load(u16 id) { g_refs[id]++; return 0; }
static s32 real_unload(u16 id) { if (!g_refs[id]) return (s32)0x805a1001; g_refs[id]--; return 0; }
static s32 real_is_loaded(u16 id) { return g_refs[id] ? 0 : (s32)0x805a1001; }
static void *orig_sceSysmoduleLoadModule = (void *)real_load;
static void *orig_sceSysmoduleUnloadModule = (void *)real_unload;
static void *orig_sceSysmoduleIsLoaded = (void *)real_is_loaded;
#define CALL_ORIG(type, name, ...) (((type)orig_##name)(__VA_ARGS__))
#include "sysmodule_src.inc"

static int load(u16 id) { int before = g_repatches; h_sceSysmoduleLoadModule(id); return g_repatches - before; }

int main(void) {
  EXPECT("first load of the setup dialog re-patches", load(0xeb) == 1);
  EXPECT("a repeat while it is in doesn't (Rush of Blood's 0x1e)", load(0xeb) == 0);
  h_sceSysmoduleUnloadModule(0xeb);
  EXPECT("still in after one of two unloads", h_sceSysmoduleIsLoaded(0xeb) == 0);
  h_sceSysmoduleUnloadModule(0xeb);
  EXPECT("gone after the last unload", h_sceSysmoduleIsLoaded(0xeb) != 0);
  EXPECT("loaded again for the second dialog: re-patched", load(0xeb) == 1);
  /* libSceHmd: Unity's VR device shutdown unloads it, the next device loads it again */
  EXPECT("libSceHmd first load", load(0xd4) == 1);
  h_sceSysmoduleUnloadModule(0xd4);
  EXPECT("libSceHmd after Unity's device shutdown: re-patched", load(0xd4) == 1);
  /* a module the system had in before the game asked (loaded before the hooks) */
  g_refs[0x80] = 1;
  EXPECT("a module in before the hooks gets one re-patch on the game's first load", load(0x80) == 1);
  EXPECT("and none on the next", load(0x80) == 0);
  /* unloaded by a path we don't see: the table says out, so the next load re-patches */
  g_refs[0x80] = 0;
  EXPECT("unloaded behind our back, then loaded: re-patched", load(0x80) == 1);
  /* WipEout (11-08): loads modules, never imports IsLoaded, so the hooks have no original for it
   * (address 0 before, a crash at its first LoadModule). Our own table answers instead. */
  orig_sceSysmoduleIsLoaded = 0;
  EXPECT("no IsLoaded import: the first load re-patches, no call to address 0", load(0xad) == 1);
  EXPECT("no IsLoaded import: a repeat while it is in doesn't", load(0xad) == 0);
  h_sceSysmoduleUnloadModule(0xad);
  EXPECT("no IsLoaded import: an unload that worked counts as gone, the next load re-patches", load(0xad) == 1);
  printf("%s: %d failed\n", fails ? "test_sysmodule FAILED" : "test_sysmodule ok", fails);
  return fails != 0;
}
