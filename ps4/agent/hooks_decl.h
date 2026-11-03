/* The real functions behind the game's hooked imports (table.c), for the hooks that pass a call
 * on. SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#define H(name) extern void *orig_##name;
#include "hooks.inc"
#undef H
#define CALL_ORIG(type, name, ...) (((type)orig_##name)(__VA_ARGS__))
