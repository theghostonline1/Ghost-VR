/* The real functions behind the game's hooked imports (table.c), for the hooks that pass a call
 * on. SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#define H(name) extern void *orig_##name;
#include "hooks.inc"
#undef H
#define CALL_ORIG(type, name, ...) (((type)orig_##name)(__VA_ARGS__))
/* A console function that another function's hook needs: the game may not import it, and orig_ then stays empty.
 * Everybody's Golf VR (report 604) opens the special pad port without importing scePadGetControllerInformation, and
 * went to address 0 from its first read of it. The agent's own import (imports.def) answers for such a game.
 * HAVE_REAL is 0 while neither is known. */
#define REAL_FN(name) (orig_##name ? orig_##name : (void *)name)
#define HAVE_REAL(name) (REAL_FN(name) != 0)
#define CALL_REAL(type, name, ...) (((type)REAL_FN(name))(__VA_ARGS__))
