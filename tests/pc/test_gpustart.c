/* PS5XR's submissions that don't wait for the GPU (xr_gpustart.c) against a stand-in for the console: a driver whose
 * table is on a read-only page, as libvulkan.prx has it, and a suspend point that takes as long as the GPU does.
 * RESIDENT EVIL 7, 12-28: 16 ms of every frame went on that call. */
#include <assert.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include "xr_gpustart.h"

static uint64_t now_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000 + (uint64_t)t.tv_nsec / 1000; }
uint64_t psvr2_now_us(void) { return now_us(); }
int scePthreadSetprio(pthread_t t, int p) { (void)t; (void)p; return 0; }
static char said[4096];
void ps5xr_log(const char *f, ...) { va_list a; va_start(a, f); vsnprintf(said, sizeof said, f, a); va_end(a); }
static float g_mode = -1;
float cfg_float(const char *k, float d) { assert(!strcmp(k, "gpu_start")); return g_mode < 0 ? d : g_mode; }

/* the GPU: a submission is done 5 ms after the suspend point that starts it */
static _Atomic int submitted, finished, calls;
static _Atomic(pthread_t) caller;
static int sceAgcSuspendPoint_(void)
{
    const int upto = submitted;
    caller = pthread_self();
    usleep(5000);
    calls++;
    finished = upto; /* last: drain() waits for it */
    return 0;
}
static bool no_agc, no_vk;
static int sceAgcDriverSubmitDcb_(const void *d) { return *(const int *)d + 1; }
int sceKernelDlsym(int h, const char *n, void **a)
{
    if (h == 8) { assert(!strcmp(n, "sceAgcDriverSubmitDcb")); *a = (void *)sceAgcDriverSubmitDcb_; return 0; }
    assert(h == 7 && !strcmp(n, "sceAgcSuspendPoint")); *a = (void *)sceAgcSuspendPoint_; return 0;
}
static uint64_t *table; /* one page of the driver's data */
int psvr2_module_data(const char *file, int *h, uintptr_t addr[4], uint32_t size[4], int prot[4])
{
    if (!strcmp(file, "libSceAgc.sprx")) return no_agc ? -1 : (*h = 7, 0);
    if (!strcmp(file, "libSceAgcDriver.sprx")) return no_agc ? -1 : (*h = 8, 0);
    assert(!strcmp(file, "libvulkan.prx"));
    if (no_vk) return -1;
    *h = 9;
    addr[0] = 0x1000, size[0] = 1 << 20, prot[0] = 4; /* its code, which may not be read: a look there would crash */
    addr[1] = (uintptr_t)table, size[1] = 0x4000, prot[1] = 1;
    return 2;
}
static int submit(void) { submitted++; return ((int (*)(void))(uintptr_t)table[1000])(); }
static void lay(int times)
{
    assert(!mprotect(table, 0x4000, PROT_READ | PROT_WRITE));
    for (int i = 0; i < 0x4000 / 8; i++) table[i] = (uint64_t)i * 0x9e3779b97f4a7c15ull;
    for (int i = 0; i < times; i++) table[1000 + i * 37] = (uint64_t)(uintptr_t)sceAgcSuspendPoint_;
    assert(!mprotect(table, 0x4000, PROT_READ));
}
static uint64_t frame(int n) { const uint64_t t = now_us(); for (int i = 0; i < n; i++) assert(submit() == 0); return now_us() - t; }
/* a frame ends, and the start it gives the GPU is over too: what is counted from here on comes from what follows */
static void settled(void)
{
    const int was = calls;
    gpustart_frame();
    for (int i = 0; i < 400 && calls == was; i++) usleep(1000);
    assert(calls == was + 1), calls = 0;
}
static void drain(void) { for (int i = 0; i < 400 && finished < submitted; i++) usleep(1000); assert(finished == submitted); }

/* a game whose frame takes a or b ms by the mode it is given, `frames` of them; the last mode, and how many had THREAD */
static uint64_t clk = 1;
static int play(gpustart_trial *t, double once, double each, int frames, int *thread)
{
    static int mode = GPUSTART_FRAME;
    *thread = 0;
    if (!t->chosen) mode = GPUSTART_FRAME;
    for (int i = 0; i < frames; i++) {
        const double ms = (mode == GPUSTART_FRAME ? once : each) + (i * 7919 % 13) * 0.1;
        clk += (uint64_t)(ms * 1000);
        mode = gpustart_try(t, ms * 1000, 16350, clk);
        *thread += mode == GPUSTART_THREAD;
    }
    return mode;
}
static void trials(void)
{
    gpustart_trial t = {0};
    int th;
    assert(play(&t, 12, 9, 5000, &th) == GPUSTART_FRAME && th == 0);             /* holds 60: nothing is tried */
    assert(play(&t, 23, 24.6, 600, &th) == GPUSTART_FRAME && th == 180);         /* RESIDENT EVIL 7: tried once, kept */
    assert(play(&t, 23, 24.6, 5000, &th) == GPUSTART_FRAME && th == 0);          /* and left alone for three minutes */
    memset(&t, 0, sizeof t);
    assert(play(&t, 27, 19, 600, &th) == GPUSTART_THREAD);                       /* one that waits for the GPU in its frame */
    assert(play(&t, 27, 19, 20000, &th) == GPUSTART_THREAD && th > 19000);       /* stays there, whatever is tried later */
    assert(play(&t, 14, 15, 30000, &th) == GPUSTART_THREAD && th == 30000);      /* lighter now: 60 holds, nothing to do */
    assert(play(&t, 20, 26, 20000, &th) == GPUSTART_FRAME);                      /* and changes back when that is better */
}

/* Two threads that each want to know whether their own submission went off: the one that composes, and a DirectX 11 game's
 * with an upscaler. A submission of anybody else's says nothing about theirs. */
static _Atomic int wrong_answers;
static void *asks(void *p)
{
    const int me = (int)(intptr_t)p;
    for (int i = 0; i < 400; i++) {
        gpustart_watch();
        const bool send = (i * 7 + me * 3) % 5 < 2;
        if (send)
            submit();
        wrong_answers += gpustart_watched() != send;
    }
    wrong_answers += gpustart_watched(); /* nobody asked */
    return NULL;
}
static void watchers(void)
{
    pthread_t t[3];
    gpustart_frame();
    for (int i = 0; i < 3; i++)
        assert(!pthread_create(&t[i], NULL, asks, (void *)(intptr_t)i));
    for (int i = 0; i < 100; i++)
        gpustart_frame(), usleep(300);
    for (int i = 0; i < 3; i++)
        pthread_join(t[i], NULL);
    assert(!wrong_answers);
    gpustart_frame();
    drain();
}

/* The other call of the driver's that is taken over, the submission itself (pc/upscale/qssr): beside the first, whichever goes first */
static gpustart_call sends;
static int seen_sends;
static int sees(const void *d) { seen_sends++; return ((int (*)(const void *))sends.real)(d); }
static void submissions(void)
{
    unsigned found;
    const int d = 41;
    lay(1);
    assert(!gpustart_find(&sends, "libSceAgcDriver.sprx", "sceAgcDriverSubmitDcb", &found) && !found && sends.real);
    for (int first = 0; first < 2; first++) {
        lay(1);
        assert(!mprotect(table, 0x4000, PROT_READ | PROT_WRITE));
        table[1300] = (uint64_t)(uintptr_t)sceAgcDriverSubmitDcb_;
        assert(!mprotect(table, 0x4000, PROT_READ));
        if (first) gpustart_install();
        assert(gpustart_find(&sends, "libSceAgcDriver.sprx", "sceAgcDriverSubmitDcb", &found) && found == 1 && sends.slot == &table[1300]);
        assert(gpustart_put(&sends, (void *)sees));
        if (!first) gpustart_install();
        seen_sends = 0;
        assert(((int (*)(const void *))(uintptr_t)table[1300])(&d) == 42 && seen_sends == 1);
        assert(frame(2) < 5000);
        gpustart_frame(), drain();
        assert(gpustart_put(&sends, sends.real) && table[1300] == (uint64_t)(uintptr_t)sceAgcDriverSubmitDcb_);
        assert(((int (*)(const void *))(uintptr_t)table[1300])(&d) == 42 && seen_sends == 1);
        gpustart_stop();
        assert(table[1000] == (uint64_t)(uintptr_t)sceAgcSuspendPoint_);
    }
}

int main(void)
{
    trials();
    table = mmap(NULL, 0x4000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    gpustart_count n;
    lay(1);
    const uint64_t before = frame(8);
    assert(before >= 40000); /* the driver's way: every submission takes as long as the GPU */
    gpustart_install();
    assert(strstr(said, "no longer wait"));
    gpustart_counts(&n);
    assert(n.mode == GPUSTART_FRAME);
    settled(); /* a frame ends: one suspend point for all of it */
    assert(frame(8) < 5000 && calls == 0);
    usleep(3000);
    assert(calls == 0 && finished < submitted);
    gpustart_frame();
    drain();
    assert(calls == 1 && !pthread_equal(caller, pthread_self()));
    /* somebody waits for work the driver only sends off a little later, on a thread of its own: it starts as it comes */
    settled();
    submit(), usleep(2000);
    assert(!calls);
    gpustart_now(), usleep(8000), submit();
    drain();
    assert(calls >= 1 && calls <= 2);
    usleep(25000), settled();
    submit(), usleep(2000);
    assert(!calls); /* and then a frame at a time again */
    watchers();
    usleep(120000); /* no frame for a while (loading): each submission again */
    submit();
    drain();
    gpustart_mode(GPUSTART_THREAD);
    gpustart_counts(&n);
    const uint64_t asked = n.asked;
    calls = 0;
    const uint64_t after = frame(8);
    assert(after < 5000); /* the game goes on ... */
    drain();              /* ... and the GPU gets all of it, on another thread, in fewer calls */
    gpustart_counts(&n);
    assert(n.mode == GPUSTART_THREAD && n.asked == asked + 8 && calls >= 1 && calls <= 3 && !pthread_equal(caller, pthread_self()));
    for (int i = 0; i < 30; i++) { submit(); usleep((useconds_t)(i * 397 % 7000)); } /* whatever the beat, the last one runs too */
    drain();
    gpustart_mode(GPUSTART_DRIVER);
    assert(frame(2) >= 10000);
    gpustart_mode(GPUSTART_THREAD);
    submit();
    gpustart_stop(); /* the driver's own call back, nothing left behind that calls into this module */
    assert(table[1000] == (uint64_t)(uintptr_t)sceAgcSuspendPoint_ && frame(2) >= 10000);
    gpustart_install(); /* the next instance */
    assert(frame(8) < 5000);
    gpustart_frame();
    drain();
    gpustart_stop();
    for (int times = 0; times <= 2; times += 2) { /* not there, or twice: left as it is */
        lay(times);
        gpustart_install();
        gpustart_counts(&n);
        assert(n.mode == GPUSTART_DRIVER && strstr(said, "left alone") && (!times || table[1000] == (uint64_t)(uintptr_t)sceAgcSuspendPoint_));
        gpustart_stop();
    }
    lay(1);
    for (int k = 0; k < 3; k++) { /* no AGC, no driver, or turned off */
        no_agc = k == 0, no_vk = k == 1, g_mode = k == 2 ? 0 : -1;
        gpustart_install();
        assert(table[1000] == (uint64_t)(uintptr_t)sceAgcSuspendPoint_);
        gpustart_stop();
    }
    no_agc = no_vk = false, g_mode = -1;
    submissions();
    printf("gpu start: 8 submissions held the game %.1f ms, now %.2f ms: all passed\n", before / 1000.0, after / 1000.0);
    return 0;
}
