/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 * Submissions that don't hold up the game (xr_gpustart.h). */
#include "xr_gpustart.h"

#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#include "psvr2.h"
#include "xr_internal.h"

#define TRIAL_FRAMES 90
#define TRIAL_SKIP 15        /* a turn's first frames still have the other way's work in them */
#define TRIAL_PAUSE_US 180000000ull

static int by_size(const void *a, const void *b)
{
    const float x = *(const float *)a, y = *(const float *)b;
    return x < y ? -1 : x > y;
}

int gpustart_try(gpustart_trial *t, double us, double budget_us, uint64_t now)
{
    if (!t->chosen)
        t->chosen = GPUSTART_FRAME;
    t->us[t->n++] = (float)us;
    if (t->n == TRIAL_FRAMES) {
        const unsigned from = t->turn ? TRIAL_SKIP : 0, k = TRIAL_FRAMES - from;
        qsort(t->us + from, k, sizeof t->us[0], by_size);
        const double median = t->us[from + k / 2];
        t->n = 0;
        if (t->turn) {
            t->sum[(t->turn - 1) & 1] += median / 2;
            if (++t->turn > 4) {
                const double frame = t->sum[0], each = t->sum[1];
                const int best = each < frame * (t->chosen == GPUSTART_THREAD ? 1.0 : 0.95) ? GPUSTART_THREAD : GPUSTART_FRAME;
                t->pause = best != t->chosen || !t->pause ? TRIAL_PAUSE_US : t->pause < 8 * TRIAL_PAUSE_US ? t->pause * 2 : t->pause;
                t->chosen = best;
                t->next_at = now + t->pause;
                t->turn = 0;
            }
        } else if (median > budget_us && now >= t->next_at) {
            t->turn = 1;
            t->sum[0] = t->sum[1] = 0.0;
        }
    }
    return !t->turn ? t->chosen : t->turn & 1 ? GPUSTART_FRAME : GPUSTART_THREAD;
}

#if defined(__FreeBSD__) || defined(GPUSTART_TEST) /* the console, or a test's stand-in for it */
int sceKernelDlsym(int handle, const char *name, void **addr);
int psvr2_module_data(const char *file, int *handle, uintptr_t addr[4], uint32_t size[4], int prot[4]); /* psvr2.c */
int scePthreadSetprio(pthread_t thread, int priority);

#define QUIET_US 100000
#define HURRY_US 20000 /* gpustart_now: a submission the driver still holds is out by then */

typedef int (*suspend_fn)(void);

static struct {
    suspend_fn real;
    uint64_t *slot;
    _Atomic int mode;
    pthread_t th;
    _Atomic bool running;
    _Atomic uint64_t frame_us, hurry_us;
    bool looked, quit, want, asleep;
    pthread_mutex_t mu;
    pthread_cond_t cv;
    gpustart_count n;
} G = {.mu = PTHREAD_MUTEX_INITIALIZER, .cv = PTHREAD_COND_INITIALIZER, .mode = GPUSTART_FRAME};
static gpustart_trial trial;
static bool automatic;
/* The threads that want to know: the one that composes, and a DirectX 11 game's with an upscaler (no thread-local storage
 * here: this runs on Wine's threads). */
enum { NOBODY, COMING, WATCHING, SENT, WATCHERS = 4 };
static struct { _Atomic(pthread_t) who; _Atomic int state; } watcher[WATCHERS]; /* a slot is its own thread's from COMING to NOBODY */

uint64_t *gpustart_slot(uintptr_t data, size_t size, uintptr_t fn, unsigned *found)
{
    uint64_t *at = NULL;
    unsigned n = 0;
    for (uintptr_t p = (data + 7) & ~(uintptr_t)7; fn && p + 8 <= data + size; p += 8)
        if (*(const uint64_t *)p == fn) {
            at = (uint64_t *)p;
            n++;
        }
    if (found)
        *found += n;
    return n == 1 ? at : NULL;
}

static void *starter(void *arg)
{
    (void)arg;
    scePthreadSetprio(pthread_self(), 330); /* a few microseconds of work, and the GPU stands still until it is done */
    pthread_mutex_lock(&G.mu);
    while (!G.quit) {
        if (!G.want) {
            G.asleep = true;
            pthread_cond_wait(&G.cv, &G.mu);
            G.asleep = false;
            continue;
        }
        G.want = false;
        pthread_mutex_unlock(&G.mu);
        const uint64_t t = psvr2_now_us();
        G.real();
        const uint64_t us = psvr2_now_us() - t;
        pthread_mutex_lock(&G.mu);
        G.n.made++;
        G.n.in_us += us;
        if (us > G.n.worst_us)
            G.n.worst_us = us;
    }
    pthread_mutex_unlock(&G.mu);
    return NULL;
}

static void ask(void)
{
    pthread_mutex_lock(&G.mu);
    G.want = true;
    const bool wake = G.asleep;
    pthread_mutex_unlock(&G.mu);
    if (wake)
        pthread_cond_signal(&G.cv);
}

/* In place of the driver's call, on the thread that submitted. The driver takes anything but 0 for a lost GPU. */
static int suspend_point(void)
{
    const int mode = G.mode;
    for (int i = 0; i < WATCHERS; i++)
        if (watcher[i].state == WATCHING && pthread_equal(pthread_self(), watcher[i].who))
            watcher[i].state = SENT;
    if (mode == GPUSTART_DRIVER || (mode != GPUSTART_NEVER && !G.running))
        return G.real();
    __atomic_add_fetch(&G.n.asked, 1, __ATOMIC_RELAXED);
    /* no frame for a while (a loading screen, a game that isn't in VR yet): each submission again */
    const uint64_t now = mode == GPUSTART_FRAME ? psvr2_now_us() : 0;
    if (mode == GPUSTART_THREAD || (mode == GPUSTART_FRAME && (now - G.frame_us > QUIET_US || now < G.hurry_us)))
        ask();
    return 0;
}

void gpustart_watch(void)
{
    for (int i = 0; i < WATCHERS; i++) {
        int nobody = NOBODY;
        if (!atomic_compare_exchange_strong(&watcher[i].state, &nobody, COMING))
            continue;
        watcher[i].who = pthread_self(), watcher[i].state = WATCHING;
        return;
    }
}
bool gpustart_watched(void)
{
    for (int i = 0; i < WATCHERS; i++) {
        const int state = watcher[i].state;
        if (state < WATCHING || !pthread_equal(pthread_self(), watcher[i].who))
            continue;
        watcher[i].state = NOBODY;
        return state == SENT;
    }
    return false;
}

void gpustart_now(void)
{
    if (G.mode != GPUSTART_FRAME || !G.slot || !G.running)
        return;
    G.hurry_us = psvr2_now_us() + HURRY_US;
    ask();
}

void gpustart_frame(void)
{
    G.frame_us = psvr2_now_us();
    if (G.mode == GPUSTART_FRAME && G.slot && G.running)
        ask();
}

bool gpustart_find(gpustart_call *c, const char *library, const char *name, unsigned *found)
{
    int module = -1;
    uintptr_t addr[4];
    uint32_t size[4];
    int prot[4];
    *c = (gpustart_call){0};
    *found = 0;
    if (psvr2_module_data(library, &module, addr, size, prot) < 0 || sceKernelDlsym(module, name, &c->real) != 0 || !c->real)
        return false;
    const int segs = psvr2_module_data("libvulkan.prx", &module, addr, size, prot);
    for (int i = 0; i < segs; i++)
        if ((prot[i] & 1) && !(prot[i] & 4)) { /* data: a title may not read its code */
            uint64_t *const at = gpustart_slot(addr[i], size[i], (uintptr_t)c->real, found);
            c->slot = at ? at : c->slot;
        }
    return *found == 1 && c->slot;
}

bool gpustart_put(const gpustart_call *c, void *fn)
{
    void *page = (void *)((uintptr_t)c->slot & ~(uintptr_t)0x3fff);
    if (mprotect(page, 0x4000, PROT_READ | PROT_WRITE) != 0) {
        XRLOG("gpu start: mprotect failed (0x%x)", errno);
        return false;
    }
    __atomic_store_n(c->slot, (uint64_t)(uintptr_t)fn, __ATOMIC_SEQ_CST);
    return true; /* the page stays writable: the driver's own data is on it on some builds */
}

void gpustart_mode(int mode)
{
    automatic = mode == GPUSTART_AUTO;
    memset(&trial, 0, sizeof trial);
    G.mode = automatic ? GPUSTART_FRAME : mode;
}

void gpustart_cost(double us, double budget_us)
{
    if (!automatic || !G.slot)
        return;
    const int was = trial.chosen, turn = trial.turn;
    G.mode = gpustart_try(&trial, us, budget_us, psvr2_now_us());
    if (turn && !trial.turn)
        XRLOG("gpu start: once a frame %.1f ms, after each submission %.1f: %s%s", trial.sum[0] / 1000.0, trial.sum[1] / 1000.0,
              trial.chosen == GPUSTART_FRAME ? "once a frame" : "after each", trial.chosen == was ? " as before" : "");
}

void gpustart_counts(gpustart_count *out)
{
    pthread_mutex_lock(&G.mu);
    *out = G.n;
    pthread_mutex_unlock(&G.mu);
    out->mode = G.slot ? G.mode : GPUSTART_DRIVER;
}

void gpustart_install(void)
{
    if (G.looked)
        return;
    G.looked = true;
    gpustart_mode((int)cfg_float("gpu_start", GPUSTART_AUTO));
    if (G.mode == GPUSTART_DRIVER)
        return;
    gpustart_call call;
    unsigned found = 0;
    if (!gpustart_find(&call, "libSceAgc.sprx", "sceAgcSuspendPoint", &found)) {
        if (call.real)
            XRLOG("gpu start: the driver's suspend point found %u times, left alone", found);
        else
            XRLOG("gpu start: no sceAgcSuspendPoint here, the driver's way");
        return;
    }
    G.real = (suspend_fn)call.real;
    G.quit = false;
    G.running = pthread_create(&G.th, NULL, starter, NULL) == 0;
    if (!G.running) {
        XRLOG("gpu start: no thread, the driver's way");
        return;
    }
    if (!gpustart_put(&call, (void *)suspend_point))
        return;
    G.slot = call.slot;
    XRLOG("gpu start: submissions no longer wait for the GPU (mode %d)", G.mode);
}

void gpustart_stop(void)
{
    if (G.slot)
        gpustart_put(&(gpustart_call){.slot = G.slot}, (void *)G.real);
    G.slot = NULL;
    if (G.running) {
        pthread_mutex_lock(&G.mu);
        G.quit = true;
        pthread_mutex_unlock(&G.mu);
        pthread_cond_signal(&G.cv);
        pthread_join(G.th, NULL);
        G.running = false;
    }
    G.looked = false;
}
#else /* the Mac's tests of the rest: its own Vulkan */
void gpustart_install(void) {}
void gpustart_mode(int mode) { (void)mode; }
void gpustart_cost(double us, double budget_us) { (void)us, (void)budget_us; }
void gpustart_frame(void) {}
void gpustart_watch(void) {}
bool gpustart_watched(void) { return false; }
void gpustart_now(void) {}
void gpustart_stop(void) {}
bool gpustart_find(gpustart_call *c, const char *library, const char *name, unsigned *found) { (void)library, (void)name; *c = (gpustart_call){0}, *found = 0; return false; }
bool gpustart_put(const gpustart_call *c, void *fn) { (void)c, (void)fn; return false; }
void gpustart_counts(gpustart_count *out) { memset(out, 0, sizeof *out); }
#endif
