/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * dmem_learn.h: when a PS4 game's own blocks fill its whole direct memory range, so its next start puts the blocks
 * that fit in the extra segment first (profile flag 0x400000, OUT_DIR/profiles/<TITLEID>).
 *
 * PS VR2's graphics driver finds its memory in the game's own range as VR starts, so TGOVR holds 32 MB at the top
 * of that range until then (ps4/agent/vr2.c reserve_hidden). A game whose blocks are fixed sizes that add up to
 * its whole range can't fit beside that hold, whatever size it is told: RESIDENT EVIL 7 asks for three blocks and
 * then one of 3723264 KB (01.11, report 526) or 3727360 KB (01.00, 524) whether it was told 5120 MB or 5088, and
 * that last block ends 4 MB under the top (526) or at the top itself (524). On 1.0.18 it failed beside the hold and
 * the game wrote into memory it never got (526: libc memset at 0x3e000000); on 1.0.15 the hold went back, the
 * block fit and PS VR2 found 4 MB as VR started (506: "no room for PS VR2", a black picture).
 *
 * So the first start gives the holds back and the block fits (the game runs), the agent says so with DL_MARK,
 * and the payload sets the flag: from the next start on, the game's requests over its whole range go to the extra
 * segment first while they fit there (RE7's first block, 251 MB), and its last block then fits below the holds.
 * Requests for a slot of the game's own choosing never move (Skyrim VR 265). */
#ifndef GV_DMEM_LEARN_H
#define GV_DMEM_LEARN_H

#include <stdint.h>

#define DL_PROFILE_DMEM_FIRST 0x400000u /* agent.h's PROFILE_DMEM_FIRST */
/* the agent's log line (vr2.c) that the payload looks for in the relayed log */
#define DL_MARK "mem: the game's blocks fill its whole range"

/* The game's next profile, or 0 to leave it: `marked` = the agent logged DL_MARK this run. A title that already
 * has the flag and still fills its range keeps its profile (the log then shows what the extra segment held). */
static inline uint32_t dl_next_profile(uint32_t profile, int marked) {
  if (!marked || (profile & DL_PROFILE_DMEM_FIRST))
    return 0;
  return profile | DL_PROFILE_DMEM_FIRST;
}

#endif
