/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 * The graphics at the clock the console's own games get (xr_clock.h). */
#include "xr_clock.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#define CLK_ASK_MHZ 2230
#include "clocks.h"
#include "xr_internal.h"

#if defined(__FreeBSD__) || defined(CLOCK_TEST)
#ifndef CLOCK_TEST
#define DRIVER_OPEN() open("/dev/mp1", O_RDWR)
#define DRIVER_GIVEN(fd) dup(fd)
#define DRIVER_CLOSE(fd) close(fd)
#define DRIVER_ASK(fd, what, v) ioctl(fd, what, v)
#define LOOK_MS 2000
#endif

/* the driver's calls, as ps4/payload/clocks.c has them */
#define MP1_STATE 0x406cae01ul    /* 27 words; [21] the graphics in MHz */
#define MP1_GPU 0x8004ae17ul      /* MHz */
#define MP1_CORE 0xc00cae1eul     /* core, its state, MHz */
#define MP1_CORE_SET 0x8008ae1dul /* cores (a bit each), state */
#define USUAL_MHZ 1800            /* what a title of ours is left with once it shows in the headset */

static struct {
    pthread_mutex_t mu;
    pthread_cond_t cv;
    pthread_t th;
    bool running, quit, on;
    struct clk c;
} K = {.mu = PTHREAD_MUTEX_INITIALIZER, .cv = PTHREAD_COND_INITIALIZER};
static int g_fd = -1;

/* The driver is root's (0600). A tile that runs as another user opened it while it was root and names its descriptor
 * (PW_PS5XR_CLOCK_FD, vrtitle/patches/0026). */
static int driver(void)
{
    const int fd = DRIVER_OPEN();
    if (fd >= 0)
        return fd;
    const int why = errno, given = (int)cfg_float("clock_fd", -1.0f);
    const int again = given >= 0 ? DRIVER_GIVEN(given) : -1;
    if (again < 0)
        errno = why;
    return again;
}

static int gpu(unsigned *mhz)
{
    uint32_t v[27] = {0};
    if (DRIVER_ASK(g_fd, MP1_STATE, v) != 0)
        return -1;
    /* A title starts at the console's full 2230 and is put down to 1800 a moment later (14.23), so the first look says
     * nothing about what it will get: it is always asked for, and asked again when it went down after all. */
    *mhz = v[21] && !K.c.began ? USUAL_MHZ : v[21];
    return 0;
}
static int gpu_set(unsigned mhz)
{
    uint32_t v = mhz;
    return DRIVER_ASK(g_fd, MP1_GPU, &v) == 0 ? 0 : -1;
}
static int core(unsigned i, unsigned *state, unsigned *mhz)
{
    uint32_t v[3] = {i, 0, 0};
    if (DRIVER_ASK(g_fd, MP1_CORE, v) != 0)
        return -1;
    *state = v[1], *mhz = v[2];
    return 0;
}
static int core_set(unsigned i, unsigned state)
{
    uint32_t v[2] = {1u << i, state};
    return DRIVER_ASK(g_fd, MP1_CORE_SET, v) == 0 ? 0 : -1;
}
static const struct clk_io k_io = {gpu, gpu_set, core, core_set};

/* One look, with the lock held; false: nothing more to do for this game. */
static bool look(void)
{
    g_fd = driver();
    if (g_fd < 0) {
        XRLOG("clocks: the console's driver doesn't open (%d): its usual ones", errno);
        return false;
    }
    const int what = clk_step(&K.c, &k_io, K.on);
    if (what == CLK_FASTER) {
        unsigned slow;
        const unsigned was = K.c.was_gpu; /* the first look's own number is above */
        clk_look(&K.c, &k_io, &slow);
        XRLOG("clocks: graphics %u -> %u MHz, the slowest core %u", was, K.c.gpu, K.c.core_mhz);
    } else if (what == CLK_ASKED_AGAIN && K.c.again <= 3) {
        XRLOG("clocks: the console had set its own again (graphics %u MHz, the slowest core %u): asked once more", K.c.gpu, K.c.core_mhz);
    } else if (what == CLK_LEFT) {
        XRLOG("clocks: the console keeps setting its own (graphics %u MHz): left at those", K.c.gpu);
    } else if (what == CLK_NO_ANSWER) {
        XRLOG("clocks: the console's driver doesn't answer: its usual ones");
    } else if (what == CLK_BACK) {
        XRLOG("clocks: as the console sets them");
    }
    DRIVER_CLOSE(g_fd);
    g_fd = -1;
    return what != CLK_LEFT && what != CLK_NO_ANSWER;
}

static void *watch(void *arg)
{
    (void)arg;
    pthread_mutex_lock(&K.mu);
    bool more = true;
    while (!K.quit) {
        if (more)
            more = look();
        struct timespec until;
        clock_gettime(CLOCK_REALTIME, &until);
        until.tv_nsec += (LOOK_MS % 1000) * 1000000L;
        until.tv_sec += LOOK_MS / 1000 + until.tv_nsec / 1000000000;
        until.tv_nsec %= 1000000000;
        pthread_cond_timedwait(&K.cv, &K.mu, &until);
    }
    pthread_mutex_unlock(&K.mu);
    return NULL;
}

void clock_start(void)
{
    pthread_mutex_lock(&K.mu);
    if (!K.running && cfg_float("clocks", 1.0f) != 0.0f) {
        K.quit = false;
        K.on = true;
        memset(&K.c, 0, sizeof K.c);
        K.running = pthread_create(&K.th, NULL, watch, NULL) == 0;
    }
    pthread_mutex_unlock(&K.mu);
}

void clock_stop(void)
{
    pthread_mutex_lock(&K.mu);
    const bool was = K.running;
    K.quit = true;
    pthread_mutex_unlock(&K.mu);
    if (!was)
        return;
    pthread_cond_signal(&K.cv);
    pthread_join(K.th, NULL);
    K.running = false;
    if (K.c.began && (g_fd = driver()) >= 0) {
        clk_end(&K.c, &k_io);
        DRIVER_CLOSE(g_fd);
        g_fd = -1;
    }
}

void clock_set(bool on)
{
    pthread_mutex_lock(&K.mu);
    K.on = on;
    pthread_mutex_unlock(&K.mu);
    pthread_cond_signal(&K.cv);
}

void clock_get(clock_state *out)
{
    pthread_mutex_lock(&K.mu);
    *out = (clock_state){K.running && K.on && !K.c.over, K.c.was_gpu, K.c.gpu, K.c.core_mhz, K.c.again};
    pthread_mutex_unlock(&K.mu);
}
#else /* the Mac's tests of the rest */
void clock_start(void) {}
void clock_stop(void) {}
void clock_set(bool on) { (void)on; }
void clock_get(clock_state *out) { memset(out, 0, sizeof *out); }
#endif
