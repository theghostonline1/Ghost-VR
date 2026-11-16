/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * What PS5XR calls outside its backend on the console, for host builds that use
 * a backend without these (the WiVRn remote backend, remote/backend). */
#include <stddef.h>
#include <stdio.h>
#include <unistd.h>

int sceKernelUsleep(unsigned usec) { return usleep(usec); }

int sceKernelSendNotificationRequest(int device, void *request, size_t size, int flags)
{
    (void)device, (void)size, (void)flags;
    fprintf(stderr, "ps5xr: notification: %s\n", (const char *)request + 45);
    return 0;
}

/* xr_debug.c (the debug server) is left out of host builds. */
struct ps5xr_session;
void debug_start(void) {}
void debug_stop(void) {}
struct ps5xr_session *debug_session(void) { return 0; }
void debug_set_session(struct ps5xr_session *s) { (void)s; }
