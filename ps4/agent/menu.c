/* The settings menu in the headset (core/vrmenu.h, the same one PS5XR shows: pc/ps5xr/runtime/src/xr_menu.c): the
 * player's controllers on their way to the game, the menu's step once a frame, and its panel for the compositor.
 *
 *  - The DualSense is seen in system.c's pad hooks, the Sense pair in sense.c's sense_read: all the game has of them
 *    (Moves, the Aim, the DualShock 4's stand-in presses) comes through those two, so while the menu is open nothing
 *    reaches the game, and the poses go on.
 *  - The panel stands in the room (VrTracker2's space, so centring the view doesn't move it) and is drawn into the eye
 *    pictures by the compositor (gpu/compose.c), over the game and its colour controls. In a 2D VR title it is in the
 *    middle of the screen.
 *  - A change goes into g_vrset at once, where the agent reads every setting; nothing is written. Kept ones go to
 *    g_vrset_ask, which the payload sees and writes to the game's vr.ini (payload/main.c vr_settings_tick).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "vr2.h"
#include "vrmenu.h"
#include "perf.h"

__attribute__((used)) vrset_live g_vrset_ask; /* to the payload: what the player kept; serial counts them */

static struct {
  vrmenu m;
  int started;
  volatile u32 sense_now, sense_seen, pad_now, pad_seen; /* VRM_*: held now, and held since the last step */
  volatile u32 sense_b[2];                               /* each Sense controller's own buttons and stick */
  volatile float stick[2][2];
  u32 hidden[2], pad_hidden; /* vrm_pass's memory per controller */
  volatile u64 sense_us, pad_us;
  vrm_place at;
  float head[3], turn[4]; /* this frame's head in VrTracker2's space */
  u8 *px;      /* VRM_W x VRM_H, for the menu or the performance view (perf.c), whichever is there */
  int drawn;   /* what is in it: 0 nothing, 1 the menu, 2 the view, with `rows` rows */
  int view, rows;
  u32 tsharp[8];
  u32 map_serial;
  int broken; /* no memory, or no compositor: never opened again */
} g_menu;

static void give(volatile u32 *now, volatile u32 *seen, u32 held) {
  __atomic_store_n(now, held, __ATOMIC_RELEASE);
  __atomic_fetch_or(seen, held, __ATOMIC_ACQ_REL);
}
/* held now, or pressed and let go between two frames */
static u32 take(volatile u32 *now, volatile u32 *seen) {
  return __atomic_exchange_n(seen, 0, __ATOMIC_ACQ_REL) | __atomic_load_n(now, __ATOMIC_ACQUIRE);
}

int menu_open(void) { return g_menu.started && vrm_has_input(&g_menu.m, now_us()); }
int menu_showing(void) { return (g_menu.m.open || g_menu.view) && g_menu.px; }

/* One sample of the player's controller (0x78 bytes, ScePadData) before anything else looks at it. */
void menu_pad(u8 *d) {
  u32 b = *(u32 *)d;
  if (!g_menu.started || (b & 0x80000000u)) /* the console's own screen has the pad */
    return;
  u64 now = now_us();
  give(&g_menu.pad_now, &g_menu.pad_seen, vrm_from_pad(b, ((float)d[4] - 128.0f) / 127.0f, (128.0f - (float)d[5]) / 127.0f));
  __atomic_store_n(&g_menu.pad_us, now, __ATOMIC_RELEASE);
  int open = vrm_has_input(&g_menu.m, now);
  *(u32 *)d = vrm_pass(&g_menu.m, &g_menu.pad_hidden, b, vrm_pad_takes(b), now);
  if (open) {
    d[4] = d[5] = d[6] = d[7] = 128; /* both sticks */
    d[8] = d[9] = 0;                 /* both triggers */
    d[0x34] = 0;                     /* no finger on the touchpad */
  }
}

/* One read of a Sense controller, before the game's side of the agent gets it. */
void menu_sense(int side, struct sense_state *s) {
  if (!g_menu.started || s->intercepted)
    return;
  u64 now = now_us();
  u32 b = s->connected ? s->buttons : 0;
  g_menu.sense_b[side] = b;
  g_menu.stick[side][0] = s->connected ? s->stick[0] : 0, g_menu.stick[side][1] = s->connected ? s->stick[1] : 0;
  u32 l = g_menu.sense_b[0], r = g_menu.sense_b[1];
  float ls[2] = {g_menu.stick[0][0], g_menu.stick[0][1]}, rs[2] = {g_menu.stick[1][0], g_menu.stick[1][1]};
  give(&g_menu.sense_now, &g_menu.sense_seen, vrm_from_sense(l, r, ls, rs));
  __atomic_store_n(&g_menu.sense_us, now, __ATOMIC_RELEASE);
  int open = vrm_has_input(&g_menu.m, now);
  s->buttons = vrm_pass(&g_menu.m, &g_menu.hidden[side], b, vrm_sense_takes(l, r), now);
  if (open) {
    s->touch = s->trigger = s->l2 = s->r2 = 0;
    s->stick[0] = s->stick[1] = 0;
  }
}

static int panel_memory(void) {
  if (!g_menu.px) {
    g_menu.px = vr2_dalloc(VRM_W * VRM_H * 4, 0x10000);
    if (g_menu.px)
      compose_rgba_tsharp(g_menu.tsharp, (u64)g_menu.px, VRM_W, VRM_H, VRM_W);
  }
  return g_menu.px != 0;
}

/* The performance view, while the menu is closed. */
static void view_frame(void) {
  g_menu.view = 0;
  if (!perf_level())
    return;
  if (!panel_memory()) {
    LOG("performance view: no memory for its picture");
    perf_give_up();
    return;
  }
  if (g_menu.drawn != 2 || perf_new()) {
    g_menu.rows = perf_draw(g_menu.px, VRM_W);
    g_menu.drawn = 2;
  }
  g_menu.view = 1;
}

/* The compositor can't show it (no memory for its pictures, or the GPU never finished one): the player gets the
 * controllers and the old settings back, and the menu stays away. */
void menu_give_up(const char *why) {
  if (g_menu.broken)
    return;
  g_menu.broken = 1, g_menu.view = 0;
  perf_give_up();
  LOG("menu: can't be shown (%s)", why);
  if (g_menu.m.open) {
    for (int i = 0; i < VRSET_N; i++)
      g_vrset.v[i] = g_menu.m.was[i];
    vrm_close(&g_menu.m);
  }
  __atomic_store_n(&g_menu.m.step_us, 0, __ATOMIC_RELEASE);
}

/* Once a frame on the VR thread, before the frame's pictures are made. */
void menu_frame(const struct vr_frame *f) {
  if (g_menu.broken || g_vrset.n != VRSET_N)
    return;
  if (!g_menu.started) {
    vrmenu_init(&g_menu.m, VRSET_PS4);
    g_menu.started = 1;
  }
  g_menu.m.engine = graphics_engine(); /* its page is there for an engine the payload knows */
  u64 now = now_us();
  if (now - g_menu.sense_us > 100000) /* a game that reads no Sense controller at the moment: looked at for the menu */
    for (int side = 0; side < 2; side++) {
      struct sense_state s;
      sense_read(side, 0, &s);
      if (!s.connected)
        menu_sense(buttons_side(side), &s);
    }
  if (now - g_menu.pad_us > 500000)
    give(&g_menu.pad_now, &g_menu.pad_seen, 0);
  vr_game_to_tracker(&f->render_pose, g_menu.head, g_menu.turn);
  u32 sense = take(&g_menu.sense_now, &g_menu.sense_seen), pad = take(&g_menu.pad_now, &g_menu.pad_seen), serial;
  u32 held = sense | pad;
  vrm_buttons(&g_menu.m, buttons_map(&serial), sense ? BTN_SENSE : pad ? BTN_PAD : g_menu.m.kind);
  if (serial != g_menu.map_serial) /* another map in the same place */
    g_menu.map_serial = serial, g_menu.m.dirty = 1;
  if (held & VRM_TOGGLE)
    held = VRM_TOGGLE; /* the shortcut's own shoulder buttons aren't a page */
  float v[VRSET_N];
  for (int i = 0; i < VRSET_N; i++)
    v[i] = setting(i);
  u32 ev = vrmenu_step(&g_menu.m, held, v, now);
  if (memcmp(g_menu.m.strip, perf_strip(), sizeof g_menu.m.strip)) { /* a setting's price, as it is changed */
    memcpy(g_menu.m.strip, perf_strip(), sizeof g_menu.m.strip);
    g_menu.m.dirty = 1;
  }
  if (ev & VRM_EV_OPEN) {
    if (!panel_memory()) {
      menu_give_up("no memory for its picture");
      return;
    }
    vrm_put(&g_menu.at, g_menu.head, g_menu.turn, 1);
    LOG("menu: open");
  }
  if (ev & VRM_EV_SET)
    for (int i = 0; i < VRSET_N; i++)
      g_vrset.v[i] = g_menu.m.v[i];
  if (ev & VRM_EV_KEEP) {
    for (int i = 0; i < VRSET_N; i++)
      g_vrset_ask.v[i] = g_menu.m.v[i];
    g_vrset_ask.n = VRSET_N;
    __atomic_store_n(&g_vrset_ask.serial, g_vrset_ask.serial + 1, __ATOMIC_RELEASE);
  }
  if (ev & VRM_EV_CLOSE)
    LOG("menu: closed%s", ev & VRM_EV_KEEP ? ", settings kept" : ev & VRM_EV_SET ? ", settings as before" : "");
  if (ev & VRM_EV_TEST)
    feel_test();
  if (ev & VRM_EV_RECENTRE)
    vr_request_recenter("the menu");
  if (!g_menu.m.open) {
    view_frame();
    return;
  }
  g_menu.view = 0;
  vrm_put(&g_menu.at, g_menu.head, g_menu.turn, (ev & VRM_EV_RECENTRE) != 0);
  if (g_menu.m.dirty || g_menu.drawn != 1) {
    g_menu.m.dirty = 0, g_menu.drawn = 1;
    vrmenu_draw(&g_menu.m, g_menu.px, VRM_W); /* the GPU is between two frames: compose.c waits for each */
  }
}

/* The panel in one eye's picture, for the compositor's constants: 1 when there is one. */
int menu_panel(const struct vr_frame *f, int eye, u32 tsharp[8], u32 sampler[4], float row[3][4]) {
  if (!menu_showing())
    return 0;
  static const u32 k_bilinear[4] = {0x92, 0x00fff000, 0x05500000, 0}; /* clamped to the edge */
  memcpy(tsharp, g_menu.tsharp, 32);
  memcpy(sampler, k_bilinear, 16);
  if (g_menu.view)
    compose_rgba_tsharp(tsharp, (u64)g_menu.px, PRF_W, (u32)g_menu.rows, VRM_W);
  if (f->layer[0].kind == LAYER_SCREEN) {
    /* u, v of the flat screen, which shows the game's whole picture: a square in its middle */
    float w = (float)tsharp_width(f->layer[0].tsharp[0]), h = (float)tsharp_height(f->layer[0].tsharp[0]);
    float down = 1.0f / 0.92f, across = down * w / (h > 1 ? h : 1);
    memset(row, 0, 48);
    if (g_menu.view) { /* the performance view: three eighths of the screen wide, at its lower edge */
      float wide = 0.375f, high = wide * (float)g_menu.rows / PRF_W * w / (h > 1 ? h : 1);
      row[0][0] = 1 / wide, row[0][2] = 0.5f - 0.5f / wide;
      row[1][1] = 1 / high, row[1][2] = -(0.96f - high) / high;
      row[2][2] = 1;
      return 1;
    }
    row[0][0] = across, row[0][2] = 0.5f - 0.5f * across;
    row[1][1] = down, row[1][2] = 0.5f - 0.5f * down;
    row[2][2] = 1;
    return 1;
  }
  float at[3], out[3] = {(eye ? 0.5f : -0.5f) * g_vr.ipd, 0, 0};
  if (g_menu.view) {
    prf_rows(out[0], g_menu.rows, row);
    return 1;
  }
  vrm_turn(g_menu.turn, out, at);
  for (int i = 0; i < 3; i++)
    at[i] += g_menu.head[i];
  vrm_rows(&g_menu.at, at, g_menu.turn, row);
  return 1;
}
