/* The hook table the injector patches into the game's import slots: the implemented functions
 * (hooks.def -> hooks.inc) and the logged defaults (vrlibs.tsv -> defaults.inc).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "agent.h"

#define H(name) void *orig_##name; void h_##name(void);
#include "hooks.inc"
#undef H
#define D(i, nid_, name_, mod_) void d_##i(void);
#include "defaults.inc"
#undef D

static void *orig_default; /* the defaults never call the PS4 library */

struct agent_hook g_hooks[] = {
#define H(name) {HNID_##name, (void *)h_##name, &orig_##name, 0},
#include "hooks.inc"
#undef H
#define D(i, nid_, name_, mod_) {nid_, (void *)d_##i, &orig_default, 0},
#include "defaults.inc"
#undef D
    {0, 0, 0, 0},
};
