/* libSceCamera: a PlayStation Camera that is attached and delivers blank frames at its frame rate,
 * so games that need one for PS VR start and run; the PS VR tracking it fed is answered by
 * vrtracker.c instead. Getters report what was last set (or the camera's defaults).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "vr2.h"
#include "hooks_decl.h"

#define CAM_HANDLE 1
#define CAM_W 1280
#define CAM_H 800
static u8 g_cam_frame[CAM_W * CAM_H * 2] __attribute__((aligned(256)));
static struct {
  volatile u32 opened, started;
  u32 format[2][4];
  u32 framerate;
  struct cam_exposure_gain eg[2];
  struct cam_white_balance wb[2];
  struct cam_gamma gamma[2];
  u32 auto_eg[2], auto_wb[2], saturation[2], contrast[2], sharpness[2], dpc[2], lens[2];
  s32 hue[2];
  u64 count, frame_time, next_time;
  struct cam_config config;
} g_cam = {.framerate = 60};

s32 h_sceCameraIsAttached(s32 index) { return index == 0 ? 1 : 0; }

s32 h_sceCameraOpen(s32 user, s32 type, s32 index, void *param) {
  LOG("cam: Open(user %d, type %d, index %d) -> %d", user, type, index, CAM_HANDLE);
  g_cam.opened = 1;
  return CAM_HANDLE;
}
s32 h_sceCameraClose(s32 handle) {
  LOG("cam: Close(%d)", handle);
  g_cam.opened = g_cam.started = 0;
  return 0;
}
s32 h_sceCameraCloseByHandle(s32 handle) { return h_sceCameraClose(handle); }

s32 h_sceCameraStart(s32 handle, const void *param) {
  LOG("cam: Start(%d)", handle);
  g_cam.started = 1;
  g_cam.next_time = 0;
  return 0;
}
s32 h_sceCameraStartByHandle(s32 handle, const void *param) {
  return h_sceCameraStart(handle, param);
}
s32 h_sceCameraStop(s32 handle) {
  LOG("cam: Stop(%d)", handle);
  g_cam.started = 0;
  return 0;
}
s32 h_sceCameraStopByHandle(s32 handle) { return h_sceCameraStop(handle); }

s32 h_sceCameraSetConfig(s32 handle, const struct cam_config *c) {
  if (!c)
    return CAM_ERR_PARAM;
  LOG("cam: SetConfig(%d, type %u, fmt0 %u/%u/%u/%u fmt1 %u, %u fps)", handle, c->type,
      c->ext[0].format.level[0], c->ext[0].format.level[1], c->ext[0].format.level[2],
      c->ext[0].format.level[3], c->ext[1].format.level[0], c->ext[0].framerate);
  for (int d = 0; d < 2; d++)
    for (int l = 0; l < 4; l++)
      g_cam.format[d][l] = c->ext[d].format.level[l];
  if (c->ext[0].framerate)
    g_cam.framerate = c->ext[0].framerate;
  memcpy(&g_cam.config, c, sizeof g_cam.config);
  return 0;
}
s32 h_sceCameraSetConfigInternal(s32 handle, const struct cam_config *c) {
  return h_sceCameraSetConfig(handle, c);
}
s32 h_sceCameraGetConfig(s32 handle, struct cam_config *c) {
  if (!c)
    return CAM_ERR_PARAM;
  u32 size = c->size_this;
  memcpy(c, &g_cam.config, sizeof *c);
  c->size_this = size;
  return 0;
}
s32 h_sceCameraIsConfigChangeDone(void) { return 1; }

s32 h_sceCameraGetDeviceInfo(s32 handle, u32 *info) {
  if (!info)
    return CAM_ERR_PARAM;
  info[1] = 1, info[2] = 2, info[3] = 0; /* info and device revision */
  return 0;
}
s32 h_sceCameraGetDeviceConfig(s32 handle, void *cfg) {
  if (!cfg)
    return CAM_ERR_PARAM;
  return 0;
}
s32 h_sceCameraGetDeviceConfigWithoutHandle(void *cfg) { return cfg ? 0 : (s32)CAM_ERR_PARAM; }
s32 h_sceCameraGetProductInfo(u8 *info) {
  if (!info)
    return CAM_ERR_PARAM;
  memset(info, 0, 16);
  return 0;
}
s32 h_sceCameraGetMmapConnectedCount(u32 *count) {
  if (count)
    *count = 1;
  return 0;
}

s32 h_sceCameraSetVideoSync(s32 handle, const void *p) { return 0; }
s32 h_sceCameraSetVideoSyncInternal(s32 handle, const void *p) { return 0; }

#define CH_LOOP(ch) for (int d = 0; d < 2; d++) if ((ch) & (1 << d))
s32 h_sceCameraSetAutoExposureGain(s32 h, s32 ch, u32 en, void *o) {
  CH_LOOP(ch) g_cam.auto_eg[d] = en;
  return 0;
}
s32 h_sceCameraGetAutoExposureGain(s32 h, s32 ch, u32 *en, void *o) {
  if (en)
    *en = g_cam.auto_eg[ch & 2 ? 1 : 0];
  return en ? 0 : (s32)CAM_ERR_PARAM;
}
s32 h_sceCameraSetAutoWhiteBalance(s32 h, s32 ch, u32 en, void *o) {
  CH_LOOP(ch) g_cam.auto_wb[d] = en;
  return 0;
}
s32 h_sceCameraGetAutoWhiteBalance(s32 h, s32 ch, u32 *en, void *o) {
  if (en)
    *en = g_cam.auto_wb[ch & 2 ? 1 : 0];
  return en ? 0 : (s32)CAM_ERR_PARAM;
}
s32 h_sceCameraSetExposureGain(s32 h, s32 ch, const struct cam_exposure_gain *eg, void *o) {
  if (!eg)
    return CAM_ERR_PARAM;
  CH_LOOP(ch) g_cam.eg[d] = *eg;
  return 0;
}
s32 h_sceCameraGetExposureGain(s32 h, s32 ch, struct cam_exposure_gain *eg, void *o) {
  if (!eg)
    return CAM_ERR_PARAM;
  *eg = g_cam.eg[ch & 2 ? 1 : 0];
  return 0;
}
s32 h_sceCameraSetWhiteBalance(s32 h, s32 ch, const struct cam_white_balance *wb, void *o) {
  if (!wb)
    return CAM_ERR_PARAM;
  CH_LOOP(ch) g_cam.wb[d] = *wb;
  return 0;
}
s32 h_sceCameraGetWhiteBalance(s32 h, s32 ch, struct cam_white_balance *wb, void *o) {
  if (!wb)
    return CAM_ERR_PARAM;
  *wb = g_cam.wb[ch & 2 ? 1 : 0];
  return 0;
}
s32 h_sceCameraSetGamma(s32 h, s32 ch, const struct cam_gamma *g, void *o) {
  if (!g)
    return CAM_ERR_PARAM;
  CH_LOOP(ch) g_cam.gamma[d] = *g;
  return 0;
}
s32 h_sceCameraGetGamma(s32 h, s32 ch, struct cam_gamma *g, void *o) {
  if (!g)
    return CAM_ERR_PARAM;
  *g = g_cam.gamma[ch & 2 ? 1 : 0];
  return 0;
}
#define CAM_U32(Name, field)                                                                     \
  s32 h_sceCameraSet##Name(s32 h, s32 ch, u32 v, void *o) {                                     \
    CH_LOOP(ch) g_cam.field[d] = v;                                                              \
    return 0;                                                                                    \
  }                                                                                              \
  s32 h_sceCameraGet##Name(s32 h, s32 ch, u32 *v, void *o) {                                    \
    if (!v)                                                                                      \
      return CAM_ERR_PARAM;                                                                      \
    *v = g_cam.field[ch & 2 ? 1 : 0];                                                            \
    return 0;                                                                                    \
  }
CAM_U32(Saturation, saturation)
CAM_U32(Contrast, contrast)
CAM_U32(Sharpness, sharpness)
CAM_U32(DefectivePixelCancellation, dpc)
CAM_U32(LensCorrection, lens)
s32 h_sceCameraSetHue(s32 h, s32 ch, s32 v, void *o) {
  CH_LOOP(ch) g_cam.hue[d] = v;
  return 0;
}
s32 h_sceCameraGetHue(s32 h, s32 ch, s32 *v, void *o) {
  if (!v)
    return CAM_ERR_PARAM;
  *v = g_cam.hue[ch & 2 ? 1 : 0];
  return 0;
}
s32 h_sceCameraGetAttribute(s32 h, u32 *a) {
  if (!a)
    return CAM_ERR_PARAM;
  u32 size = a[0];
  memset(a + 1, 0, size > 8 && size < 0x200 ? size - 4 : 0);
  return 0;
}
s32 h_sceCameraSetAttribute(s32 h, const void *a) { return a ? 0 : (s32)CAM_ERR_PARAM; }

s32 h_sceCameraGetCalibrationData(const u32 *param, struct cam_calibration_data *out) {
  LOG("cam: GetCalibrationData");
  if (!param || !out)
    return CAM_ERR_PARAM;
  memset(out, 0, sizeof *out);
  out->format_type = param[1];
  out->function_type = param[2];
  return 0;
}
s32 h_sceCameraGetCalibData(s32 id, void *data, void *r) { return data ? 0 : (s32)CAM_ERR_PARAM; }
/* the FW writes the device id to arg 2 (a logged default left it unwritten) */
s32 h_sceCameraGetDeviceID(s32 handle, u64 *id) {
  if (!id)
    return CAM_ERR_PARAM;
  *id = 1;
  return 0;
}
s32 h_sceCameraGetDeviceIDWithoutOpen(s32 index, u64 *id) { return h_sceCameraGetDeviceID(index, id); }

static void fill_frame(struct cam_frame_data *fd) {
  struct cam_frame_data f;
  memset(&f, 0, sizeof f);
  for (int d = 0; d < 2; d++) {
    for (int l = 0; l < 4; l++) {
      u32 w = CAM_W >> l, h = CAM_H >> l;
      f.position[d][l].xsize = w;
      f.position[d][l].ysize = h;
      f.frame[d][l] = g_cam_frame;
      f.frame_garlic[d][l] = g_cam_frame;
      f.frame_size[d][l] = w * h * 2;
      f.meta.format[d][l] = g_cam.format[d][l];
    }
    f.status[d] = 1;
    f.meta.frame[d] = g_cam.count - 1;
    f.meta.timestamp[d] = g_cam.frame_time;
    f.meta.device_timestamp[d] = (u32)g_cam.frame_time;
    f.meta.exposure_gain[d] = g_cam.eg[d];
  }
  f.meta.acc_y = 1.0f;
  f.meta.vcounter = g_cam.count - 1;
  size_t hdr = 8, size = fd->size_this < sizeof f ? fd->size_this : sizeof f;
  if (size > hdr)
    memcpy((u8 *)fd + hdr, (u8 *)&f + hdr, size - hdr);
}

s32 h_sceCameraGetFrameData(s32 handle, struct cam_frame_data *fd) {
  static u32 n;
  if (!fd || fd->size_this > sizeof(struct cam_frame_data) + 64)
    return CAM_ERR_PARAM;
  if (!g_cam.started)
    return CAM_ERR_NOT_START;
  /* read mode bit 0: wait for the next frame */
  if ((fd->read_mode & 1) || g_cam.count == 0) {
    u64 t = now_us(), period = 1000000 / (g_cam.framerate ? g_cam.framerate : 60);
    if (g_cam.next_time > t)
      sceKernelUsleep((u32)(g_cam.next_time - t));
    g_cam.frame_time = now_us();
    g_cam.next_time =
        (g_cam.next_time > g_cam.frame_time ? g_cam.next_time : g_cam.frame_time) + period;
    g_cam.count++;
  }
  fill_frame(fd);
  LOG_FIRST(n, 2, "cam: GetFrameData(size %u, mode %u) frame %lu", fd->size_this, fd->read_mode,
            g_cam.count - 1);
  return 0;
}
s32 h_sceCameraIsValidFrameData(s32 handle, const struct cam_frame_data *fd) { return fd ? 1 : 0; }

/* the camera's microphone: not there */
s32 h_sceCameraAudioOpen(void) { return (s32)0x802e0005; }
s32 h_sceCameraAudioClose(void) { return 0; }
s32 h_sceCameraAudioGetData(void) { return (s32)0x802e0005; }
s32 h_sceCameraAudioGetData2(void) { return (s32)0x802e0005; }
s32 h_sceCameraAudioReset(void) { return 0; }
s32 h_sceCameraAccGetData(float *acc) {
  if (acc)
    acc[0] = 0, acc[1] = 1.0f, acc[2] = 0;
  return 0;
}
