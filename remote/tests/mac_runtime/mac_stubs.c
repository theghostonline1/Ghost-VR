/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * What PS5XR calls outside its backend on the console, for host builds that use
 * a backend without these (the WiVRn remote backend, remote/backend). */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

int sceKernelUsleep(unsigned usec) { return usleep(usec); }

/* The console's direct memory on the Mac: a 12 GiB pool whose largest free block is GV_SIM_DMEM_FREE_MB (all of it when
 * unset), so a streamed session's memory reads and PS5XR's size learner can be driven here (MADiSON 472). */
size_t sceKernelGetDirectMemorySize(void) { return (size_t)12 << 30; }
int sceKernelAvailableDirectMemorySize(int64_t start, int64_t end, size_t align, int64_t *start_out, size_t *size_out)
{
    const char *mb = getenv("GV_SIM_DMEM_FREE_MB");
    (void)align;
    *start_out = start;
    *size_out = mb ? (size_t)strtoull(mb, NULL, 10) << 20 : (size_t)(end - start);
    return 0;
}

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
