/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * The unload simulation's stand-in for wineopenxr's Unix bridge
 * (pc/wineopenxr/unix/bridge_unix.c), linked into the runtime image
 * (build/mac/tests/x86_64-unix/wineopenxr.so) that tests/xr_pattern.c loads and
 * frees through tests/pw_dl_sim.c the way Wine does on the console.
 * gv_runtime_pin runs the console's code (remote/backend/gv_runtime_pin.h)
 * against the game's pw_wine_dl stand-in, found as the console finds ntdll's
 * exports. GV_SIM_NO_PIN=1 leaves it out, as Quest RC1 (11-14) did. */
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "gv_runtime_pin.h"

/* wineopenxr.prx's table of Unix calls; here only its address counts (it tells the
 * pin it got this image back). */
const void *const __wine_unix_call_funcs[1] = {0};

int gv_runtime_pin(char *msg, size_t size)
{
    if (getenv("GV_SIM_NO_PIN")) {
        snprintf(msg, size, "runtime not pinned (GV_SIM_NO_PIN: as Quest RC1)");
        return 0;
    }
    return gv_runtime_pin_with((gv_pin_dlopen_fn)(uintptr_t)dlsym(RTLD_DEFAULT, "pw_sim_dlopen"),
                               (gv_pin_dlsym_fn)(uintptr_t)dlsym(RTLD_DEFAULT, "pw_sim_dlsym"),
                               getenv("WINE_PS5_NTDLL_DIR"), __wine_unix_call_funcs, msg, size);
}
