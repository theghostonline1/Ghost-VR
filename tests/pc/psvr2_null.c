/*
 * A null PS VR2 for host tests of PS5XR (PLAN section 8): it stands in for
 * psvr2.c with a fixed head, PS VR2's own field of view (the out/in/top/bottom
 * tangents Hmd2 reports, as Horizon Call of the Mountain gets them), a 90 Hz
 * vblank clock, and a record of the last frame psvr2_submit got.
 */
#include "psvr2.h"
#include "psvr2_null.h"

#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

null_hmd g_null = {
    .fov = {1.8418f, 0.9472f, 1.3290f, 1.3290f},
    .head = {{0, 1.6f, 0}, {0, 0, 0, 1}},
    .ipd = 0.063f,
    .last_buf = -1,
};

static const uint64_t period_us = 11111; /* 90 Hz */
static uint64_t t0_us;
static int mode = PSVR2_MODE_90;

uint64_t psvr2_now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t t = (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
    if (!t0_us)
        t0_us = t;
    return t;
}

int sceKernelUsleep(unsigned usec)
{
    return usleep(usec);
}

/* the system notification PS5XR sends when a render size failed: printed on the host */
int sceKernelSendNotificationRequest(int device, void *request, size_t size, int flags)
{
    (void)device, (void)size, (void)flags;
    fprintf(stderr, "notification: %s\n", (const char *)request + 45);
    return 0;
}

int psvr2_init(void) { return 0; }
const void *psvr2_mirror_buffer(size_t *size) { *size = 0; return NULL; }
int psvr2_init_output(void) { return 0; }
void psvr2_set_defer_output(int on) { (void)on; }
int psvr2_selftest(const char *tag, int frames) { (void)tag; (void)frames; return 0; }
void psvr2_set_clean_init_thread(int on) { (void)on; }
void psvr2_shutdown(void) {}
int psvr2_ready(void) { return 1; }

void psvr2_get_info(psvr2_info *info)
{
    memset(info, 0, sizeof *info);
    memcpy(info->fov, g_null.fov, sizeof info->fov);
    info->panel_w = 2000;
    info->panel_h = 2040;
    info->ipd = g_null.ipd;
    info->worn = 1;
}

int psvr2_output_start(uint32_t eye_w, uint32_t eye_h, void *const *buffers, int count, int m)
{
    g_null.eye_w = eye_w;
    g_null.eye_h = eye_h;
    for (int i = 0; i < count && i < 8; i++)
        g_null.buffers[i] = buffers[i];
    mode = m;
    return 0;
}

void psvr2_tv_mode(uint32_t w, uint32_t h)
{
    (void)w;
    (void)h;
}

int psvr2_set_warp(const warp_axis warp[2][2], uint32_t eye_w, uint32_t eye_h)
{
    memcpy(g_null.warp, warp, sizeof g_null.warp);
    (void)eye_w;
    (void)eye_h;
    return 0;
}

void psvr2_output_stop(void) {}
int psvr2_output_mode(void) { return mode; }
int psvr2_output_set_mode(int m) { mode = m; return 0; }
float psvr2_refresh_hz(void) { return 90.0f; }
float psvr2_frame_hz(void) { return 90.0f; }

int psvr2_begin_frame(uint64_t frame, uint64_t *display_us)
{
    (void)frame;
    *display_us = psvr2_now_us() + 2 * period_us;
    return 0;
}

int psvr2_vblank(uint64_t *count, uint64_t *time_us)
{
    const uint64_t t = psvr2_now_us();
    const uint64_t n = (t - t0_us) / period_us;
    *count = n;
    *time_us = t0_us + n * period_us;
    return 0;
}

int psvr2_submit(int buf, uint64_t frame, uint64_t display_us, const psvr2_pose *pose, const float tan_left[4],
                 const float tan_right[4])
{
    (void)display_us;
    g_null.last_buf = buf;
    g_null.last_frame = frame;
    g_null.last_pose = *pose;
    memcpy(g_null.last_tan[0], tan_left, sizeof g_null.last_tan[0]);
    memcpy(g_null.last_tan[1], tan_right, sizeof g_null.last_tan[1]);
    g_null.submits++;
    return 0;
}

int psvr2_head(uint64_t time_us, psvr2_pose *device, psvr2_pose eyes[2], float lin_vel[3], float ang_vel[3])
{
    (void)time_us;
    if (device)
        *device = g_null.head;
    if (eyes)
        for (int e = 0; e < 2; e++) {
            /* The head's orientation is identity in these tests, so the eyes sit on its x axis. */
            eyes[e] = g_null.head;
            eyes[e].pos[0] += (e ? 0.5f : -0.5f) * g_null.ipd;
        }
    if (lin_vel)
        memset(lin_vel, 0, 12);
    if (ang_vel)
        memset(ang_vel, 0, 12);
    return 1;
}

void psvr2_poll(void) {}

void psvr2_get_controller(int side, uint64_t time_us, psvr2_controller *out)
{
    (void)time_us;
    *out = g_null.ctl[side & 1];
}

void psvr2_repeat_frame(uint64_t frame)
{
    (void)frame;
    g_null.repeats++;
}

void psvr2_haptic(int side, float amplitude, float seconds) { (void)side; (void)amplitude; (void)seconds; }
void psvr2_headset_haptic(float amplitude) { (void)amplitude; }
void psvr2_set_trigger(int side, uint32_t m, const uint8_t data[4]) { (void)side; (void)m; (void)data; }
void psvr2_set_weapon_triggers(int hands) { (void)hands; }

void psvr2_inject(int side, int pose_set, const psvr2_pose *pose, int input_set, const psvr2_controller *input,
                  uint64_t until_us)
{
    (void)side; (void)pose_set; (void)pose; (void)input_set; (void)input; (void)until_us;
}

int psvr2_worn(void) { return !g_null.unworn; }
int psvr2_take_recenter(void) { return 0; }
void psvr2_take_pace(float out[4]) { memset(out, 0, 16); }
void psvr2_set_mirror(int on) { (void)on; }
void psvr2_set_dualsense(int use) { (void)use; }
int psvr2_user(void) { return 0; }
int psvr2_exit_requested(void) { return 0; }
void psvr2_request_exit(void) {}
void psvr2_get_stats(psvr2_stats *out)
{
    memset(out, 0, sizeof *out);
    out->late = g_null.late;
}
void psvr2_note_gpu(uint64_t us) { g_null.gpu_us = us; }

/* xr_debug.c (the debug server) is left out of host builds, except the reload test
 * (tests/pc/test_reload.c, PSVR2_NULL_DEBUG_SERVER), which runs the real one. */
#ifndef PSVR2_NULL_DEBUG_SERVER
struct ps5xr_session;
void debug_start(void) {}
void debug_stop(void) {}
struct ps5xr_session *debug_session(void) { return 0; }
void debug_set_session(struct ps5xr_session *s) { (void)s; }
#endif

void psvr2_direct_memory(uint64_t *pool, uint64_t *allocated, uint64_t *largest_free)
{
    *pool = *allocated = *largest_free = 0;
}

/* the Mac's stand-in heap: 40 MB in use, 64 at most, 96 from the system */
int psvr2_libc_heap(uint64_t *in_use, uint64_t *most, uint64_t *system)
{
    *in_use = 40ull << 20, *most = 64ull << 20, *system = 96ull << 20;
    return 0;
}

uint64_t psvr2_direct_largest_free(void)
{
    return g_null.dmem_largest ? g_null.dmem_largest : UINT64_MAX;
}

/* Eye gaze and hand tracking (psvr2.h since 0.9.17's WiVRn work): the null headset has neither. */
int psvr2_gaze(psvr2_pose *out)
{
    (void)out;
    return 0;
}
int psvr2_hands_supported(void) { return 0; }
void psvr2_hands_enable(int on) { (void)on; }
int psvr2_hand_joints(int side, uint64_t time_us, psvr2_hand *out)
{
    (void)side, (void)time_us, (void)out;
    return 0;
}
