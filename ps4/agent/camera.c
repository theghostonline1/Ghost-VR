/* libSceCamera: a PlayStation Camera that is attached and delivers pictures at its frame rate.
 * PS VR's own tracking from it is answered by vrtracker.c. Games that find the controllers in the
 * pictures themselves (Dreams' MmTracker: stereo peaks of each Move's sphere colour, research/07)
 * see what the PS Camera would see of the PS VR2 player: every lit Move sphere where its Sense
 * controller is, in the colour the game gave it, on black, in both of the camera's pictures. The
 * camera model is the PS Camera's as games use it: 1280x800 per eye, focal length 823.63 px, centre
 * (640, 400), the two lenses 8 cm apart (MmTracker: Z = 65.890396 / disparity), RAW16 Bayer BGGR
 * with 12-bit samples (shadPS4's conversion), and a calibration mesh that leaves points where they
 * are. Getters report what was last set (or the camera's defaults).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "vr2.h"
#include "hooks_decl.h"

#define CAM_HANDLE 1
#define CAM_W 1280
#define CAM_H 800
#define CAM_IMG (CAM_W * CAM_H * 2)
#define CAM_F 823.63f          /* focal length in pixels */
#define CAM_CX 640.0f
#define CAM_CY 400.0f
#define CAM_BASELINE 0.08f     /* metres between the lenses */
#define CAM_MESH_H 44          /* calibration mesh: 44 x 29 vertices (1276, libSceCamera's maximum) */
#define CAM_MESH_V 29
/* blank pictures for what isn't drawn (scaled levels, or no GPU memory for the drawn ones) */
static u8 g_cam_frame[CAM_IMG] __attribute__((aligned(256)));
static struct {
  volatile u32 opened, started;
  u32 format[2][4];
  u32 framerate;
  struct cam_exposure_gain eg[2];
  struct cam_white_balance wb[2];
  struct cam_gamma gamma[2];
  u32 auto_eg[2], auto_wb[2], saturation[2], contrast[2], sharpness[2], dpc[2], lens[2];
  s32 hue[2];
  u64 t0, period;
  struct cam_config config;
  /* drawn pictures: two sets (frame n uses set n & 1, so a picture being read is never redrawn),
   * left and right; the box last drawn in each, to clear */
  u16 *img[2][2];
  s32 box[2][2][CAM_MAX_SPHERES][4];
  u32 nbox[2][2];
  volatile u64 drawn; /* frame number + 1 last drawn */
  volatile u32 lock;
  u32 tried_alloc;
  struct {
    void *thread;
    u64 frame;
  } reader[8];
} g_cam = {.framerate = 60};

static float cam_sqrt(float x) {
  float r;
  __asm__("sqrtss %1, %0" : "=x"(r) : "x"(x));
  return r;
}

static void cam_lock(void) {
  while (__atomic_exchange_n(&g_cam.lock, 1, __ATOMIC_ACQUIRE))
    sceKernelUsleep(20);
}
static void cam_unlock(void) { __atomic_store_n(&g_cam.lock, 0, __ATOMIC_RELEASE); }

/* GPU-visible memory for the drawn pictures (the game's GPU reads them) */
static void cam_alloc(void) {
  if (g_cam.tried_alloc)
    return;
  g_cam.tried_alloc = 1;
  u8 *m = vr2_dalloc(4 * (size_t)CAM_IMG, 0x10000);
  if (!m) {
    LOG("cam: no memory for the drawn pictures: the camera shows black");
    return;
  }
  for (int set = 0; set < 2; set++)
    for (int eye = 0; eye < 2; eye++)
      g_cam.img[set][eye] = (u16 *)(m + (size_t)(set * 2 + eye) * CAM_IMG);
  LOG("cam: pictures drawn at %p (4 x %u KB)", m, CAM_IMG >> 10);
}

static void clear_boxes(int set, int eye) {
  u16 *img = g_cam.img[set][eye];
  for (u32 i = 0; i < g_cam.nbox[set][eye]; i++) {
    s32 *b = g_cam.box[set][eye][i];
    for (s32 y = b[1]; y < b[3]; y++)
      memset(img + (size_t)y * CAM_W + b[0], 0, (size_t)(b[2] - b[0]) * 2);
  }
  g_cam.nbox[set][eye] = 0;
}

/* a lit sphere of radius r px at (cx, cy), RGB 0..255 into BGGR 12-bit, its edge anti-aliased */
static void draw_disc(int set, int eye, float cx, float cy, float r, const u8 rgb[3]) {
  s32 x0 = (s32)(cx - r - 2), x1 = (s32)(cx + r + 3), y0 = (s32)(cy - r - 2), y1 = (s32)(cy + r + 3);
  x0 = x0 < 0 ? 0 : x0, y0 = y0 < 0 ? 0 : y0;
  x1 = x1 > CAM_W ? CAM_W : x1, y1 = y1 > CAM_H ? CAM_H : y1;
  if (x0 >= x1 || y0 >= y1 || g_cam.nbox[set][eye] >= CAM_MAX_SPHERES)
    return;
  s32 *b = g_cam.box[set][eye][g_cam.nbox[set][eye]++];
  b[0] = x0, b[1] = y0, b[2] = x1, b[3] = y1;
  u16 *img = g_cam.img[set][eye];
  for (s32 y = y0; y < y1; y++) {
    float dy = (float)y + 0.5f - cy;
    for (s32 x = x0; x < x1; x++) {
      float dx = (float)x + 0.5f - cx, cover = r + 0.5f - cam_sqrt(dx * dx + dy * dy);
      if (cover <= 0)
        continue;
      if (cover > 1)
        cover = 1;
      /* BGGR: even rows B G, odd rows G R */
      int c = (y & 1) ? ((x & 1) ? 0 : 1) : ((x & 1) ? 1 : 2);
      u32 v = (u32)((float)rgb[c] * 16.0f * cover);
      u16 *px = img + (size_t)y * CAM_W + x;
      if (v > *px)
        *px = (u16)v;
    }
  }
}

/* Draws frame n's pictures (once, whichever reader asks first) */
static void draw_frame(u64 n) {
  if (!g_cam.img[0][0] || __atomic_load_n(&g_cam.drawn, __ATOMIC_ACQUIRE) == n + 1)
    return;
  cam_lock();
  if (g_cam.drawn != n + 1) {
    int set = (int)(n & 1);
    clear_boxes(set, 0);
    clear_boxes(set, 1);
    struct cam_sphere sp[CAM_MAX_SPHERES];
    int ns = move_camera_spheres(sp, CAM_MAX_SPHERES);
    int old = (vr_profile() & PROFILE_CAM_MIRROR) != 0;
    for (int i = 0; i < ns; i++) {
      /* The PS Camera's pictures come mirrored, the player's right on the picture's right: drawn
       * the other way, Dreams' tracker swapped the hands and moved them backwards (console 11-16,
       * the user in the headset; mirrored, both right). PROFILE_CAM_MIRROR draws the old way. */
      float z = sp[i].pos[2], x = old ? -sp[i].pos[0] : sp[i].pos[0], y = sp[i].pos[1];
      if (z < 0.15f || z > 5.5f)
        continue;
      float u = CAM_CX + CAM_F * x / z, v = CAM_CY - CAM_F * y / z, r = CAM_F * sp[i].radius / z;
      /* the left lens is the origin; the right one sees the point CAM_F * baseline / z further left */
      draw_disc(set, 0, u, v, r, sp[i].rgb);
      draw_disc(set, 1, u - CAM_F * CAM_BASELINE / z, v, r, sp[i].rgb);
      static u32 nlog;
      if (nlog < 6 || (n % 600) == 0) {
        nlog++;
        LOG("cam: frame %lu sphere %d rgb %u %u %u at %f %f %f m -> %f %f r %f px", n, i,
            sp[i].rgb[0], sp[i].rgb[1], sp[i].rgb[2], sp[i].pos[0], sp[i].pos[1], z, u, v, r);
      }
    }
    __atomic_store_n(&g_cam.drawn, n + 1, __ATOMIC_RELEASE);
  }
  cam_unlock();
}

/* The camera checks a game makes before it offers VR: logged once each, so a report shows whether a
 * game that never opened the headset asked for the camera first (Minecraft 277: GetDeviceInformation
 * ready and worn, the setup dialog, then 90 s without sceHmdOpen and no camera line to say why). */
s32 h_sceCameraIsAttached(s32 index) {
  static u32 n;
  LOG_FIRST(n, 4, "cam: IsAttached(%d) -> %d", index, index == 0 ? 1 : 0);
  return index == 0 ? 1 : 0;
}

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
  /* one free-running camera for every reader: its clock starts at the first start */
  if (!g_cam.t0) {
    g_cam.period = 1000000 / (g_cam.framerate ? g_cam.framerate : 60);
    g_cam.t0 = now_us();
  }
  cam_alloc();
  g_cam.started = 1;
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
  /* types 1-5 are presets that leave the extension blank: their base formats (left, right) as
   * shadPS4 lists them, 0 YUV422, 1 RAW16. Dreams' VR camera thread uses type 5. */
  static const u8 k_preset[5][2] = {{0, 1}, {0, 0}, {0, 0}, {1, 1}, {0, 1}};
  if (c->type >= 1 && c->type <= 5)
    for (int d = 0; d < 2; d++)
      g_cam.format[d][0] = k_preset[c->type - 1][d];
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
  static u32 n;
  LOG_FIRST(n, 2, "cam: GetDeviceInfo(%d)", handle);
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
  static u32 n;
  LOG_FIRST(n, 2, "cam: GetProductInfo");
  if (!info)
    return CAM_ERR_PARAM;
  memset(info, 0, 16);
  return 0;
}
s32 h_sceCameraGetMmapConnectedCount(u32 *count) {
  static u32 n;
  LOG_FIRST(n, 2, "cam: GetMmapConnectedCount -> 1");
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
/* the attribute block: size, channels, ..., exposure and gain at +0x18 (control, exposure, gain,
 * mode; Dreams: manual, 100 then 20, gain 100), reported back in each frame's meta */
s32 h_sceCameraSetAttribute(s32 h, const u32 *a) {
  if (!a)
    return CAM_ERR_PARAM;
  if (a[0] >= 0x28) {
    struct cam_exposure_gain eg = {a[6], a[7], a[8], a[9]};
    CH_LOOP(a[1]) g_cam.eg[d] = eg;
    static u32 n;
    LOG_FIRST(n, 4, "cam: SetAttribute(channels %u, exposure control %u, exposure %u, gain %u)",
              a[1], a[6], a[7], a[8]);
  }
  return 0;
}

s32 h_sceCameraGetCalibrationData(const u32 *param, struct cam_calibration_data *out) {
  LOG("cam: GetCalibrationData");
  if (!param || !out)
    return CAM_ERR_PARAM;
  memset(out, 0, sizeof *out);
  out->format_type = param[1];
  out->function_type = param[2];
  /* a mesh that maps every point to itself (either way round): the pictures are drawn rectified.
   * MmTracker looks points up bilinearly in it, in 0..1 picture coordinates. */
  for (int c = 0; c < 2; c++) {
    struct cam_calibration_element *e = &out->data[c];
    e->h_vertices = CAM_MESH_H, e->v_vertices = CAM_MESH_V;
    for (int r = 0; r < CAM_MESH_V; r++)
      for (int k = 0; k < CAM_MESH_H; k++) {
        e->x_table[r * CAM_MESH_H + k] = (float)k / (float)(CAM_MESH_H - 1);
        e->y_table[r * CAM_MESH_H + k] = (float)r / (float)(CAM_MESH_V - 1);
      }
  }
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

static void fill_frame(struct cam_frame_data *fd, u64 n) {
  struct cam_frame_data f;
  memset(&f, 0, sizeof f);
  u64 ts = g_cam.t0 + n * g_cam.period;
  for (int d = 0; d < 2; d++) {
    for (int l = 0; l < 4; l++) {
      u32 w = CAM_W >> l, h = CAM_H >> l;
      void *pic = g_cam_frame;
      if (l == 0 && g_cam.format[d][0] == 1 && g_cam.img[n & 1][d]) /* RAW16: the drawn picture */
        pic = g_cam.img[n & 1][d];
      f.position[d][l].xsize = w;
      f.position[d][l].ysize = h;
      f.frame[d][l] = pic;
      f.frame_garlic[d][l] = pic;
      f.frame_size[d][l] = w * h * 2;
      f.meta.format[d][l] = g_cam.format[d][l];
    }
    f.status[d] = 1;
    f.meta.frame[d] = n;
    f.meta.timestamp[d] = ts;
    f.meta.device_timestamp[d] = (u32)ts;
    f.meta.exposure_gain[d] = g_cam.eg[d];
  }
  f.meta.acc_y = 1.0f;
  f.meta.vcounter = n;
  size_t hdr = 8, size = fd->size_this < sizeof f ? fd->size_this : sizeof f;
  if (size > hdr)
    memcpy((u8 *)fd + hdr, (u8 *)&f + hdr, size - hdr);
}

/* each reading thread gets each frame once: read mode bit 0 waits for the next frame, and in read
 * mode 0 a thread that already has the newest one waits for the next too (Dreams' camera thread
 * reads in mode 0 in a loop with no sleep of its own, so a camera at its frame rate paces it). Other
 * modes get the newest frame at once (DiRT Rally, below). */
static int reader_slot(void) {
  void *self = scePthreadSelf();
  for (int i = 0; i < 8; i++)
    if (g_cam.reader[i].thread == self)
      return i;
  for (int i = 0; i < 8; i++)
    if (!g_cam.reader[i].thread && __atomic_compare_exchange_n(&g_cam.reader[i].thread, &(void *){0},
                                                                self, 0, __ATOMIC_ACQ_REL,
                                                                __ATOMIC_ACQUIRE))
      return i;
  return -1;
}

s32 h_sceCameraGetFrameData(s32 handle, struct cam_frame_data *fd) {
  static u32 nlog;
  if (!fd || fd->size_this > sizeof(struct cam_frame_data) + 64)
    return CAM_ERR_PARAM;
  if (!g_cam.started || !g_cam.period)
    return CAM_ERR_NOT_START;
  u64 n = (now_us() - g_cam.t0) / g_cam.period;
  int slot = reader_slot();
  /* The "a thread that already has the newest frame waits for the next" pacing is for read mode 0
   * only (Dreams). DiRT Rally reads in mode 0x10 once per game frame from its tracker thread, right
   * after clearing its frame buffer; its watcher (eboot 0xce1190) reads status[0] of that same buffer
   * in the same frame, and when it sees 0 for 1 s it restarts the headset setup and recalibrates
   * (reason 3 at 0xce1940): the wait kept the buffer at 0 whenever it looked, so the recalibration
   * message came back every 8-15 s. Without bit 0 the camera answers at once with the newest frame,
   * as PS4's does. */
  if ((fd->read_mode & 1) || (fd->read_mode == 0 && slot >= 0 && g_cam.reader[slot].frame == n + 1))
    n++;
  u64 at = g_cam.t0 + n * g_cam.period, t = now_us();
  if (at > t)
    sceKernelUsleep((u32)(at - t));
  if (slot >= 0)
    g_cam.reader[slot].frame = n + 1;
  if (g_cam.format[0][0] == 1)
    draw_frame(n);
  fill_frame(fd, n);
  LOG_FIRST(nlog, 2, "cam: GetFrameData(size %u, mode %u) frame %lu", fd->size_this, fd->read_mode, n);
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
