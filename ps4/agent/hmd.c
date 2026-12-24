/* libSceHmd (with libSceHmdDistortion and libsceHmdReprojectionMultilayer), libSceHmdSetupDialog
 * and libSceVrServiceDialog, answered on PS VR2. The headset is always connected and ready; every
 * way a game hands over a frame (Start, WithOverlay, WideNear, 2dVr, Multilayer, the distortion
 * command) ends up as one struct vr_frame for the PS VR2 output (vr2.c).
 * Layouts and return codes follow the console's own PS4 libSceHmd (research/decomp).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "vr2.h"

struct vr_state g_vr = {
    .user_id = -1,
    .ipd = 0.063f,
    /* The field of view a real PS VR reports (out, in, top, bottom), from Sony's lens pass
     * (core/psvr1_optics). Games draw a coarse rim where PS VR never showed and place it by the
     * field of view they are given: with PS VR2's own (1.8418, 0.9472, 1.3290, the tangents Hmd2
     * reports and Call of the Mountain renders with) Rush of Blood's rim landed in clear view on
     * the nose side (twice, 10-30 and 10-31) and looked soft. With PS VR's, the rim sits past PS
     * VR's lens view, which vr2.c lays over the picture as PS VR showed it (research/03 sec. 1). */
    .title_fov = {1.20743f, 1.181346f, 1.262872f, 1.262872f},
    .force_modes = 1,
    .refresh_code = 0x0d,
    .main_last_index = -1,
};

#include "hooks_decl.h"

#define HMD_HANDLE 0x0f000000

static struct {
  volatile u32 initialized, opened, distortion_init;
  volatile u32 reproj_started;
  s32 display_count, display_index[4];
  u64 *labels[16]; /* labels of frames not yet released (zeroed when a newer one is shown) */
  u32 nlabels;
  u32 nop_cb_dw;
  u32 *nop_cb; /* GPU-visible NOP command buffer handed out for the distortion commands */
} g_hmd;

/* ---------------------------------------------------------------- core */
s32 h_sceHmdInitialize(const void *param) {
  LOG("hmd: Initialize(%p)", param);
  g_hmd.initialized = 1;
  return 0;
}

/* No Heroes Allowed (450) called it 347 times, every ~22 ms, until it hung: the first ones say from where,
 * then a count, so a game that keeps calling it doesn't fill the log. */
s32 h_sceHmdInitialize315(const void *param) {
  static u32 n;
  n++;
  if (n <= 4 || !(n % 200)) {
    const char *mod;
    u64 from = (u64)__builtin_return_address(0), base = vr2_module_of(from, &mod);
    LOG("hmd: Initialize315(%p) from %s+0x%lx%s, call %u%s", param, mod, from - base,
        g_hmd.initialized ? " (already initialized)" : "", n, n == 4 ? "; next lines every 200th" : "");
  }
  g_hmd.initialized = 1;
  return 0;
}

s32 h_sceHmdTerminate(void) {
  LOG("hmd: Terminate");
  g_hmd.initialized = 0;
  return 0;
}

s32 h_sceHmdOpen(s32 user, s32 type, s32 index, void *param) {
  LOG("hmd: Open(user %d, type %d, index %d, %p) -> 0x%x", user, type, index, param, HMD_HANDLE);
  if (user >= 0)
    g_vr.user_id = user;
  g_hmd.opened = 1;
  if (!g_vr.hmd_open_us)
    g_vr.hmd_open_us = now_us();
  return HMD_HANDLE;
}

s32 h_sceHmdClose(s32 handle) {
  LOG("hmd: Close(0x%x)", handle);
  g_hmd.opened = 0;
  return 0;
}

static void fill_info(struct hmd_device_information *info, s32 user) {
  if (g_vr.user_id < 0) {
    s32 u = -1;
    if (sceUserServiceGetInitialUser(&u) == 0 && u >= 0)
      g_vr.user_id = u;
  }
  memset(info, 0, sizeof *info);
  info->status = HMD_STATUS_READY;
  info->user_id = user >= 0 ? user : g_vr.user_id;
  info->panel_width = 1920;
  info->panel_height = 1080;
  info->latency_90hz = 13000;
  info->latency_120hz = 10000;
  info->hmu_mount = !g_vr.hmd_off;
}

s32 h_sceHmdGetDeviceInformation(struct hmd_device_information *info) {
  static u32 n;
  if (!info)
    return HMD_ERR_PARAMETER_NULL;
  agent_tick();
  fill_info(info, -1);
  u32 k = __atomic_fetch_add(&n, 1, __ATOMIC_RELAXED);
  if (k < 4 || k % 1200 == 0)
    LOG("hmd: GetDeviceInformation #%u -> ready, user %d, worn %u", k, info->user_id,
        info->hmu_mount);
  return 0;
}

s32 h_sceHmdGetDeviceInformationByHandle(s32 handle, struct hmd_device_information *info) {
  if (!info)
    return HMD_ERR_PARAMETER_NULL;
  agent_tick();
  fill_info(info, -1);
  return 0;
}

/* PS VR2's own field of view (sceHmd2GetFieldOfView), for comparison */
static const struct hmd_fov k_psvr2_fov = {1.8418f, 0.9472f, 1.3290f, 1.3290f};

const struct hmd_fov *vr_title_fov(void) {
  return vr_profile() & PROFILE_PSVR2_FOV ? &k_psvr2_fov : &g_vr.title_fov;
}

s32 h_sceHmdGetFieldOfView(s32 handle, struct hmd_fov *fov) {
  if (!fov)
    return HMD_ERR_PARAMETER_NULL;
  *fov = *vr_title_fov();
  /* only when it changes: PS VR Worlds asked 763 times in 16 s (report 108) */
  static struct hmd_fov last;
  static u32 said;
  if (!said || memcmp(&last, fov, sizeof last)) {
    said = 1;
    last = *fov;
    LOG("hmd: GetFieldOfView(0x%x) -> %f %f %f %f", handle, fov->tan_out, fov->tan_in, fov->tan_top,
        fov->tan_bottom);
  }
  return 0;
}

s32 h_sceHmdGet2DEyeOffset(s32 handle, struct hmd_eye_offset *l, struct hmd_eye_offset *r) {
  if (!l || !r)
    return HMD_ERR_PARAMETER_NULL;
  memset(l, 0, sizeof *l);
  memset(r, 0, sizeof *r);
  l->x = -g_vr.ipd * 0.5f;
  r->x = g_vr.ipd * 0.5f;
  /* only when it changes: Squadrons asks every frame, 97% of a 22000-line log (report 33), and the
   * app sends a log's last 1 MB */
  static float said = -1;
  if (r->x != said) {
    said = r->x;
    LOG("hmd: Get2DEyeOffset(0x%x) -> +-%f", handle, r->x);
  }
  return 0;
}

/* The headset's motion sensor, as libSceHmd reads it: here from PS VR2's head pose. Device frame:
 * +X right, +Y up, +Z back (towards the wearer); gravity reads +1 g on the up axis at rest. */
static s32 inertial(s32 handle, struct hmd_inertial_sample *out, s32 max) {
  if (!out)
    return HMD_ERR_PARAMETER_NULL;
  if (max < 1)
    return HMD_ERR_PARAMETER_INVALID;
  static u64 counter;
  struct tracked t;
  vr_get_pose(1, 0, &t);
  memset(out, 0, sizeof *out);
  out->counter = ++counter;
  out->timestamp = now_us();
  /* world up (0,1,0) in the device frame: conj(q) * up */
  const float *q = t.pose.rot;
  float x = q[0], y = q[1], z = q[2], w = q[3];
  out->accel[0] = 2 * (x * y + w * z);
  out->accel[1] = 1 - 2 * (x * x + z * z);
  out->accel[2] = 2 * (y * z - w * x);
  /* angular velocity, world -> device frame */
  float vx = t.ang_vel[0], vy = t.ang_vel[1], vz = t.ang_vel[2];
  float cx = -x, cy = -y, cz = -z;
  float tx = 2 * (cy * vz - cz * vy), ty = 2 * (cz * vx - cx * vz), tz = 2 * (cx * vy - cy * vx);
  out->gyro[0] = vx + w * tx + (cy * tz - cz * ty);
  out->gyro[1] = vy + w * ty + (cz * tx - cx * tz);
  out->gyro[2] = vz + w * tz + (cx * ty - cy * tx);
  static u32 n;
  LOG_FIRST(n, 2, "hmd: inertial sensor data(0x%x, max %d)", handle, max);
  return 1;
}

s32 h_sceHmdGetInertialSensorData(s32 handle, struct hmd_inertial_sample *out, s32 max) {
  return inertial(handle, out, max);
}
s32 h_sceHmdGetInertialSensorData2(s32 handle, struct hmd_inertial_sample *out, s32 max) {
  return inertial(handle, out, max);
}

s32 h_sceHmdGetAssyError(float *out) {
  if (!out)
    return HMD_ERR_PARAMETER_NULL;
  memset(out, 0, 16);
  return 0;
}

/* PS VR's lens model (the values libSceHmd gives when it can't read the headset). PS VR2 has no
 * use for them; a game that distorts its picture itself is not supported. */
s32 h_sceHmdGetDistortionParams(u32 *p) {
  static const u32 k[19] = {0x3f54ee29, 0x3e24a0fd, 0x3e823775, 0xbeaebda3, 0x3e997836,
                            0x3f561ab5, 0x3e2306f4, 0x3e97506d, 0xbed6592e, 0x3eb767ef,
                            0x3f576400, 0x3e1f8b12, 0x3eb3b5a1, 0xbf063dbd, 0x3edf9bec,
                            0xbeaf1aa0, 0,          0x3eaf1aa0, 0};
  if (!p)
    return HMD_ERR_PARAMETER_NULL;
  memcpy(p, k, sizeof k);
  LOG("hmd: GetDistortionParams (PS VR defaults)");
  return 0;
}

/* ---- the internal calls games are known to make ---- */
s32 h_sceHmdInternalGetDeviceStatus(u32 *status) {
  if (status)
    *status = HMD_STATUS_READY;
  return 0;
}
s32 h_sceHmdInternalMmapIsConnect(void) { return 1; }
s32 h_sceHmdInternalGetIPD(float *ipd) {
  if (ipd)
    *ipd = g_vr.ipd * 1000.0f;
  return 0;
}
s32 h_sceHmdInternalGetDeviceInformation(struct hmd_device_information *info) {
  if (!info)
    return HMD_ERR_PARAMETER_NULL;
  fill_info(info, -1);
  return 0;
}
s32 h_sceHmdInternalGetDeviceInformationByHandle(s32 h, struct hmd_device_information *info) {
  if (!info)
    return HMD_ERR_PARAMETER_NULL;
  fill_info(info, -1);
  return 0;
}

/* ---------------------------------------------------------------- reprojection */
u32 h_sceHmdReprojectionQueryOnionBuffSize(void) { return 0x100000; }
u32 h_sceHmdReprojectionQueryOnionBuffAlign(void) { return 0x100; }
u32 h_sceHmdReprojectionQueryGarlicBuffSize(void) { return 0x100000; }
u32 h_sceHmdReprojectionQueryGarlicBuffAlign(void) { return 0x100; }

s32 h_sceHmdReprojectionInitialize(const struct hmd_reprojection_resource *res, s32 type,
                                          void *option) {
  if (option)
    return HMD_ERR_PARAMETER_INVALID;
  if (!res || !res->onion_buff || !res->garlic_buff)
    return HMD_ERR_PARAMETER_NULL;
  LOG("hmd: ReprojectionInitialize(type %d) prio %d mask 0x%lx pipe %u queue %u", type,
      res->thread_priority, res->cpu_affinity_mask, res->pipe_id, res->queue_id);
  g_vr.reproj_prio = res->thread_priority;
  g_vr.reproj_affinity = res->cpu_affinity_mask;
  g_vr.reproj_initialized = 1;
  vr2_preload();
  return 0;
}

static void release_labels(volatile u64 *keep) {
  for (u32 i = 0; i < g_hmd.nlabels; i++)
    if (g_hmd.labels[i] && g_hmd.labels[i] != keep)
      *(volatile u64 *)g_hmd.labels[i] = 0;
  g_hmd.nlabels = 0;
  if (keep)
    g_hmd.labels[g_hmd.nlabels++] = (u64 *)keep;
}

s32 h_sceHmdReprojectionFinalize(void) {
  LOG("hmd: ReprojectionFinalize");
  release_labels(0);
  g_vr.reproj_initialized = 0;
  g_vr.vr_active = 0;
  return 0;
}

s32 h_sceHmdReprojectionSetDisplayBuffers(s32 vo, s32 i0, s32 i1, void *option) {
  LOG("hmd: ReprojectionSetDisplayBuffers(vo 0x%x, %d, %d, %p)", vo, i0, i1, option);
  g_vr.display_vo = vo;
  g_vr.display_index[0] = i0;
  g_vr.display_index[1] = i1;
  g_hmd.display_count = 2;
  g_hmd.display_index[0] = i0, g_hmd.display_index[1] = i1;
  return 0;
}

s32 h_sceHmdReprojectionAddDisplayBuffer(s32 index, void *option) {
  LOG("hmd: ReprojectionAddDisplayBuffer(%d)", index);
  if (g_hmd.display_count < 4)
    g_hmd.display_index[g_hmd.display_count++] = index;
  return 0;
}

s32 h_sceHmdReprojectionUnsetDisplayBuffers(void) {
  LOG("hmd: ReprojectionUnsetDisplayBuffers");
  g_hmd.display_count = 0;
  return 0;
}

/* The game's minimum output colour: PS VR's pass kept every channel at or above it (compose.c). */
static s32 min_color(float r, float g, float b, const char *what) {
  LOG("hmd: %sSetOutputMinColor(%f %f %f)", what, r, g, b);
  g_vr.min_color[0] = r, g_vr.min_color[1] = g, g_vr.min_color[2] = b;
  return 0;
}
s32 h_sceHmdReprojectionSetOutputMinColor(float r, float g, float b) {
  return min_color(r, g, b, "Reprojection");
}

s32 h_sceHmdReprojectionSetUserEventEnd(void *eq, s32 id) {
  LOG("hmd: ReprojectionSetUserEventEnd(eq %p, id %d)", eq, id);
  g_vr.end_eq = eq;
  g_vr.end_id = id;
  __atomic_store_n(&g_vr.end_set, 1, __ATOMIC_RELEASE);
  agent_tick();
  return 0;
}

s32 h_sceHmdReprojectionSetUserEventStart(void *eq, s32 id) {
  LOG("hmd: ReprojectionSetUserEventStart(eq %p, id %d)", eq, id);
  g_vr.start_eq = eq;
  g_vr.start_id = id;
  agent_tick();
  return 0;
}

s32 h_sceHmdReprojectionClearUserEventEnd(void) {
  g_vr.end_eq = 0;
  return 0;
}
s32 h_sceHmdReprojectionClearUserEventStart(void) {
  g_vr.start_eq = 0;
  return 0;
}

s32 h_sceHmdReprojectionSetCallback(void *const *cb) {
  if (!cb || !cb[0] || !cb[1])
    return HMD_ERR_PARAMETER_NULL;
  /* {before, after, user data before, user data after}: PS VR's reprojection calls the first
   * before each of its GPU passes and the second once the pass is done, each with a record whose
   * +0x18 is the user data (libSceHmd sub_7510). A game may count the passes in the second one
   * and pace its frames on that count (Rush of Blood: 40 fps while they weren't called). */
  __atomic_store_n(&g_vr.reproj_cb_user[0], cb[2], __ATOMIC_RELAXED);
  __atomic_store_n(&g_vr.reproj_cb_user[1], cb[3], __ATOMIC_RELAXED);
  __atomic_store_n(&g_vr.reproj_cb[1], cb[1], __ATOMIC_RELEASE);
  __atomic_store_n(&g_vr.reproj_cb[0], cb[0], __ATOMIC_RELEASE);
  LOG("hmd: ReprojectionSetCallback(%p, %p, user %p %p): called every VR refresh", cb[0], cb[1],
      cb[2], cb[3]);
  agent_tick();
  return 0;
}
s32 h_sceHmdReprojectionUnsetCallback(void) {
  __atomic_store_n(&g_vr.reproj_cb[0], 0, __ATOMIC_RELEASE);
  __atomic_store_n(&g_vr.reproj_cb[1], 0, __ATOMIC_RELEASE);
  return 0;
}

s32 h_sceHmdReprojectionStop(void) {
  LOG("hmd: ReprojectionStop");
  release_labels(0);
  g_vr.vr_active = 0;
  g_hmd.reproj_started = 0;
  return 0;
}

s32 h_sceHmdReprojectionDebugGetLastInfo(void *info) {
  if (!info)
    return HMD_ERR_PARAMETER_NULL;
  memset(info, 0, 0x40);
  return 0;
}
s32 h_sceHmdReprojectionDebugGetLastInfoMultilayer(void *info) {
  if (!info)
    return HMD_ERR_PARAMETER_NULL;
  memset(info, 0, 0x40);
  return 0;
}

static void log_tsharp(const char *what, const u32 *t) {
  /* GCN T#: base = (dw0 | (dw1 & 0xff) << 32) << 8, dfmt dw1[25:20], nfmt dw1[29:26],
   * width-1 dw2[13:0], height-1 dw2[27:14], tiling index dw3[24:20], type dw3[31:28],
   * pitch-1 dw4[26:13]. */
  LOG("  %s base 0x%lx %ux%u dfmt %u nfmt %u tile %u type %u pitch %u", what, tsharp_base(t),
      tsharp_width(t), tsharp_height(t), (t[1] >> 20) & 0x3f, (t[1] >> 26) & 0xf,
      (t[3] >> 20) & 0x1f, t[3] >> 28, ((t[4] >> 13) & 0x3fff) + 1);
}

/* One layer from a texture pair, a sampler and the per-eye uv mapping. */
static void set_layer(struct vr_layer *l, u32 kind, const void *tl, const void *tr,
                      const void *s, const struct hmd_eye_uv *uv) {
  l->kind = kind;
  memcpy(l->tsharp[0], tl, 32);
  memcpy(l->tsharp[1], tr ? tr : tl, 32);
  if (s)
    memcpy(l->sampler, s, 16);
  else
    memset(l->sampler, 0, 16);
  l->uv[0] = uv[0];
  l->uv[1] = uv[1];
}

static void set_pose(struct vr_frame *f, const struct hmd_tracker_state *ts) {
  if (ts) {
    memcpy(f->render_pose.pos, ts->position, 12);
    memcpy(f->render_pose.rot, ts->orientation, 16);
    f->render_time = ts->timestamp;
  } else {
    struct tracked t;
    vr_get_pose(1, 0, &t);
    f->render_pose = t.pose;
    f->render_time = now_us();
  }
}

/* Every frame of every kind ends here. */
static s32 submit(struct vr_frame *f, u64 *label, s64 flip_arg, const char *what) {
  u32 n = __atomic_fetch_add(&g_vr.frames_in, 1, __ATOMIC_RELAXED);
  f->handed_us = now_us();
  /* Frames back after a load: where the game has the head as it starts the new scene (vr_watch_head). SUPERHOT VR
   * 710 711's hub came after 4 s without a frame and nothing said where the game had the head as it set it up. */
  static u64 last_handed;
  if (last_handed && f->handed_us - last_handed > 2000000) {
    static char why[64];
    agent_snprintf(why, sizeof why, "its frames came back (%lu ms without one)",
                   (unsigned long)((f->handed_us - last_handed) / 1000));
    vr_watch_head(why);
  }
  last_handed = f->handed_us;
  f->flip_arg = flip_arg;
  f->label = label;
  f->label_at_start = label ? *(volatile u64 *)label : 0;
  if (n < 3 || (n % 7200) == 0) {
    LOG("hmd: %s #%u flip_arg %ld layers %u label %p (now 0x%lx)", what, n, flip_arg, f->nlayers,
        label, f->label_at_start);
    for (u32 i = 0; i < f->nlayers; i++) {
      LOG(" layer %u kind %u uv L %f %f %f %f R %f %f %f %f", i, f->layer[i].kind,
          f->layer[i].uv[0].scale_x, f->layer[i].uv[0].scale_y, f->layer[i].uv[0].offset_x,
          f->layer[i].uv[0].offset_y, f->layer[i].uv[1].scale_x, f->layer[i].uv[1].scale_y,
          f->layer[i].uv[1].offset_x, f->layer[i].uv[1].offset_y);
      log_tsharp("L", f->layer[i].tsharp[0]);
      if (memcmp(f->layer[i].tsharp[0], f->layer[i].tsharp[1], 32))
        log_tsharp("R", f->layer[i].tsharp[1]);
    }
    LOG("  pose %f %f %f q %f %f %f %f t %lu", f->render_pose.pos[0], f->render_pose.pos[1],
        f->render_pose.pos[2], f->render_pose.rot[0], f->render_pose.rot[1],
        f->render_pose.rot[2], f->render_pose.rot[3], f->render_time);
  }
  vr_submit_frame(f);
  /* The PS VR reprojection zeroes the label of every frame older than the newest once it is done
   * with it (libSceHmd sub_fff0); a game waits for that before reusing an eye buffer. */
  release_labels(label);
  g_vr.vr_active = 1;
  g_vr.last_frame_us = now_us();
  if (!g_hmd.reproj_started) {
    g_hmd.reproj_started = 1;
    LOG("hmd: VR frames start (%s)", what);
  }
  agent_tick();
  return 0;
}

static int check_common(const struct hmd_reprojection_param *p) {
  if (!p || !p->texture[0] || !p->texture[1] || !p->sampler || !p->frame_label)
    return HMD_ERR_PARAMETER_NULL;
  if (((u64)p->frame_label & 7) || p->time_mode > 1)
    return HMD_ERR_PARAMETER_INVALID;
  return 0;
}

s32 h_sceHmdReprojectionStart(const struct hmd_reprojection_param *p,
                                     const struct hmd_tracker_state *ts, s64 flip_arg,
                                     void *option) {
  s32 rc = check_common(p);
  if (rc)
    return rc;
  if (!ts)
    return HMD_ERR_PARAMETER_NULL;
  struct vr_frame f;
  memset(&f, 0, sizeof f);
  f.source = SRC_START;
  f.nlayers = 1;
  set_layer(&f.layer[0], LAYER_EYES, p->texture[0], p->texture[1], p->sampler, p->uv);
  set_pose(&f, ts);
  return submit(&f, p->frame_label, flip_arg, "Start");
}

s32 h_sceHmdReprojectionStartWithOverlay(const struct hmd_reprojection_param *p,
                                                const struct hmd_tracker_state *ts, s64 flip_arg,
                                                const struct hmd_overlay_param *o, void *option) {
  if (!o || !o->texture[0] || !o->texture[1] || !o->sampler)
    return HMD_ERR_PARAMETER_NULL;
  s32 rc = check_common(p);
  if (rc)
    return rc;
  if (!ts)
    return HMD_ERR_PARAMETER_NULL;
  struct vr_frame f;
  memset(&f, 0, sizeof f);
  f.source = SRC_OVERLAY;
  f.nlayers = 2;
  set_layer(&f.layer[0], LAYER_EYES, p->texture[0], p->texture[1], p->sampler, p->uv);
  set_layer(&f.layer[1], LAYER_OVERLAY, o->texture[0], o->texture[1], o->sampler, o->uv);
  set_pose(&f, ts);
  return submit(&f, p->frame_label, flip_arg, "StartWithOverlay");
}

/* WideNear (libSceHmd sub_12270 checks): textures wide L, near L, wide R, near R; sampler; uv for
 * each in the same order; two floats; label; latency; time; mode; flags. StartWideNear reorders
 * both the textures (vpermpd 0xd8) and the uvs to 0, 2, 1, 3, so its wide layer is entries 0 and
 * 2 and its near layer 1 and 3 (Bravo Team: uv 0 and 2 share a scale, mirrored about the middle;
 * taken as 0 and 1 the left eye saw only the wide picture, the right a zoomed mix). The inner
 * (near) pictures replace the wide ones where they cover them. */
struct hmd_widenear_param {
  const void *texture[4];
  const void *sampler;
  struct hmd_eye_uv uv[4];
  float range[2];
  u64 *frame_label;
  u32 latency_us, pad0;
  u64 display_time;
  u32 time_mode, pad1;
  u64 flags;
  u64 reserved[4];
};

static s32 widenear(const struct hmd_widenear_param *p, const struct hmd_tracker_state *ts,
                    s64 flip_arg, const struct hmd_overlay_param *o, const char *what) {
  if (!p || !ts || !p->texture[0] || !p->texture[1] || !p->texture[2] || !p->texture[3] ||
      !p->sampler || !p->frame_label)
    return HMD_ERR_PARAMETER_NULL;
  struct vr_frame f;
  memset(&f, 0, sizeof f);
  f.source = SRC_WIDENEAR;
  f.nlayers = 2;
  const struct hmd_eye_uv wide[2] = {p->uv[0], p->uv[2]}, near[2] = {p->uv[1], p->uv[3]};
  set_layer(&f.layer[0], LAYER_EYES, p->texture[0], p->texture[2], p->sampler, wide);
  set_layer(&f.layer[1], LAYER_NEAR, p->texture[1], p->texture[3], p->sampler, near);
  f.near_range[0] = p->range[0], f.near_range[1] = p->range[1];
  static u32 n;
  LOG_FIRST(n, 2, "hmd: %s range %f %f, latency %u us, time mode %u, flags 0x%lx", what, p->range[0],
            p->range[1], p->latency_us, p->time_mode, p->flags);
  if (o && o->texture[0]) {
    set_layer(&f.layer[2], LAYER_OVERLAY, o->texture[0], o->texture[1], o->sampler, o->uv);
    f.nlayers = 3;
  }
  set_pose(&f, ts);
  return submit(&f, p->frame_label, flip_arg, what);
}

s32 h_sceHmdReprojectionStartWideNear(const struct hmd_widenear_param *p,
                                             const struct hmd_tracker_state *ts, s64 flip_arg,
                                             void *option) {
  return widenear(p, ts, flip_arg, 0, "StartWideNear");
}

s32 h_sceHmdReprojectionStartWideNearWithOverlay(const struct hmd_widenear_param *p,
                                                        const struct hmd_tracker_state *ts,
                                                        s64 flip_arg,
                                                        const struct hmd_overlay_param *o,
                                                        void *option) {
  return widenear(p, ts, flip_arg, o, "StartWideNearWithOverlay");
}

/* 2D VR: one flat picture the system shows on a screen in front of the player. */
s32 h_sceHmdReprojectionStart2dVr(const struct hmd_2dvr_param *p, s64 flip_arg,
                                         void *option) {
  if (option)
    return HMD_ERR_PARAMETER_INVALID;
  if (!p || !p->texture || !p->sampler || !p->frame_label)
    return HMD_ERR_PARAMETER_NULL;
  struct vr_frame f;
  memset(&f, 0, sizeof f);
  f.source = SRC_2DVR;
  f.nlayers = 1;
  static const struct hmd_eye_uv full[2] = {{1, 1, 0, 0}, {1, 1, 0, 0}};
  set_layer(&f.layer[0], LAYER_SCREEN, p->texture, p->texture, p->sampler, full);
  set_pose(&f, 0);
  return submit(&f, p->frame_label, flip_arg, "Start2dVr");
}

/* Multilayer: up to 4 layers of 0xa8 bytes (libSceHmd sub_12960): textures at +0 (L, R, and for
 * types 1 and 3 a second pair), sampler +0x20, uv L +0x28, uv R +0x38, type +0x78. The first is
 * the scene, the others are drawn over it. Common part: label, latency, ?, mode, flags. */
struct hmd_ml_layer {
  const void *texture[4];
  const void *sampler;
  struct hmd_eye_uv uv[2];
  u8 rest[0xa8 - 0x48];
};
_Static_assert(sizeof(struct hmd_ml_layer) == 0xa8, "multilayer layer");
struct hmd_ml_common {
  u64 *frame_label;
  u32 latency_us, pad0;
  u64 display_time;
  u32 time_mode, pad1;
  u64 flags;
};

static s32 multilayer(const struct hmd_ml_layer *ls, u32 count, const struct hmd_ml_common *c,
                      const struct hmd_tracker_state *ts, s64 flip_arg, const char *what) {
  if (!ls || !c || !c->frame_label)
    return HMD_ERR_PARAMETER_NULL;
  if (count < 1 || count > 4)
    return HMD_ERR_PARAMETER_INVALID;
  struct vr_frame f;
  memset(&f, 0, sizeof f);
  f.source = SRC_MULTILAYER;
  for (u32 i = 0; i < count; i++) {
    if (!ls[i].texture[0] || !ls[i].texture[1])
      return HMD_ERR_PARAMETER_NULL;
    u32 type = *(const u32 *)(ls[i].rest + 0x78 - 0x48);
    set_layer(&f.layer[i], i == 0 ? LAYER_EYES : LAYER_OVERLAY, ls[i].texture[0],
              ls[i].texture[1], ls[i].sampler, ls[i].uv);
    static u32 n;
    LOG_FIRST(n, 4, "hmd: %s layer %u type %u", what, i, type);
  }
  f.nlayers = count;
  set_pose(&f, ts);
  return submit(&f, c->frame_label, flip_arg, what);
}

s32 h_sceHmdReprojectionStartMultilayer(const struct hmd_ml_layer *ls, u32 count,
                                               const struct hmd_ml_common *c,
                                               const struct hmd_tracker_state *ts, s64 flip_arg,
                                               void *option) {
  return multilayer(ls, count, c, ts, flip_arg, "StartMultilayer");
}

/* Multilayer2 takes no tracker state: the console's PS4 libSceHmd (13.60, 0x13750) hands its 4th
 * argument on as the flip_arg (Multilayer's 5th) and its 5th as the option. Read as Multilayer's
 * arguments, Ace Combat 7's flip counter became a pose pointer: SIGSEGV reading 0xc6d in memcpy on
 * its ReprojectionAsyncTaskThreadPS4 (report 113). Its layers carry what a pose there would; the
 * frame uses the head pose of now until that is read. */
s32 h_sceHmdReprojectionStartMultilayer2(const struct hmd_ml_layer *ls, u32 count,
                                                const struct hmd_ml_common *c, s64 flip_arg,
                                                void *option) {
  static u32 n;
  if (ls && n++ < 2) {
    const float *f = (const float *)(ls[0].rest); /* +0x48 .. +0x6c of the first layer */
    LOG("hmd: Multilayer2 layer 0 +0x48: %f %f %f | %f %f %f %f | %f %f", f[0], f[1], f[2], f[3], f[4],
        f[5], f[6], f[8], f[9]);
  }
  return multilayer(ls, count, c, 0, flip_arg, "StartMultilayer2");
}

/* Live capture / capture (development features): accepted, nothing captured. */
s32 h_sceHmdReprojectionInitializeCapture(void *p) { return 0; }
s32 h_sceHmdReprojectionFinalizeCapture(void) { return 0; }
s32 h_sceHmdReprojectionStartCapture(void) { return 0; }
s32 h_sceHmdReprojectionStopCapture(void *p) { return 0; }
s32 h_sceHmdReprojectionStartLiveCapture(void *p) { return 0; }
s32 h_sceHmdReprojectionStopLiveCapture(void) { return 0; }

/* ---------------------------------------------------------------- distortion */
/* The game draws its eyes, asks for the command that distorts them for PS VR into its output and
 * flips that output itself. Here the command is a NOP and the eye pictures become the frame; the
 * output's flip (system.c) is when the frame is ready. */
s32 h_sceHmdDistortionInitialize(void *work) {
  LOG("hmd: DistortionInitialize(%p)", work);
  g_hmd.distortion_init = 1;
  return 0;
}
u32 h_sceHmdGetDistortionWorkMemorySize(void) { return 0x20000; }
u32 h_sceHmdGetDistortionWorkMemoryAlign(void) { return 0x400; }
s32 h_sceHmdDistortionSetOutputMinColor(float r, float g, float b) {
  return min_color(r, g, b, "Distortion");
}

struct hmd_distortion_param {
  const void *texture[2];
  const void *sampler;
  struct hmd_eye_uv uv[2];
  const void *output; /* sce::Gnm::RenderTarget */
  u64 arg8;
  u32 mode, reserved;
};

struct hmd_command {
  u32 *addr;
  u32 dwords;
};

static int nop_command(struct hmd_command *out) {
  if (!g_hmd.nop_cb) {
    g_hmd.nop_cb = vr2_dalloc(0x10000, 0x10000);
    if (!g_hmd.nop_cb)
      return -1;
    g_hmd.nop_cb[0] = 0xc0001000u; /* type-3 NOP with no body: 1 dword */
    g_hmd.nop_cb[1] = 0xc0001000u;
    g_hmd.nop_cb_dw = 2;
  }
  out->addr = g_hmd.nop_cb;
  out->dwords = g_hmd.nop_cb_dw;
  return 0;
}

static volatile u32 g_dist_pending;
static struct vr_frame g_dist_frame;

/* the game's flip of its output after a distortion command: the frame is ready (system.c) */
void hmd_distortion_flipped(s64 flip_arg) {
  if (!__atomic_exchange_n(&g_dist_pending, 0, __ATOMIC_ACQ_REL))
    return;
  struct vr_frame f = g_dist_frame;
  submit(&f, 0, flip_arg, "distortion flip");
}

static s32 distortion(s32 handle, const struct hmd_distortion_param *p, struct hmd_command *out,
                      u32 kind, const char *what) {
  if (!p || !out || !p->texture[0] || !p->texture[1] || !p->sampler)
    return HMD_ERR_PARAMETER_NULL;
  if (nop_command(out) != 0)
    return HMD_ERR_PARAMETER_INVALID;
  memset(&g_dist_frame, 0, sizeof g_dist_frame);
  g_dist_frame.source = SRC_DISTORTION;
  g_dist_frame.nlayers = 1;
  set_layer(&g_dist_frame.layer[0], kind, p->texture[0], p->texture[1], p->sampler, p->uv);
  set_pose(&g_dist_frame, 0);
  __atomic_store_n(&g_dist_pending, 1, __ATOMIC_RELEASE);
  static u32 n;
  LOG_FIRST(n, 3, "hmd: %s(0x%x): eye pictures kept, NOP command", what, handle);
  return 0;
}

s32 h_sceHmdGetDistortionCorrectionCommand(s32 h, const struct hmd_distortion_param *p,
                                                  struct hmd_command *out) {
  return distortion(h, p, out, LAYER_EYES, "GetDistortionCorrectionCommand");
}
s32 h_sceHmdGetWideNearDistortionCorrectionCommand(s32 h,
                                                          const struct hmd_distortion_param *p,
                                                          struct hmd_command *out) {
  return distortion(h, p, out, LAYER_EYES, "GetWideNearDistortionCorrectionCommand");
}
s32 h_sceHmdGet2dVrCommand(s32 h, const struct hmd_distortion_param *p,
                                  struct hmd_command *out) {
  return distortion(h, p, out, LAYER_SCREEN, "Get2dVrCommand");
}
s32 h_sceHmdDistortionGetCompoundEyeCorrectionCommand(void) {
  return HMD_ERR_PARAMETER_INVALID; /* as the real one */
}

/* libSceHmdDistortion exports the same functions under its own names; on the left as logged
 * defaults they gave a 0-byte work buffer and an unwritten command pointer (01e gap 5). */
u32 h_sceHmdDistortionGetWorkMemorySize(void) { return h_sceHmdGetDistortionWorkMemorySize(); }
u32 h_sceHmdDistortionGetWorkMemoryAlign(void) { return h_sceHmdGetDistortionWorkMemoryAlign(); }
s32 h_sceHmdDistortionGetCorrectionCommand(s32 h, const struct hmd_distortion_param *p,
                                           struct hmd_command *out) {
  return distortion(h, p, out, LAYER_EYES, "DistortionGetCorrectionCommand");
}
s32 h_sceHmdDistortionGetWideNearCorrectionCommand(s32 h, const struct hmd_distortion_param *p,
                                                   struct hmd_command *out) {
  return distortion(h, p, out, LAYER_EYES, "DistortionGetWideNearCorrectionCommand");
}
s32 h_sceHmdDistortionGet2dVrCommand(s32 h, const struct hmd_distortion_param *p,
                                     struct hmd_command *out) {
  return distortion(h, p, out, LAYER_SCREEN, "DistortionGet2dVrCommand");
}

/* ---------------------------------------------------------------- setup dialog */
static volatile u32 g_setup_status;

s32 h_sceHmdSetupDialogInitialize(void) {
  static u32 n;
  LOG_FIRST(n, 3, "hmdsetup: Initialize");
  g_setup_status = CDLG_STATUS_INITIALIZED;
  return 0;
}
s32 h_sceHmdSetupDialogOpen(const void *param) {
  /* OrbisHmdSetupDialogParam: CommonDialog base (48 bytes), u64 size, s32 user_id */
  s32 user = param ? *(const s32 *)((const u8 *)param + 56) : -1;
  static u32 n;
  LOG_FIRST(n, 3, "hmdsetup: Open(%p) user %d -> closes at once", param, user);
  if (user >= 0)
    g_vr.user_id = user;
  g_setup_status = CDLG_STATUS_FINISHED;
  return 0;
}
/* The status as a CommonDialog's goes: INITIALIZED after Initialize, FINISHED once opened (it closes at once).
 * Both Hatsune Miku games (reports 309, 319) wait for INITIALIZED before they open it: answered FINISHED from
 * Initialize on, they never opened it, never went on to VR and sat on a black screen ("hmdsetup: Initialize",
 * then nothing). Every other game opens it straight away. */
s32 h_sceHmdSetupDialogUpdateStatus(void) {
  /* a real dialog opened before the hooks went in sees the update call too */
  if (orig_sceHmdSetupDialogUpdateStatus)
    CALL_ORIG(s32(*)(void), sceHmdSetupDialogUpdateStatus);
  return g_setup_status ? (s32)g_setup_status : CDLG_STATUS_FINISHED;
}
s32 h_sceHmdSetupDialogGetStatus(void) { return (s32)g_setup_status; }
s32 h_sceHmdSetupDialogGetResult(struct hmd_setup_dialog_result *r) {
  static u32 n;
  LOG_FIRST(n, 3, "hmdsetup: GetResult -> OK");
  if (r)
    r->result = 0;
  return 0;
}
s32 h_sceHmdSetupDialogClose(void) { return 0; }
s32 h_sceHmdSetupDialogTerminate(void) {
  static u32 n;
  s32 real = orig_sceHmdSetupDialogTerminate
                 ? CALL_ORIG(s32(*)(void), sceHmdSetupDialogTerminate)
                 : 0;
  LOG_FIRST(n, 3, "hmdsetup: Terminate (real -> 0x%x)", real);
  g_setup_status = 0;
  return 0;
}

/* ---------------------------------------------------------------- VR service dialog */
static volatile u32 g_service_status;
s32 h_sceVrServiceDialogInitialize(void) {
  g_service_status = CDLG_STATUS_INITIALIZED;
  return 0;
}
/* What the game asked for and who asked, once per param address (and its first bytes): DOOM 3 VR (508, 531) opened it
 * ten times in 0.2 s, once more 8 s later with another param, and 2 s after that called address 0. The fields past
 * the CommonDialog base aren't known here, so the log carries them for the next report. */
static void service_dialog_say(const char *what, const void *p, u32 len, u64 from) {
  static const void *seen[8];
  static u32 nseen;
  for (u32 i = 0; i < nseen; i++)
    if (seen[i] == p)
      return;
  if (nseen >= 8)
    return;
  seen[nseen++] = p;
  char hex[3 * 96 + 1];
  u32 o = 0;
  for (u32 i = 0; p && i < len && i < 96; i++)
    o += (u32)agent_snprintf(hex + o, sizeof hex - o, "%02x%s", ((const u8 *)p)[i], (i & 7) == 7 ? " " : "");
  hex[o] = 0;
  const char *mod;
  u64 base = vr2_module_of(from, &mod);
  LOG("vrservice: %s(%p) from %s+0x%lx: %s", what, p, mod, (unsigned long)(from - base), p ? hex : "-");
}
s32 h_sceVrServiceDialogOpen(const void *param) {
  service_dialog_say("Open", param, 96, (u64)__builtin_return_address(0));
  LOG("vrservice: Open(%p) -> closes at once", param);
  g_service_status = CDLG_STATUS_FINISHED;
  return 0;
}
/* as the setup dialog's: INITIALIZED until it is opened */
s32 h_sceVrServiceDialogUpdateStatus(void) { return g_service_status ? (s32)g_service_status : CDLG_STATUS_FINISHED; }
s32 h_sceVrServiceDialogGetStatus(void) { return (s32)g_service_status; }
s32 h_sceVrServiceDialogGetResult(s32 *r) {
  if (r) {
    service_dialog_say("GetResult before", r, 32, (u64)__builtin_return_address(0));
    memset(r, 0, 8);
  }
  return 0;
}
s32 h_sceVrServiceDialogClose(void) { return 0; }
s32 h_sceVrServiceDialogTerminate(void) {
  g_service_status = 0;
  return 0;
}

