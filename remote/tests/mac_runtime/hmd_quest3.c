/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * A Quest 3 stand-in headset for PS5XR on the Mac (MoltenVK), so the real
 * WiVRn client can run here as the receiving end of the PS5 WiVRn server.
 * Same psvr2.h surface as ghostvr/tests/pc/psvr2_null.c (which it follows),
 * with Quest 3 values: 2064x2208 per eye, 120 Hz (GV_Q3_HZ = 72/80/90/120),
 * the Quest 3 field of view, a head that turns slowly and controllers in front
 * of it with a trigger press every two seconds (GV_Q3_SCRIPT=0: still and idle).
 *
 * GV_Q3_PANEL=WxH + GV_Q3_NAME: another Quest's recommended size and name, e.g. a Quest 1 as adam's
 * log shows it (GV_Q3_PANEL=1440x1591 GV_Q3_NAME="Oculus Quest" GV_Q3_HZ=72).
 *
 * GV_Q3_DUMP_DIR + GV_Q3_DUMP_EVERY=N: every Nth shown frame is written there
 * as a PPM (both eyes side by side, as the client composed them), so tests can
 * check what the client put on screen. Haptics are logged to stderr.
 */
#include "psvr2.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static struct {
	float fov[4];
	float ipd;
	float hz;
	int script;
	uint32_t eye_w, eye_h;
	void * buffers[8];
	int count;
	int mode;
	uint64_t submits, repeats;
	const char * dump_dir;
	int dump_every;
} q3 = {
        /* tangents out, in, top, bottom of the left eye: XrFovf -0.890/+0.733/+0.855/-0.855 rad */
        .fov = {1.2346f, 0.8972f, 1.1508f, 1.1508f},
        .ipd = 0.0635f,
        .hz = 120.f,
        .script = 1,
};

static uint64_t t0_us;

uint64_t psvr2_now_us(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	uint64_t t = (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
	if (!t0_us)
		t0_us = t;
	return t;
}

static uint64_t period_us(void) { return (uint64_t)(1000000.0f / q3.hz + 0.5f); }

int sceKernelUsleep(unsigned usec) { return usleep(usec); }

/* The console's direct memory on the Mac: a 12 GiB pool whose largest free block is GV_SIM_DMEM_FREE_MB (all of it when
 * unset), so a streamed session's memory reads and PS5XR's size learner can be driven here (MADiSON 472). */
size_t sceKernelGetDirectMemorySize(void) { return (size_t)12 << 30; }
int sceKernelAvailableDirectMemorySize(int64_t start, int64_t end, size_t align, int64_t *start_out, size_t *size_out)
{
	const char *mb = getenv("GV_SIM_DMEM_FREE_MB");
	(void)align;
	*start_out = start;
	*size_out = mb ? (size_t)strtoull(mb, NULL, 10) << 20 : (size_t)(end - start);
	return 0;
}

int sceKernelSendNotificationRequest(int device, void * request, size_t size, int flags)
{
	(void)device, (void)size, (void)flags;
	fprintf(stderr, "quest3: notification: %s\n", (const char *)request + 45);
	return 0;
}

int psvr2_init(void)
{
	const char * hz = getenv("GV_Q3_HZ");
	if (hz && atof(hz) > 30.f)
		q3.hz = (float)atof(hz);
	const char * s = getenv("GV_Q3_SCRIPT");
	if (s)
		q3.script = atoi(s);
	q3.dump_dir = getenv("GV_Q3_DUMP_DIR");
	const char * every = getenv("GV_Q3_DUMP_EVERY");
	q3.dump_every = every ? atoi(every) : 0;
	fprintf(stderr, "quest3: stand-in headset %.0f Hz, script %d\n", q3.hz, q3.script);
	return 0;
}
const void * psvr2_mirror_buffer(size_t * size) { *size = 0; return NULL; }
int psvr2_init_output(void) { return 0; }
void psvr2_set_defer_output(int on) { (void)on; }
int psvr2_selftest(const char * tag, int frames) { (void)tag; (void)frames; return 0; }
void psvr2_set_clean_init_thread(int on) { (void)on; }
void psvr2_shutdown(void) {}
int psvr2_ready(void) { return 1; }

void psvr2_get_info(psvr2_info * info)
{
	memset(info, 0, sizeof *info);
	memcpy(info->fov, q3.fov, sizeof info->fov);
	uint32_t pw = 2064, ph = 2208;
	const char * panel = getenv("GV_Q3_PANEL");
	if (panel)
		sscanf(panel, "%ux%u", &pw, &ph);
	info->panel_w = pw;
	info->panel_h = ph;
	info->ipd = q3.ipd;
	info->worn = 1;
	/* What Meta's runtime tells an app on a Quest 3 (the WiVRn client sizes its
	 * stream request from the recommended rect). */
	const char * name = getenv("GV_Q3_NAME");
	snprintf(info->system_name, sizeof info->system_name, "%s", name && *name ? name : "Meta Quest 3");
	info->vendor_id = 0x2833; /* Oculus VR */
	info->render_w = pw;
	info->render_h = ph;
}

int psvr2_output_start(uint32_t eye_w, uint32_t eye_h, void * const * buffers, int count, int m)
{
	q3.eye_w = eye_w;
	q3.eye_h = eye_h;
	q3.count = count < 8 ? count : 8;
	for (int i = 0; i < q3.count; i++)
		q3.buffers[i] = buffers[i];
	q3.mode = m;
	fprintf(stderr, "quest3: output %ux%u per eye, %d buffers\n", eye_w, eye_h, count);
	return 0;
}

void psvr2_tv_mode(uint32_t w, uint32_t h)
{
    (void)w;
    (void)h;
}

int psvr2_set_warp(const warp_axis warp[2][2], uint32_t eye_w, uint32_t eye_h)
{
	(void)warp, (void)eye_w, (void)eye_h;
	return 0;
}

void psvr2_output_stop(void) {}
int psvr2_output_mode(void) { return q3.mode; }
int psvr2_output_set_mode(int m) { q3.mode = m; return 0; }
float psvr2_refresh_hz(void) { return q3.hz; }
float psvr2_frame_hz(void) { return q3.hz; }

int psvr2_begin_frame(uint64_t frame, uint64_t * display_us)
{
	(void)frame;
	/* pace like a headset: wait for the next vblank, display two periods out */
	const uint64_t p = period_us(), t = psvr2_now_us();
	const uint64_t next = t0_us + ((t - t0_us) / p + 1) * p;
	if (next > t)
		usleep((useconds_t)(next - t));
	*display_us = next + 2 * p;
	return 0;
}

int psvr2_vblank(uint64_t * count, uint64_t * time_us)
{
	const uint64_t t = psvr2_now_us(), p = period_us();
	const uint64_t n = (t - t0_us) / p;
	*count = n;
	*time_us = t0_us + n * p;
	return 0;
}

static void dump(int buf)
{
	if (!q3.dump_dir || q3.dump_every <= 0 || buf < 0 || buf >= q3.count || !q3.buffers[buf])
		return;
	if (q3.submits % (uint64_t)q3.dump_every)
		return;
	char path[512];
	snprintf(path, sizeof path, "%s/frame_%06llu.ppm", q3.dump_dir, (unsigned long long)q3.submits);
	FILE * f = fopen(path, "wb");
	if (!f)
		return;
	const uint32_t w = 2 * q3.eye_w, h = q3.eye_h;
	fprintf(f, "P6\n%u %u\n255\n", w, h);
	const uint8_t * px = q3.buffers[buf];
	uint8_t * row = malloc((size_t)w * 3);
	for (uint32_t y = 0; y < h && row; y++)
	{
		for (uint32_t x = 0; x < w; x++)
			memcpy(row + x * 3, px + ((size_t)y * w + x) * 4, 3);
		fwrite(row, 3, w, f);
	}
	free(row);
	fclose(f);
}

int psvr2_submit(int buf, uint64_t frame, uint64_t display_us, const psvr2_pose * pose, const float tan_left[4],
                 const float tan_right[4])
{
	(void)frame, (void)display_us, (void)pose, (void)tan_left, (void)tan_right;
	q3.submits++;
	dump(buf);
	return 0;
}

/* Head motion while scripted (GV_Q3_SCRIPT), an exact function of time so the
 * poses the client reports for any time are ground truth:
 *   1: 1.6 m up, turning +-20 degrees about y at 0.2 Hz (default; calm)
 *   2: +-34 degrees at 1 Hz (up to 216 deg/s, a quick head turn) and swaying
 *      +-15 cm sideways at 0.7 Hz (up to 0.66 m/s): prediction stress */
static void motion_at(uint64_t t_us, float * yaw, float * dyaw, float * x, float * dx)
{
	*yaw = *dyaw = *x = *dx = 0.f;
	if (!q3.script)
		return;
	const float t = (float)(t_us - t0_us) * 1e-6f, tau = 2.f * 3.14159265f;
	const float amp = q3.script == 2 ? 0.6f : 0.349f, f = q3.script == 2 ? 1.0f : 0.2f;
	*yaw = amp * sinf(tau * f * t);
	*dyaw = amp * tau * f * cosf(tau * f * t);
	if (q3.script == 2)
	{
		*x = 0.15f * sinf(tau * 0.7f * t);
		*dx = 0.15f * tau * 0.7f * cosf(tau * 0.7f * t);
	}
}

static float yaw_at(uint64_t t_us)
{
	float yaw, dyaw, x, dx;
	motion_at(t_us, &yaw, &dyaw, &x, &dx);
	return yaw;
}

static void yaw_pose(float yaw, float x, float y, float z, psvr2_pose * out)
{
	const float c = cosf(yaw), s = sinf(yaw);
	out->pos[0] = c * x + s * z;
	out->pos[1] = y;
	out->pos[2] = -s * x + c * z;
	out->quat[0] = 0.f;
	out->quat[1] = sinf(yaw * 0.5f);
	out->quat[2] = 0.f;
	out->quat[3] = cosf(yaw * 0.5f);
}

int psvr2_head(uint64_t time_us, psvr2_pose * device, psvr2_pose eyes[2], float lin_vel[3], float ang_vel[3])
{
	const uint64_t t = time_us ? time_us : psvr2_now_us();
	float yaw, dyaw, sway, dsway;
	motion_at(t, &yaw, &dyaw, &sway, &dsway);
	psvr2_pose head;
	yaw_pose(yaw, 0.f, 0.f, 0.f, &head);
	head.pos[0] = sway;
	head.pos[1] = 1.6f;
	if (device)
		*device = head;
	if (eyes)
		for (int e = 0; e < 2; e++)
		{
			yaw_pose(yaw, (e ? 0.5f : -0.5f) * q3.ipd, 1.6f, 0.f, &eyes[e]);
			eyes[e].pos[0] += sway;
		}
	if (lin_vel)
	{
		memset(lin_vel, 0, 12);
		lin_vel[0] = dsway;
	}
	if (ang_vel)
	{
		memset(ang_vel, 0, 12);
		ang_vel[1] = dyaw;
	}
	return 1;
}

void psvr2_poll(void) {}

void psvr2_get_controller(int side, uint64_t time_us, psvr2_controller * out)
{
	const uint64_t t = time_us ? time_us : psvr2_now_us();
	memset(out, 0, sizeof *out);
	out->connected = 1;
	out->tracked = 1;
	out->source = 1;
	yaw_pose(yaw_at(t), side ? 0.2f : -0.2f, 1.2f, -0.35f, &out->pose);
	if (q3.script)
	{
		const uint64_t ms = (t - t0_us) / 1000u;
		if (ms % 2000u < 200u)
		{
			out->trigger = 1.f;
			out->buttons |= PSVR2_BTN_TRIGGER;
		}
	}
}

void psvr2_repeat_frame(uint64_t frame)
{
	(void)frame;
	q3.repeats++;
}

void psvr2_haptic(int side, float amplitude, float seconds)
{
	fprintf(stderr, "quest3: haptic %s amplitude %.2f for %.3f s\n", side ? "right" : "left", amplitude, seconds);
}
void psvr2_headset_haptic(float amplitude) { (void)amplitude; }
void psvr2_set_trigger(int side, uint32_t m, const uint8_t data[4]) { (void)side, (void)m, (void)data; }
void psvr2_set_weapon_triggers(int hands) { (void)hands; }
void psvr2_set_pad_triggers(const uint32_t m[2], const uint8_t d[8]) { (void)m, (void)d; }
void psvr2_inject(int side, int pose_set, const psvr2_pose * pose, int input_set, const psvr2_controller * input,
                  uint64_t until_us)
{
	(void)side, (void)pose_set, (void)pose, (void)input_set, (void)input, (void)until_us;
}
int psvr2_worn(void) { return 1; }
int psvr2_take_recenter(void) { return 0; }
void psvr2_take_pace(float out[4]) { memset(out, 0, 16); }
void psvr2_set_mirror(int on) { (void)on; }
void psvr2_set_dualsense(int use) { (void)use; }
int psvr2_user(void) { return 0; }
int psvr2_exit_requested(void) { return 0; }
void psvr2_request_exit(void) {}
void psvr2_get_stats(psvr2_stats * out) { memset(out, 0, sizeof *out); }
void psvr2_note_gpu(uint64_t us) { (void)us; }

/* xr_debug.c (the debug server) is left out of host builds. */
struct ps5xr_session;
void debug_start(void) {}
void debug_stop(void) {}
struct ps5xr_session * debug_session(void) { return 0; }
void debug_set_session(struct ps5xr_session * s) { (void)s; }

void psvr2_direct_memory(uint64_t * pool, uint64_t * allocated, uint64_t * largest_free)
{
	*pool = *allocated = *largest_free = 0;
}

/* Eye gaze and hand tracking (psvr2.h, the Stream from PC work): a Quest 3 has no eye tracker, and this
 * stand-in doesn't simulate hands (hmd_psvr2.c does both for PS VR2). */
int psvr2_gaze(psvr2_pose *out) { (void)out; return 0; }
int psvr2_gaze_tan(float t[2], uint64_t now_us) { (void)now_us; t[0] = t[1] = 0; return 0; }
int psvr2_pad(uint32_t *buttons, float left[2]) { *buttons = 0, left[0] = left[1] = 0; return 0; }
int psvr2_hands_supported(void) { return 0; }
void psvr2_hands_enable(int on) { (void)on; }
int psvr2_hand_joints(int side, uint64_t time_us, psvr2_hand *out) { (void)side, (void)time_us, (void)out; return 0; }

/* The console's memory, which a Mac stand-in hasn't got: PS5XR's size learner reads plenty (c950d5b) and its
 * memory line has no libc heap to show (70d1757). */
uint64_t psvr2_direct_largest_free(void)
{
	return UINT64_MAX;
}

int psvr2_libc_heap(uint64_t *in_use, uint64_t *most, uint64_t *system)
{
	(void)in_use, (void)most, (void)system;
	return -1;
}
