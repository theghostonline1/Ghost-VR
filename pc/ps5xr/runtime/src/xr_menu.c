/* The settings menu in the headset (xr_menu.h, core/vrmenu.h): the player's controllers on their way to the game, the
 * menu's step once a frame and its place in the room. The picture goes to the headset as one more quad layer over the
 * game's (xr_vulkan.c menu_layer).
 *
 * The controllers come two ways. The Sense pair (or a remote headset's) is read by PS5XR itself; the DualSense belongs
 * to prospero-win's title in a hosted game, which hands each sample through ps5xr_host_pad before the game gets it. A
 * title without that call still opens the menu: PS5XR peeks at the pad (psvr2_pad), but the game sees the presses too.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "xr_menu.h"

#include <pthread.h>
#include <string.h>

#include "winview.h"

#include "xr_buttons.h"
#include "xr_comfort.h"
#include "xr_feel.h"
#include "xr_internal.h"
#include "xr_perf.h"
#include "xr_set.h"

#define HOST_PAD_FRESH_US 500000u
#define CONTROLLERS_FRESH_US 100000u

static struct {
    vrmenu m;
    bool started;
    /* the controllers, written where they are read, taken by the next frame's step */
    uint32_t sense_now, sense_seen, pad_now, pad_seen; /* VRM_*: held now, and held since the last step */
    uint32_t hidden[2], pad_hidden, pad_prev;          /* vrm_pass's memory per controller */
    uint64_t sense_us, host_us;
    vrm_place at;                                      /* the panel */
} U;

/* The game's window on the panel (core/winview.h): wineopenxr.dll offers it and hands its picture (gvrWindow), the
 * menu's line opens it, the hand that last pulled its trigger points at it (the right one first). */
#define WINDOW_FRESH_US 1000000u /* no gvrWindow for this long: the DLL has nothing to show any more */
static struct {
    pthread_mutex_t lock; /* the picture */
    uint8_t px[WV_MAX_W * WV_MAX_H * 4];
    int w, h;
    uint32_t offer, want, shown, hand;     /* WV_*; chosen in the menu; on the panel; the pointing hand */
    int32_t trigger[2], stick[2], circle;  /* as read, before the game's are taken (thousandths) */
    uint32_t ray_ok[2];
    float ray[2][6];                       /* the hands' aim rays this frame (menu_aims) */
    float pu, pv, u, v;                    /* the pointer on the panel and on the window; -1: off */
    uint64_t offer_us, step_us;
    wv_hand mouse;
} W = {.lock = PTHREAD_MUTEX_INITIALIZER, .pu = -1, .pv = -1, .u = -1, .v = -1};

bool menu_window_shown(void) { return __atomic_load_n(&W.shown, __ATOMIC_ACQUIRE) != 0; }
static bool window_live(uint64_t now_us)
{
    const uint64_t at = __atomic_load_n(&W.step_us, __ATOMIC_ACQUIRE);
    return menu_window_shown() && at && (now_us < at || now_us - at < VRM_LIVE_US);
}

static void window_close(const char *why)
{
    if (__atomic_exchange_n(&W.shown, 0, __ATOMIC_ACQ_REL))
        XRLOG("window: closed (%s)", why);
    W.want = 0, W.mouse.button = 0, W.mouse.back = 0, W.pu = W.pv = W.u = W.v = -1;
}

int32_t menu_window_io(void *arg)
{
    wv_io *io = arg;
    if (!io || io->size < sizeof *io)
        return -1;
    const uint32_t offer = io->offer <= WV_REFRAMEWORK ? io->offer : WV_WINDOW;
    if (__atomic_exchange_n(&W.offer, offer, __ATOMIC_ACQ_REL) != offer)
        XRLOG("window: %s", offer == WV_REFRAMEWORK ? "REFramework's menu can be shown (the menu's page More)"
                            : offer ? "the game's window can be shown (the menu's page More)" : "nothing to show");
    __atomic_store_n(&W.offer_us, psvr2_now_us(), __ATOMIC_RELEASE);
    if (io->px && io->w > 0 && io->h > 0 && io->w <= WV_MAX_W && io->h <= WV_MAX_H && io->pitch >= io->w * 4) {
        pthread_mutex_lock(&W.lock);
        for (int y = 0; y < io->h; y++)
            memcpy(W.px + (size_t)y * (size_t)io->w * 4, io->px + (size_t)y * (size_t)io->pitch, (size_t)io->w * 4);
        W.w = io->w, W.h = io->h;
        pthread_mutex_unlock(&W.lock);
    }
    io->shown = menu_window_shown();
    io->button = io->shown && W.mouse.button;
    io->u = io->shown ? W.u : -1, io->v = io->shown ? W.v : -1;
    io->wheel = __atomic_exchange_n(&W.mouse.wheel, 0, __ATOMIC_ACQ_REL);
    return 0;
}

void menu_aims(const float ray[2][6], const bool ok[2])
{
    for (int side = 0; side < 2; side++) {
        W.ray_ok[side] = ok[side];
        if (ok[side])
            memcpy(W.ray[side], ray[side], sizeof W.ray[side]);
    }
}

void window_draw(uint8_t *rgba, int pitch)
{
    pthread_mutex_lock(&W.lock);
    wv_draw(rgba, pitch, W.w ? W.px : NULL, W.w, W.h, W.w * 4, (int)__atomic_load_n(&W.offer, __ATOMIC_ACQUIRE), W.pu, W.pv);
    pthread_mutex_unlock(&W.lock);
}

/* Once a frame while it is shown: the pointer, the buttons, closing. */
static void window_step(uint64_t now_us, uint32_t held)
{
    for (int side = 0; side < 2; side++)
        if (side != (int)W.hand && __atomic_load_n(&W.trigger[side], __ATOMIC_ACQUIRE) >= (int32_t)(WV_PRESS * 1000))
            W.hand = (uint32_t)side; /* pulled in: this hand points now, and the pull clicks where it points */
    const int h = (int)W.hand;
    const float trigger = (float)__atomic_load_n(&W.trigger[h], __ATOMIC_ACQUIRE) / 1000.0f;
    const float stick = (float)__atomic_load_n(&W.stick[h], __ATOMIC_ACQUIRE) / 1000.0f;
    __atomic_store_n(&W.step_us, now_us, __ATOMIC_RELEASE);
    if (wv_step(&W.mouse, trigger, __atomic_load_n(&W.circle, __ATOMIC_ACQUIRE), stick, now_us)) {
        window_close("Circle");
        return;
    }
    if (held & VRM_TOGGLE) {
        window_close("the menu's shortcut");
        return;
    }
    float pu, pv, u = -1, v = -1;
    if (!W.ray_ok[h] || !wv_hit(&U.at, W.ray[h], W.ray[h] + 3, &pu, &pv))
        pu = pv = -1;
    pthread_mutex_lock(&W.lock);
    const wv_box b = wv_fit(W.w, W.h);
    pthread_mutex_unlock(&W.lock);
    if (pu >= 0 && !wv_on_window(b, pu, pv, &u, &v))
        u = v = -1;
    W.pu = pu, W.pv = pv, W.u = u, W.v = v;
}

static const struct { uint32_t btn, pad; } k_btn[] = {
    {PSVR2_BTN_A, VRM_PAD_CROSS}, {PSVR2_BTN_B, VRM_PAD_CIRCLE}, {PSVR2_BTN_X, VRM_PAD_SQUARE}, {PSVR2_BTN_Y, VRM_PAD_TRIANGLE},
};

/* a hand's buttons as libScePad's bits, as a Sense controller's own are */
static uint32_t pad_bits(int side, const psvr2_controller *c)
{
    uint32_t b = (c->buttons & PSVR2_BTN_GRIP ? (side ? VRM_PAD_R1 : VRM_PAD_L1) : 0) |
                 (c->buttons & PSVR2_BTN_STICK ? (side ? VRM_PAD_R3 : VRM_PAD_L3) : 0);
    for (unsigned i = 0; i < sizeof k_btn / sizeof k_btn[0]; i++)
        if (c->buttons & k_btn[i].btn)
            b |= k_btn[i].pad;
    return b;
}

static void give(uint32_t *now, uint32_t *seen, uint32_t held)
{
    __atomic_store_n(now, held, __ATOMIC_RELEASE);
    __atomic_fetch_or(seen, held, __ATOMIC_ACQ_REL);
}

/* held now, or pressed and let go between two frames */
static uint32_t take(uint32_t *now, uint32_t *seen)
{
    return __atomic_exchange_n(seen, 0, __ATOMIC_ACQ_REL) | __atomic_load_n(now, __ATOMIC_ACQUIRE);
}

void menu_start(void)
{
    vrmenu_init(&U.m, VRSET_PC);
    U.sense_now = U.sense_seen = U.pad_now = U.pad_seen = 0;
    U.started = true;
    window_close("a new session");
    W.hand = 1;
}

bool menu_open(void) { return __atomic_load_n(&U.m.open, __ATOMIC_ACQUIRE) != 0; }
static bool has_input(void)
{
    const uint64_t now = psvr2_now_us();
    return vrm_has_input(&U.m, now) != 0 || window_live(now);
}

static void menu_takes(psvr2_controller c[2]);
void menu_controllers(psvr2_controller c[2])
{
    feel_controllers(c);
    perf_controllers(c);
    if (U.started)
        menu_takes(c);
    buttons_controllers(c, U.started && has_input()); /* what the menu leaves: the player's buttons and hands, */
    if (!buttons_as_pad())                            /* (as the gamepad they turn with it, ps5xr_host_pad) */
        comfort_controllers(c);                       /* then their own turning takes its part of the stick */
}

static void menu_takes(psvr2_controller c[2])
{
    uint32_t b[2] = {0, 0};
    static const float still[2] = {0, 0};
    for (int side = 0; side < 2; side++)
        if (c[side].connected)
            b[side] = pad_bits(side, &c[side]);
    /* stand-in hands of a DualSense (a native title): its shoulders and sticks are the grips and sticks here too */
    give(&U.sense_now, &U.sense_seen, vrm_from_sense(b[0], b[1], c[0].connected ? c[0].stick : still, c[1].connected ? c[1].stick : still));
    __atomic_store_n(&U.sense_us, psvr2_now_us(), __ATOMIC_RELEASE);
    for (int side = 0; side < 2; side++) { /* the window's mouse, before the game's are taken */
        const bool on = c[side].connected != 0;
        __atomic_store_n(&W.trigger[side], on ? (int32_t)(c[side].trigger * 1000.0f) : 0, __ATOMIC_RELEASE);
        __atomic_store_n(&W.stick[side], on ? (int32_t)(c[side].stick[1] * 1000.0f) : 0, __ATOMIC_RELEASE);
    }
    __atomic_store_n(&W.circle, c[1].connected && (c[1].buttons & PSVR2_BTN_B) ? 1 : 0, __ATOMIC_RELEASE);
    const uint32_t taken = vrm_sense_takes(b[0], b[1]);
    for (int side = 0; side < 2; side++) {
        const bool open = has_input();
        const uint32_t may = vrm_pass(&U.m, &U.hidden[side], b[side], taken, psvr2_now_us()), gone = b[side] & ~may;
        if (gone & (VRM_PAD_L1 | VRM_PAD_R1))
            c[side].buttons &= ~PSVR2_BTN_GRIP, c[side].grip = 0;
        if (gone & (VRM_PAD_L3 | VRM_PAD_R3))
            c[side].buttons &= ~PSVR2_BTN_STICK;
        for (unsigned i = 0; i < sizeof k_btn / sizeof k_btn[0]; i++)
            if (gone & k_btn[i].pad)
                c[side].buttons &= ~k_btn[i].btn;
        if (open) {
            c[side].buttons = 0, c[side].touches = 0;
            c[side].trigger = c[side].grip = c[side].stick[0] = c[side].stick[1] = 0;
        }
    }
}

int ps5xr_host_pad(ps5xr_pad *p)
{
    if (!p || p->size < sizeof *p)
        return 0;
    feel_pad(p, psvr2_now_us());
    if (!U.started) {
        const bool changed = buttons_pad(p, false);
        p->connected = 0;
        return comfort_pad(p) || changed;
    }
    const ps5xr_pad in = *p;
    const uint32_t raw = p->held;
    give(&U.pad_now, &U.pad_seen, vrm_from_pad(raw, ((float)p->lx - 128.0f) / 127.0f, (128.0f - (float)p->ly) / 127.0f));
    __atomic_store_n(&U.host_us, psvr2_now_us(), __ATOMIC_RELEASE);
    const bool open = has_input();
    const uint32_t may = vrm_pass(&U.m, &U.pad_hidden, raw, vrm_pad_takes(raw), psvr2_now_us()), kept = open ? ~0u : U.pad_hidden;
    p->held = may;
    p->pressed &= ~kept;
    p->released = (p->released & ~kept) | (U.pad_prev & ~may); /* what the game saw held comes up when it is taken away */
    U.pad_prev = may;
    if (open) {
        p->neutral = 1;
        p->lx = p->ly = p->rx = p->ry = 0x80;
        p->l2 = p->r2 = 0;
    }
    const bool changed = buttons_pad(p, open), sense = buttons_add_sense(p, open), turns = comfort_pad(p);
    buttons_tell_pad(&in, p, open);
    return open || may != raw || changed || sense || turns;
}

bool menu_frame(uint64_t now_us, const psvr2_pose *head, psvr2_pose *pose, bool *redraw, bool *recentre)
{
    *redraw = *recentre = false;
    if (!U.started)
        return false;
    if (now_us - __atomic_load_n(&U.sense_us, __ATOMIC_ACQUIRE) > CONTROLLERS_FRESH_US) {
        psvr2_controller c[2]; /* a game that reads no motion controllers: looked at for the menu */
        psvr2_poll();
        for (int side = 0; side < 2; side++)
            psvr2_get_controller(side, 0, &c[side]);
        menu_controllers(c);
    }
    if (now_us - __atomic_load_n(&U.host_us, __ATOMIC_ACQUIRE) > HOST_PAD_FRESH_US) {
        uint32_t b = 0;
        float l[2] = {0, 0};
        give(&U.pad_now, &U.pad_seen, psvr2_pad(&b, l) ? vrm_from_pad(b, l[0], l[1]) : 0);
    }
    const uint32_t sense = take(&U.sense_now, &U.sense_seen), pad = take(&U.pad_now, &U.pad_seen);
    uint32_t held = sense | pad;
    U.m.upscaler = sess_upscaler();
    vrm_buttons(&U.m, set_buttons(), sense ? BTN_SENSE : pad ? BTN_PAD : U.m.kind);
    if (held & VRM_TOGGLE)
        held = VRM_TOGGLE; /* the shortcut's own shoulder buttons aren't a page */
    const bool fresh = now_us - __atomic_load_n(&W.offer_us, __ATOMIC_ACQUIRE) < WINDOW_FRESH_US;
    const int offer = fresh ? (int)__atomic_load_n(&W.offer, __ATOMIC_ACQUIRE) : WV_NONE;
    if (U.m.window != offer)
        U.m.window = offer, U.m.dirty = 1;
    if (menu_window_shown()) {
        if (!offer)
            window_close("the game has no window to show now");
        else {
            window_step(now_us, held & ~U.m.prev); /* the shortcut closes it; the menu opens at its next press */
            U.m.prev = held;
        }
        if (menu_window_shown()) {
            vrm_put(&U.at, head->pos, head->quat, 0);
            memcpy(pose->pos, U.at.pos, sizeof pose->pos);
            pose->quat[0] = pose->quat[2] = 0, pose->quat[1] = U.at.s, pose->quat[3] = U.at.c;
            *redraw = true; /* its picture and the pointer move */
            return true;
        }
        return false;
    }
    const uint32_t ev = vrmenu_step(&U.m, held, set_values(), now_us);
    if (ev & VRM_EV_WINDOW)
        W.want = 1;
    if (memcmp(U.m.strip, perf_strip(), sizeof U.m.strip)) /* a setting's price, as it is changed */
        memcpy(U.m.strip, perf_strip(), sizeof U.m.strip), U.m.dirty = 1;
    if (ev & VRM_EV_OPEN) {
        vrm_put(&U.at, head->pos, head->quat, 1);
        XRLOG("menu: open");
    }
    if (ev & VRM_EV_SET)
        set_try(U.m.v);
    if (ev & VRM_EV_KEEP)
        XRLOG("menu: settings kept%s", set_save(U.m.v) == 0 ? "" : ", but not written: this run only");
    if (ev & VRM_EV_CLOSE) {
        if (!(ev & VRM_EV_KEEP))
            set_try(NULL);
        XRLOG("menu: closed%s", ev & VRM_EV_KEEP ? "" : ev & VRM_EV_SET ? ", settings as before" : "");
    }
    if (ev & VRM_EV_TEST)
        feel_test();
    *recentre = (ev & VRM_EV_RECENTRE) != 0;
    if (W.want && !U.m.open) {
        W.want = 0;
        if (offer) {
            W.hand = 1;
            W.mouse = wv_start((float)__atomic_load_n(&W.trigger[1], __ATOMIC_ACQUIRE) / 1000.0f,
                               (int)__atomic_load_n(&W.circle, __ATOMIC_ACQUIRE));
            __atomic_store_n(&W.step_us, now_us, __ATOMIC_RELEASE);
            __atomic_store_n(&W.shown, 1, __ATOMIC_RELEASE);
            vrm_put(&U.at, head->pos, head->quat, 1);
            XRLOG("window: shown (%s)", offer == WV_REFRAMEWORK ? "REFramework's menu" : "the game's window");
            memcpy(pose->pos, U.at.pos, sizeof pose->pos);
            pose->quat[0] = pose->quat[2] = 0, pose->quat[1] = U.at.s, pose->quat[3] = U.at.c;
            *redraw = true;
            return true;
        }
    }
    if (!U.m.open)
        return false;
    vrm_put(&U.at, head->pos, head->quat, *recentre);
    memcpy(pose->pos, U.at.pos, sizeof pose->pos);
    pose->quat[0] = pose->quat[2] = 0, pose->quat[1] = U.at.s, pose->quat[3] = U.at.c;
    *redraw = U.m.dirty != 0;
    U.m.dirty = 0;
    return true;
}

void menu_draw(uint8_t *rgba, int pitch) { vrmenu_draw(&U.m, rgba, pitch); }
