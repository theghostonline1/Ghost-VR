/*
 * PS5XR - the session: its states, reference and action spaces, the frame
 * loop (paced by Hmd2's predicted display times) and the views.
 */
#include "xr_internal.h"
#include "xr_qssr.h"
#include "xr_set.h"
#include "xr_jump.h"
#include "xr_room.h"
#include "xr_buttons.h"
#include "xr_comfort.h"
#include "xr_frames.h"
#include "xr_perf.h"
#include "xr_clock.h"
#include "xr_gpustart.h"
#include "xr_prof.h"
#include "comfort.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Every live space, under space_mu: a handle the app passes is looked up here before it is read, as a
 * destroyed one is freed memory (report 217: Unity ended a frame on the space it had just replaced, and
 * the magic check read the freed block). The session lists change under the same lock. */
static pthread_mutex_t space_mu = PTHREAD_MUTEX_INITIALIZER;
static ps5xr_space **live_spaces;
static size_t live_n, live_cap;

static bool live_has(XrSpace h)
{
    bool found = false;
    pthread_mutex_lock(&space_mu);
    for (size_t i = 0; i < live_n && !found; i++)
        found = (XrSpace)live_spaces[i] == h;
    pthread_mutex_unlock(&space_mu);
    return found;
}

void sess_action_gone(const ps5xr_action *a)
{
    pthread_mutex_lock(&space_mu);
    for (size_t i = 0; i < live_n; i++)
        if (live_spaces[i]->kind == SPACE_ACTION && live_spaces[i]->action == a)
            live_spaces[i]->action = NULL;
    pthread_mutex_unlock(&space_mu);
}

/* The last reference spaces destroyed. Unity makes a new floor space at every recentre and destroys the one before
 * while its render thread still holds a frame that names it: xrEndFrame came 2.9 to 6.4 ms after xrDestroySpace
 * (reports 217, 583, 624, 627). Refused, Unity's plugin throws and that frame is lost. So a destroyed reference space still says where it was for as long as its session lives and 64 more aren't
 * destroyed after it. */
#define SPACE_GONE 64
static struct {
    XrSpace h;
    uint64_t us;
    ps5xr_space was;
} space_gone[SPACE_GONE];
static unsigned space_gone_n;

static void live_del_locked(ps5xr_space *sp)
{
    for (size_t i = 0; i < live_n; i++)
        if (live_spaces[i] == sp) {
            live_spaces[i] = live_spaces[--live_n];
            break;
        }
}


int sceKernelUsleep(unsigned usec);

#define DEG(x) ((x) * 0.017453292f)

/* -- states ------------------------------------------------------------------ */
static const char *state_name(XrSessionState st)
{
    static const char *names[] = {"UNKNOWN", "IDLE", "READY", "SYNCHRONIZED", "VISIBLE",
                                  "FOCUSED", "STOPPING", "LOSS_PENDING", "EXITING"};
    return (unsigned)st < 9 ? names[st] : "?";
}

void sess_set_state(ps5xr_session *s, XrSessionState state)
{
    if (s->state == state)
        return;
    XRLOG("session: %s -> %s", state_name(s->state), state_name(state));
    s->state = state;
    XrEventDataSessionStateChanged e = {XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED};
    e.session = (XrSession)s;
    e.state = state;
    e.time = xr_now();
    inst_push_event(s->inst, &e, sizeof e);
}

static void step_down_to_stopping(ps5xr_session *s)
{
    if (s->state == XR_SESSION_STATE_FOCUSED)
        sess_set_state(s, XR_SESSION_STATE_VISIBLE);
    if (s->state == XR_SESSION_STATE_VISIBLE)
        sess_set_state(s, XR_SESSION_STATE_SYNCHRONIZED);
    sess_set_state(s, XR_SESSION_STATE_STOPPING);
}

/* -- tracking ------------------------------------------------------------------ */
/* A tracker sample for `time`, the same one for every query of that time. */
/* The eyes now (gaze.h), one state for everything that follows them: the sharp area and quad views. */
gaze_state sess_gaze(ps5xr_session *s)
{
    float t[2];
    pthread_mutex_lock(&s->gaze_lock);
    const uint64_t now = psvr2_now_us();
    if (!s->gaze.step_us || now - s->gaze.step_us > 1000)
        gaze_step(&s->gaze, psvr2_gaze_tan(t, now) ? t : NULL, now);
    const gaze_state g = s->gaze;
    pthread_mutex_unlock(&s->gaze_lock);
    return g;
}

const head_sample *sess_head(ps5xr_session *s, XrTime time)
{
    pthread_mutex_lock(&s->frame_lock);
    for (uint32_t i = 0; i < 8; i++)
        if (s->samples[i].time == time && time) {
            pthread_mutex_unlock(&s->frame_lock);
            return &s->samples[i];
        }
    head_sample *h = &s->samples[s->sample_next];
    s->sample_next = (s->sample_next + 1) % 8;
    memset(h, 0, sizeof *h);
    h->time = time;
    uint64_t us = xr_to_us(time);
    const uint64_t now = psvr2_now_us();
    if (us > now + 40000)
        us = now + 40000;   /* the tracker predicts a short way ahead */
    h->tracked = psvr2_head(us, &h->device, h->eyes, h->lin_vel, h->ang_vel);
    qsr_shift(s, h);
    if (s->quad && s->inst->quads == QUADS_EYES) {
        const gaze_state g = sess_gaze(s);
        const float on = g.follow * g.follow * (3.0f - 2.0f * g.follow); /* lost: back to the middle, softly */
        h->gaze[0] = g.at[0] * on, h->gaze[1] = g.at[1] * on;
    }
    static psvr2_pose last_dev, last_eyes[2];
    static int have_last;
    const bool has_pos = h->device.pos[0] != 0 || h->device.pos[1] != 0 || h->device.pos[2] != 0;
    if (h->tracked || (!have_last && has_pos)) {
        last_dev = h->device;
        last_eyes[0] = h->eyes[0];
        last_eyes[1] = h->eyes[1];
        have_last = 1;
    } else if (have_last) {
        h->device = last_dev;
        h->eyes[0] = last_eyes[0];
        h->eyes[1] = last_eyes[1];
    } else {
        /* No headset yet: a seated head at the stage origin. */
        h->device = (psvr2_pose){{0, 1.2f, 0}, {0, 0, 0, 1}};
        h->eyes[0] = (psvr2_pose){{-0.032f, 1.2f, 0}, {0, 0, 0, 1}};
        h->eyes[1] = (psvr2_pose){{0.032f, 1.2f, 0}, {0, 0, 0, 1}};
    }
    pthread_mutex_unlock(&s->frame_lock);
    /* LOCAL is placed on the first real head pose (the tracker's first poses
     * after it starts are a stale default). */
    if (!s->local_set && h->tracked && now >= s->local_after_us)
        sess_recenter(s, true);
    return h;
}

void sess_recenter(ps5xr_session *s, bool notify)
{
    psvr2_pose dev;
    if (!psvr2_head(0, &dev, NULL, NULL, NULL))
        return;
    xpose head = {{dev.quat[0], dev.quat[1], dev.quat[2], dev.quat[3]}, {dev.pos[0], dev.pos[1], dev.pos[2]}};
    const bool first = !s->local_set;
    pthread_mutex_lock(&s->origin_lock);
    s->local = s->seat = xp_yaw_only(head);
    s->ahead_deg = cmf_yaw(s->local.q), s->neck_deg = 0;
    memset(s->was, 0, sizeof s->was);
    s->local_set = true;
    pthread_mutex_unlock(&s->origin_lock);
    XRLOG("session: LOCAL %s at %.2f %.2f %.2f yaw q %.3f %.3f", first ? "placed" : "recentred",
          (double)s->local.p[0], (double)s->local.p[1], (double)s->local.p[2], (double)s->local.q[1],
          (double)s->local.q[3]);
    if (!notify)
        return;
    XrReferenceSpaceType types[3] = {XR_REFERENCE_SPACE_TYPE_LOCAL, XR_REFERENCE_SPACE_TYPE_STAGE,
                                     XR_REFERENCE_SPACE_TYPE_LOCAL_FLOOR_EXT};
    for (int i = 0; i < (s->inst->ext.local_floor ? 3 : 2); i++) {
        XrEventDataReferenceSpaceChangePending e = {XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING};
        e.session = (XrSession)s;
        e.referenceSpaceType = types[i];
        e.changeTime = xr_now();
        e.poseValid = XR_FALSE;
        e.poseInPreviousSpace.orientation.w = 1;
        inst_push_event(s->inst, &e, sizeof e);
    }
}

/* Once a frame: the menu-button hold, and putting the headset back on after
 * at least 2 s off (LOCAL may have been placed while it lay on a desk), both
 * place LOCAL at the head again. */
void sess_recenter_checks(ps5xr_session *s, uint64_t now)
{
    if (psvr2_take_recenter() && s->local_set)
        sess_recenter(s, true);
    const int worn = psvr2_worn();
    if (!worn) {
        if (s->last_worn != 0)
            s->off_since_us = now;
        s->recenter_at_us = 0;
    } else if (s->last_worn == 0 && now - s->off_since_us >= 2000000) {
        s->recenter_at_us = set_value(VRSET_WEARCENTRE) != 0 ? now + 1500000 : 0;   /* let the head settle */
    }
    s->last_worn = worn;
    /* the tracker moved to its map frame under a LOCAL placed in the old one (xr_jump.h): placed again. Whether the headset
     * says it's on or not: that reads "off" for a whole session on some (DiRT Rally 2.0 649 played 200 s with it, the
     * reset came 1.7 s after LOCAL and the view stayed 90 degrees round; HL:A 499). */
    psvr2_pose dev;
    if (s->local_set && psvr2_head(0, &dev, NULL, NULL, NULL)) {
        float metres, cos_half;
        if (s->jump_t && now > s->jump_t &&
            xr_tracker_jumped(s->jump_pos, s->jump_q, dev.pos, dev.quat, now - s->jump_t, &metres, &cos_half)) {
            static unsigned said;
            if (said++ < 40)
                XRLOG("session: the tracker jumped %.2f m, cos %.3f, in %u ms (it relocalised): LOCAL placed again",
                      (double)metres, (double)cos_half, (unsigned)((now - s->jump_t) / 1000));
            s->jump_t = 0;
            sess_recenter(s, true);
            return;
        }
        memcpy(s->jump_pos, dev.pos, sizeof s->jump_pos);
        memcpy(s->jump_q, dev.quat, sizeof s->jump_q);
        s->jump_t = now;
    } else {
        s->jump_t = 0;
    }
    if (s->recenter_at_us && now >= s->recenter_at_us) {
        s->recenter_at_us = 0;
        if (s->local_set) {
            XRLOG("session: headset put on, recentring");
            sess_recenter(s, true);
        }
    }
}

/* The player's own turning (xr_comfort.h), at the start of the frame shown at `t`: LOCAL, and the floor under it, turn
 * about the head, so to the game the player has turned where they stand. Nothing is said to the game: as with a real
 * turn, its spaces stay where they are. Its layers of a frame before come with that frame's time (`was`). */
static void sess_turn(ps5xr_session *s, XrTime t, uint64_t shown_us)
{
    const uint64_t now = psvr2_now_us();
    const float deg = comfort_turn(now), neck = set_value(VRSET_NECK), low = comfort_low(now);
    psvr2_pose dev;
    if (!s->local_set)
        return;
    const bool turns = (deg != 0 || neck != 1 || s->neck_deg != 0) &&
                       psvr2_head(shown_us > now + 40000 ? now + 40000 : shown_us, &dev, NULL, NULL, NULL);
    pthread_mutex_lock(&s->origin_lock);
    if (turns) {
        if (deg != 0)
            cmf_turn_about(s->seat.p, s->seat.q, dev.pos, deg);
        s->local = s->seat;
        s->neck_deg = comfort_neck(cmf_wrap(cmf_yaw(dev.quat) - s->ahead_deg));
        if (s->neck_deg != 0)
            cmf_turn_about(s->local.p, s->local.q, dev.pos, s->neck_deg);
    }
    s->was[s->was_next].t = t;
    s->was[s->was_next].at = s->local;
    s->was[s->was_next].low = s->low = low;
    s->was_next = (s->was_next + 1) % 8;
    pthread_mutex_unlock(&s->origin_lock);
    static uint32_t said;
    if (deg >= 5 || deg <= -5) {
        frames_cut();
        if (said++ < 8)
            XRLOG("comfort: turned %.0f degrees to the %s", (double)fabsf(deg), deg > 0 ? "left" : "right");
    }
}

/* LOCAL's origin for poses at `time`, and how far the player crouches: that frame's own, or the newest. */
static xpose origin_at(ps5xr_session *s, XrTime time, float *low)
{
    pthread_mutex_lock(&s->origin_lock);
    xpose at = s->local;
    *low = s->low;
    for (int i = 0; i < 8; i++)
        if (time && s->was[i].t == time)
            at = s->was[i].at, *low = s->was[i].low;
    pthread_mutex_unlock(&s->origin_lock);
    return at;
}

xpose sess_ref_origin(ps5xr_session *s, XrReferenceSpaceType type, XrTime time)
{
    float low = 0;
    const xpose local = s->local_set ? origin_at(s, time, &low) : xp_identity();
    const float eyes = s->local_set ? local.p[1] - s->floor_y : 1e3f; /* above the floor, at the recentre */
    switch (type) {
    case XR_REFERENCE_SPACE_TYPE_VIEW: {
        const head_sample *h = sess_head(s, time);
        xpose v = {{h->device.quat[0], h->device.quat[1], h->device.quat[2], h->device.quat[3]},
                   {h->device.pos[0], h->device.pos[1], h->device.pos[2]}};
        return v;
    }
    case XR_REFERENCE_SPACE_TYPE_LOCAL: {
        if (!s->local_set) {
            xpose l = {{0, 0, 0, 1}, {0, 1.2f, 0}};
            return l;
        }
        xpose at = local;
        at.p[1] += low - comfort_lift(false, eyes);
        return at;
    }
    case XR_REFERENCE_SPACE_TYPE_LOCAL_FLOOR_EXT: {
        xpose l = local;
        l.p[1] = s->floor_y + low - comfort_lift(true, eyes);
        return l;
    }
    case XR_REFERENCE_SPACE_TYPE_STAGE:
    default: {
        /* PS VR2 has no play area here, so the stage sits on the floor under LOCAL: games that
         * stand in STAGE (Half-Life: Alyx through OpenComposite) start centred and follow the
         * recentre too. It used to be the tracker's own origin, often a metre or more away. */
        xpose st = local;
        st.p[1] = s->floor_y + low - comfort_lift(true, eyes);
        return st;
    }
    }
}

static xpose pose_of(const psvr2_pose *p)
{
    xpose r = {{p->quat[0], p->quat[1], p->quat[2], p->quat[3]}, {p->pos[0], p->pos[1], p->pos[2]}};
    return r;
}

static xpose rot_x(float deg)
{
    xpose r = {{sinf(DEG(deg) * 0.5f), 0, 0, cosf(DEG(deg) * 0.5f)}, {0, 0, 0}};
    return r;
}

static xpose rot_y(float deg)
{
    xpose r = {{0, sinf(DEG(deg) * 0.5f), 0, cosf(DEG(deg) * 0.5f)}, {0, 0, 0}};
    return r;
}

/* A Touch controller's aim pose, as games see it on Meta's runtime: 60 degrees below its grip pose and 10 cm ahead of
 * it, the same for both hands (VirtualDesktop-OpenXR measured both poses on one controller; SteamVR's own files for the
 * controller come to 58). PS5XR shows the Sense controllers as Touch controllers, but gave one pose for both: a game that
 * draws its gloves or its laser from the aim pose had them 60 degrees too high, more than the app's Hand angle can take
 * back (Boxing Underdog 680, Ancient Dungeon 306 453 503). SteamVR games read the grip through OpenComposite. */
static const xpose TOUCH_AIM = {{-0.5f, 0, 0, 0.8660254f}, {0, -0.0672724f, -0.0734808f}};

/* A hand's grip (kind 0) or aim (kind 1) pose as the game gets it, in tracker space. */
static xpose hand_pose(const ps5xr_session *s, int hand, int kind, const psvr2_controller *c)
{
    xpose p = pose_of(kind == 1 && c->source == 4 ? &c->aim : &c->pose);
    if (c->source == 1) {
        /* A Sense controller's tracked pose, turned into the grip pose a Touch controller has in the same hand, and from
         * there into its aim pose (each tunable in ps5xr.ini). hand_yaw then turns both about the hand's own up, the
         * same way on both hands: the app's Hand turn, for a game whose hands point to one side (VR Worlds w29: "adjust
         * the tilt of the hands, a bit to the left"), where the pitch alone went only up or down. */
        p = xp_mul(p, rot_x(kind == 1 ? s->aim_pitch_deg : s->grip_pitch_deg));
        if (s->hand_yaw_deg != 0.0f)
            p = xp_mul(p, rot_y(s->hand_yaw_deg));
        xpose off = {{0, 0, 0, 1}, {s->grip_offset[0] * (buttons_side(hand) ? 1.0f : -1.0f), s->grip_offset[1], s->grip_offset[2]}};
        p = xp_mul(p, off);
        if (kind == 1)
            p = xp_mul(p, TOUCH_AIM);
    }
    return p;
}

bool sess_aim_ray(const ps5xr_session *s, int hand, float ray[6])
{
    static const float ahead[3] = {0, 0, -1};
    const psvr2_controller *c = &s->ctl[hand];
    if (!c->connected || !c->tracked)
        return false;
    const xpose p = hand_pose(s, hand, 1, c);
    memcpy(ray, p.p, 12);
    xq_rot(p.q, ahead, ray + 3);
    return true;
}

/* Where a pose points from the head: degrees to its right and up. */
static void from_head(xpose head, xpose p, float deg[2], float at[3])
{
    static const float ahead[3] = {0, 0, -1};
    const xpose r = xp_mul(xp_inv(head), p);
    float f[3];
    xq_rot(r.q, ahead, f);
    deg[0] = atan2f(f[0], -f[2]) * 57.29578f;
    deg[1] = asinf(fmaxf(-1, fminf(1, f[1]))) * 57.29578f;
    if (at)
        memcpy(at, r.p, 12);
}

/* When a trigger is pulled: where the hand's poses point from where the player looks, and which of them the game reads.
 * A player shoots at what they look at: a crosshair beside its place with the hand straight ahead is drawn wrong by the
 * game, one with the hand turned by the same angle comes from the pose (Borderlands 2 VR 690, "20 deg off to the right":
 * nothing in its log told the two apart). Forty lines a hand, two seconds apart. */
void sess_trigger_told(ps5xr_session *s, XrTime time)
{
    for (int hand = 0; hand < 2; hand++) {
        const psvr2_controller *own = &s->ctl[buttons_side(hand)]; /* s->ctl is by controller, `hand` the game's */
        const bool held = own->connected && own->trigger > 0.5f;
        const bool pulled = held && !s->told_held[hand];
        s->told_held[hand] = held;
        if (!pulled || s->told[hand] >= 40 || (s->told[hand] && time - s->told_at[hand] < 2000000000))
            continue;
        psvr2_controller c;
        buttons_controller(hand, xr_to_us(time), &c);
        const head_sample *h = sess_head(s, time);
        if (!c.connected || !(c.tracked || c.source == 2) || !h->tracked)
            continue;
        s->told[hand]++;
        s->told_at[hand] = time;
        float grip[2], aim[2], at[3];
        from_head(pose_of(&h->device), hand_pose(s, hand, 0, &c), grip, at);
        from_head(pose_of(&h->device), hand_pose(s, hand, 1, &c), aim, NULL);
        XRLOG("hands: %s trigger pulled: from where the head looks the grip pose points %+.0f right %+.0f up, the aim pose "
              "%+.0f right %+.0f up; the hand is %+.2f right %+.2f up %+.2f ahead; the game read the grip %u times, the aim %u",
              hand ? "right" : "left", (double)grip[0], (double)grip[1], (double)aim[0], (double)aim[1], (double)at[0],
              (double)at[1], (double)-at[2], s->pose_asks[hand][0], s->pose_asks[hand][1]);
    }
}

/* A space's pose in tracker space at `time`. */
bool sess_space_pose(ps5xr_session *s, ps5xr_space *sp, XrTime time, xpose *out, bool *tracked,
                     float lin_vel[3], float ang_vel[3])
{
    if (lin_vel)
        memset(lin_vel, 0, 12);
    if (ang_vel)
        memset(ang_vel, 0, 12);
    if (sp->kind == SPACE_REFERENCE && sp->ref == XR_REFERENCE_SPACE_TYPE_COMBINED_EYE_VARJO) {
        /* where both eyes look, from the head: the same pose as the gaze action's. Games ask it to hear whether the
         * eyes are tracked. */
        psvr2_pose g;
        if (!psvr2_gaze(&g))
            return false;
        const head_sample *h = sess_head(s, time);
        *out = xp_mul(xp_mul(pose_of(&h->device), pose_of(&g)), sp->offset);
        if (tracked)
            *tracked = h->tracked;
        return true;
    }
    if (sp->kind == SPACE_REFERENCE) {
        *out = xp_mul(sess_ref_origin(s, sp->ref, time), sp->offset);
        if (tracked)
            *tracked = sp->ref != XR_REFERENCE_SPACE_TYPE_VIEW || sess_head(s, time)->tracked;
        if (sp->ref == XR_REFERENCE_SPACE_TYPE_VIEW) {
            const head_sample *h = sess_head(s, time);
            if (lin_vel)
                memcpy(lin_vel, h->lin_vel, 12);
            if (ang_vel)
                memcpy(ang_vel, h->ang_vel, 12);
        }
        return true;
    }
    int hand = -1, kind = 0;
    if (!sp->action || !input_pose_binding(s, sp->action, sp->subaction, &hand, &kind))
        return false;
    if (kind == 2) {
        /* Eye gaze: a pose in headset space, turned into tracker space with the
         * head pose. The gaze space is located against the base the app chose,
         * as any action space is (xp_mul(... , sp->offset) below). */
        psvr2_pose g;
        if (!psvr2_gaze(&g))
            return false;
        const head_sample *h = sess_head(s, time);
        xpose head = pose_of(&h->device);
        *out = xp_mul(xp_mul(head, pose_of(&g)), sp->offset);
        if (tracked)
            *tracked = h->tracked;
        return true;
    }
    psvr2_controller c;
    buttons_controller(hand, xr_to_us(time) > psvr2_now_us() + 40000 ? psvr2_now_us() + 40000 : xr_to_us(time), &c);
    if (!c.connected || !(c.tracked || c.source == 2))
        return false;
    s->pose_asks[hand][kind == 1]++;
    *out = xp_mul(hand_pose(s, hand, kind, &c), sp->offset);
    if (tracked)
        *tracked = c.tracked != 0;
    if (lin_vel)
        memcpy(lin_vel, c.lin_vel, 12);
    if (ang_vel)
        memcpy(ang_vel, c.ang_vel, 12);
    return true;
}

/* -- session ------------------------------------------------------------------ */
static XrResult XRAPI_CALL x_CreateSession(XrInstance instance, const XrSessionCreateInfo *info, XrSession *out)
{
    ps5xr_instance *inst = inst_get(instance);
    if (!inst)
        return XR_ERROR_HANDLE_INVALID;
    if (!info || info->type != XR_TYPE_SESSION_CREATE_INFO || !out)
        return XR_ERROR_VALIDATION_FAILURE;
    if (info->systemId != PS5XR_SYSTEM_ID)
        return XR_ERROR_SYSTEM_INVALID;
    if (inst->session)
        return XR_ERROR_LIMIT_REACHED;
    const XrGraphicsBindingVulkanKHR *binding = NULL;
    for (const XrBaseInStructure *n = info->next; n; n = n->next)
        if (n->type == XR_TYPE_GRAPHICS_BINDING_VULKAN_KHR)
            binding = (const XrGraphicsBindingVulkanKHR *)n;
    if (!binding)
        return XR_ERROR_GRAPHICS_DEVICE_INVALID;
    if (!psvr2_ready() && psvr2_init_output() != 0)
        return XR_ERROR_RUNTIME_FAILURE;
    gpustart_install(); /* the game has its Vulkan device now */
    clock_start();
    ps5xr_session *s = calloc(1, sizeof *s);
    if (!s)
        return XR_ERROR_OUT_OF_MEMORY;
    s->magic = MAGIC_SESSION;
    s->inst = inst;
    s->state = XR_SESSION_STATE_UNKNOWN;
    s->shown_index = -1;
    pthread_mutex_init(&s->frame_lock, NULL);
    pthread_mutex_init(&s->gaze_lock, NULL);
    pthread_mutex_init(&s->origin_lock, NULL);
    s->local_after_us = psvr2_now_us() + 1500000;
    s->last_worn = -1;
    s->floor_y = cfg_float("floor_y", 0.0f);
    /* A Sense controller points about 32 degrees lower than the grip pose games draw hands at (measured in Half-Life:
     * Alyx by a tester; testers saw the same in every PC game at 0). aim_pitch is the grip's angle as the aim pose
     * starts from it: the same number unless a game's laser alone is off. */
    s->grip_pitch_deg = cfg_float("grip_pitch", 32.0f);
    s->aim_pitch_deg = cfg_float("aim_pitch", 32.0f);
    s->hand_yaw_deg = cfg_float("hand_yaw", 0.0f);
    if (s->grip_pitch_deg != 32.0f || s->aim_pitch_deg != 32.0f || s->hand_yaw_deg != 0.0f) {
        char turned[64] = "";
        if (s->hand_yaw_deg != 0.0f)
            snprintf(turned, sizeof turned, ", both turned %.0f degrees %s (Hand turn)", fabsf(s->hand_yaw_deg),
                     s->hand_yaw_deg < 0 ? "right" : "left");
        XRLOG("hands: the grip %.0f degrees up from the controller, the aim from %.0f (32 unless the game's page sets "
              "Hand angle)%s", s->grip_pitch_deg, s->aim_pitch_deg, turned);
    }
    s->grip_offset[0] = cfg_float("grip_x", 0.0f);
    s->grip_offset[1] = cfg_float("grip_y", 0.0f);
    s->grip_offset[2] = cfg_float("grip_z", 0.0f);
    s->mode = refresh_mode(cfg_str("refresh", "120")); /* the tile's PW_PS5XR_REFRESH, else ps5xr.ini's */
    /* lock = auto|off|<fps>: frames paced on whole headset refreshes (see sess_cadence) */
    const char *lock = cfg_str("lock", "auto");
    s->lock_fps = !strcmp(lock, "off") ? 0.0f : !strcmp(lock, "auto") ? -1.0f : cfg_float("lock", -1.0f);
    s->lock_n = 1;
    /* mirror = on|off: the headset's view on the TV (Hmd2's social screen);
     * unset keeps the default (on, or off when the host owns the TV). */
    const char *mirror = cfg_str("mirror", "");
    if (!strcmp(mirror, "on") || !strcmp(mirror, "off"))
        psvr2_set_mirror(!strcmp(mirror, "on"));
    XrResult r = vk_session_init(s, binding);
    if (XR_FAILED(r)) {
        free(s);
        return r;
    }
    inst->session = s;
    *out = (XrSession)s;
    debug_set_session(s);
    sess_set_state(s, XR_SESSION_STATE_IDLE);
    sess_set_state(s, XR_SESSION_STATE_READY);
    return XR_SUCCESS;
}

static pthread_mutex_t upscale_mu = PTHREAD_MUTEX_INITIALIZER;
static ps5xr_session *upscale_session; /* the one that shows the game, for sess_upscale */
static bool output_learns(const ps5xr_session *s) /* a fixed-size output teaches nothing */
{
    psvr2_info hi;
    psvr2_get_info(&hi);
    return s->grid_deg == 0 && !hi.output_w && psvr2_refresh_hz() > 0.0f;
}

static XrResult XRAPI_CALL x_DestroySession(XrSession session)
{
    ps5xr_session *s = sess_get(session);
    if (!s)
        return XR_ERROR_HANDLE_INVALID;
    debug_set_session(NULL);
    if (s->out_cost.n >= 300 && output_learns(s))
        output_learn(s->inst->app_name, s->out_scale, s->out_cost.app_ms / (double)s->out_cost.n,
                     s->out_cost.comp_ms / (double)s->out_cost.n, s->out_cost.frame_ms / (double)s->out_cost.n,
                     1000.0 / psvr2_refresh_hz(), s->out_part.least, false);
    if (s->out_cost.n >= 300)
        render_learn_speed(s->inst->app_name, s->out_cost.app_ms / (double)s->out_cost.n,
                           s->out_cost.comp_ms / (double)s->out_cost.n, s->out_cost.frame_ms / (double)s->out_cost.n,
                           psvr2_refresh_hz() > 0.0f ? 1000.0 / psvr2_refresh_hz() : 0.0);
    frames_stop();
    psvr2_output_stop();
    vk_session_destroy(s);
    pthread_mutex_lock(&upscale_mu); /* the upscaler asks from the game's render thread */
    s->running = false;
    upscale_session = NULL;
    pthread_mutex_unlock(&upscale_mu);
    pthread_mutex_lock(&space_mu);
    for (ps5xr_space *sp = s->spaces, *n; sp; sp = n) {
        n = sp->next;
        live_del_locked(sp);
        sp->magic = 0;
        free(sp);
    }
    s->spaces = NULL;
    for (int i = 0; i < SPACE_GONE; i++) /* the next session may get this one's address */
        if (space_gone[i].was.session == s)
            space_gone[i].h = XR_NULL_HANDLE;
    pthread_mutex_unlock(&space_mu);
    s->magic = 0;
    s->inst->session = NULL;
    free(s);
    XRLOG("session destroyed");
    return XR_SUCCESS;
}

static XrResult XRAPI_CALL x_BeginSession(XrSession session, const XrSessionBeginInfo *info)
{
    ps5xr_session *s = sess_get(session);
    if (!s)
        return XR_ERROR_HANDLE_INVALID;
    const bool quad = info && s->inst->quads && info->primaryViewConfigurationType == XR_VIEW_CONFIGURATION_TYPE_PRIMARY_QUAD_VARJO;
    if (!info || (info->primaryViewConfigurationType != XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO && !quad))
        return XR_ERROR_VIEW_CONFIGURATION_TYPE_UNSUPPORTED;
    if (s->running)
        return XR_ERROR_SESSION_RUNNING;
    if (s->state != XR_SESSION_STATE_READY)
        return XR_ERROR_SESSION_NOT_READY;
    XrResult r = vk_output_start(s);
    if (XR_FAILED(r))
        return r;
    s->running = true;
    pthread_mutex_lock(&upscale_mu);
    upscale_session = s;
    pthread_mutex_unlock(&upscale_mu);
    s->quad = quad;
    s->vis_frames = 0;
    render_probe_start();
    XRLOG("session: running, %ux%u per eye, mode %d%s", s->eye_w, s->eye_h, s->mode, quad ? ", quad views" : "");
    /* The process's direct memory each session: a game that frees the runtime and loads it again
     * gets a new image, and an image that isn't kept loaded allocates Hmd2's buffers anew. */
    uint64_t pool = 0, used = 0, largest = 0;
    psvr2_direct_memory(&pool, &used, &largest);
    XRLOG("session: direct memory %llu MB allocated of %llu MB, largest free %llu MB",
          (unsigned long long)(used >> 20), (unsigned long long)(pool >> 20), (unsigned long long)(largest >> 20));
    return XR_SUCCESS;
}

static XrResult XRAPI_CALL x_EndSession(XrSession session)
{
    ps5xr_session *s = sess_get(session);
    if (!s)
        return XR_ERROR_HANDLE_INVALID;
    if (!s->running)
        return XR_ERROR_SESSION_NOT_RUNNING;
    if (s->state != XR_SESSION_STATE_STOPPING)
        return XR_ERROR_SESSION_NOT_STOPPING;
    frames_stop();
    if (s->vk.DeviceWaitIdle)
        s->vk.DeviceWaitIdle(s->vk_device);
    psvr2_output_stop();
    s->out_started = false;
    s->running = false;
    s->begun = s->begin_known = false;
    s->unbegun = s->begin_late = 0;
    sess_set_state(s, XR_SESSION_STATE_IDLE);
    if (s->exit_requested) {
        sess_set_state(s, XR_SESSION_STATE_EXITING);
        /* An app on its way out may end the process with the instance alive
         * (Venture). The tracker then goes down at exit, where it frees its
         * instance under its own boundary thread (SIGSEGV in
         * SceVrtBoundaryMgrClientThr, 11-03). Hosted, take the headset down
         * now, while the process is whole; a new session starts it again. */
        if (host_shutdown_on_destroy())
            psvr2_shutdown();
    } else {
        sess_set_state(s, XR_SESSION_STATE_READY);
    }
    return XR_SUCCESS;
}

static XrResult XRAPI_CALL x_RequestExitSession(XrSession session)
{
    ps5xr_session *s = sess_get(session);
    if (!s)
        return XR_ERROR_HANDLE_INVALID;
    if (!s->running)
        return XR_ERROR_SESSION_NOT_RUNNING;
    s->exit_requested = true;
    step_down_to_stopping(s);
    return XR_SUCCESS;
}

/* -- reference and action spaces ----------------------------------------------- */
static XrResult XRAPI_CALL x_EnumerateReferenceSpaces(XrSession session, uint32_t cap, uint32_t *count,
                                                      XrReferenceSpaceType *spaces)
{
    ps5xr_session *s = sess_get(session);
    if (!s)
        return XR_ERROR_HANDLE_INVALID;
    XrReferenceSpaceType all[5] = {XR_REFERENCE_SPACE_TYPE_VIEW, XR_REFERENCE_SPACE_TYPE_LOCAL,
                                   XR_REFERENCE_SPACE_TYPE_STAGE, XR_REFERENCE_SPACE_TYPE_LOCAL_FLOOR_EXT};
    uint32_t n = s->inst->ext.local_floor ? 4 : 3;
    if (s->inst->ext.quad_gaze)
        all[n++] = XR_REFERENCE_SPACE_TYPE_COMBINED_EYE_VARJO;
    *count = n;
    if (!cap)
        return XR_SUCCESS;
    if (cap < n)
        return XR_ERROR_SIZE_INSUFFICIENT;
    memcpy(spaces, all, n * sizeof *spaces);
    return XR_SUCCESS;
}

static ps5xr_space *space_new(ps5xr_session *s, const XrPosef *pose)
{
    ps5xr_space *sp = calloc(1, sizeof *sp);
    if (!sp)
        return NULL;
    sp->magic = MAGIC_SPACE;
    sp->session = s;
    sp->offset = xp_from_xr(pose);
    pthread_mutex_lock(&space_mu);
    if (live_n == live_cap) {
        size_t cap = live_cap ? live_cap * 2 : 32;
        ps5xr_space **grown = realloc(live_spaces, cap * sizeof *grown);
        if (!grown) {
            pthread_mutex_unlock(&space_mu);
            free(sp);
            return NULL;
        }
        live_spaces = grown, live_cap = cap;
    }
    live_spaces[live_n++] = sp;
    sp->next = s->spaces;
    s->spaces = sp;
    pthread_mutex_unlock(&space_mu);
    return sp;
}

static ps5xr_space *space_get(XrSpace h)
{
    if (!h || !live_has(h))
        return NULL;
    ps5xr_space *sp = (ps5xr_space *)h;
    return sp->magic == MAGIC_SPACE ? sp : NULL;
}

static void space_gone_note(const ps5xr_space *sp)
{
    unsigned i = space_gone_n++ % SPACE_GONE;
    space_gone[i].h = (XrSpace)sp;
    space_gone[i].us = psvr2_now_us();
    space_gone[i].was = *sp;
}

/* The space a handle names: a living one, or a copy in *was of a reference space destroyed a moment ago. */
static ps5xr_space *space_or_gone(ps5xr_session *s, XrSpace h, ps5xr_space *was)
{
    ps5xr_space *sp = space_get(h);
    if (sp)
        return sp;
    if (!h)
        return NULL;
    int at = -1;
    uint64_t us = 0;
    pthread_mutex_lock(&space_mu);
    for (int i = 0; i < SPACE_GONE; i++)
        if (space_gone[i].h == h && space_gone[i].was.session == s && space_gone[i].was.kind == SPACE_REFERENCE &&
            (at < 0 || space_gone[i].us > us))
            at = i, us = space_gone[i].us;
    if (at >= 0)
        *was = space_gone[at].was;
    pthread_mutex_unlock(&space_mu);
    if (at < 0)
        return NULL;
    static unsigned said;
    if (said++ < 8)
        XRLOG("space %p was destroyed %.1f ms before (reference type %d): still placed where it was", (void *)h,
              (psvr2_now_us() - us) / 1000.0, (int)was->ref);
    return was;
}

static XrResult XRAPI_CALL x_CreateReferenceSpace(XrSession session, const XrReferenceSpaceCreateInfo *info,
                                                  XrSpace *out)
{
    ps5xr_session *s = sess_get(session);
    if (!s)
        return XR_ERROR_HANDLE_INVALID;
    switch (info->referenceSpaceType) {
    case XR_REFERENCE_SPACE_TYPE_VIEW:
    case XR_REFERENCE_SPACE_TYPE_LOCAL:
    case XR_REFERENCE_SPACE_TYPE_STAGE:
        break;
    case XR_REFERENCE_SPACE_TYPE_LOCAL_FLOOR_EXT:
        if (s->inst->ext.local_floor)
            break;
        goto unsupported;
    case XR_REFERENCE_SPACE_TYPE_COMBINED_EYE_VARJO:
        if (s->inst->ext.quad_gaze)
            break;
        /* fall through */
    default:
    unsupported:
        XRLOG("xrCreateReferenceSpace: type %d not supported", (int)info->referenceSpaceType);
        return XR_ERROR_REFERENCE_SPACE_UNSUPPORTED;
    }
    XRLOG("xrCreateReferenceSpace: type %d", (int)info->referenceSpaceType);
    ps5xr_space *sp = space_new(s, &info->poseInReferenceSpace);
    if (!sp)
        return XR_ERROR_OUT_OF_MEMORY;
    sp->kind = SPACE_REFERENCE;
    sp->ref = info->referenceSpaceType;
    *out = (XrSpace)sp;
    return XR_SUCCESS;
}

/* The room around the stage's middle (xr_room.h): from the outline the player drew when the headset was set up, or the
 * metre around them that seated and standing play have. Games place players and opponents by it. Asked every frame by
 * some, so worked out once a second at most, and at once after a recentre, which moves the stage inside the outline. */
static volatile int room_again;
void sess_room_again(void)
{
    room_again = 1;
}

bool sess_room(ps5xr_session *s, float *width, float *depth)
{
    static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
    static uint64_t asked, first;
    static xpose from;
    static float w, d;
    static int have, said_n = -1, said_rc;
    static float said_w, said_d;
    static float xz[2 * PSVR2_ROOM_CORNERS];
    const xpose st = sess_ref_origin(s, XR_REFERENCE_SPACE_TYPE_STAGE, 0);
    const uint64_t now = psvr2_now_us();
    pthread_mutex_lock(&mu);
    if (!asked || room_again || now - asked > 1000000 || memcmp(&st, &from, sizeof st) != 0) {
        room_again = 0;
        if (!first)
            first = now;
        int rc = 0;
        const int n = psvr2_play_area(xz, PSVR2_ROOM_CORNERS, &rc);
        const xpose in = xp_inv(st);
        for (int i = 0; i < n; i++) {
            const xpose p = xp_mul(in, (xpose){{0, 0, 0, 1}, {xz[2 * i], st.p[1], xz[2 * i + 1]}});
            xz[2 * i] = p.p[0], xz[2 * i + 1] = p.p[2];
        }
        have = xr_room_rect(xz, n, &w, &d) || !XR_ROOM_NOT_YET(rc) || now - first > XR_ROOM_WAIT_US;
        if (n < 3)
            w = d = have ? XR_ROOM_LEAST : 0;
        asked = now, from = st;
        if (n != said_n || rc != said_rc || fabsf(w - said_w) > 0.05f || fabsf(d - said_d) > 0.05f) {
            said_n = n, said_rc = rc, said_w = w, said_d = d;
            if (have && n >= 3)
                XRLOG("room: the outline has %d corners, %.2f m wide and %.2f m deep around the stage's middle", n, (double)w,
                      (double)d);
            else
                XRLOG("room: the headset gives no outline (0x%08x), so games %s", (unsigned)rc,
                      have ? "are told of 1 x 1 m, as for seated and standing play" : "wait for it");
        }
    }
    const bool ok = have;
    *width = w, *depth = d;
    pthread_mutex_unlock(&mu);
    return ok;
}

static XrResult XRAPI_CALL x_GetReferenceSpaceBoundsRect(XrSession session, XrReferenceSpaceType type, XrExtent2Df *bounds)
{
    ps5xr_session *s = sess_get(session);
    if (!s)
        return XR_ERROR_HANDLE_INVALID;
    if (!bounds)
        return XR_ERROR_VALIDATION_FAILURE;
    if (type == XR_REFERENCE_SPACE_TYPE_STAGE && sess_room(s, &bounds->width, &bounds->height))
        return XR_SUCCESS;
    bounds->width = 0;
    bounds->height = 0;
    return XR_SPACE_BOUNDS_UNAVAILABLE;
}

static XrResult XRAPI_CALL x_CreateActionSpace(XrSession session, const XrActionSpaceCreateInfo *info, XrSpace *out)
{
    ps5xr_session *s = sess_get(session);
    if (!s)
        return XR_ERROR_HANDLE_INVALID;
    ps5xr_action *a = (ps5xr_action *)info->action;
    if (!a || a->magic != MAGIC_ACTION)
        return XR_ERROR_HANDLE_INVALID;
    if (a->type != XR_ACTION_TYPE_POSE_INPUT)
        return XR_ERROR_ACTION_TYPE_MISMATCH;
    if (info->subactionPath) {
        bool found = false;
        for (uint32_t i = 0; i < a->sub_count; i++)
            found |= a->subs[i] == info->subactionPath;
        if (!found)
            return XR_ERROR_PATH_UNSUPPORTED;
    }
    ps5xr_space *sp = space_new(s, &info->poseInActionSpace);
    if (!sp)
        return XR_ERROR_OUT_OF_MEMORY;
    sp->kind = SPACE_ACTION;
    sp->action = a;
    sp->subaction = info->subactionPath;
    *out = (XrSpace)sp;
    /* Ancient Dungeon 306 ('angle of vr controllers is odd ... rotated higher up') at the 32 degrees Ghost Town and
     * Half-Life: Alyx look right with: which pose action a game draws a hand from, and the turn it adds itself */
    static int told;
    if (told++ < 8) {
        const XrQuaternionf q = info->poseInActionSpace.orientation;
        const XrVector3f v = info->poseInActionSpace.position;
        const double pitch = asin(fmax(-1.0, fmin(1.0, 2.0 * (q.w * q.x - q.y * q.z)))) * 57.29578;
        const char *sub = info->subactionPath ? path_str(s->inst, info->subactionPath) : NULL;
        XRLOG("input: pose space for '%s' %s (%u bindings), its own offset %.3f %.3f %.3f pitch %.1f deg", a->name,
              sub && sub[0] ? sub : "(both hands)", a->bind_count, (double)v.x, (double)v.y, (double)v.z, pitch);
    }
    return XR_SUCCESS;
}

static XrResult XRAPI_CALL x_DestroySpace(XrSpace space)
{
    ps5xr_space *sp = space_get(space);
    if (!sp)
        return XR_ERROR_HANDLE_INVALID;
    ps5xr_session *s = sp->session;
    pthread_mutex_lock(&space_mu);
    for (ps5xr_space **p = &s->spaces; *p; p = &(*p)->next)
        if (*p == sp) {
            *p = sp->next;
            break;
        }
    live_del_locked(sp);
    space_gone_note(sp);
    sp->magic = 0;
    pthread_mutex_unlock(&space_mu);
    free(sp);
    return XR_SUCCESS;
}

static XrResult XRAPI_CALL x_LocateSpace(XrSpace space, XrSpace base, XrTime time, XrSpaceLocation *loc)
{
    ps5xr_space *sp = space_get(space), was;
    ps5xr_space *bs = sp ? space_or_gone(sp->session, base, &was) : NULL;
    if (!sp || !bs)
        return XR_ERROR_HANDLE_INVALID;
    if (time <= 0)
        return XR_ERROR_TIME_INVALID;
    ps5xr_session *s = sp->session;
    xpose a, b;
    bool ta = false, tb = false;
    float lv[3], av[3], blv[3], bav[3];
    XrSpaceVelocity *vel = NULL;
    for (XrBaseOutStructure *n = (XrBaseOutStructure *)loc->next; n; n = n->next)
        if (n->type == XR_TYPE_SPACE_VELOCITY)
            vel = (XrSpaceVelocity *)n;
    if (!sess_space_pose(s, sp, time, &a, &ta, lv, av) || !sess_space_pose(s, bs, time, &b, &tb, blv, bav)) {
        loc->locationFlags = 0;
        loc->pose.orientation.x = loc->pose.orientation.y = loc->pose.orientation.z = 0;
        loc->pose.orientation.w = 1;
        loc->pose.position.x = loc->pose.position.y = loc->pose.position.z = 0;
        if (vel)
            vel->velocityFlags = 0;
        return XR_SUCCESS;
    }
    xpose rel = xp_mul(xp_inv(b), a);
    xp_to_xr(rel, &loc->pose);
    loc->locationFlags = XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | XR_SPACE_LOCATION_POSITION_VALID_BIT;
    if (ta && tb)
        loc->locationFlags |= XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT | XR_SPACE_LOCATION_POSITION_TRACKED_BIT;
    if (vel) {
        /* Velocities relative to the base space, in its axes (the base is
         * taken as still unless it is the head). */
        float binv[4] = {-b.q[0], -b.q[1], -b.q[2], b.q[3]};
        float d[3] = {lv[0] - blv[0], lv[1] - blv[1], lv[2] - blv[2]};
        float w[3] = {av[0] - bav[0], av[1] - bav[1], av[2] - bav[2]};
        float o[3];
        xq_rot(binv, d, o);
        vel->linearVelocity.x = o[0];
        vel->linearVelocity.y = o[1];
        vel->linearVelocity.z = o[2];
        xq_rot(binv, w, o);
        vel->angularVelocity.x = o[0];
        vel->angularVelocity.y = o[1];
        vel->angularVelocity.z = o[2];
        vel->velocityFlags = XR_SPACE_VELOCITY_LINEAR_VALID_BIT | XR_SPACE_VELOCITY_ANGULAR_VALID_BIT;
    }
    return XR_SUCCESS;
}

/* -- views ------------------------------------------------------------------------ */
static void eye_fov(int eye, XrFovf *fov)
{
    psvr2_info info;
    psvr2_get_info(&info);
    const float out = info.fov[0], in = info.fov[1], top = info.fov[2], bottom = info.fov[3];
    fov->angleUp = atanf(top);
    fov->angleDown = -atanf(bottom);
    if (eye == 0) {
        fov->angleLeft = -atanf(out);
        fov->angleRight = atanf(in);
    } else {
        fov->angleLeft = -atanf(in);
        fov->angleRight = atanf(out);
    }
}

/* An eye as a game with two views gets it: the headset's, or the middle share of its width (view_width). */
static void game_fov(const ps5xr_instance *inst, int eye, XrFovf *fov)
{
    eye_fov(eye, fov);
    if (inst->view_width < 1.0f) {
        fov->angleLeft = atanf(tanf(fov->angleLeft) * inst->view_width);
        fov->angleRight = atanf(tanf(fov->angleRight) * inst->view_width);
    }
}

/* ... and its picture's width in pixels, even */
uint32_t view_px(const ps5xr_instance *inst, uint32_t w)
{
    return inst->view_width < 1.0f ? ((uint32_t)((float)w * inst->view_width) + 1u) & ~1u : w;
}

bool sess_locate_handle(ps5xr_session *s, XrSpace space, XrTime time, xpose *out)
{
    ps5xr_space was;
    ps5xr_space *sp = space_or_gone(s, space, &was); /* the live list first: a destroyed space isn't read */
    if (!sp || sp->session != s) {
        static unsigned said;
        if (said++ < 8)
            XRLOG("frame layer: space %p is not one of this session's spaces", (void *)space);
        return false;
    }
    bool tracked = false;
    sess_space_pose(s, sp, time, out, &tracked, NULL, NULL);
    return true;
}

bool sess_space_stands(ps5xr_session *s, XrSpace space)
{
    ps5xr_space was;
    const ps5xr_space *const sp = space_or_gone(s, space, &was);
    return sp && sp->session == s && !sp->action && sp->ref != XR_REFERENCE_SPACE_TYPE_VIEW;
}

void sess_eye_view(ps5xr_session *s, XrTime time, int eye, xpose *pose, float tan[4])
{
    XrFovf f;
    eye_fov(eye, &f);
    tan[0] = tanf(-f.angleLeft);
    tan[1] = tanf(f.angleRight);
    tan[2] = tanf(f.angleUp);
    tan[3] = tanf(-f.angleDown);
    *pose = pose_of(&sess_head(s, time)->eyes[eye]);
}

/* A quad view's sharp part of an eye (quads.h) at a head sample's time. */
void sess_quad_part(ps5xr_session *s, const head_sample *h, int eye, float tan[4])
{
    const ps5xr_instance *inst = s->inst;
    const quads_plan plan = quads_for(inst->quads, inst->quad_detail);
    uint32_t w, hh;
    psvr2_info hmd;
    XrFovf f;
    eye_fov(eye, &f);
    const float all[4] = {tanf(-f.angleLeft), tanf(f.angleRight), tanf(f.angleUp), tanf(-f.angleDown)};
    psvr2_get_info(&hmd);
    render_size_asked(inst->app_name, hmd.render_w, hmd.render_h, &w, &hh);
    quads_part(tan, all, h->gaze, plan.part, quads_px(w, plan.part), quads_px(hh, plan.part));
}

/* An eye's tangents as a game gets them for this sample: less than a pixel aside while QSSR draws (xr_qssr.c). */
static bool fov_shift(const head_sample *h, float t[4])
{
    if (h->shift[0] == 0.0f && h->shift[1] == 0.0f)
        return false;
    t[0] -= h->shift[0], t[1] += h->shift[0], t[2] += h->shift[1], t[3] -= h->shift[1];
    return true;
}
static XrFovf fov_of(const float t[4]) { return (XrFovf){-atanf(t[0]), atanf(t[1]), atanf(t[2]), -atanf(t[3])}; }

/* The tangents a sharp picture was really drawn for, given the ones the game names (tan) and the view it names (tracker
 * space). Some name others than they drew with (mbucchia's Quad-Views-Foveated found DCS World to): the ones handed out
 * for this frame's time are right then, unless the game shows an older frame again, whose view and tangents agree. */
void sess_quad_drawn(ps5xr_session *s, XrTime time, int eye, xpose view, float tan[4])
{
    head_sample had[8];
    float t[4];
    const head_sample *now = NULL;
    pthread_mutex_lock(&s->frame_lock);
    memcpy(had, s->samples, sizeof had);
    pthread_mutex_unlock(&s->frame_lock);
    for (int i = 0; i < 8; i++)
        if (time && had[i].time == time)
            now = &had[i];
    if (!now)
        return;
    for (int i = -1; i < 8; i++) { /* this frame's first */
        const head_sample *h = i < 0 ? now : &had[i];
        if (!h->time)
            continue;
        sess_quad_part(s, h, eye, t);
        fov_shift(h, t);
        float off = 0;
        for (int k = 0; k < 4; k++)
            off = fmaxf(off, fabsf(t[k] - tan[k]));
        for (int k = 0; k < 3 && i >= 0; k++)
            off = fmaxf(off, fabsf(h->eyes[eye].pos[k] - view.p[k]));
        if (off < 1e-3f)
            return;
    }
    static bool said;
    if (!said) {
        said = true;
        sess_quad_part(s, now, eye, t);
        fov_shift(now, t);
        XRLOG("quad views: the game names another field of view (%.3f %.3f %.3f %.3f) than it was given (%.3f %.3f %.3f "
              "%.3f): the given one is used", (double)tan[0], (double)tan[1], (double)tan[2], (double)tan[3], (double)t[0],
              (double)t[1], (double)t[2], (double)t[3]);
    }
    sess_quad_part(s, now, eye, tan);
    fov_shift(now, tan);
}

/* The upscaler in the game's process asks (core/upscale.h, pc/upscale): what the player wants of it and, for its sharp
 * parts, where in each eye's picture they look; straight ahead when the middle is wanted or the eyes are lost. */
static volatile uint32_t upscale_asked;
bool sess_upscaler(void) { return upscale_asked != 0; }
int32_t sess_upscale(gvr_upscale *a)
{
    if (!a || a->size < sizeof *a)
        return -1;
    if (a->say[0]) {
        a->say[sizeof a->say - 1] = 0;
        XRLOG("upscaler: %s", a->say);
        a->say[0] = 0;
    }
    upscale_asked = 1;
    a->backend = (int32_t)set_value(VRSET_UPSCALER);
    a->where = (int32_t)set_value(VRSET_UPWHERE);
    a->part = a->where == UP_WHOLE ? 1.0f : up_share(a->where, (int)set_value(VRSET_UPPART));
    float look[2] = {0, 0};
    uint32_t w, h;
    psvr2_info hmd;
    psvr2_get_info(&hmd);
    pthread_mutex_lock(&upscale_mu);
    ps5xr_session *s = upscale_session;
    a->running = s && s->running;
    if (a->running && a->where == UP_EYES) {
        const gaze_state g = sess_gaze(s);
        const float on = g.follow * g.follow * (3.0f - 2.0f * g.follow);
        look[0] = g.at[0] * on, look[1] = g.at[1] * on;
    }
    render_size_asked(s ? s->inst->app_name : "", hmd.render_w, hmd.render_h, &w, &h);
    const ps5xr_instance *const narrow = s && !s->quad ? s->inst : NULL;
    if (narrow)
        w = view_px(narrow, w);
    XrFovf fov[2];
    for (int eye = 0; eye < 2; eye++)
        narrow ? game_fov(narrow, eye, &fov[eye]) : eye_fov(eye, &fov[eye]);
    pthread_mutex_unlock(&upscale_mu);
    a->aspect = h ? (float)w / (float)h : 1.0f;
    for (int eye = 0; eye < 2; eye++) {
        const XrFovf f = fov[eye];
        const float l = tanf(-f.angleLeft), r = tanf(f.angleRight), u = tanf(f.angleUp), d = tanf(-f.angleDown);
        a->at[eye][0] = fminf(fmaxf((l + look[0]) / (l + r), 0.0f), 1.0f);
        a->at[eye][1] = fminf(fmaxf((u - look[1]) / (u + d), 0.0f), 1.0f);
    }
    return 0;
}

#ifdef PS5XR_QSSR
int32_t sess_qssr(qssr_ask *a)
{
    if (a && a->size >= sizeof *a && (a->op == QSSR_WATCH || a->op == QSSR_WATCHED)) { /* (on the asking thread) */
        a->result = 0;
        if (a->op == QSSR_WATCH)
            gpustart_watch();
        else if (!gpustart_watched())
            gpustart_now(), a->result = QSSR_E_LATE;
        return a->result;
    }
    if (a && a->size >= sizeof *a && (a->op == QSSR_NEED || a->op == QSSR_MAKE || a->op == QSSR_DRAW) && !a->work)
        a->work = qssr_work(set_value(VRSET_UPWORK)); /* (a changed pick counts from the next picture on) */
    return qssr_answer(a);
}
#endif

/* Once a session, when the head is tracked: how far apart the two eyes the game draws from are, beside the headset's
 * IPD, and where their middle is in the space the game asks in. A world drawn from eyes set wider than the player's
 * looks smaller and nearer, and a menu a game puts a set way from where it thinks the head is moves with that place
 * (Gal*Gun 2 692: "some menus shows too much closer to the player"; its log had the headset's IPD, not this). */
static void sess_views_told(ps5xr_session *s, const ps5xr_space *sp, int tracked, const XrView *views)
{
    if (s->views_told || !tracked)
        return;
    s->views_told = true;
    psvr2_info hi;
    psvr2_get_info(&hi);
    const XrVector3f *a = &views[0].pose.position, *b = &views[1].pose.position;
    const float dx = b->x - a->x, dy = b->y - a->y, dz = b->z - a->z;
    const XrQuaternionf *qa = &views[0].pose.orientation, *qb = &views[1].pose.orientation;
    float dot = fabsf(qa->x * qb->x + qa->y * qb->y + qa->z * qb->z + qa->w * qb->w);
    dot = dot > 1.0f ? 1.0f : dot;
    const char *in = sp->kind == SPACE_ACTION                          ? "a hand's"
                     : sp->ref == XR_REFERENCE_SPACE_TYPE_STAGE          ? "stage"
                     : sp->ref == XR_REFERENCE_SPACE_TYPE_LOCAL_FLOOR_EXT ? "local floor"
                     : sp->ref == XR_REFERENCE_SPACE_TYPE_LOCAL          ? "local"
                     : sp->ref == XR_REFERENCE_SPACE_TYPE_VIEW           ? "view"
                                                                          : "another";
    XRLOG("views: the game's eyes are %.1f mm apart (the headset's IPD %.1f mm), turned %.1f degrees from each other; "
          "their middle is %+.2f m right, %+.2f m up, %+.2f m back in the %s space it asks in",
          (double)(sqrtf(dx * dx + dy * dy + dz * dz) * 1000.0f), (double)(hi.ipd * 1000.0f),
          (double)(2.0f * acosf(dot) * 57.29578f), (double)((a->x + b->x) / 2), (double)((a->y + b->y) / 2),
          (double)((a->z + b->z) / 2), in);
}

static XrResult XRAPI_CALL x_LocateViews(XrSession session, const XrViewLocateInfo *info, XrViewState *state,
                                         uint32_t cap, uint32_t *count, XrView *views)
{
    ps5xr_session *s = sess_get(session);
    if (!s)
        return XR_ERROR_HANDLE_INVALID;
    const bool quad = s->inst->quads && info->viewConfigurationType == XR_VIEW_CONFIGURATION_TYPE_PRIMARY_QUAD_VARJO;
    if (info->viewConfigurationType != XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO && !quad)
        return XR_ERROR_VIEW_CONFIGURATION_TYPE_UNSUPPORTED;
    if (info->displayTime <= 0)
        return XR_ERROR_TIME_INVALID;
    const uint32_t n = quad ? 4 : 2;
    *count = n;
    if (!cap)
        return XR_SUCCESS;
    if (cap < n)
        return XR_ERROR_SIZE_INSUFFICIENT;
    ps5xr_space was;
    ps5xr_space *sp = space_or_gone(s, info->space, &was);
    if (!sp)
        return XR_ERROR_HANDLE_INVALID;
    const head_sample *h = sess_head(s, info->displayTime);
    xpose base;
    bool tracked = false;
    sess_space_pose(s, sp, info->displayTime, &base, &tracked, NULL, NULL);
    const xpose binv = xp_inv(base);
    for (const XrBaseInStructure *c = (const XrBaseInStructure *)info->next; quad && c; c = c->next)
        if (c->type == XR_TYPE_VIEW_LOCATE_FOVEATED_RENDERING_VARJO &&
            !((const XrViewLocateFoveatedRenderingVARJO *)c)->foveatedRenderingActive)
            memset(((head_sample *)h)->gaze, 0, sizeof h->gaze); /* the game wants it in the middle */
    for (int i = 0; i < 2; i++) {
        xpose eye = pose_of(&h->eyes[i]);
        xp_to_xr(xp_mul(binv, eye), &views[i].pose);
        if (!quad)
            game_fov(s->inst, i, &views[i].fov);
        else
            eye_fov(i, &views[i].fov);
        float t[4];
        if (quad) {
            sess_quad_part(s, h, i, t);
            fov_shift(h, t);
            views[2 + i].pose = views[i].pose;
            views[2 + i].fov = fov_of(t);
        } else {
            vk_tangents(&views[i].fov, t);
            if (fov_shift(h, t))
                views[i].fov = fov_of(t);
        }
    }
    state->viewStateFlags = XR_VIEW_STATE_ORIENTATION_VALID_BIT | XR_VIEW_STATE_POSITION_VALID_BIT;
    if (h->tracked)
        state->viewStateFlags |= XR_VIEW_STATE_ORIENTATION_TRACKED_BIT | XR_VIEW_STATE_POSITION_TRACKED_BIT;
    sess_views_told(s, sp, h->tracked, views);
    return XR_SUCCESS;
}

/* -- frames ------------------------------------------------------------------------ */
/* Frame ids for the display times handed out, so xrEndFrame finds its frame. */
static struct { XrTime t; uint64_t frame; uint64_t us; } frame_map[8];
static uint32_t frame_map_next;

/* How many of the last frames (us, a ring that n frames went into) would have missed their refresh with k of them each,
 * played through as sess_cadence paces them: a frame has half a refresh to spare, one that ran over starts the next that
 * much later, and the time left over in the frames after it makes up for it. Past the half refresh it is shown a refresh
 * later. */
uint32_t cadence_late(const float *us, uint32_t n, double refresh_us, int k)
{
    const uint32_t have = n < CADENCE_FRAMES ? n : CADENCE_FRAMES;
    double behind = 0.0;
    uint32_t late = 0;
    for (uint32_t i = 0; i < have; i++) {
        behind += us[(n - have + i) % CADENCE_FRAMES] - k * refresh_us;
        if (behind > refresh_us * 0.5) {
            late++;
            behind -= ceil(behind / refresh_us - 0.5) * refresh_us;
        }
        if (behind < 0.0)
            behind = 0.0;
    }
    return late;
}

/* The share of late frames, over about the last five seconds: one second of nothing but late ones is 15 of 100, and so are
 * two seconds at 19 ms a frame on two refreshes. A place RESIDENT EVIL 7 draws for the first time costs it that much for a
 * second or two, and a share over the last quarter of a second put it on 40 each time (12-28). With made pictures in between
 * (`made`) four late frames in a row are enough: a frame of the game's that comes late leaves none to make them from. */
double cadence_miss(double share, bool late, bool made)
{
    const double one = made ? 0.05 : 0.003;
    return share * (1.0 - one) + (late ? one : 0.0);
}

/* How long a rate that didn't last isn't tried again, us: twice as long each time (`last`: the time before's), up to about a
 * minute; one that lasted half a minute starts over. It began at ten seconds, which RE7 spent at 40 after every new place. */
uint64_t cadence_hold(uint64_t last, bool lasted)
{
    return lasted || !last ? 4000000u : last < 64000000u ? last * 2u : last;
}

/* The fewest refreshes the game keeps up with, `most` when it does with none: a little to spare on average, and at most 6 of
 * 100 frames shown late (more than 15 of 100 end the lock: lock_miss). It was the mean and two deviations, which held RESIDENT
 * EVIL 7's menu at 40 for a few hitches, then the share of frames that fit by themselves, which held its swamp at 40: 15 ms
 * a frame with every tenth one over, all of them on time at 60 (12-28). gpu_us: what the GPU needs a frame, when known. */
int cadence_fit(const float *us, uint32_t n, double gpu_us, double refresh_us, int most)
{
    const uint32_t have = n < CADENCE_FRAMES ? n : CADENCE_FRAMES;
    float sorted[CADENCE_FRAMES];
    double mean = 0.0;
    uint32_t in = 0;
    /* what it needs a frame, the longest twentieth left out: a loading screen's hitches say nothing about the rest */
    for (uint32_t i = 0; i < have; i++) {
        uint32_t at = i;
        for (; at > 0 && sorted[at - 1] > us[i]; at--)
            sorted[at] = sorted[at - 1];
        sorted[at] = us[i];
    }
    for (; in < have - have / 20u; in++)
        mean += sorted[in];
    mean = in ? mean / in : 0.0;
    int k = 1;
    for (; k < most; k++)
        if (gpu_us <= k * refresh_us - 300.0 && mean <= k * refresh_us * 0.97 && cadence_late(us, n, refresh_us, k) * 100u <= have * 6u)
            break;
    return k;
}

/* The same with made pictures in between: nearly every frame (peak_us: the mean and two deviations) has to fit by itself, or a
 * refresh goes without its picture (12-28: by cadence_fit, 60 of the game's got 35 made ones a second, where 40 got 71). */
int cadence_fit_made(double peak_us, double gpu_us, double refresh_us)
{
    const int k = (int)ceil(((gpu_us > peak_us ? gpu_us : peak_us) + 300.0) / refresh_us);
    return k < 1 ? 1 : k;
}

/* Cadence lock, as Astro Bot runs on PS VR2: the game renders 60 frames a
 * second and Hmd2 shows each on two 120 Hz refreshes, reprojecting the head
 * pose for the second. A PC game that can't hold 60 here (RE7: 35 to 60) puts
 * its frames on two refreshes, then three, then two, so the picture judders
 * even though the head turns smoothly. Locked, each frame starts n refreshes
 * after the last (120 Hz: n = 2 is 60 fps, 3 is 40), timed on the headset's
 * own vblanks to be ready half a refresh before its display, and Hmd2
 * reprojects the refreshes in between. lock = auto takes the fastest n that
 * the game keeps up with (cadence_fit; locking after it has for 1 s,
 * going faster after 2 s), and takes a slower one, or runs free for 5 s when there is none, when more than 15% of
 * frames miss; a game slower than 40 fps runs free. lock = <fps> holds one
 * rate. Off in the half-rate mode (Hmd2 paces that itself) and for a game
 * that keeps up with the refresh. */
static void sess_cadence(ps5xr_session *s, uint64_t latency)
{
    const float hz = psvr2_refresh_hz();
    uint64_t vc = 0, vt = 0;
    const bool made = frames_wanted(); /* the refreshes between get pictures of their own (xr_frames.h) */
    if ((s->lock_fps == 0.0f && !made) || psvr2_frame_hz() != hz || psvr2_vblank(&vc, &vt) != 0) {
        s->lock_n = 1;
        return;
    }
    const double nominal = 1001000.0 / hz;
    if (!s->vb_count0 || vc < s->vb_count0) {
        s->vb_count0 = vc;
        s->vb_time0 = vt;
    } else if (vc - s->vb_count0 >= (uint64_t)hz) {
        const double p = (double)(vt - s->vb_time0) / (double)(vc - s->vb_count0);
        if (fabs(p - nominal) < nominal * 0.02)
            s->refresh_us = p;
        else
            s->vb_count0 = 0;
    }
    const double P = s->refresh_us > 0.0 ? s->refresh_us : nominal;
    const uint64_t now = psvr2_now_us();
    const int n_max = made ? frames_most() : hz > 100.0f ? 3 : 2, n_set = made ? (int)set_value(VRSET_FRAMES) : 0;
    if (frames_on())
        frames_clock(&vt); /* the beat its pictures are shown on */
    int want;
    if (n_set > 1) {
        want = n_set < n_max ? n_set : n_max;
    } else if (s->lock_fps > 0.0f) {
        want = (int)lround(hz / s->lock_fps);
        want = want < 1 ? 1 : want > 4 ? 4 : want;
    } else if (made && s->lock_n > 1 && s->lock_n < n_max && s->lock_miss > 0.15) {
        XRLOG("pace: %.0f%% of frames missed their refresh: one more for each", s->lock_miss * 100.0);
        s->lock_free_until = now + 5000000;
        want = s->lock_n + 1;
    } else if (s->lock_n > 1 && s->lock_miss > 0.15) {
        /* the game can't hold it: the next slower rate if it keeps up with that, else it runs free, and stays free a while */
        XRLOG("pace: %.0f%% of frames missed their refresh", s->lock_miss * 100.0);
        s->lock_free_until = now + 5000000;
        want = cadence_fit(s->busy_last, s->busy_n, frames_on() ? frames_cost_us() * 1.1 : 0.0, P, n_max + 1);
        want = want <= s->lock_n ? s->lock_n + 1 : want;
        if (want > n_max)
            want = 1;
        s->lock_pending = want;
    } else {
        /* refreshes nearly all of the game's frames fit; a lock only ends on misses */
        const double gpu = frames_on() ? frames_cost_us() * 1.1 : 0.0;
        const int fit = made ? cadence_fit_made(s->busy_peak_us, gpu, P) : cadence_fit(s->busy_last, s->busy_n, gpu, P, n_max + 1);
        if (s->lock_n > 1)
            want = fit < s->lock_n && now >= s->lock_free_until ? fit : s->lock_n;
        else
            want = fit <= n_max && now >= s->lock_free_until ? fit : 1;
        /* a new cadence has to hold first: 1 s to lock, 2 s to go faster */
        if (want != s->lock_n) {
            if (want != s->lock_pending) {
                s->lock_pending = want;
                s->lock_room_since = now;
            }
            if (now - s->lock_room_since < (s->lock_n > 1 ? 2000000u : 1000000u))
                want = s->lock_n;
        } else {
            s->lock_pending = want;
        }
    }
    if (want != s->lock_n) {
        XRLOG("pace: %s (game %.1f ms a frame, peak %.1f; refresh %.3f ms)",
              want > 1 ? "locked" : "unlocked", s->busy_est_us / 1000.0, s->busy_peak_us / 1000.0, P / 1000.0);
        if (want > 1)
            XRLOG("pace: each frame on %d refreshes, %.1f fps", want, 1e6 / (P * want));
        /* Some of the work is only seen at the faster rate (turbo: the GPU's). One that didn't last isn't tried again for a
         * while, each time twice as long; one that lasted half a minute starts over with that. */
        if (made) { /* only one that ended within 8 s */
            if (want < s->lock_n) {
                s->lock_faster_at = now;
            } else if (s->lock_faster_at && now - s->lock_faster_at < 8000000 && frames_on()) {
                s->lock_hold = s->lock_hold ? (s->lock_hold < 80000000 ? s->lock_hold * 2 : s->lock_hold) : 10000000;
                if (s->lock_free_until < now + s->lock_hold)
                    s->lock_free_until = now + s->lock_hold;
                s->lock_faster_at = 0;
            }
        } else if (want == 1 || (s->lock_n > 1 && want > s->lock_n)) {
            const bool lasted = s->lock_faster_at && now - s->lock_faster_at > 30000000;
            s->lock_hold = cadence_hold(s->lock_hold, lasted);
            if (want > 1 && s->lock_free_until < now + s->lock_hold)
                s->lock_free_until = now + s->lock_hold;
        } else {
            s->lock_faster_at = now;
        }
        s->lock_n = want;
        s->lock_display_us = 0;
        s->lock_room_since = 0;
        s->lock_miss = 0.0;
    }
    if (s->lock_n < 2)
        return;
    /* Start lead before the refresh this frame is for: the game's time and
     * the flip latency (need), plus half a refresh to spare either way. A
     * game running late uses the spare; past it, the frame takes the next
     * refresh still in reach. */
    const double need = s->busy_est_us + (double)latency + (frames_on() ? frames_cost_us() : 0.0), lead = need + P * 0.5;
    double target = s->lock_display_us ? (double)s->lock_display_us + s->lock_n * P : (double)now + lead;
    target = (double)vt + floor((target - (double)vt) / P + 0.5) * P;
    const bool late = target - need < (double)now;
    if (late) {
        target = (double)vt + ceil(((double)now + need - (double)vt) / P) * P;
        if (s->lock_display_us)
            s->lock_late++;
    }
    if (s->lock_display_us)
        s->lock_miss = cadence_miss(s->lock_miss, late, made);
    s->lock_display_us = (uint64_t)target;
    const double start = target - lead;
    if (start > (double)now) {
        uint64_t nap = (uint64_t)(start - (double)now);
        if (nap > (uint64_t)(4 * P))
            nap = (uint64_t)(4 * P);
        sceKernelUsleep((unsigned)nap);
        s->tm_nap += nap;
    }
}

/* "A subsequent xrWaitFrame call must block until the previous frame has been begun with xrBeginFrame" (OpenXR). Unreal
 * 5.5 counts on it: its game thread asks for the next frame as soon as it can, and only this holds it to the thread
 * that draws. Not held, it was two frames ahead: PS5XR took the frame still being drawn for abandoned and gave Hmd2 the
 * last picture in its place, so Hmd2 refused the real one, every one of them, and the headset kept an old picture from
 * an old head pose (Into the Radius 2 765: "handed 624 again 312 err 312", "flickering and picture in vr is upside
 * down"; tests/pc/test_frame_order.c). A game that waits and begins on one thread is never held: nobody else could
 * begin the frame. A second is the most it takes, so a game that stops drawing for longer goes on as before; three such
 * in a row and it isn't held again (a game that never begins some of its frames). */
#define BEGIN_WAIT_US 1000000
static ps5xr_session *wait_for_begin(XrSession session, ps5xr_session *s)
{
    if (!__atomic_load_n(&s->unbegun, __ATOMIC_ACQUIRE) || !s->begin_known || s->begin_late >= 3 ||
        pthread_equal(s->begin_thread, pthread_self()))
        return s;
    const uint64_t from = psvr2_now_us();
    uint64_t held = 0;
    uint32_t left = 1;
    while (s && s->running && left && held < BEGIN_WAIT_US) {
        sceKernelUsleep(200);
        held = psvr2_now_us() - from;
        s = sess_get(session); /* it may be gone by now */
        left = s ? __atomic_load_n(&s->unbegun, __ATOMIC_ACQUIRE) : 0;
    }
    if (!s)
        return NULL;
    s->tm_held += held;
    static bool said;
    static unsigned late;
    if (!said) {
        said = true;
        XRLOG("frames: the game asks for the next frame before the one before has begun (another thread draws): held until "
              "it has, %.1f ms this time", held / 1000.0);
    }
    if (!left) {
        s->begin_late = 0;
    } else if (s->running) {
        s->begin_late++;
        if (late++ < 8)
            XRLOG("frames: %u frame(s) not begun %.0f ms after the game asked for the next one (frame %lu): %s", left,
                  held / 1000.0, (unsigned long)s->frame_id + 1, s->begin_late >= 3 ? "not held again" : "it goes on");
    }
    return s;
}

static XrResult x_WaitFrame_body(XrSession session, const XrFrameWaitInfo *wait, XrFrameState *fs)
{
    (void)wait;
    ps5xr_session *s = sess_get(session);
    if (!s)
        return XR_ERROR_HANDLE_INVALID;
    if (!s->running)
        return XR_ERROR_SESSION_NOT_RUNNING;
    s = wait_for_begin(session, s);
    if (!s)
        return XR_ERROR_HANDLE_INVALID;
    if (!s->running)
        return XR_ERROR_SESSION_NOT_RUNNING;
    const uint64_t t_in = psvr2_now_us();
    sess_recenter_checks(s, t_in);
    if (s->tm_end_out && t_in > s->tm_end_out && t_in - s->tm_end_out < 200000)
        s->busy_cur_us += (double)(t_in - s->tm_end_out);
    const float hz = psvr2_frame_hz();
    const uint64_t period = (uint64_t)(1e6f / hz);
    const uint64_t latency = psvr2_refresh_hz() > 100 ? 4160 : 5555;
    sess_cadence(s, frames_on() ? frames_way_us(latency) : latency);
    uint64_t disp = 0;
    const uint64_t frame = s->frame_id + 1;
    if (frames_on())
        disp = frames_wait(s, s->refresh_us > 0.0 ? s->refresh_us : 1001000.0 / (double)psvr2_refresh_hz(), latency);
    else if (psvr2_begin_frame(frame, &disp) != 0)
        disp = psvr2_now_us() + period + latency;
    s->frame_id = frame;
    if (s->lock_n > 1 && s->lock_display_us && !frames_on()) {
        static uint32_t logged;
        if (logged < 8 || frame % 900 == 0) {
            logged++;
            XRLOG("pace: frame %lu: Hmd2 predicts %+ld us from its locked refresh", (unsigned long)frame,
                  (long)(disp - s->lock_display_us));
        }
    }
    /* Pace: a game with time to spare wakes a period plus the flip latency
     * before the display time, so the frame is rendered just in time and not
     * queued. One that needs most of the period (its measured cost) is not
     * held at all: a nap there only loses frames (RE7 at 16 ms of work ran
     * 18 ms frames). */
    const uint64_t now = psvr2_now_us();
    uint64_t lead = period + latency + 1500;
    if (frames_on() && (uint64_t)frames_need_us(s, latency) + 500 > lead) /* turbo: the GPU's part comes after it */
        lead = (uint64_t)frames_need_us(s, latency) + 500;
    const bool slack = s->lock_n < 2 && s->busy_est_us * 1.25 < (double)period * 0.8;
    const uint64_t due = disp - (frames_on() ? frames_delay_us() : 0); /* its made pictures' time isn't the game's to sleep through */
    if (slack && due > now + lead) {
        uint64_t nap = due - lead - now;
        if (nap > 3 * period)
            nap = 3 * period;
        sceKernelUsleep((unsigned)nap);
        s->tm_nap += nap;
    }
    s->frame_display_us = disp;
    s->frame_display = us_to_xr(disp);
    frame_map[frame_map_next].t = s->frame_display;
    frame_map[frame_map_next].frame = frame;
    frame_map[frame_map_next].us = disp;
    frame_map_next = (frame_map_next + 1) % 8;
    sess_turn(s, s->frame_display, disp);
    fs->predictedDisplayTime = s->frame_display;
    fs->predictedDisplayPeriod = (XrDuration)period * 1000;
    if (s->state == XR_SESSION_STATE_READY) {
        sess_set_state(s, XR_SESSION_STATE_SYNCHRONIZED);
        sess_set_state(s, XR_SESSION_STATE_VISIBLE);
        sess_set_state(s, XR_SESSION_STATE_FOCUSED);
    }
    fs->shouldRender = s->state == XR_SESSION_STATE_VISIBLE || s->state == XR_SESSION_STATE_FOCUSED;
    s->wait_thread = pthread_self();
    __atomic_add_fetch(&s->unbegun, 1, __ATOMIC_RELEASE);
    s->tm_wait_ret = psvr2_now_us();
    s->tm_wait += s->tm_wait_ret - t_in;
    /* fps for the debug server */
    if (!s->fps_t0)
        s->fps_t0 = now;
    s->fps_n++;
    if (now - s->fps_t0 >= 1000000) {
        s->fps = s->fps_n * 1e6 / (double)(now - s->fps_t0);
        s->fps_t0 = now;
        s->fps_n = 0;
    }
    return XR_SUCCESS;
}

static XrResult XRAPI_CALL x_WaitFrame(XrSession session, const XrFrameWaitInfo *wait, XrFrameState *fs)
{
    render_probe_call(PROBE_CALL_WAIT, 0, 0);
    cost_at(FC_WAIT_IN);
    prof_here(PROF_WAIT);
    const XrResult rc = x_WaitFrame_body(session, wait, fs);
    cost_at(FC_WAIT_OUT);
    render_probe_call(PROBE_CALL_WAIT, 1, rc);
    return rc;
}

static XrResult x_BeginFrame_body(XrSession session, const XrFrameBeginInfo *info)
{
    (void)info;
    ps5xr_session *s = sess_get(session);
    if (!s)
        return XR_ERROR_HANDLE_INVALID;
    if (!s->running)
        return XR_ERROR_SESSION_NOT_RUNNING;
    if (!__atomic_load_n(&s->unbegun, __ATOMIC_ACQUIRE))
        return XR_ERROR_CALL_ORDER_INVALID;
    s->begin_thread = pthread_self();
    s->begin_known = true;
    /* an xrWaitFrame held for this goes on. A thread that waited more than once begins the last of those. */
    if (pthread_equal(s->wait_thread, s->begin_thread))
        __atomic_store_n(&s->unbegun, 0, __ATOMIC_RELEASE);
    else
        __atomic_sub_fetch(&s->unbegun, 1, __ATOMIC_RELEASE);
    /* A frame begun again over a discarded one gets a new begin timestamp too. */
    vk_frame_begin(s);
    if (s->begun)
        return XR_FRAME_DISCARDED;
    s->begun = true;
    return XR_SUCCESS;
}

static XrResult XRAPI_CALL x_BeginFrame(XrSession session, const XrFrameBeginInfo *info)
{
    render_probe_call(PROBE_CALL_BEGIN, 0, 0);
    cost_at(FC_BEGIN_IN);
    const XrResult rc = x_BeginFrame_body(session, info);
    cost_at(FC_BEGIN_OUT);
    render_probe_call(PROBE_CALL_BEGIN, 1, rc);
    return rc;
}

static XrResult end_frame(ps5xr_session *s, const XrFrameEndInfo *info);

static XrResult x_EndFrame_body(XrSession session, const XrFrameEndInfo *info)
{
    ps5xr_session *s = sess_get(session);
    if (!s)
        return XR_ERROR_HANDLE_INVALID;
    if (!s->running)
        return XR_ERROR_SESSION_NOT_RUNNING;
    if (!s->begun)
        return XR_ERROR_CALL_ORDER_INVALID;
    if (info->displayTime <= 0)
        return XR_ERROR_TIME_INVALID;
    if (info->environmentBlendMode != XR_ENVIRONMENT_BLEND_MODE_OPAQUE)
        return XR_ERROR_ENVIRONMENT_BLEND_MODE_UNSUPPORTED;
    s->begun = false;
    {
        /* which kinds of layers this frame has (bit per type: projection, quad, cylinder, ...) and how many */
        uint32_t kinds = 0;
        for (uint32_t i = 0; i < info->layerCount && i < MAX_LAYERS; i++)
            if (info->layers[i])
                kinds |= 1u << ((uint32_t)info->layers[i]->type % 31u);
        if (!info->layerCount)
            s->lay_empty++;
        else if (s->tm_n && (info->layerCount != s->lay_prev || kinds != s->lay_kinds_prev))
            s->lay_changed++;
        s->lay_prev = info->layerCount, s->lay_kinds_prev = kinds;
    }
    const uint64_t t_in = psvr2_now_us();
    XrResult r = end_frame(s, info);
    if (XR_FAILED(r))
        s->lay_refused++;
    const uint64_t t_out = psvr2_now_us();
    if (s->tm_wait_ret && t_in > s->tm_wait_ret) {
        s->tm_app += t_in - s->tm_wait_ret;
        /* the game's own time per frame, our waits left out */
        const double busy = s->busy_cur_us + (double)(t_out - s->tm_wait_ret);
        s->busy_est_us = s->busy_est_us ? s->busy_est_us * 0.9 + busy * 0.1 : busy;
        const double d = busy - s->busy_est_us;
        s->busy_var = s->busy_var * 0.95 + d * d * 0.05;
        /* nearly all frames are under this: the mean plus two deviations */
        s->busy_peak_us = s->busy_est_us + 2.0 * sqrt(s->busy_var);
        s->busy_last[s->busy_n++ % CADENCE_FRAMES] = (float)busy;
        gpustart_cost(busy, 2.0 * 0.98 * 1001000.0 / (double)psvr2_refresh_hz()); /* 60 at the headset's 120 */
    }
    s->busy_cur_us = 0;
    s->tm_end_out = t_out;
    s->tm_end += t_out - t_in;
    s->tm_n++;
    s->perf.app_cpu_ms = s->tm_wait_ret && t_in > s->tm_wait_ret ? (float)((t_in - s->tm_wait_ret) / 1000.0) : 0;
    s->perf.comp_cpu_ms = (float)((t_out - t_in) / 1000.0);
    psvr2_stats st;
    psvr2_get_stats(&st);
    const uint64_t missed = st.late + st.repeated;
    s->perf.dropped = s->perf.missed0 && missed >= s->perf.missed0 ? (uint32_t)(missed - s->perf.missed0) : 0;
    s->perf.missed0 = missed;
    if (!s->tm_t0)
        s->tm_t0 = t_out;
    if (t_out - s->tm_t0 >= 5000000 && s->tm_n) {
        const double n = (double)s->tm_n;
        s->tm_last[0] = (float)(s->tm_wait / n / 1000.0);
        s->tm_last[1] = (float)(s->tm_app / n / 1000.0);
        s->tm_last[2] = (float)(s->tm_end / n / 1000.0);
        s->tm_last[3] = (float)((t_out - s->tm_t0) / n / 1000.0);
        float pc[4];
        psvr2_take_pace(pc);
        char held[48] = "";
        if (s->tm_held)
            snprintf(held, sizeof held, "; held for xrBeginFrame %.1f", s->tm_held / n / 1000.0);
        XRLOG("frame timing: %.1f fps, per frame %.1f ms: in xrWaitFrame %.1f (begin nap %.1f, BeginFrame %.1f, "
              "wait nap %.1f), app %.1f, xrEndFrame %.1f; display ahead %.1f, step %.1f; cost %.1f; lock %d, late %u%s",
              1000.0 / s->tm_last[3], (double)s->tm_last[3], (double)s->tm_last[0], (double)pc[0], (double)pc[1],
              s->tm_nap / n / 1000.0, (double)s->tm_last[1], (double)s->tm_last[2], (double)pc[2], (double)pc[3],
              s->busy_est_us / 1000.0, s->lock_n, s->lock_late, held);
        /* every minute, the title's libc heap beside the console's direct memory (psvr2_libc_heap: Earth 416) */
        if (s->tm_reports++ % 12 == 0) {
            uint64_t in_use = 0, most = 0, system = 0;
            if (psvr2_libc_heap(&in_use, &most, &system) == 0)
                XRLOG("memory: libc heap %.1f MB in use (most %.1f), %.1f MB from the system; direct memory's largest "
                      "free block %llu MB", in_use / 1048576.0, most / 1048576.0, system / 1048576.0,
                      (unsigned long long)(psvr2_direct_largest_free() >> 20));
        }
        if (s->lay_changed || s->lay_empty || s->lay_refused)
            XRLOG("frame layers: %u frames changed their layers from the frame before, %u had none (the last picture "
                  "repeated), %u refused; last %u layers", s->lay_changed, s->lay_empty, s->lay_refused, s->lay_prev);
        s->lay_changed = s->lay_empty = s->lay_refused = 0;
        s->tm_wait = s->tm_app = s->tm_end = s->tm_n = s->tm_nap = s->tm_held = 0;
        s->lock_late = 0;
        s->tm_t0 = t_out;
    }
    return r;
}

static XrResult XRAPI_CALL x_EndFrame(XrSession session, const XrFrameEndInfo *info)
{
    render_probe_call(PROBE_CALL_END, 0, 0);
    cost_at(FC_END_IN);
    prof_here(PROF_END);
    const XrResult rc = x_EndFrame_body(session, info);
    cost_at(FC_END_OUT);
    render_probe_call(PROBE_CALL_END, 1, rc);
    return rc;
}

static XrResult end_frame(ps5xr_session *s, const XrFrameEndInfo *info)
{
    /* The Hmd2 frame this is. One ended without an image still has to be
     * submitted (psvr2_repeat_frame), or it holds its place in Hmd2's queue. */
    uint64_t frame = s->frame_id, disp_us = xr_to_us(info->displayTime);
    for (int i = 0; i < 8; i++)
        if (frame_map[i].t == info->displayTime) {
            frame = frame_map[i].frame;
            disp_us = frame_map[i].us;
        }
    if (!info->layerCount) {
        if (!frames_on()) /* its thread shows the last one again by itself */
            psvr2_repeat_frame(frame);
        return XR_SUCCESS;
    }
    if (info->layerCount > MAX_LAYERS)
        return XR_ERROR_LAYER_LIMIT_EXCEEDED;
    for (uint32_t i = 0; i < info->layerCount; i++)
        if (!info->layers[i])
            return XR_ERROR_LAYER_INVALID;
    int buf = -1;
    float tl[4], tr[4];
    xpose views[2];
    XrSpace view_space = XR_NULL_HANDLE;
    XrResult r = vk_compose(s, info, &buf, tl, tr, views, &view_space);
    if (XR_FAILED(r) || buf < 0) {
        if (frames_on())
            frames_drop();
        else
            psvr2_repeat_frame(frame);
        return XR_FAILED(r) ? r : XR_SUCCESS;
    }
    /* The head pose this frame was rendered with. */
    const head_sample *h = sess_head(s, info->displayTime);
    psvr2_pose dev = h->device;
    /* If the app's views are not the ones located for that time, take the
     * device pose from its left view instead (one eye at a time: from the eye it drew last). */
    const int v = s->turns_now ? s->turns.last : 0;
    ps5xr_space was;
    ps5xr_space *sp = space_or_gone(s, view_space, &was);
    if (sp) {
        xpose base;
        bool tracked;
        sess_space_pose(s, sp, info->displayTime, &base, &tracked, NULL, NULL);
        xpose left = xp_mul(base, views[v]);
        const xpose eye0 = pose_of(&h->eyes[v]);
        float dpos = fabsf(left.p[0] - eye0.p[0]) + fabsf(left.p[1] - eye0.p[1]) + fabsf(left.p[2] - eye0.p[2]);
        float dq = fabsf(left.q[0] * eye0.q[0] + left.q[1] * eye0.q[1] + left.q[2] * eye0.q[2] + left.q[3] * eye0.q[3]);
        if (dpos > 0.002f || dq < 0.99999f) {
            /* device = left * inv(eye0) * device */
            xpose d = xp_mul(xp_mul(left, xp_inv(eye0)), pose_of(&h->device));
            memcpy(dev.pos, d.p, 12);
            memcpy(dev.quat, d.q, 16);
        }
    }
    /* only when the backend captures the TV: a frame the TV didn't take is not what a capture
     * shows, so the backend keeps the last one (the console skipped 1 in 7 for no free image) */
    if (frames_on()) {
        const float tan[2][4] = {{tl[0], tl[1], tl[2], tl[3]}, {tr[0], tr[1], tr[2], tr[3]}};
        float eyes[2][4]; /* that head's eyes */
        const xpose to = xp_mul(s->out_eye[v], xp_inv(pose_of(&h->eyes[v])));
        for (int e = 0; e < 2; e++)
            memcpy(eyes[e], s->turns_now ? xp_mul(to, pose_of(&h->eyes[e])).q : s->out_eye[e].q, sizeof eyes[e]);
        frames_put(s, buf, disp_us, &dev, eyes, tan);
    } else if (tv_present(s, buf) < 0)
        psvr2_repeat_frame(frame);
    else
        psvr2_submit(buf, frame, disp_us, &dev, tl, tr);
    s->shown_index = buf;
    s->frames_ended++;
    set_frame();
    render_probe_frame(s->frames_ended);
    /* what this launch costs, for the next one's output size (output_learn): after 10 s, with GPU times */
    const uint64_t now_us = psvr2_now_us();
    if (!s->out_cost.t0)
        s->out_cost.t0 = now_us;
    /* Turbo too (Fallout 4 VR, 12-29: nothing was learned with it on). Not while pictures are made between the game's or
     * its eyes take turns: that work is on the GPU beside the game's, and a frame isn't a whole one */
    if (!frames_wanted() && s->out_cost.last && now_us - s->out_cost.t0 > 10000000 && s->perf.app_gpu_ms > 0.0f &&
        s->perf.comp_gpu_ms > 0.0f && now_us - s->out_cost.last < 100000) {
        s->out_cost.app_ms += s->perf.app_gpu_ms;
        s->out_cost.comp_ms += s->perf.comp_gpu_ms;
        s->out_cost.frame_ms += (double)(now_us - s->out_cost.last) / 1000.0;
        s->out_cost.n++;
        s->out_part.app_ms += s->perf.app_gpu_ms;
        s->out_part.comp_ms += s->perf.comp_gpu_ms;
        s->out_part.frame_ms += (double)(now_us - s->out_cost.last) / 1000.0;
        /* and the output's size, by parts of 1500 frames: it was only learned at a clean xrDestroySession */
        if (++s->out_part.n == 1500) {
            if (output_learns(s))
                s->out_part.least =
                    output_learn(s->inst->app_name, s->out_scale, s->out_part.app_ms / 1500.0, s->out_part.comp_ms / 1500.0,
                                 s->out_part.frame_ms / 1500.0, 1000.0 / psvr2_refresh_hz(), s->out_part.least, true);
            s->out_part.app_ms = s->out_part.comp_ms = s->out_part.frame_ms = 0.0;
            s->out_part.n = 0;
        }
        /* the speed learner while the game runs (at 600 counted frames, then every 3000), not only at a clean
         * xrDestroySession: players close a game from the system, which never ends its session, so Moss II (441:
         * 33-41 fps, 29 ms a frame at 3400x3468) launched at the same size every time and nothing was learned */
        if (s->out_cost.n == 600 || (s->out_cost.n > 600 && !(s->out_cost.n % 3000)))
            render_learn_speed(s->inst->app_name, s->out_cost.app_ms / (double)s->out_cost.n,
                               s->out_cost.comp_ms / (double)s->out_cost.n, s->out_cost.frame_ms / (double)s->out_cost.n,
                               psvr2_refresh_hz() > 0.0f ? 1000.0 / psvr2_refresh_hz() : 0.0);
    }
    s->out_cost.last = now_us;
    return XR_SUCCESS;
}

/* -- refresh rate (XR_FB_display_refresh_rate) ---------------------------------- */
static XrResult XRAPI_CALL x_EnumerateDisplayRefreshRatesFB(XrSession session, uint32_t cap, uint32_t *count, float *rates)
{
    if (!sess_get(session))
        return XR_ERROR_HANDLE_INVALID;
    static const float all[2] = {60.0f, 120.0f}; /* refresh_mode: the headset runs at 120 either way */
    *count = 2;
    if (!cap)
        return XR_SUCCESS;
    if (cap < 2)
        return XR_ERROR_SIZE_INSUFFICIENT;
    memcpy(rates, all, sizeof all);
    return XR_SUCCESS;
}

static XrResult XRAPI_CALL x_GetDisplayRefreshRateFB(XrSession session, float *rate)
{
    ps5xr_session *s = sess_get(session);
    if (!s)
        return XR_ERROR_HANDLE_INVALID;
    *rate = s->mode == PSVR2_MODE_90 ? 90.0f : s->mode == PSVR2_MODE_120 ? 120.0f : 60.0f;
    return XR_SUCCESS;
}

static XrResult XRAPI_CALL x_RequestDisplayRefreshRateFB(XrSession session, float rate)
{
    ps5xr_session *s = sess_get(session);
    if (!s)
        return XR_ERROR_HANDLE_INVALID;
    int mode;
    if (rate == 0.0f) /* the runtime's own choice: what it is */
        mode = s->mode;
    else if (rate > 115 && rate < 125)
        mode = PSVR2_MODE_120;
    else if (rate > 55 && rate < 95) /* 72, 80 and 90 aren't offered, and a game that asks all the same gets 60 */
        mode = PSVR2_MODE_120_HALF;
    else
        return XR_ERROR_DISPLAY_REFRESH_RATE_UNSUPPORTED_FB;
    float from = 0;
    x_GetDisplayRefreshRateFB(session, &from);
    if (s->out_started && mode != s->mode) {
        /* A live switch wedged Hmd2 (LESSONS): the rate is the game's to choose before its first
         * frame, and stays for the session after that. */
        XRLOG("session: refresh %.0f asked for after the headset started: kept at %.0f", (double)rate,
              (double)from);
        return XR_SUCCESS;
    }
    s->mode = mode;
    float to = 0;
    x_GetDisplayRefreshRateFB(session, &to);
    XRLOG("session: refresh %.0f asked for: the game runs on %.0f, the headset at %.0f", (double)rate, (double)to,
          mode == PSVR2_MODE_90 ? 90.0 : 120.0);
    XrEventDataDisplayRefreshRateChangedFB e = {XR_TYPE_EVENT_DATA_DISPLAY_REFRESH_RATE_CHANGED_FB};
    e.fromDisplayRefreshRate = from;
    e.toDisplayRefreshRate = to;
    inst_push_event(s->inst, &e, sizeof e);
    return XR_SUCCESS;
}

/* -- XR_EXT_hand_tracking --------------------------------------------------------- */
static XrResult XRAPI_CALL x_CreateHandTrackerEXT(XrSession session, const XrHandTrackerCreateInfoEXT *info,
                                                  XrHandTrackerEXT *out)
{
    ps5xr_session *s = sess_get(session);
    if (!s)
        return XR_ERROR_HANDLE_INVALID;
    if (!info || info->type != XR_TYPE_HAND_TRACKER_CREATE_INFO_EXT || !out)
        return XR_ERROR_VALIDATION_FAILURE;
    if (!psvr2_hands_supported())
        return XR_ERROR_FEATURE_UNSUPPORTED;
    if (info->handJointSet != XR_HAND_JOINT_SET_DEFAULT_EXT)
        return XR_ERROR_VALIDATION_FAILURE;
    ps5xr_hand_tracker *h = calloc(1, sizeof *h);
    if (!h)
        return XR_ERROR_OUT_OF_MEMORY;
    h->magic = MAGIC_HANDTRACKER;
    h->session = s;
    h->side = info->hand == XR_HAND_RIGHT_EXT ? 1 : 0;
    if (s->hand_trackers++ == 0)
        psvr2_hands_enable(1); /* the first tracker opens the cameras */
    *out = (XrHandTrackerEXT)h;
    XRLOG("hand tracker created (%s)", h->side ? "right" : "left");
    return XR_SUCCESS;
}

static XrResult XRAPI_CALL x_DestroyHandTrackerEXT(XrHandTrackerEXT handle)
{
    ps5xr_hand_tracker *h = (ps5xr_hand_tracker *)handle;
    if (!h || h->magic != MAGIC_HANDTRACKER)
        return XR_ERROR_HANDLE_INVALID;
    if (--h->session->hand_trackers == 0)
        psvr2_hands_enable(0);
    h->magic = 0;
    free(h);
    return XR_SUCCESS;
}

static XrResult XRAPI_CALL x_LocateHandJointsEXT(XrHandTrackerEXT handle, const XrHandJointsLocateInfoEXT *info,
                                                 XrHandJointLocationsEXT *locations)
{
    ps5xr_hand_tracker *h = (ps5xr_hand_tracker *)handle;
    if (!h || h->magic != MAGIC_HANDTRACKER)
        return XR_ERROR_HANDLE_INVALID;
    if (!info || info->type != XR_TYPE_HAND_JOINTS_LOCATE_INFO_EXT || !locations ||
        locations->type != XR_TYPE_HAND_JOINT_LOCATIONS_EXT)
        return XR_ERROR_VALIDATION_FAILURE;
    if (locations->jointCount != XR_HAND_JOINT_COUNT_EXT)
        return XR_ERROR_VALIDATION_FAILURE;
    ps5xr_session *s = h->session;
    XrHandJointVelocitiesEXT *vels = NULL;
    for (XrBaseOutStructure *n = (XrBaseOutStructure *)locations->next; n; n = n->next)
        if (n->type == XR_TYPE_HAND_JOINT_VELOCITIES_EXT)
            vels = (XrHandJointVelocitiesEXT *)n;
    psvr2_hand hand;
    ps5xr_space *bs = space_get(info->baseSpace);
    xpose base;
    bool btracked = false;
    if (!bs || !sess_space_pose(s, bs, info->time, &base, &btracked, NULL, NULL) ||
        !psvr2_hand_joints(h->side, xr_to_us(info->time), &hand)) {
        locations->isActive = XR_FALSE;
        for (uint32_t i = 0; i < locations->jointCount; i++) {
            locations->jointLocations[i].locationFlags = 0;
            if (vels)
                vels->jointVelocities[i].velocityFlags = 0;
        }
        return XR_SUCCESS;
    }
    xpose binv = xp_inv(base);
    locations->isActive = XR_TRUE;
    for (uint32_t i = 0; i < locations->jointCount; i++) {
        xpose rel = xp_mul(binv, pose_of(&hand.joint[i])); /* joints are in tracker space */
        xp_to_xr(rel, &locations->jointLocations[i].pose);
        locations->jointLocations[i].radius = hand.radius[i];
        locations->jointLocations[i].locationFlags =
            XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | XR_SPACE_LOCATION_POSITION_VALID_BIT |
            (btracked ? XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT | XR_SPACE_LOCATION_POSITION_TRACKED_BIT : 0);
        if (vels) {
            vels->jointVelocities[i].velocityFlags = 0; /* libSceVrHand gives no per-joint velocity */
            memset(&vels->jointVelocities[i].linearVelocity, 0, sizeof(XrVector3f));
            memset(&vels->jointVelocities[i].angularVelocity, 0, sizeof(XrVector3f));
        }
    }
    return XR_SUCCESS;
}

/* OpenXR 1.1: several spaces at once, each as xrLocateSpace would, velocities too when asked. */
static XrResult XRAPI_CALL x_LocateSpaces(XrSession session, const XrSpacesLocateInfo *info, XrSpaceLocations *out)
{
    if (!sess_get(session))
        return XR_ERROR_HANDLE_INVALID;
    if (!info || !out || info->type != XR_TYPE_SPACES_LOCATE_INFO || out->type != XR_TYPE_SPACE_LOCATIONS ||
        out->locationCount != info->spaceCount)
        return XR_ERROR_VALIDATION_FAILURE;
    XrSpaceVelocities *vels = NULL;
    for (XrBaseOutStructure *n = (XrBaseOutStructure *)out->next; n; n = n->next)
        if (n->type == XR_TYPE_SPACE_VELOCITIES)
            vels = (XrSpaceVelocities *)n;
    if (vels && vels->velocityCount != info->spaceCount)
        return XR_ERROR_VALIDATION_FAILURE;
    for (uint32_t i = 0; i < info->spaceCount; i++) {
        XrSpaceVelocity v = {XR_TYPE_SPACE_VELOCITY};
        XrSpaceLocation l = {XR_TYPE_SPACE_LOCATION, vels ? &v : NULL};
        XrResult r = x_LocateSpace(info->spaces[i], info->baseSpace, info->time, &l);
        if (XR_FAILED(r))
            return r;
        out->locations[i].locationFlags = l.locationFlags;
        out->locations[i].pose = l.pose;
        if (vels) {
            vels->velocities[i].velocityFlags = v.velocityFlags;
            vels->velocities[i].linearVelocity = v.linearVelocity;
            vels->velocities[i].angularVelocity = v.angularVelocity;
        }
    }
    return XR_SUCCESS;
}

/* -- XR_META_performance_metrics -------------------------------------------------- */
/* The last frame's times (B6): what OpenComposite turns into OpenVR frame timing, so a game's
 * own quality scaling (Half-Life: Alyx's auto fidelity) sees the real cost. */
static const char *const kCounters[] = {
    "/perfmetrics_meta/app/cpu_frametime",       "/perfmetrics_meta/app/gpu_frametime",
    "/perfmetrics_meta/compositor/cpu_frametime", "/perfmetrics_meta/compositor/gpu_frametime",
    "/perfmetrics_meta/compositor/dropped_frame_count",
};

static XrResult XRAPI_CALL x_EnumeratePerformanceMetricsCounterPathsMETA(XrInstance instance, uint32_t cap,
                                                                         uint32_t *count, XrPath *paths)
{
    ps5xr_instance *inst = inst_get(instance);
    if (!inst)
        return XR_ERROR_HANDLE_INVALID;
    if (!count)
        return XR_ERROR_VALIDATION_FAILURE;
    const uint32_t n = sizeof kCounters / sizeof *kCounters;
    *count = n;
    if (!cap)
        return XR_SUCCESS;
    if (cap < n)
        return XR_ERROR_SIZE_INSUFFICIENT;
    for (uint32_t i = 0; i < n; i++)
        if (!(paths[i] = path_get(inst, kCounters[i])))
            return XR_ERROR_PATH_COUNT_EXCEEDED;
    return XR_SUCCESS;
}

static XrResult XRAPI_CALL x_SetPerformanceMetricsStateMETA(XrSession session, const XrPerformanceMetricsStateMETA *state)
{
    ps5xr_session *s = sess_get(session);
    if (!s)
        return XR_ERROR_HANDLE_INVALID;
    if (!state || state->type != XR_TYPE_PERFORMANCE_METRICS_STATE_META)
        return XR_ERROR_VALIDATION_FAILURE;
    if (s->perf.enabled != (state->enabled != XR_FALSE))
        XRLOG("session: performance metrics %s", state->enabled ? "on" : "off");
    s->perf.enabled = state->enabled != XR_FALSE;
    return XR_SUCCESS;
}

static XrResult XRAPI_CALL x_GetPerformanceMetricsStateMETA(XrSession session, XrPerformanceMetricsStateMETA *state)
{
    ps5xr_session *s = sess_get(session);
    if (!s)
        return XR_ERROR_HANDLE_INVALID;
    if (!state || state->type != XR_TYPE_PERFORMANCE_METRICS_STATE_META)
        return XR_ERROR_VALIDATION_FAILURE;
    state->enabled = s->perf.enabled ? XR_TRUE : XR_FALSE;
    return XR_SUCCESS;
}

static XrResult XRAPI_CALL x_QueryPerformanceMetricsCounterMETA(XrSession session, XrPath path,
                                                                XrPerformanceMetricsCounterMETA *counter)
{
    ps5xr_session *s = sess_get(session);
    if (!s)
        return XR_ERROR_HANDLE_INVALID;
    if (!counter || counter->type != XR_TYPE_PERFORMANCE_METRICS_COUNTER_META || !s->perf.enabled)
        return XR_ERROR_VALIDATION_FAILURE;
    const char *name = path_str(s->inst, path);
    int which = -1;
    for (int i = 0; name && i < (int)(sizeof kCounters / sizeof *kCounters); i++)
        if (!strcmp(name, kCounters[i]))
            which = i;
    if (which < 0)
        return XR_ERROR_PATH_UNSUPPORTED;
    const float ms[4] = {s->perf.app_cpu_ms, s->perf.app_gpu_ms, s->perf.comp_cpu_ms, s->perf.comp_gpu_ms};
    counter->counterFlags = XR_PERFORMANCE_METRICS_COUNTER_ANY_VALUE_VALID_BIT_META;
    if (which < 4) {
        /* GPU times only when the queue gives timestamps. */
        if ((which == 1 || which == 3) && !s->ts_pool) {
            counter->counterFlags = 0;
            return XR_SUCCESS;
        }
        counter->counterFlags |= XR_PERFORMANCE_METRICS_COUNTER_FLOAT_VALUE_VALID_BIT_META;
        counter->counterUnit = XR_PERFORMANCE_METRICS_COUNTER_UNIT_MILLISECONDS_META;
        counter->floatValue = ms[which];
    } else {
        counter->counterFlags |= XR_PERFORMANCE_METRICS_COUNTER_UINT_VALUE_VALID_BIT_META;
        counter->counterUnit = XR_PERFORMANCE_METRICS_COUNTER_UNIT_GENERIC_META;
        counter->uintValue = s->perf.dropped;
    }
    return XR_SUCCESS;
}

/* -- exports to the function table ------------------------------------------------ */
PFN_xrCreateSession ps5xr_xrCreateSession = x_CreateSession;
PFN_xrDestroySession ps5xr_xrDestroySession = x_DestroySession;
PFN_xrBeginSession ps5xr_xrBeginSession = x_BeginSession;
PFN_xrEndSession ps5xr_xrEndSession = x_EndSession;
PFN_xrRequestExitSession ps5xr_xrRequestExitSession = x_RequestExitSession;
PFN_xrWaitFrame ps5xr_xrWaitFrame = x_WaitFrame;
PFN_xrBeginFrame ps5xr_xrBeginFrame = x_BeginFrame;
PFN_xrEndFrame ps5xr_xrEndFrame = x_EndFrame;
PFN_xrLocateViews ps5xr_xrLocateViews = x_LocateViews;
PFN_xrEnumerateReferenceSpaces ps5xr_xrEnumerateReferenceSpaces = x_EnumerateReferenceSpaces;
PFN_xrCreateReferenceSpace ps5xr_xrCreateReferenceSpace = x_CreateReferenceSpace;
PFN_xrGetReferenceSpaceBoundsRect ps5xr_xrGetReferenceSpaceBoundsRect = x_GetReferenceSpaceBoundsRect;
PFN_xrCreateActionSpace ps5xr_xrCreateActionSpace = x_CreateActionSpace;
PFN_xrLocateSpace ps5xr_xrLocateSpace = x_LocateSpace;
PFN_xrLocateSpaces ps5xr_xrLocateSpaces = x_LocateSpaces;
PFN_xrCreateHandTrackerEXT ps5xr_xrCreateHandTrackerEXT = x_CreateHandTrackerEXT;
PFN_xrDestroyHandTrackerEXT ps5xr_xrDestroyHandTrackerEXT = x_DestroyHandTrackerEXT;
PFN_xrLocateHandJointsEXT ps5xr_xrLocateHandJointsEXT = x_LocateHandJointsEXT;
PFN_xrDestroySpace ps5xr_xrDestroySpace = x_DestroySpace;
PFN_xrEnumerateDisplayRefreshRatesFB ps5xr_xrEnumerateDisplayRefreshRatesFB = x_EnumerateDisplayRefreshRatesFB;
PFN_xrGetDisplayRefreshRateFB ps5xr_xrGetDisplayRefreshRateFB = x_GetDisplayRefreshRateFB;
PFN_xrRequestDisplayRefreshRateFB ps5xr_xrRequestDisplayRefreshRateFB = x_RequestDisplayRefreshRateFB;
PFN_xrEnumeratePerformanceMetricsCounterPathsMETA ps5xr_xrEnumeratePerformanceMetricsCounterPathsMETA =
    x_EnumeratePerformanceMetricsCounterPathsMETA;
PFN_xrSetPerformanceMetricsStateMETA ps5xr_xrSetPerformanceMetricsStateMETA = x_SetPerformanceMetricsStateMETA;
PFN_xrGetPerformanceMetricsStateMETA ps5xr_xrGetPerformanceMetricsStateMETA = x_GetPerformanceMetricsStateMETA;
PFN_xrQueryPerformanceMetricsCounterMETA ps5xr_xrQueryPerformanceMetricsCounterMETA =
    x_QueryPerformanceMetricsCounterMETA;
