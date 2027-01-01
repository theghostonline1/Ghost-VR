/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline */
#ifndef PS5XR_GPUSTART_H
#define PS5XR_GPUSTART_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The PS5's Vulkan driver (PS5_Mesa, radv_ps5_submit) calls sceAgcSuspendPoint after everything it hands to the GPU.
 * That starts the work at once, but it also comes back only when the GPU has finished it, so the thread that draws
 * stood still for as long as the GPU worked: 16 ms of every RESIDENT EVIL 7 frame (12-28, 14.23), and the game's own
 * thread behind it. Here the call is made by a thread of its own: the GPU still starts at once, the console still gets
 * the suspend points it wants from a title, and nobody waits. */
enum { GPUSTART_DRIVER = 0,   /* as the driver does it */
       GPUSTART_NEVER = 1,    /* no suspend points at all (tests) */
       GPUSTART_THREAD = 2,   /* after each submission, on a thread of its own */
       GPUSTART_FRAME = 3,    /* once a frame, after its last submission, on that thread */
       GPUSTART_AUTO = 4 };   /* once a frame; for a game that then can't hold 60, whichever of the two is faster */

typedef struct { uint64_t asked, made, in_us, worst_us; int mode; } gpustart_count;

void gpustart_install(void);            /* once per process; finds the driver's call and takes it over */
void gpustart_frame(void);              /* the frame's last submission has gone in (xr_vulkan.c) */
void gpustart_mode(int mode);
void gpustart_cost(double us, double budget_us); /* what the last frame took the game, and what it may take */
void gpustart_counts(gpustart_count *out);
/* Whether the driver sent this thread's submission off before vkQueueSubmit came back: from gpustart_watch() to
 * gpustart_watched(), which is false too where that can't be seen. It has a thread of its own for them once a game waits
 * for something nobody has signalled yet. */
void gpustart_watch(void);
bool gpustart_watched(void);
/* When it hasn't and somebody waits for that work: what is there starts now, and what comes in the next moments as it comes. */
void gpustart_now(void);
void gpustart_stop(void);               /* the driver's own call back, the thread gone: before this module goes */

/* Once a frame is what a PS5 title does, and nothing in the frame waits: the driver can't take a submission while a
 * suspend point is on, so one after each held the drawing thread up again (RESIDENT EVIL 7: 7.4 ms in xrEndFrame, 0.1
 * without). But the console may start work up to a refresh late until then, and a game that waits for the GPU in the
 * middle of its frame would wait for that. So a game over its budget is measured both ways, twice in turn, and gets the
 * better one; again after three minutes at the earliest, later each time nothing changed. */
typedef struct {
    float us[90];
    unsigned n;
    int turn, chosen;       /* 0: watching; 1 to 4: a try's turns */
    double sum[2];
    uint64_t next_at, pause;
} gpustart_trial;
int gpustart_try(gpustart_trial *t, double us, double budget_us, uint64_t now); /* the mode for the next frame */

/* A call the Vulkan driver makes into one of the console's libraries: where the driver has its address, and what it calls.
 * false: it isn't there exactly once (`found`), or there is no such library. gpustart_put() writes another in its place. */
typedef struct { uint64_t *slot; void *real; } gpustart_call;
bool gpustart_find(gpustart_call *c, const char *library, const char *name, unsigned *found);
bool gpustart_put(const gpustart_call *c, void *fn);

/* The place in a module's data that holds fn, or NULL when there is none or more than one. */
uint64_t *gpustart_slot(uintptr_t data, size_t size, uintptr_t fn, unsigned *found);
#endif
