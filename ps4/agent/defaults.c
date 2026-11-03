/* Every export of the replaced PS VR libraries that has no implementation of its own (generated
 * from vrlibs.tsv into defaults.inc): it reports success, so no call reaches the PS4 PS VR code,
 * and its first calls are logged with their arguments. defaults_report() lists what a game used.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "vr.h"

static const struct {
  const char *nid, *fn, *module;
} k_def[] = {
#define D(i, nid_, name_, mod_) {nid_, name_, mod_},
#include "defaults.inc"
#undef D
};
#define NDEF (sizeof k_def / sizeof k_def[0])
static volatile u32 g_calls[NDEF];

static s64 tgovr_default(u32 i, s64 a, s64 b, s64 c, s64 d, s64 e, s64 f) {
  u32 n = __atomic_fetch_add(&g_calls[i], 1, __ATOMIC_RELAXED);
  if (n < 3)
    LOG("default: %s %s(0x%lx, 0x%lx, 0x%lx, 0x%lx, 0x%lx) -> 0 (call %u)", k_def[i].module,
        k_def[i].fn, a, b, c, d, e, n + 1);
  return 0;
}

#define D(i, nid_, name_, mod_)                                                                  \
  s64 d_##i(s64 a, s64 b, s64 c, s64 d, s64 e, s64 f) { return tgovr_default(i, a, b, c, d, e, f); }
#include "defaults.inc"
#undef D

void defaults_report(void) {
  char line[400];
  int len = 0, any = 0;
  for (u32 i = 0; i < NDEF; i++) {
    if (!g_calls[i])
      continue;
    any = 1;
    int w = agent_snprintf(line + len, sizeof line - len, " %s x%u", k_def[i].fn, g_calls[i]);
    if (w < 0 || len + w >= (int)sizeof line - 1) {
      LOG("defaults used:%s", line);
      len = 0;
      w = agent_snprintf(line, sizeof line, " %s x%u", k_def[i].fn, g_calls[i]);
    }
    len += w;
  }
  if (len)
    LOG("defaults used:%s", line);
  else if (!any)
    LOG("defaults used: none");
}
