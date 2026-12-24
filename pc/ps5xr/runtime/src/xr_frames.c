/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline */
#include "xr_frames.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "psvr2.h"
#include "turn.h"
#include "xr_made.h"
#include "xr_perf.h"
#include "xr_set.h"

int sceKernelUsleep(unsigned usec);
#ifdef __FreeBSD__
int scePthreadSetprio(pthread_t thread, int priority); /* 256 first .. 767 last; a title's threads start at 700 */
#endif

#define STEP_US 250       /* how often the waits look */
#define SPARE_US 600      /* a picture this late before its refresh is still taken */
enum { IN_QUEUE = 1, SHOWN = 2, OLDER = 4, AT_WORK = 8 }; /* why a buffer isn't free */

typedef struct {
    int buf;
    uint64_t due;         /* the display time it is for */
    psvr2_pose pose;
    float tan[2][4];
    bool made;            /* by the job at work or the last one; else the game's */
    bool stands;          /* made, in place of the game's (one eye at a time) */
    uint64_t sent_us;     /* the game's, and the GPU may still be at it (turbo): since then; 0 = finished */
} shot;

typedef struct { int buf; uint64_t due; psvr2_pose pose; float eye[2][4], tan[2][4]; uint32_t id; } past;

static struct {
    ps5xr_session *s;
    pthread_t th;
    volatile bool running, quit;
    pthread_mutex_t mu;   /* everything below */
    int bufs, most;       /* output buffers; refreshes a frame of the game's can fill with them */
    uint8_t held[OUT_MAX];
    uint64_t free_at[OUT_MAX]; /* the headset may read it until then */
    shot q[OUT_MAX];      /* in the order of their times */
    int nq, showing, taken;
    uint64_t ticks, tick_us, ticks_seen, last_told;
    double refresh_us;
    uint64_t latency;
    past older, oldest;   /* the game's last picture; with one eye a frame the one before it too, else buf -1 */
    shot instead;         /* the game's, not shown unless the pictures at work are no good; buf -1: none */
    uint32_t next_id;
    bool cut;
    /* the pictures being made */
    bool at_work, cant;
    double tail_us;       /* turbo: from the game's frame handed in to its picture there */
    uint64_t looked_us;
    int work[2 + MADE_MAX], nwork;
    VkCommandBuffer cb;
    VkFence fence;
    VkQueryPool ts;
    double cost_us;
    unsigned made_untold;
    frames_count n;
    uint64_t said_us;
    frames_count said;
    float w_of_u[2][2][TURN_LUT + 1];
    float turn[2][TURN_GRID][TURN_GRID][2], seen[2][TURN_GRID][TURN_GRID][2];
} F = {.mu = PTHREAD_MUTEX_INITIALIZER, .showing = -1, .older.buf = -1, .oldest.buf = -1, .instead.buf = -1};

bool frames_on(void) { return F.running; }
static bool turns(void) { return F.s && F.s->turns.mode != ET_BOTH && set_value(VRSET_EYES) != 0.0f; }
bool frames_wanted(void) { return F.running && !F.cant && (set_value(VRSET_FRAMES) > 0.0f || turns()); }
int frames_most(void) /* one eye at a time, nothing more asked for: two pictures a frame, however long it lasts */
{
    const int slow = (int)(1e6 / F.refresh_us / 20);
    return turns() && set_value(VRSET_FRAMES) <= 0.0f && slow > F.most ? slow : F.most;
}
static bool turbo(void) { return set_value(VRSET_TURBO) != 0.0f; }
double frames_cost_us(void) { return (frames_wanted() ? F.cost_us : 0.0) + (turbo() ? F.tail_us : 0.0); }
void frames_cut(void) { F.cut = true; }

int frames_buffers(ps5xr_session *s)
{
    const int eyes = set_value(VRSET_EYES) != 0.0f, want = (int)set_value(VRSET_FRAMES) > 0 ? (int)set_value(VRSET_FRAMES) : eyes;
    if (want <= 0)
        return turbo() ? OUT_BUFFERS + 2 : OUT_BUFFERS;
    /* one on show, one the headset may still read, the game's last, and what one frame of the game's becomes; with
     * turbo the game is at the next one already. One eye at a time shows none of the game's own: it is kept beside
     * them, and the last of them may still wait when the next are made */
    return 3 + (want == 1 ? (s->mode == PSVR2_MODE_90 ? 3 : 4) : want < 4 ? want : 4) + turbo() + 2 * eyes;
}

bool frames_clock(uint64_t *display_us)
{
    pthread_mutex_lock(&F.mu);
    const uint64_t t = F.tick_us;
    pthread_mutex_unlock(&F.mu);
    if (t)
        *display_us = t;
    return t != 0;
}

void frames_counts(frames_count *out)
{
    pthread_mutex_lock(&F.mu);
    *out = F.n;
    pthread_mutex_unlock(&F.mu);
}

/* -- under F.mu --------------------------------------------------------------------------------------------------- */
static void let_go(int i) /* the queue's entry i */
{
    F.held[F.q[i].buf] &= (uint8_t)~IN_QUEUE;
    memmove(&F.q[i], &F.q[i + 1], sizeof F.q[0] * (size_t)(F.nq - i - 1));
    F.nq--;
}

static void queue(const shot *q) /* newer ones for the same time and after go: they were guesses, or of an older frame */
{
    while (F.nq && F.q[F.nq - 1].due + (uint64_t)(F.refresh_us * 0.5) >= q->due)
        let_go(F.nq - 1);
    F.held[q->buf] |= IN_QUEUE;
    F.q[F.nq++] = *q;
}

/* The pictures at work are done (or wait: they have to be): what they cost, and whether they are any good. */
static bool finish(bool wait)
{
    if (!F.at_work)
        return true;
    ps5xr_session *s = F.s;
    const VkResult r = wait ? s->vk.WaitForFences(s->vk_device, 1, &F.fence, VK_TRUE, 500000000ull)
                            : s->vk.GetFenceStatus(s->vk_device, F.fence);
    if (r != VK_SUCCESS && !wait)
        return false;
    F.at_work = false;
    for (int i = 0; i < F.nwork; i++)
        F.held[F.work[i]] &= (uint8_t)~AT_WORK;
    const turn_found f = made_read(s);
    const bool cut = r != VK_SUCCESS || turn_is_cut(&f);
    if (cut) {
        F.n.cuts++;
        for (int i = F.nq - 1; i >= 0; i--)
            if (F.q[i].made)
                let_go(i);
        if (F.instead.buf >= 0)
            queue(&F.instead);
    }
    F.instead.buf = -1;
    uint64_t t[2];
    if (r == VK_SUCCESS && F.ts &&
        s->vk.GetQueryPoolResults(s->vk_device, F.ts, 0, 2, sizeof t, t, sizeof t[0], VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
        const double us = (double)((t[1] - t[0]) & s->ts_mask) * s->ts_ns / 1e3;
        F.cost_us = F.cost_us ? F.cost_us * 0.9 + us * 0.1 : us;
        F.n.gpu_ms = (float)(us / 1e3);
    }
    return true;
}

/* The game's pictures the GPU has finished since the last look, and how long that took from xrEndFrame on. */
static void look(void)
{
    const uint64_t now = psvr2_now_us();
    for (int i = 0; i < F.nq; i++)
        if (F.q[i].sent_us && F.s->vk.GetFenceStatus(F.s->vk_device, F.s->fence[F.q[i].buf]) != VK_NOT_READY) {
            const double took = (double)(now - F.q[i].sent_us);
            if (now - F.looked_us < 1000) /* seen as it happened */
                F.tail_us = F.tail_us ? F.tail_us * 0.9 + took * 0.1 : took;
            else if (!F.tail_us || took < F.tail_us) /* later than it was */
                F.tail_us = took;
            F.q[i].sent_us = 0;
        }
    F.looked_us = now;
}

/* The picture for a refresh: 1 = it is in out; 0 = none, the last one again; -1 = one may still come. */
static int pick(uint64_t display_us, bool last_call, shot *out)
{
    const uint64_t to = display_us + (uint64_t)(F.refresh_us * 0.5);
    int at = -1;
    look();
    while (at + 1 < F.nq && F.q[at + 1].due <= to)
        at++;
    if (at < 0)
        return F.nq || last_call ? 0 : -1;
    if ((F.q[at].made ? !finish(false) : F.q[at].sent_us != 0) && !last_call)
        return -1;
    /* One that came too late for its own refresh: this one's may still come. Taking the old one at once would leave
     * that for the refresh after, and so every one of them from then on. */
    if (!last_call && at == F.nq - 1 && F.q[at].due + (uint64_t)(F.refresh_us * 0.5) < display_us)
        return -1;
    if (!F.q[at].made && F.q[at].sent_us) { /* not there in time: the GPU takes at least this long now (or has a hitch) */
        const double took = (double)(psvr2_now_us() - F.q[at].sent_us);
        if (took > F.tail_us && took < 2 * F.refresh_us)
            F.tail_us = took;
    }
    /* a cut may have taken some of them away, and what is still at work is too late */
    for (at = F.nq - 1; at >= 0; at--)
        if (F.q[at].due <= to && !(F.q[at].made && F.at_work) && !F.q[at].sent_us) {
            *out = F.q[at];
            for (; at >= 0; at--)
                let_go(at);
            return 1;
        }
    F.n.late++;
    return 0;
}

static int spare(bool hard) /* a free buffer, the one longest out of sight */
{
    const uint64_t now = psvr2_now_us();
    int best = -1;
    for (int i = 0; i < F.bufs; i++)
        if (!F.held[i] && (hard || F.free_at[i] <= now) && (best < 0 || F.free_at[i] < F.free_at[best]))
            best = i;
    return best;
}

/* -- the headset's thread ------------------------------------------------------------------------------------------ */
static void *refreshes(void *arg)
{
    (void)arg;
#ifdef __FreeBSD__
    scePthreadSetprio(pthread_self(), 320); /* before the game's own threads: it has next to nothing to do, on time */
#endif
    for (uint64_t id = 1; !F.quit; id++) {
        uint64_t display = 0;
        if (psvr2_begin_frame(id, &display) != 0) {
            sceKernelUsleep(2000);
            continue;
        }
        pthread_mutex_lock(&F.mu);
        F.ticks++;
        F.tick_us = display;
        const uint64_t last = display - F.latency - SPARE_US;
        shot it;
        int got;
        while ((got = pick(display, F.quit || psvr2_now_us() >= last, &it)) < 0) {
            pthread_mutex_unlock(&F.mu);
            sceKernelUsleep(STEP_US);
            pthread_mutex_lock(&F.mu);
        }
        if (got) {
            if (F.showing >= 0) {
                F.held[F.showing] &= (uint8_t)~SHOWN;
                F.free_at[F.showing] = display;
            }
            F.showing = it.buf;
            F.held[it.buf] |= SHOWN;
            F.made_untold += it.made && !it.stands;
            *(it.made && !it.stands ? &F.n.made : &F.n.real) += 1;
        } else {
            F.n.again++;
        }
        pthread_mutex_unlock(&F.mu);
        if (got)
            psvr2_submit(it.buf, id, display, &it.pose, it.tan[0], it.tan[1]);
        else
            psvr2_repeat_frame(id);
    }
    return NULL;
}

/* -- the game's side ------------------------------------------------------------------------------------------------ */
/* From a frame's start to its refresh, at least: the game's own time, what comes after xrEndFrame, the way to the
 * headset, and the refresh takes its picture SPARE_US before. */
double frames_need_us(const ps5xr_session *s, uint64_t latency)
{
    return s->busy_est_us + (turbo() ? F.tail_us : 0.0) + (turns() ? F.cost_us : 0.0) + (double)latency + SPARE_US + 2 * STEP_US;
}

uint64_t frames_wait(ps5xr_session *s, double refresh_us, uint64_t latency)
{
    pthread_mutex_lock(&F.mu);
    F.refresh_us = refresh_us;
    F.latency = latency;
    const int n = s->lock_n;
    if (n < 2) { /* not held to a beat (sess_cadence did the waiting otherwise): one frame a refresh at most */
        const uint64_t in = psvr2_now_us();
        while (F.ticks == F.ticks_seen && psvr2_now_us() - in < (uint64_t)(3 * refresh_us)) {
            pthread_mutex_unlock(&F.mu);
            sceKernelUsleep(STEP_US);
            pthread_mutex_lock(&F.mu);
        }
    }
    F.ticks_seen = F.ticks;
    uint64_t t;
    if (n > 1 && s->lock_display_us) {
        t = s->lock_display_us;
        if (frames_wanted() && set_value(VRSET_MADEWAY) == 0.0f)
            t += (uint64_t)((n - 1) * refresh_us + 0.5); /* its made pictures go first */
    } else {
        const double ready = (double)psvr2_now_us() + frames_need_us(s, latency);
        const double late = F.tick_us ? ceil((ready - (double)F.tick_us) / refresh_us) : 1;
        t = (F.tick_us ? F.tick_us : psvr2_now_us()) + (uint64_t)((late > 0 ? late : 0) * refresh_us);
    }
    if (t < F.last_told + (uint64_t)(refresh_us * 0.75))
        t = F.last_told + (uint64_t)refresh_us;
    F.last_told = t;
    pthread_mutex_unlock(&F.mu);
    return t;
}

int frames_take(void)
{
    const uint64_t in = psvr2_now_us();
    pthread_mutex_lock(&F.mu);
    int b;
    for (;;) {
        finish(false);
        if ((b = spare(false)) >= 0)
            break;
        if (psvr2_now_us() - in > (uint64_t)(2 * F.refresh_us)) { /* can't happen while the headset keeps its beat */
            while (F.nq && (b = spare(true)) < 0)
                let_go(0);
            if (b < 0 && (b = spare(true)) < 0) {
                finish(true);
                if (F.older.buf >= 0)
                    F.held[F.older.buf] &= (uint8_t)~OLDER, F.older.buf = -1;
                if (F.oldest.buf >= 0)
                    F.held[F.oldest.buf] &= (uint8_t)~OLDER, F.oldest.buf = -1;
                b = spare(true);
            }
            if (b < 0)
                b = (F.showing + 1) % F.bufs;
            break;
        }
        pthread_mutex_unlock(&F.mu);
        sceKernelUsleep(STEP_US);
        pthread_mutex_lock(&F.mu);
    }
    F.held[b] |= AT_WORK;
    F.taken = b;
    pthread_mutex_unlock(&F.mu);
    return b;
}

void frames_drop(void)
{
    pthread_mutex_lock(&F.mu);
    if (F.taken >= 0)
        F.held[F.taken] &= (uint8_t)~AT_WORK;
    F.taken = -1;
    pthread_mutex_unlock(&F.mu);
}

/* Where each pixel of the newer view lies in the older one, the head's turn (and another field of view) alone. Back:
 * the farthest any of them moved, in pixels. */
static float turn_grids(const ps5xr_session *s, float out[2][TURN_GRID][TURN_GRID][2], const float was[2][4],
                        const float now[2][4], const float tan_was[2][4], const float tan_now[2][4])
{
    float most = 0;
    for (int e = 0; e < 2; e++) {
        float q[4], at[2][TURN_GRID];
        turn_between(was[e], now[e], q);
        const bool warped = s->warp[e][0].strength > 0.0f;
        for (int axis = 0; axis < 2; axis++)
            for (int i = 0; i < TURN_GRID; i++) {
                const float w = (float)i / (TURN_GRID - 1);
                const float u = s->warp[e][axis].strength > 0.0f ? (float)warp_u_of_w(&s->warp[e][axis], w) : w;
                const float lo = tan_now[e][axis * 2], hi = tan_now[e][axis * 2 + 1];
                at[axis][i] = u * (lo + hi) - lo; /* right, down */
            }
        const float *const lut[2] = {warped ? F.w_of_u[e][0] : NULL, warped ? F.w_of_u[e][1] : NULL};
        const float far = turn_grid(&out[e][0][0][0], TURN_GRID, at, q, tan_was[e], lut, (float)s->eye_w, (float)s->eye_h);
        most = far > most ? far : most;
    }
    return most;
}

/* The passes on the game's queue, on its thread: nobody else may use it. */
static bool record(ps5xr_session *s, const made_job *j)
{
    const vkfns *v = &s->vk;
    const VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, NULL, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, NULL};
    v->ResetCommandBuffer(F.cb, 0);
    if (v->BeginCommandBuffer(F.cb, &bi) != VK_SUCCESS)
        return false;
    if (F.ts) {
        v->CmdResetQueryPool(F.cb, F.ts, 0, 2);
        v->CmdWriteTimestamp(F.cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, F.ts, 0);
    }
    VkMemoryBarrier b = {VK_STRUCTURE_TYPE_MEMORY_BARRIER, NULL, VK_ACCESS_MEMORY_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT,
                         VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT};
    v->CmdPipelineBarrier(F.cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &b, 0, NULL, 0, NULL);
    made_record(s, F.cb, j);
    b.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_HOST_READ_BIT | VK_ACCESS_MEMORY_READ_BIT;
    v->CmdPipelineBarrier(F.cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT | VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                          0, 1, &b, 0, NULL, 0, NULL);
    if (F.ts)
        v->CmdWriteTimestamp(F.cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, F.ts, 1);
    if (v->EndCommandBuffer(F.cb) != VK_SUCCESS)
        return false;
    v->ResetFences(s->vk_device, 1, &F.fence);
    VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1;
    si.pCommandBuffers = &F.cb;
    return v->QueueSubmit(s->queue, 1, &si, F.fence) == VK_SUCCESS;
}

static void say(uint64_t now)
{
    if (!F.said_us || now - F.said_us < 60000000u) {
        F.said_us = F.said_us ? F.said_us : now;
        return;
    }
    const double t = (double)(now - F.said_us) / 1e6;
    XRLOG("made pictures: a second %.1f of the game's, %.1f made, %.1f shown again; %llu cuts, %llu late, %.1f ms GPU",
          (double)(F.n.real - F.said.real) / t, (double)(F.n.made - F.said.made) / t, (double)(F.n.again - F.said.again) / t,
          (unsigned long long)(F.n.cuts - F.said.cuts), (unsigned long long)(F.n.late - F.said.late), (double)F.n.gpu_ms);
    F.said_us = now;
    F.said = F.n;
}

static int between(const past *a, uint64_t due) /* refreshes; 0: no picture there, or it isn't the older one */
{
    return a->buf >= 0 && due > a->due ? (int)lround((double)(due - a->due) / F.refresh_us) : 0;
}

void frames_put(ps5xr_session *s, int buf, uint64_t display_us, const psvr2_pose *dev, const float eyes[2][4], const float tan[2][4])
{
    shot real = {.buf = buf, .due = display_us, .pose = *dev, .sent_us = s->in_flight == buf ? psvr2_now_us() : 0};
    memcpy(real.tan, tan, sizeof real.tan);
    float eye[2][4];
    for (int e = 0; e < 2; e++)
        memcpy(eye[e], s->out_eye[e].q, sizeof eye[e]);
    if (frames_wanted() && !made_ready(s))
        F.cant = true;
    const bool want = frames_wanted(), ahead = set_value(VRSET_MADEWAY) != 0.0f, all = set_value(VRSET_FRAMES) > 0.0f;
    const int by = want ? s->turns_now : ET_BOTH; /* one eye at a time: ET_PAIR, ET_EACH */

    pthread_mutex_lock(&F.mu);
    finish(true); /* long done: it belongs to the frame before */
    F.taken = -1;
    const double P = F.refresh_us;
    const past from = by == ET_EACH ? F.oldest : F.older;
    const int gap = between(&F.older, display_us), own = between(&from, display_us);
    const int n = ahead && s->lock_n > 1 ? s->lock_n : gap;
    /* with one eye at a time every picture is a made one, also the one for display_us; without made pictures between
     * them one for each eye the game drew */
    const int one = by ? ahead ? 0 : 1 : 1, last = by && !ahead ? n : n - 1;
    const bool few = by && (n > MADE_MAX || (!all && (by == ET_EACH || n != 3))); /* 3 refreshes don't halve */
    const int longest = by ? 2 * MADE_MAX : MADE_MAX + 1; /* refreshes a frame: the game is stuck beyond them */
    shot made[MADE_MAX];
    made_job j = {.older_id = from.id, .newer_id = ++F.next_id, .m = ahead ? 1.0f : 0.5f};
    if (want && !F.cut && own >= 1 && gap >= 1 && gap <= longest && n >= (by ? 1 : 2) && n <= longest)
        for (int i = one; i <= last && j.count < MADE_MAX; i++) {
            const uint64_t due = (ahead ? display_us : F.older.due) + (uint64_t)(i * P + 0.5);
            const int left = ahead ? i : n - i;
            if (few && left && (by == ET_EACH || left != n / 2))
                continue;
            if (!ahead && due + (uint64_t)(P * 0.5) < F.tick_us)
                continue; /* its refresh has gone */
            const int b = spare(false);
            if (b < 0)
                break;
            F.held[b] |= AT_WORK;
            float t[2];
            if (by)
                et_times(&s->turns, (ahead ? 1.0f + (float)i / (float)own : 1.0f - (float)(n - i) / (float)own), t);
            else
                t[0] = t[1] = (ahead ? 1.0f : 0.0f) + (float)i / (float)(ahead ? gap : n);
            shot *m = &made[j.count];
            *m = (shot){.buf = b, .due = due, .pose = *dev, .made = true, .stands = by && i == (ahead ? 0 : n)};
            for (int k = 0; k < 3; k++)
                m->pose.pos[k] = from.pose.pos[k] + (dev->pos[k] - from.pose.pos[k]) * t[by ? s->turns.last : 0];
            memcpy(m->tan, tan, sizeof m->tan);
            memcpy(j.t[j.count], t, sizeof t);
            j.out[j.count++] = s->out_buf[b];
        }
    if (!j.count || (ahead && !by)) /* it is due now */
        queue(&real);
    const past gone = F.oldest;
    F.oldest = want && s->turns.mode == ET_EACH ? F.older : (past){.buf = -1};
    if (gone.buf >= 0)
        F.held[gone.buf] &= (uint8_t)~OLDER;
    if (F.older.buf >= 0 && F.oldest.buf < 0)
        F.held[F.older.buf] &= (uint8_t)~OLDER;
    if (j.count)
        F.held[from.buf] |= AT_WORK;
    F.older = (past){.buf = buf, .due = display_us, .pose = *dev, .id = j.newer_id};
    memcpy(F.older.eye, eye, sizeof F.older.eye);
    memcpy(F.older.tan, tan, sizeof F.older.tan);
    F.held[buf] |= OLDER | AT_WORK;
    F.cut = false;
    const unsigned untold = F.made_untold;
    F.made_untold = 0;
    say(psvr2_now_us());
    pthread_mutex_unlock(&F.mu);

    bool ok = false;
    if (j.count) {
        j.older = s->out_buf[from.buf], j.newer = s->out_buf[buf];
        j.turn = turn_grids(s, F.turn, from.eye, eye, from.tan, tan) > 0.5f ? F.turn : NULL;
        j.seen = by && turn_grids(s, F.seen, eye, eyes, tan, tan) > 0.5f ? F.seen : NULL;
        ok = record(s, &j);
    }
    pthread_mutex_lock(&F.mu);
    F.nwork = 0;
    F.work[F.nwork++] = buf;
    if (j.count)
        F.work[F.nwork++] = from.buf;
    for (int i = 0; i < j.count; i++)
        F.work[F.nwork++] = made[i].buf;
    if (ok) {
        F.at_work = true;
        for (int i = 0; i < j.count; i++)
            queue(&made[i]);
        if (by)
            F.instead = real;
    } else {
        for (int i = 0; i < F.nwork; i++)
            F.held[F.work[i]] &= (uint8_t)~AT_WORK;
    }
    if (j.count && (by ? !ok : !ahead))
        queue(&real);
    pthread_mutex_unlock(&F.mu);
    if (j.count && !ok) {
        XRLOG("made pictures: the GPU took none: off");
        F.cant = true;
        perf_made_off("off");
    }
    if (untold)
        perf_made(untold);
}

/* -- start and end --------------------------------------------------------------------------------------------------- */
void frames_start(ps5xr_session *s)
{
    const vkfns *v = &s->vk;
    frames_stop();
    F.s = s;
    F.bufs = s->out_count;
    const int eyes = set_value(VRSET_EYES) != 0.0f && F.bufs > OUT_BUFFERS + 2;
    F.most = F.bufs - 3 - (turbo() && F.bufs > OUT_BUFFERS + 2) - 2 * eyes;
    F.most = F.most < MADE_MAX + 1 ? F.most : MADE_MAX + 1;
    memset(F.held, 0, sizeof F.held);
    memset(F.free_at, 0, sizeof F.free_at);
    F.nq = 0;
    F.showing = F.taken = F.older.buf = F.oldest.buf = F.instead.buf = -1;
    F.ticks = F.tick_us = F.ticks_seen = F.last_told = 0;
    F.refresh_us = 1001000.0 / (double)psvr2_refresh_hz();
    F.latency = psvr2_refresh_hz() > 100 ? 4160 : 5555;
    F.next_id = 0;
    F.cut = F.at_work = F.quit = false;
    F.cost_us = F.tail_us = 0;
    F.made_untold = 0;
    F.said_us = 0;
    memset(&F.n, 0, sizeof F.n);
    F.said = F.n;
    for (int e = 0; e < 2; e++)
        for (int a = 0; a < 2; a++)
            for (int i = 0; i <= TURN_LUT && s->warp[e][a].strength > 0.0f; i++)
                F.w_of_u[e][a][i] = (float)warp_w_of_u(&s->warp[e][a], (double)i / TURN_LUT);
    const VkCommandBufferAllocateInfo ai = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, NULL, s->cmd_pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
    const VkFenceCreateInfo fi = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, NULL, 0};
    F.cant = v->AllocateCommandBuffers(s->vk_device, &ai, &F.cb) != VK_SUCCESS ||
             v->CreateFence(s->vk_device, &fi, NULL, &F.fence) != VK_SUCCESS || ((set_value(VRSET_FRAMES) > 0.0f || eyes) && !made_ready(s));
    if (!F.cant && s->ts_pool) {
        VkQueryPoolCreateInfo qi = {VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
        qi.queryCount = 2;
        if (v->CreateQueryPool(s->vk_device, &qi, NULL, &F.ts) != VK_SUCCESS)
            F.ts = VK_NULL_HANDLE;
    }
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 512 << 10);
    F.running = true;
    if (pthread_create(&F.th, &at, refreshes, NULL) != 0)
        F.running = false;
    pthread_attr_destroy(&at);
    XRLOG("made pictures %s, turbo %s: %s, %d output buffers, up to %d refreshes a frame of the game's",
          frames_wanted() ? "on" : "off", turbo() ? "on" : "off", F.running ? "the headset's refreshes run on their own" : "no thread",
          F.bufs, frames_most());
    if (F.cant && (set_value(VRSET_FRAMES) > 0.0f || eyes))
        perf_made_off("off"); /* asked for, and the GPU's side of them couldn't be made */
}

void frames_halt(void)
{
    if (!F.running)
        return;
    F.quit = true;
    pthread_join(F.th, NULL);
    F.running = false;
}

void frames_stop(void)
{
    if (!F.running)
        return;
    frames_halt();
    ps5xr_session *s = F.s;
    pthread_mutex_lock(&F.mu);
    finish(true);
    pthread_mutex_unlock(&F.mu);
    if (F.fence)
        s->vk.DestroyFence(s->vk_device, F.fence, NULL);
    if (F.ts)
        s->vk.DestroyQueryPool(s->vk_device, F.ts, NULL);
    F.fence = VK_NULL_HANDLE, F.ts = VK_NULL_HANDLE; /* the command buffer goes with its pool */
    XRLOG("made pictures: %llu of the game's, %llu made, %llu shown again, %llu cuts, %llu late", (unsigned long long)F.n.real,
          (unsigned long long)F.n.made, (unsigned long long)F.n.again, (unsigned long long)F.n.cuts, (unsigned long long)F.n.late);
}
