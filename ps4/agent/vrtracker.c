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

s32 h_sceVrTrackerGetPlayAreaWarningInfo(struct vrt_play_area_warning *w) {
  if (!w)
    return VRT_ERR_ARGUMENT_INVALID;
  u32 size = w->size;
  memset(w, 0, sizeof *w);
  w->size = size;
  static u32 n;
  LOG_FIRST(n, 1, "vrt: GetPlayAreaWarningInfo -> inside the play area (the game asks; always inside)");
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
  }
  if (type == VRT_DEVICE_HMD) {
    astro_head_pose(dev.ang_vel, now); /* Astro Bot 1.00's extras: the headset's motor (astro_head.c) */
    write_pose(&r->hmd.device_pose, &dev.pose);
    write_pose(&r->hmd.head_pose, &dev.head);
    write_pose(&r->hmd.left_eye_pose, &dev.eye[0]);
    write_pose(&r->hmd.right_eye_pose, &dev.eye[1]);
    r->hmd.rear_tracking_status = 1;
    r->hmd.sensor_read_system_timestamp = now;
  } else {
    write_pose(&r->pad.device_pose, &dev.pose);
  }
  LOG_FIRST(n, 8, "vrt: GetResult(type %u handle 0x%x, result %u, pred %lu, orient %u, usage %u) "
                  "pos %f %f %f status %u",
            type, handle, param->result_type, param->prediction_time, param->orientation_type,
            param->usage_type, dev.pose.pos[0], dev.pose.pos[1], dev.pose.pos[2], r->status);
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
