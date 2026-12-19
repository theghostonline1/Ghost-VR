/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * A PS VR2 stand-in headset for PS5XR on the Mac (MoltenVK), for the Stream
 * from PC client (the WiVRn client built for the PS5, here on its
 * simulations): what PS5XR's psvr2.c reports on the console, so the client
 * sizes, paces and describes itself to the PC as it will on the PS5.
 *   - Hmd2's field of view as sceHmd2GetFieldOfViewWithoutHandle answered on
 *     the console (11-14 log: tangents out 1.8418, in 0.9472, up/down 1.3290),
 *     the 2000x2040 panel per eye psvr2.c sets, render size left to PS5XR (0);
 *   - PS5XR's output modes: 90 Hz, 120 Hz, 120 Hz output with 60 rendered
 *     (GV_PSVR2_MODE = 90 / 120 / 60, default 90; the app may switch);
 *   - Sense controllers in front of a head that turns slowly, a trigger press
 *     every two seconds (GV_PSVR2_SCRIPT=0: still and idle);
 *   - the Hmd2 load: psvr2_init tells the Videodec2 simulation (in the client,
 *     gv_sim_hmd2_loaded) that PS VR2's libraries are in, after which a new
 *     compute queue is refused, as on the console.
 * GV_PSVR2_DUMP_DIR + GV_PSVR2_DUMP_EVERY=N: every Nth shown frame as a PPM
 * (both eyes side by side). Haptics are logged to stderr.
 * Built from the Quest 3 stand-in (hmd_quest3.c).
 */
#include "psvr2.h"

#include <dlfcn.h>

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
        /* tangents out, in, top, bottom of the left eye (Hmd2 on the console, 11-14) */
        .fov = {1.8418f, 0.9472f, 1.3290f, 1.3290f},
        .ipd = 0.064f,
        .hz = 90.f,
        .script = 1,
        .mode = PSVR2_MODE_90,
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

/* the app's pace: the refresh, or half of it in the 120 Hz half-rate mode (Hmd2 reprojects) */
static uint64_t period_us(void) { return (uint64_t)(1000000.0f / (q3.mode == PSVR2_MODE_120_HALF ? 60.f : q3.hz) + 0.5f); }

int sceKernelUsleep(unsigned usec) { return usleep(usec); }

int sceKernelSendNotificationRequest(int device, void * request, size_t size, int flags)
{
	(void)device, (void)size, (void)flags;
	fprintf(stderr, "psvr2: notification: %s\n", (const char *)request + 45);
	return 0;
}

static void set_mode(int m)
{
	q3.mode = m;
	q3.hz = m == PSVR2_MODE_90 ? 90.f : 120.f;
}

int psvr2_init(void)
{
	static int done;
	const char * mode = getenv("GV_PSVR2_MODE");
	if (!done && mode)
		set_mode(atoi(mode) == 120 ? PSVR2_MODE_120 : atoi(mode) == 60 ? PSVR2_MODE_120_HALF : PSVR2_MODE_90);
	const char * s = getenv("GV_PSVR2_SCRIPT");
	if (s)
		q3.script = atoi(s);
	q3.dump_dir = getenv("GV_PSVR2_DUMP_DIR");
	const char * every = getenv("GV_PSVR2_DUMP_EVERY");
	q3.dump_every = every ? atoi(every) : 0;
	if (!done)
	{
		done = 1;
		fprintf(stderr, "psvr2: stand-in headset, mode %d (%.0f Hz), script %d\n", q3.mode, q3.hz, q3.script);
		/* PS VR2's libraries are in from here: the client's Videodec2 simulation refuses new queues */
		void (*loaded)(void) = (void (*)(void))dlsym(RTLD_DEFAULT, "gv_sim_hmd2_loaded");
		if (loaded)
			loaded();
		else
			fprintf(stderr, "psvr2: no Videodec2 simulation in this process\n");
	}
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
	info->panel_w = 2000; /* psvr2.c */
	info->panel_h = 2040;
	info->ipd = q3.ipd;
	info->worn = 1;
	/* system_name, vendor_id and render size 0, as psvr2.c leaves them: PS5XR names the system
	 * "PlayStation VR2" (Sony's vendor id) and picks the render size itself */
}

int psvr2_output_start(uint32_t eye_w, uint32_t eye_h, void * const * buffers, int count, int m)
{
	q3.eye_w = eye_w;
	q3.eye_h = eye_h;
	q3.count = count < 8 ? count : 8;
	for (int i = 0; i < q3.count; i++)
		q3.buffers[i] = buffers[i];
	fprintf(stderr, "psvr2: output %ux%u per eye, %d buffers, mode %d\n", eye_w, eye_h, count, m);
	set_mode(m);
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
int psvr2_output_set_mode(int m)
{
	set_mode(m);
	fprintf(stderr, "psvr2: mode %d (%.0f Hz)\n", m, q3.hz);
	return 0;
}
float psvr2_refresh_hz(void) { return q3.hz; }
float psvr2_frame_hz(void) { return q3.mode == PSVR2_MODE_120_HALF ? 60.f : q3.hz; }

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
	fprintf(stderr, "psvr2: haptic %s amplitude %.2f for %.3f s\n", side ? "right" : "left", amplitude, seconds);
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

/* Hand tracking stand-in: 26 joints per hand in a fixed open-hand shape in front
 * of the headset, drifting slowly so the client's uploaded poses change. Both
 * hands always "tracked" here; the console gates on the real cameras. */
static int s_hands_on;
int psvr2_hands_supported(void) { return 1; }
void psvr2_hands_enable(int on) { s_hands_on = on; }
int psvr2_hand_joints(int side, uint64_t time_us, psvr2_hand * out)
{
	if (!s_hands_on)
		return 0;
	const float t = (float)((time_us ? time_us : psvr2_now_us()) - t0_us) * 1e-6f;
	const float drift = 0.02f * sinf(t * 0.6f);
	const float hx = side ? 0.12f : -0.12f, hy = 1.3f + drift, hz = -0.35f;
	for (int j = 0; j < PSVR2_HAND_JOINTS; j++)
	{
		/* a plausible spread: joints fan out along +y from the wrist */
		out->joint[j].pos[0] = hx + (float)((j % 5) - 2) * 0.012f;
		out->joint[j].pos[1] = hy + (float)(j / 5) * 0.02f;
		out->joint[j].pos[2] = hz;
		out->joint[j].quat[0] = 0.f;
		out->joint[j].quat[1] = 0.f;
		out->joint[j].quat[2] = 0.f;
		out->joint[j].quat[3] = 1.f;
		out->radius[j] = 0.008f;
	}
	return 1;
}

/* Eye gaze stand-in: a slow side-to-side gaze in headset space, so the Stream
 * from PC client's gaze action gets a changing, valid pose to upload. The pose
 * looks along a direction that sweeps +-10 deg in yaw; origin at the headset. */
int psvr2_gaze(psvr2_pose * out)
{
	const double t = (double)(psvr2_now_us() - t0_us) / 1e6;
	const float yaw = 0.1745f * sinf((float)t * 0.7f); /* +-10 deg */
	out->pos[0] = out->pos[1] = out->pos[2] = 0.f;
	out->quat[0] = 0.f;
	out->quat[1] = sinf(yaw * 0.5f);
	out->quat[2] = 0.f;
	out->quat[3] = cosf(yaw * 0.5f);
	return 1;
}
int psvr2_take_recenter(void) { return 0; }
int psvr2_gaze_tan(float t[2], uint64_t now_us)
{
	const float yaw = 0.1745f * sinf((float)((double)(now_us - t0_us) / 1e6) * 0.7f); /* psvr2_gaze's */
	t[0] = -tanf(yaw), t[1] = 0.f;
	return 1;
}
int psvr2_pad(uint32_t * buttons, float left[2])
{
	*buttons = 0, left[0] = left[1] = 0.f;
	return 0;
}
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
