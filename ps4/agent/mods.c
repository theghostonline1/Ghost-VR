/* A title's own mod files (payload mount_mods): OUT_DIR/mods/<TITLEID>/ holds files laid out as
 * the game's own, mounted read-only at /tgovr_mods in its sandbox. Any data/... file the game opens
 * with a copy there opens the copy: through Fios (the file layer most PS4 titles read with) and as
 * an AvPlayer source (videos). A class fix: nothing here knows a game; the files decide.
 * First user: Astro Bot Rescue Mission (CUSA05340), its DualSense models and tutorial videos.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "agent.h"
#include "vr.h"
#include "hooks_decl.h"

#define MODS_ROOT "/tgovr_mods/"

/* path -> /tgovr_mods/data/... when a copy exists, else 0 */
static const char *mod_path(const char *path, char *buf, u32 size) {
  if (!tgovr_hdr.mods || !path)
    return 0;
  const char *d = 0;
  for (const char *p = path; *p && !d; p++)
    if ((p == path || p[-1] == '/') && p[0] == 'd' && p[1] == 'a' && p[2] == 't' && p[3] == 'a' &&
        p[4] == '/')
      d = p;
  if (!d)
    return 0;
  agent_snprintf(buf, size, MODS_ROOT "%s", d);
  u8 st[256];
  if (sceKernelStat(buf, st) != 0)
    return 0;
  static u32 n;
  LOG_FIRST(n, 64, "mods: %s -> %s", path, buf);
  return buf;
}

s32 h_sceFiosFHOpenWithMode(const void *attr, void *fh, const char *path, const void *open, s32 mode) {
  char buf[256];
  const char *m = mod_path(path, buf, sizeof buf);
  return CALL_ORIG(s32(*)(const void *, void *, const char *, const void *, s32), sceFiosFHOpenWithMode,
                   attr, fh, m ? m : path, open, mode);
}

/* bool sceFiosFileExistsSync(attr, path) */
u8 h_sceFiosFileExistsSync(const void *attr, const char *path) {
  char buf[256];
  const char *m = mod_path(path, buf, sizeof buf);
  return CALL_ORIG(u8(*)(const void *, const char *), sceFiosFileExistsSync, attr, m ? m : path);
}

s32 h_sceAvPlayerAddSource(void *h, const char *path) {
  char buf[256];
  const char *m = mod_path(path, buf, sizeof buf);
  s32 rc = CALL_ORIG(s32(*)(void *, const char *), sceAvPlayerAddSource, h, m ? m : path);
  if (m)
    LOG("mods: AvPlayer %p plays %s -> 0x%x", h, m, rc);
  return rc;
}
