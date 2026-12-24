/* libSceVrTracker (with DeviceRejection, FourDeviceAllowed, LiveCapture, GpuTest), answered from
 * PS VR2 tracking: the headset from VrTracker2, the DualShock 4 from its own motion sensors held in
 * front of the player, Move and aim controllers from PS VR2 Sense controllers (vr.c, sense.c).
 * The camera-processing steps (GpuSubmit, CpuProcess, ...) have nothing to do.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "vr2.h"
#include "hooks_decl.h"

#define MAX_DEVICES 8
static struct {
  s32 handle;
  u32 type;
  s32 colour;
  u32 used;
  volatile u64 recal_until;
  volatile u32 recal_reported;
} g_dev[MAX_DEVICES];
static volatile u32 g_inited;

static int find_dev(s32 handle) {
  for (int i = 0; i < MAX_DEVICES; i++)
    if (g_dev[i].used && g_dev[i].handle == handle)
      return i;
  return -1;
}

/* does the game have a device of this kind tracked now; has it ever (one bit a kind) */
static volatile u32 g_ever;
int vrt_tracks(u32 type) {
  for (int i = 0; i < MAX_DEVICES; i++)
    if (g_dev[i].used && g_dev[i].type == type)
      return 1;
  return 0;
}
int vrt_tracked(u32 type) { return (g_ever >> type) & 1; }

s32 h_sceVrTrackerQueryMemory(const void *param, struct vrt_query_memory_result *r) {
  LOG("vrt: QueryMemory");
  if (!param || !r)
    return VRT_ERR_ARGUMENT_INVALID;
  u32 size = r->size;
  memset(r, 0, sizeof *r);
  r->size = size;
  r->onion_size = 0x400000;
  r->onion_align = 0x10000;
  r->garlic_size = 0x3000000;
  r->garlic_align = 0x10000;
  r->work_size = 0x1000000;
  r->work_align = 0x10000;
  return 0;
}

s32 h_sceVrTrackerInit(const void *param) {
  LOG("vrt: Init(%p)", param);
  if (!param)
    return VRT_ERR_ARGUMENT_INVALID;
  g_inited = 1;
  g_vr.tracker_init = 1;
  return 0;
}

s32 h_sceVrTrackerTerm(void) {
  LOG("vrt: Term");
  g_inited = 0;
  g_vr.tracker_init = 0;
  memset(g_dev, 0, sizeof g_dev);
  return 0;
}

s32 h_sceVrTrackerRegisterDeviceInternal(u32 type, s32 handle, s32 colour, s32 flag) {
  LOG("vrt: register %s (handle 0x%x, colour %d, flag %d)",
      type == VRT_DEVICE_HMD          ? "headset"
      : type == VRT_DEVICE_DUALSHOCK4 ? "DualShock 4"
      : type == VRT_DEVICE_MOVE       ? "Move"
      : type == VRT_DEVICE_GUN        ? "aim controller"
                                      : "?",
      handle, colour, flag);
  if (type > VRT_DEVICE_GUN || colour > 4)
    return VRT_ERR_ARGUMENT_INVALID;
  if (find_dev(handle) >= 0)
    return VRT_ERR_DEVICE_ALREADY_REGISTERED;
  for (int i = 0; i < MAX_DEVICES; i++)
    if (!g_dev[i].used) {
      g_dev[i].handle = handle, g_dev[i].type = type, g_dev[i].colour = colour < 0 ? 0 : colour;
      g_dev[i].recal_reported = 1;
      g_dev[i].used = 1;
      g_ever |= 1u << type;
      if (type == VRT_DEVICE_HMD)
        g_vr.hmd_tracker_handle = handle;
      else if (type == VRT_DEVICE_DUALSHOCK4 && !g_vr.pad_tracker_handle) {
        g_vr.pad_tracker_handle = handle;
        g_vr.pad_led = g_dev[i].colour;
      }
      /* PS VR followed the light bar with the camera; PS VR2 follows the player's hands */
      if (type == VRT_DEVICE_DUALSHOCK4)
        hand_wanted();
      if (type == VRT_DEVICE_MOVE || type == VRT_DEVICE_GUN)
        g_vr.wants_sense = 1;
      return 0;
    }
  return VRT_ERR_DEVICE_LIMIT;
}

s32 h_sceVrTrackerRegisterDevice(u32 type, s32 handle) {
  return h_sceVrTrackerRegisterDeviceInternal(type, handle, -1, 0);
}
s32 h_sceVrTrackerRegisterDevice2(u32 type, s32 handle) {
  return h_sceVrTrackerRegisterDeviceInternal(type, handle, -1, 1);
}
/* tNJrfYsY3wY(type, handle, colour) = RegisterDeviceInternal(type, handle, colour, 1) */
s32 h_sceVrTrackerRegisterDeviceColour(u32 type, s32 handle, s32 colour) {
  return h_sceVrTrackerRegisterDeviceInternal(type, handle, colour, 1);
}

s32 h_sceVrTrackerUnregisterDevice(s32 handle) {
  LOG("vrt: UnregisterDevice(0x%x)", handle);
  int i = find_dev(handle);
  if (i < 0)
    return VRT_ERR_DEVICE_NOT_REGISTERED;
  if (handle == g_vr.pad_tracker_handle)
    g_vr.pad_tracker_handle = 0;
  g_dev[i].used = 0;
  return 0;
}

s32 h_sceVrTrackerGpuSubmit(const void *p) { return 0; }
s32 h_sceVrTrackerGpuWait(const void *p) { return 0; }
s32 h_sceVrTrackerGpuWaitAndCpuProcess(void) { return 0; }
s32 h_sceVrTrackerCpuProcess(const void *p) { return 0; }
s32 h_sceVrTrackerNotifyEndOfCpuProcess(const void *p) { return 0; }
s32 h_sceVrTrackerUpdateMotionSensorData(const void *p) { return 0; }
s32 h_sceVrTrackerSetDurationUntilStatusNotTracking(u32 type, u32 frames) {
  return type > VRT_DEVICE_GUN ? VRT_ERR_ARGUMENT_INVALID : 0;
}
s32 h_sceVrTrackerSetRestingMode(void) { return 0; }
s32 h_sceVrTrackerSetExtendedMode(void) { return 0; }
s32 h_sceVrTrackerSetLEDBrightness(void) { return 0; }
s32 h_sceVrTrackerSaveInternalBuffers(void) { return 0; }
s32 h_sceVrTrackerSetDeviceRejection(void) { return 0; }

s32 h_sceVrTrackerGetTime(u64 *t) {
  if (!t)
    return VRT_ERR_ARGUMENT_INVALID;
  *t = now_us();
  return 0;
}

/* Where the headset is in the PS Camera's view, as Sony's libSceVrTracker (PS4 module, 13.60, +0x13470)
 * works it out from the headset's place in camera space (x right, y up, z away from the camera): the
 * camera sees 0.4521 rad above and below its pitch and 0.777 m to each side per metre away, from 0.6 to
 * 3.0 m. Inside (0.2 m in from top and bottom, 0.05 m from the sides, |x| / (z - 0.0515) <= 0.6958,
 * |x| <= 0.9525) the distance data is valid: vertical = the nearer of top and bottom, horizontal = the
 * nearest of z - 0.6, 3.0 - z and the side. TGOVR's camera is level (camera_orientation is identity in
 * every GetResult), so the pitch is 0 and tan(0.4521) a constant.
 * PS VR2 has no camera view to leave; its own boundary warns the player. So where Sony's would say "out",
 * this stays inside with valid data at the edge (distances down to 0). Hatsune Miku VR Future Live (447)
 * rates its camera screen from these (eboot +0x2d3f10): with is_distance_data_valid 0 the rating was
 * "no data" and X did nothing (+0x2de4bb). */
#define PA_TAN_V 0.48565455f /* tan(0.45210553): Sony's tanf(0.4521055288383065 - pitch), pitch 0 */
#define PA_TAN_H 0.777047281473766
struct play_area {
  u8 valid, edge; /* edge: Sony's would say out of the play area here */
  float vertical, horizontal;
};
static void play_area_at(const float p[3], struct play_area *a) {
  float x = p[0], y = p[1], z = p[2];
  float top = z * PA_TAN_V, bottom = -z * PA_TAN_V;
  float right = (float)(z * PA_TAN_H), left = (float)(-1.0f * z * PA_TAN_H);
  float ax = x < 0 ? -x : x, ratio = x / (z - 0.05147f);
  if (ratio < 0)
    ratio = -ratio;
  a->valid = 1;
  a->edge = 0.2f + bottom > y || y > top - 0.2f || 0.05f + left > x || x > right - 0.05f || ratio > 0.69581401f ||
            ax > 0.9525f || 0.6f > z || z > 3.0f;
  if (y > top || bottom > y)
    a->vertical = 0;
  else
    a->vertical = y - bottom > top - y ? top - y : y - bottom;
  float d[3] = {z - 0.6f, 3.0f - z, 0}, t = 0.69581401f * (z - 0.05147f);
  d[2] = (0.9525f > t ? t : 0.9525f) - ax;
  float h = 100000.0f;
  for (int i = 0; i < 3; i++)
    if (h > d[i])
      h = d[i];
  a->horizontal = h < 0 ? 0 : h;
}

/* Where the PS Camera saw the headset's lights, which every result of Sony's tracker carries while it
 * tracks the headset: per camera picture (left, right) how many it found (+0x1d8) and where each one is
 * (+0x1f0, x/y and rx/ry, 0..1 across and down the picture). TGOVR gave none, as if the camera never saw
 * the headset. Blood & Truth's calibration screen waits on that: its HeadsetPositionInCameraCalibration
 * (1.10 eboot 0x1d7c400, 1.11 0x1d7b240) reads the lights its tracker poll copied (0x100bee0 reads rx/ry,
 * +0x1f8) and says the head is in place only when there is at least one and all are inside the box its
 * script set; with none it never did and the screen stayed (reports 212, 335, 695, 698, 701, 702).
 * PS VR2 sees no lights, so the headset's centre stands for them, where Sony's camera would picture it:
 * level at the origin, looking along +z, the view of play_area_at (PA_TAN_H across, PA_TAN_V up and down),
 * mirrored as the player sees the camera's picture. Out of the picture, or the headset not tracked: none,
 * as Sony's. */
static int hmd_lights_at(const float p[3], float *u, float *v) {
  float x = p[0], y = p[1], z = p[2];
  if (!(z > 0.1f) || !(x == x) || !(y == y))
    return 0;
  *u = (float)(0.5 + x / (2.0 * z * PA_TAN_H));
  *v = 0.5f - y / (2.0f * z * PA_TAN_V);
  return *u >= 0 && *u <= 1 && *v >= 0 && *v <= 1;
}
static void hmd_lights(struct vrt_result *r, const float p[3], u64 now) {
  float u, v;
  if (!hmd_lights_at(p, &u, &v))
    return;
  r->timestamp_of_led_result = now;
  for (int c = 0; c < 2; c++) {
    r->number_of_led_result[c] = 1;
    r->led[c][0].x = r->led[c][0].rx = u;
    r->led[c][0].y = r->led[c][0].ry = v;
  }
}

s32 h_sceVrTrackerGetPlayAreaWarningInfo(struct vrt_play_area_warning *w) {
  if (!w)
    return VRT_ERR_ARGUMENT_INVALID;
  u32 size = w->size;
  memset(w, 0, sizeof *w);
  w->size = size;
  struct tracked dev;
  vr_device_pose(VRT_DEVICE_HMD, g_vr.hmd_tracker_handle ? g_vr.hmd_tracker_handle : 0x0f000000, 0, &dev);
  struct play_area a = {0};
  if (dev.status != VRT_STATUS_CALIBRATING) /* Sony's: no data while not started or calibrating */
    play_area_at(dev.pose.pos, &a);
  w->is_distance_data_valid = a.valid;
  w->distance_from_vertical_boundary = a.vertical;
  w->distance_from_horizontal_boundary = a.horizontal;
  /* the first answer, then each time it goes to or from the edge */
  static u32 said;
  static s32 last = -1;
  s32 now = a.valid ? a.edge : 2;
  if (now != last && said < 12) {
    said++;
    LOG("vrt: GetPlayAreaWarningInfo -> inside, distance data %s: %.2f m from top/bottom, %.2f m from the sides "
        "or near/far, head at %.2f %.2f %.2f in camera space%s",
        a.valid ? "valid" : "not valid (calibrating)", a.vertical, a.horizontal, dev.pose.pos[0], dev.pose.pos[1],
        dev.pose.pos[2], a.edge ? " (out of the PS Camera's view by Sony's rule: kept in, PS VR2 has its own boundary)" : "");
  }
  last = now;
  return 0;
}

/* A console's tracker answers "calibrating" for a moment after sceVrTrackerRecalibrate, then
 * "tracking" again; some games wait on their calibration screens until they have seen that, so at
 * least one result says so, however late they ask. */
static int recalibrating(int i, u64 now) {
  if (g_dev[i].recal_reported && now >= g_dev[i].recal_until)
    return 0;
  g_dev[i].recal_reported = 1;
  return 1;
}

/* PS VR's tracker re-estimated a device's camera calibration here, answering "calibrating" for a
 * moment. PS VR2 has nothing to re-estimate, but the spell stays: Farpoint's controller calibration
 * waits to see it and never went on when Recalibrate was done at once (11-01). No recentre (the view
 * is recentred only by the system's reset, research/03 sec. 3). */
s32 h_sceVrTrackerRecalibrate(const u32 *p) {
  u32 type = p ? p[1] : 0;
  LOG("vrt: Recalibrate(device %u, calibration %u)", type, p ? p[2] : 0);
  if (!p || type > VRT_DEVICE_GUN)
    return VRT_ERR_ARGUMENT_INVALID;
  for (int i = 0; i < MAX_DEVICES; i++)
    if (g_dev[i].used && g_dev[i].type == type) {
      g_dev[i].recal_until = now_us() + 200000;
      g_dev[i].recal_reported = 0;
    }
  return 0;
}

s32 h_sceVrTrackerResetAll(void) {
  LOG("vrt: ResetAll");
  vr_recenter();
  return 0;
}

s32 h_sceVrTrackerResetOrientationRelative(u32 type, s32 handle) {
  LOG("vrt: ResetOrientationRelative(type %u, handle 0x%x)", type, handle);
  if (type == VRT_DEVICE_HMD)
    vr_recenter();
  else
    vr_reset_controller(type, handle);
  return 0;
}

static void write_pose(struct vrt_pose *o, const struct pose *p) {
  o->px = p->pos[0];
  o->py = p->pos[1];
  o->pz = p->pos[2];
  o->qx = p->rot[0];
  o->qy = p->rot[1];
  o->qz = p->rot[2];
  o->qw = p->rot[3];
}

s32 h_sceVrTrackerGetResult(const struct vrt_get_result_param *param, struct vrt_result *r) {
  static u32 n;
  if (!param || !r)
    return VRT_ERR_ARGUMENT_INVALID;
  s32 handle = param->handle;
  int i = find_dev(handle);
  memset(r, 0, sizeof *r);
  r->handle = handle;
  r->user_frame_number = param->user_frame_number;
  r->camera_orientation[3] = 1.0f;
  if (i < 0) {
    /* a handle registered before the agent came in: guess from the handle the game uses most */
    if (handle == g_vr.hmd_tracker_handle || (!g_vr.hmd_tracker_handle && handle == 0x0f000000))
      i = -2;
    else
      return VRT_ERR_DEVICE_NOT_REGISTERED;
  }
  u32 type = i == -2 ? VRT_DEVICE_HMD : g_dev[i].type;
  agent_tick();
  __atomic_fetch_add(&g_vr.tracker_reads, 1, __ATOMIC_RELAXED);
  struct tracked dev;
  u64 now = now_us();
  vr_device_pose(type, handle, param->prediction_time, &dev);
  r->connected = 1;
  r->timestamp = param->prediction_time ? param->prediction_time : now;
  r->device_timestamp = now;
  r->led_color = i >= 0 ? (u32)g_dev[i].colour : 0;
  r->status = dev.status ? dev.status : VRT_STATUS_TRACKING;
  if (i >= 0 && recalibrating(i, now))
    r->status = VRT_STATUS_CALIBRATING;
  r->position_quality = dev.quality;
  r->orientation_quality = dev.quality;
  for (int k = 0; k < 3; k++) {
    r->vel[k] = dev.vel[k];
    r->ang_vel[k] = dev.ang_vel[k];
    r->acc[k] = dev.acc[k];
    r->ang_acc[k] = dev.ang_acc[k]; /* PS VR gave it (+0x64); Blood & Truth copies it with the turn rate */
  }
  if (type == VRT_DEVICE_HMD) {
    astro_head_pose(dev.ang_vel, now); /* Astro Bot 1.00's extras: the headset's motor (astro_head.c) */
    write_pose(&r->hmd.device_pose, &dev.pose);
    write_pose(&r->hmd.head_pose, &dev.head);
    write_pose(&r->hmd.left_eye_pose, &dev.eye[0]);
    write_pose(&r->hmd.right_eye_pose, &dev.eye[1]);
    r->hmd.rear_tracking_status = 1;
    r->hmd.sensor_read_system_timestamp = now;
    if (r->status == VRT_STATUS_TRACKING)
      hmd_lights(r, dev.pose.pos, now);
    static s32 lit = -1;
    static u32 lit_said;
    if (r->number_of_led_result[0] != lit && lit_said < 16) {
      lit_said++;
      LOG("vrt: the PS Camera's picture %s the headset's light%s (head %.2f %.2f %.2f, status %u)",
          r->number_of_led_result[0] ? "has" : "lost", r->number_of_led_result[0] ? "" : " (out of its view or not tracked)",
          dev.pose.pos[0], dev.pose.pos[1], dev.pose.pos[2], r->status);
    }
    lit = r->number_of_led_result[0];
  } else {
    write_pose(&r->pad.device_pose, &dev.pose);
  }
  LOG_FIRST(n, 8, "vrt: GetResult(type %u handle 0x%x, result %u, pred %lu, orient %u, usage %u) "
                  "pos %f %f %f status %u, lights in the camera's picture %d at %.3f %.3f",
            type, handle, param->result_type, param->prediction_time, param->orientation_type,
            param->usage_type, dev.pose.pos[0], dev.pose.pos[1], dev.pose.pos[2], r->status,
            r->number_of_led_result[0], r->led[0][0].rx, r->led[0][0].ry);
  if (type != VRT_DEVICE_HMD) {
    /* what a controller game is told, which the headset's first lines above never show (Beat Saber 338) */
    static u32 hands;
    LOG_FIRST(hands, 6, "vrt: controller result (type %u handle 0x%x, orient %u, usage %u) pos %f %f %f q %f %f %f %f",
              type, handle, param->orientation_type, param->usage_type, dev.pose.pos[0], dev.pose.pos[1],
              dev.pose.pos[2], dev.pose.rot[0], dev.pose.rot[1], dev.pose.rot[2], dev.pose.rot[3]);
  }
  return 0;
}

/* LiveCapture (development) */
s32 h_sceVrTrackerGetLiveCaptureId(u32 *id) {
  if (id)
    *id = 0;
  return 0;
}
s32 h_sceVrTrackerStartLiveCapture(void) { return 0; }
s32 h_sceVrTrackerStopLiveCapture(void) { return 0; }
s32 h_sceVrTrackerCpuPushMarker(void) { return 0; }
s32 h_sceVrTrackerCpuPopMarker(void) { return 0; }
