/* The composed frames' way to the headset, with the made pictures between them (made.c makes them, made_plan.h says when
 * one is due). A part of vr2.c, on its VR thread; a file of its own for tests/ps4/test_made.c, which plays a game and a
 * headset round it.
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline */
#pragma once
#include "made_plan.h"

/* Made pictures (the setting `double`, made.c), as the frames come in. Only the VR thread uses it; n is read elsewhere. */
struct made_wait { /* a picture whose refresh isn't next yet */
  int b;
  u32 at;
  struct vr_frame f;
  struct eye_window win[2];
};
static struct {
  int on;           /* their memory is there: the setting was on when the compositor started */
  volatile u32 n;   /* refreshes a frame of the game's lasts; 0: none made now */
  made_plan plan;
  struct made_wait q[2]; /* in turn */
  int waiting, sending;
  struct made_shot last;    /* the game's frame before */
  struct pose pose;
  int have;
  u32 id, made, unmade, lost, late; /* pictures made; frames without one; sent before their time; taken after it */
  float cost;               /* a made picture's time, ms: the longest lately */
  u32 due[8];               /* by frame number: the refresh it was for */
  u64 checked;
  int held, off;            /* hand-overs in a row that Hmd2 took a refresh later or more; off: it always does */
} g_made;
static u64 g_frame; /* the last one handed to Hmd2 */
/* A finished frame that had to wait for the one before to reach the headset (in_turn) */
static struct {
  u64 ready;       /* when it was done; 0: none waits */
  u64 least;       /* the shortest wait of the frames in a row that waited, us */
  u32 run, want;   /* how many that is; how many it takes to go without */
  u32 again;       /* frames left out for it: each one needs twice as many */
} g_turn;
#define TURN_WANT 270   /* 3 s at 90 Hz */
#define TURN_SPARE 3000 /* us */

/* a composed picture to the headset */
static void put(int b, const struct vr_frame *f, const struct eye_window win[2], u32 at) {
  const struct compose_target *t = &g_copy.t[b - COPY_FIRST];
  u32 tw[2] = {t->w, t->w}, th[2] = {t->h, t->h};
  g_copy.sent[b - COPY_FIRST] = ++g_frame;
  const u32 next = gen1_taken().count + 1;
  g_made.due[g_frame & 7] = (s32)(next - at) > 0 ? next : at;
  submit_frame(g_frame, b, f, win, tw, th, f->layer[0].kind == LAYER_SCREEN);
}

/* The pictures whose refresh is next (all: every one, the next is no longer what they were for), and whether Hmd2 took
 * the last ones when it should have. Called while the VR thread waits, too (vr2_nap). */
static void made_send(int all) {
  if (g_made.sending)
    return; /* Hmd2 is taking one */
  g_made.sending = 1;
  const struct gen1_take t = gen1_taken();
  if (g_made.plan.on && t.frame != g_made.checked && t.frame && g_frame - t.frame < 8) {
    g_made.checked = t.frame;
    const int d = (int)(t.at - g_made.due[t.frame & 7]);
    if (d <= 0 || d > 8) {
      g_made.held = 0;
    } else if (++g_made.held >= 6) { /* three pairs aren't enough then */
      LOG("vr2: made pictures: Hmd2 takes each picture %d refreshes after it got it: off", d);
      g_made.off = 1, g_made.n = 0;
    } else {
      g_made.late++;
      made_late(&g_made.plan, (u32)d);
      for (int i = 0; i < g_made.waiting; i++)
        g_made.q[i].at += (u32)d;
    }
  }
  while (g_made.waiting && (all || ((s32)(t.count + 1 - g_made.q[0].at) >= 0 && (t.frame == g_frame || (s32)(t.count - g_made.q[0].at) >= 1)))) {
    struct made_wait *w = &g_made.q[0];
    if (all && (s32)(t.count + 1 - w->at) < 0)
      g_made.lost++;
    if (g_turn.ready) {
      const u64 waited = now_us() - g_turn.ready;
      g_turn.least = !g_turn.run++ || waited < g_turn.least ? waited : g_turn.least;
      g_turn.ready = 0;
    }
    put(w->b, &w->f, w->win, w->at);
    if (--g_made.waiting)
      g_made.q[0] = g_made.q[1];
    if (!all)
      break; /* one a refresh */
  }
  g_made.sending = 0;
}
static void made_wait(int b, const struct vr_frame *f, const struct eye_window win[2], u32 at) {
  if (g_made.waiting == 2)
    made_send(1);
  struct made_wait *w = &g_made.q[g_made.waiting++];
  w->b = b, w->at = at, w->f = *f;
  memcpy(w->win, win, sizeof w->win);
  made_send(0);
}

/* the VR thread's sleep wherever it waits for the GPU: a picture may be due meanwhile */
void vr2_nap(u32 us) {
  sceKernelUsleep(us);
  if (g_made.waiting)
    made_send(0);
}

/* A pair to draw into: not `but`, not the frame before (the next made picture needs it), not one that waits, and one
 * Hmd2 is past; -1: none now. */
static int free_pair(int but) {
  const u64 taken = gen1_taken().frame;
  int best = -1;
  for (int i = 0; i < (int)g_copy.n; i++) {
    int no = i == but || (g_copy.n > 2 && g_made.have && g_made.last.t == &g_copy.t[i]);
    for (int k = 0; k < g_made.waiting; k++)
      no |= g_made.q[k].b == COPY_FIRST + i;
    if (!no && (!g_copy.sent[i] || g_copy.sent[i] < taken) && (best < 0 || g_copy.sent[i] < g_copy.sent[best]))
      best = i;
  }
  return best;
}
/* ... waiting up to so many refreshes for one */
static int wait_pair(int but, u32 refreshes) {
  const u64 until = now_us() + (u64)refreshes * 1000000u / (g_vr.refresh_hz ? g_vr.refresh_hz : 120);
  int p;
  while ((p = free_pair(but)) < 0 && now_us() < until)
    vr2_nap(200);
  return p;
}
/* the pair for the game's next frame: the headset may have stopped, so in the end the oldest */
static int next_pair(void) {
  int p = wait_pair(-1, 2);
  for (int i = 0; p < 0 && i < 2; i++) {
    made_send(1), g_made.have = 0;
    for (int k = 0; k < (int)g_copy.n; k++)
      if (p < 0 || g_copy.sent[k] < g_copy.sent[p])
        p = k;
  }
  return p;
}

/* A frame as it comes, in its turn. Hmd2 shows the newest picture it has at each refresh: one handed over before the
 * last one was taken replaces it, and a refresh without a new one shows the old one again. A game as fast as the headset
 * whose frames are done near the moment Hmd2 takes one had both, over and over (Blood & Truth, report 644: up to 165 of
 * 900 refreshes). So a frame waits until the one before is taken: from then on each is ready nearly a whole refresh
 * early, and a slow one is still in time. That shows it a refresh later, which is only worth it near that moment: when
 * every frame in a row had time to spare, one is left out and they go as they come again. */
static void in_turn(int b, const struct vr_frame *f, const struct eye_window win[2]) {
  const struct gen1_take t = gen1_taken();
  made_send(0); /* one whose turn it is now */
  if (g_made.waiting)
    made_send(1); /* two frames ahead of the headset: it stopped */
  if (g_copy.n < 3 || !g_frame || t.frame == g_frame || !t.count) { /* two pairs: free_pair has waited for that already */
    g_turn.run = 0;
    put(b, f, win, 0);
    return;
  }
  if (!g_turn.want)
    g_turn.want = TURN_WANT;
  if (g_turn.run >= g_turn.want && g_turn.least >= TURN_SPARE) {
    g_turn.run = 0, g_turn.again++;
    g_turn.want = g_turn.want < TURN_WANT * 32 ? g_turn.want * 2 : g_turn.want;
    put(b, f, win, 0);
    return;
  }
  if (g_turn.run >= g_turn.want)
    g_turn.run = 0; /* not enough to spare: looked at again */
  g_turn.ready = now_us();
  made_wait(b, f, win, t.count + 2);
}

/* The frame in pair b, composed: to the headset, with the made picture before it or after it. */
static void made_frame(int b, const struct vr_frame *f, const struct eye_window win[2]) {
  struct made_shot now = {.t = &g_copy.t[b - COPY_FIRST], .id = ++g_made.id ? g_made.id : ++g_made.id};
  memcpy(now.rot, f->render_pose.rot, 16);
  memcpy(now.win, win, sizeof now.win);
  const u32 n = g_made.n;
  const int ahead = setting(VRSET_MADEWAY) != 0, flat = f->layer[0].kind == LAYER_SCREEN;
  if (!n || flat) {
    if (g_made.plan.on) /* what was still to come with the made pictures */
      made_send(1);
    g_made.plan.on = 0;
    in_turn(b, f, win);
  } else {
    const float period = 1000.0f / (float)(g_vr.refresh_hz ? g_vr.refresh_hz : 120);
    const struct gen1_take t = gen1_taken();
    int skip;
    u32 at = made_slot(&g_made.plan, n, t.count, (float)(now_us() - t.us) / 1000.0f / period + (ahead ? 0 : g_made.cost / period) + 0.15f, &skip);
    float d = 0; /* a turn in steps, or the player put somewhere else: more than 15 degrees from one frame to the next */
    for (int i = 0; i < 4; i++)
      d += g_made.last.rot[i] * now.rot[i];
    const int make = g_made.have && !skip && (d > 0.9914f || d < -0.9914f);
    if (ahead)
      made_wait(b, f, win, at);
    const int to = make ? wait_pair(b - COPY_FIRST, ahead ? n + 1 : 2) : -1;
    const u64 t0 = now_us();
    const float when = ahead ? 1.5f : 0.5f;
    int there = 0;
    if (to >= 0) {
      there = made_make(&g_made.last, &now, &g_copy.t[to], when, ahead ? 1.0f : 0.5f) == 1;
      const float ms = (float)(now_us() - t0) / 1000.0f;
      g_made.cost = ms > g_made.cost ? ms : g_made.cost + (ms - g_made.cost) * 0.02f;
    }
    if (!ahead) { /* it took until after its refresh: everything moves on */
      const s32 over = (s32)(gen1_taken().count + 1 - at);
      if (over > 0)
        at += (u32)over, made_late(&g_made.plan, (u32)over), g_made.late++;
    }
    if (there) {
      struct vr_frame m = *f;
      for (int i = 0; i < 3; i++)
        m.render_pose.pos[i] = g_made.pose.pos[i] + (f->render_pose.pos[i] - g_made.pose.pos[i]) * when;
      g_made.made++;
      perf_made(1);
      made_wait(COPY_FIRST + to, &m, win, ahead ? at + n - n / 2 : at);
    } else {
      g_made.unmade++;
    }
    if (!ahead)
      made_wait(b, f, win, there ? at + n / 2 : at);
  }
  g_made.last = now, g_made.pose = f->render_pose;
  g_made.have = g_made.on && !flat;
}

/* what moves in the game is shown this much later, us */
u32 vr2_made_delay(void) {
  const u32 n = g_made.n, hz = g_vr.refresh_hz;
  return n && hz && setting(VRSET_MADEWAY) == 0 ? n / 2 * 1000000u / hz : 0;
}
