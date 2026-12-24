/* The performance view (xr_perf.h, core/perf.h; TGOVR's side: ps4/agent/perf.c). Its panel goes to the headset as the
 * menu's does (xr_vulkan.c panel_jobs).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "xr_perf.h"

#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "xr_internal.h"
#include "xr_set.h"

#define OSD_FILE "/data/ghostvr/osd" /* the app's switch for every game (Settings > Performance view) */
#define SENSE_EVERY_MS 2000
#define POWER_EVERY 3 /* every third look: the call takes longest */

static struct {
    perf_meter m;
    int level, everywhere;
    uint64_t looked_us, said_us;
    prf_turn turn;
    volatile int turned;
    char strip[64];
    bool fresh;
    /* the sensors are read on a thread of their own: the calls ask another processor and take their time */
    pthread_t th;
    bool running;
    volatile int quit, want;
    pthread_mutex_t lock;
    prf_sensors sense;
} P = {.lock = PTHREAD_MUTEX_INITIALIZER};

__attribute__((weak)) void perf_sensors(prf_sensors *out, bool power)
{
    (void)power;
    memset(out, 0, sizeof *out);
}

static void *sense_thread(void *arg)
{
    (void)arg;
    const struct timespec step = {0, 50 * 1000000};
    prf_sensors all = {0};
    for (unsigned ms = SENSE_EVERY_MS, n = 0; !P.quit; nanosleep(&step, NULL), ms += 50) {
        if (!P.want || ms < SENSE_EVERY_MS)
            continue;
        prf_sensors s;
        const bool power = n++ % POWER_EVERY == 0;
        ms = 0;
        perf_sensors(&s, power);
        if (!power)
            s.watts = all.watts;
        all = s;
        pthread_mutex_lock(&P.lock);
        P.sense = all;
        pthread_mutex_unlock(&P.lock);
    }
    return NULL;
}

void perf_start(void)
{
    perf_stop();
    prf_start(&P.m);
    P.level = P.everywhere = 0;
    P.looked_us = P.said_us = 0;
    memset(&P.turn, 0, sizeof P.turn);
    P.turned = 0;
    P.strip[0] = 0;
    P.fresh = false;
    memset(&P.sense, 0, sizeof P.sense);
}

void perf_stop(void)
{
    if (P.running) {
        P.quit = 1;
        pthread_join(P.th, NULL);
    }
    P.running = false;
    P.quit = P.want = 0;
}

void perf_controllers(const psvr2_controller c[2])
{
    const uint64_t now = psvr2_now_us();
    for (int side = 0; side < 2; side++)
        P.turned = prf_turned(&P.turn, side, c[side].connected, c[side].pose.quat, now);
}

void perf_made(unsigned pictures) { prf_made(&P.m, pictures); }
void perf_made_off(const char *what) { P.m.out.made_off = what; }
int perf_level(void) { return P.level; }
const char *perf_strip(void) { return P.strip; }
void perf_look(prf_numbers *out) { *out = P.m.out; }
bool perf_new(void) { return P.fresh; }

int perf_rows(void)
{
    prf_cell c[10];
    return prf_height(&P.m.out, P.level, prf_cells(&P.m.out, P.level, c));
}

int perf_draw(uint8_t *rgba, int pitch)
{
    P.fresh = false;
    return prf_draw(&P.m.out, P.level, rgba, pitch);
}

static int everywhere(void)
{
    char first = 0;
    FILE *f = fopen(OSD_FILE, "r");
    if (!f)
        return cfg_float("osd", 0.0f) > 0.0f ? PRF_ALL : PRF_OFF;
    if (fread(&first, 1, 1, f) != 1)
        first = 0;
    fclose(f);
    return prf_everywhere(1, first);
}

void perf_frame(const perf_measured *m)
{
    prf_frame(&P.m, m->now_us);
    if (m->shown)
        prf_shown(&P.m, m->shown);
    if (m->game_gpu >= 0)
        prf_game_gpu(&P.m, m->game_gpu);
    if (m->our_gpu >= 0)
        prf_our_gpu(&P.m, m->our_gpu);
    if (m->game_cpu >= 0)
        prf_game_cpu(&P.m, m->game_cpu);
    if (!P.looked_us || m->now_us - P.looked_us > 2000000u)
        P.looked_us = m->now_us, P.everywhere = everywhere();
    const int was = P.level;
    P.level = prf_level(set_value(VRSET_PERF), P.everywhere, P.turned);
    P.want = P.level == PRF_ALL;
    if (P.want && !P.running)
        P.running = pthread_create(&P.th, NULL, sense_thread, NULL) == 0;
    if (P.level != was) {
        XRLOG("performance view: %s", P.level == PRF_ALL ? "everything" : P.level ? "frames a second" : "off");
        P.fresh = true;
    }
    if (prf_read(&P.m, m->now_us, m->hz)) {
        prf_numbers *o = &P.m.out;
        o->game_w = m->game_w, o->game_h = m->game_h, o->out_w = m->out_w, o->out_h = m->out_h;
        pthread_mutex_lock(&P.lock);
        o->sense = P.sense;
        pthread_mutex_unlock(&P.lock);
        P.fresh = true;
        if (P.level)
            prf_strip(o, P.strip);
        /* once a minute, with or without the view: a report says how it ran */
        if (!P.said_us)
            P.said_us = m->now_us;
        if (m->now_us - P.said_us >= 60000000u) {
            P.said_us = m->now_us;
            XRLOG("performance: %.0f fps, 1%% low %.0f, %.0f shown of %.0f Hz; GPU game %.1f ms, ours %.1f; game CPU %.1f ms",
                  (double)o->real, (double)o->low, (double)o->shown, (double)o->hz, (double)o->gpu_game, (double)o->gpu_ours,
                  (double)o->cpu_game);
        }
    }
    if (!P.level)
        P.strip[0] = 0;
}
