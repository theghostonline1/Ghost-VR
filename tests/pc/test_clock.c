/* PS5XR asks for the graphics clock a title starts with (xr_clock.c, the rules in core/clocks.h), against a
 * stand-in for the console's driver: asked once, again when the console put its own back, and never against its will. */
#include <assert.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned mhz, sets, looks, opens, refuse, stubborn, no_driver, busy, gave;
static int drv_open(void) { pthread_mutex_lock(&lock); const int fd = no_driver ? -1 : (busy++, opens++, 5); pthread_mutex_unlock(&lock); return fd; }
static int drv_given(int fd) { assert(fd == 9); pthread_mutex_lock(&lock); busy++, gave++; pthread_mutex_unlock(&lock); return 5; }
static int drv_close(int fd) { assert(fd == 5); pthread_mutex_lock(&lock); busy--; pthread_mutex_unlock(&lock); return 0; }
static int drv_ask(int fd, unsigned long what, uint32_t *v)
{
    assert(fd == 5);
    int rc = 0;
    pthread_mutex_lock(&lock);
    if (refuse) rc = -1;
    else if (what == 0x406cae01ul) v[21] = mhz, looks++;
    else if (what == 0x8004ae17ul) { sets++; assert(v[0] == 2230 || v[0] == 1800); if (!stubborn) mhz = v[0]; }
    else if (what == 0xc00cae1eul) { assert(v[0] < 8); v[1] = 0, v[2] = 3200; }
    else assert(!"another call");
    pthread_mutex_unlock(&lock);
    return rc;
}
#define DRIVER_OPEN() drv_open()
#define DRIVER_GIVEN(fd) drv_given(fd)
#define DRIVER_CLOSE(fd) drv_close(fd)
#define DRIVER_ASK(fd, what, v) drv_ask(fd, what, v)
#define LOOK_MS 5
#include "../../pc/ps5xr/runtime/src/xr_clock.c"

static char said[8192];
void ps5xr_log(const char *f, ...) { va_list a; va_start(a, f); const size_t n = strlen(said); vsnprintf(said + n, sizeof said - n, f, a); va_end(a); }
static float wanted = 1, given = -1;
float cfg_float(const char *k, float d) { if (!strcmp(k, "clock_fd")) return given; assert(!strcmp(k, "clocks") && d == 1.0f); return wanted; }
static unsigned get(unsigned *what) { pthread_mutex_lock(&lock); const unsigned v = *what; pthread_mutex_unlock(&lock); return v; }
static void put(unsigned *what, unsigned v) { pthread_mutex_lock(&lock); *what = v; pthread_mutex_unlock(&lock); }
static void looked(unsigned n) { for (const unsigned to = get(&looks) + n; get(&looks) < to;) nanosleep(&(struct timespec){0, 1000000}, NULL); }
static void until(unsigned *what, unsigned v) { for (int i = 0; i < 3000 && get(what) != v; i++) nanosleep(&(struct timespec){0, 1000000}, NULL); assert(get(what) == v); }
static void game(unsigned at) { said[0] = 0; put(&mhz, at); put(&sets, 0); clock_start(); }

int main(void)
{
    clock_state k;
    game(1800);
    until(&mhz, 2230);
    looked(4);
    assert(get(&sets) == 1); /* asked once */
    clock_get(&k);
    assert(k.on && k.was == 1800 && k.gpu == 2230 && k.core == 3200 && strstr(said, "1800 -> 2230 MHz"));
    put(&mhz, 2140); /* the console minding its temperature */
    looked(6);
    assert(get(&sets) == 1);
    put(&mhz, 1800); /* the PS button's menu set its own */
    until(&mhz, 2230);
    assert(get(&sets) == 2 && strstr(said, "asked once more"));
    clock_start(); /* a second session: the same thread */
    clock_set(false);
    until(&mhz, 1800);
    clock_set(true);
    until(&mhz, 2230);
    clock_stop();
    assert(get(&mhz) == 1800 && !get(&busy)); /* back, and the driver closed */
    clock_stop();
    game(450); /* asked while the title starts: the home screen's clock isn't the one to go back to */
    until(&mhz, 2230);
    clock_stop();
    assert(get(&mhz) == 1800);
    game(2230); /* as a title starts; put down a moment later, as the console does */
    looked(3);
    put(&mhz, 1800);
    until(&mhz, 2230);
    clock_stop();
    put(&stubborn, 1); /* a console that keeps its own: ten times, then left */
    game(1800);
    until(&sets, 11);
    for (int i = 0; i < 40; i++) nanosleep(&(struct timespec){0, 2000000}, NULL);
    clock_get(&k);
    assert(get(&sets) == 11 && !k.on && strstr(said, "left at those"));
    clock_stop();
    put(&stubborn, 0);
    for (int way = 0; way < 3; way++) { /* turned off, no driver, or one that doesn't answer */
        wanted = way != 0, put(&no_driver, way == 1), put(&refuse, way == 2);
        const unsigned were = get(&opens);
        game(1800);
        for (int i = 0; i < 30; i++) nanosleep(&(struct timespec){0, 1000000}, NULL);
        clock_stop();
        assert(get(&sets) == 0 && !get(&busy) && (way > 1 || get(&opens) == were));
        assert(way != 1 || strstr(said, "doesn't open"));
        assert(way != 2 || (strstr(said, "doesn't answer") && get(&opens) <= were + 2));
    }
    wanted = 1, put(&no_driver, 1), put(&refuse, 0), given = 9; /* a tile that isn't root: the descriptor it was given */
    game(1800);
    until(&mhz, 2230);
    clock_stop();
    assert(get(&mhz) == 1800 && !get(&busy) && get(&gave) && strstr(said, "1800 -> 2230 MHz"));
    printf("clocks: all passed\n");
    return 0;
}
