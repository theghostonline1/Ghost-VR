/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * The reload test's stand-in for wineopenxr's Unix bridge init (pc/wineopenxr/unix/bridge_unix.c
 * u_init), linked into the runtime image tests/pc/test_reload.c loads and frees. As on the console:
 * the host config is set and the runtime pinned at the image's first init (gv_runtime_pin from
 * remote/tests/mac_runtime/bridge_sim.c, which runs the console's pin code against the test's
 * pw_wine_dl stand-in; GV_SIM_NO_PIN=1 leaves it out), and every later init only counts. */
#include "ps5xr_host.h"
#include <stdio.h>
#include <stdlib.h>

int gv_runtime_pin(char *msg, size_t size);

static int host_set, loads;

int wxr_sim_init(void)
{
    if (!host_set) {
        ps5xr_host_config cfg = {0};
        cfg.config_path = getenv("GV_RELOAD_INI"); /* NULL: none on the Mac, defaults and PW_PS5XR_* */
        cfg.host_owns_dualsense = 1;
        cfg.host_owns_tv = 1;
        cfg.shutdown_on_destroy = 1;
        ps5xr_set_host(&cfg);
        char msg[400];
        gv_runtime_pin(msg, sizeof msg);
        printf("bridge: init: %s\n", msg);
        host_set = 1;
    }
    loads++;
    printf("bridge: init: PS5XR hosted%s\n", loads > 1 ? " (the game loaded the runtime again)" : "");
    fflush(stdout);
    return loads;
}

/* 0.9.18's xr_debug.c had no debug_stop; run.sh builds that variant to show the test sees the bug.
 * The real one (xr_debug.c) wins wherever it exists. */
__attribute__((weak)) void debug_stop(void) {}
