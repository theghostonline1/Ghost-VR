/* hello_vr - the smallest whole program on psvr2.h: a floor with a grid, a sky and a ball in each hand, drawn by the
 * processor. The same file runs on a PS5, inside a title's process, and on a Mac or Linux PC with the null headset
 * (mac/psvr2_null.c), where it also writes the last picture to hello_vr.ppm.
 *
 *   hello_vr [frames] [log file]
 *
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gv_modlog.h"
#include "psvr2.h"

enum { EYE = 512, BUFFERS = 3 };

#ifdef __PROSPERO__
int sceKernelAllocateDirectMemory(int64_t start, int64_t end, size_t len, size_t align, int type, int64_t *offset);
int sceKernelMapDirectMemory(void **addr, size_t len, int prot, int flags, int64_t offset, size_t align);
int sceKernelGetSystemSwVersion(void *info);

/* What the headset reads has to be direct memory, mapped for the processor and the GPU (0x33), 64 KB aligned. */
static void *output_memory(size_t size)
{
    int64_t offset = 0;
    void *at = NULL;
    size = (size + 0xffff) & ~(size_t)0xffff;
    if (sceKernelAllocateDirectMemory(0, (int64_t)16 << 30, size, 0x10000, 12, &offset) != 0 ||
        sceKernelMapDirectMemory(&at, size, 0x33, 0, offset, 0x10000) != 0)
        return NULL;
    return at;
}

static unsigned firmware(void)
{
    struct { uint64_t size; char text[0x1c]; uint32_t version; } info = {.size = sizeof info};
    return sceKernelGetSystemSwVersion(&info) == 0 ? info.version >> 16 : 0;
}
#else
#include "psvr2_null.h"
static void *output_memory(size_t size) { return calloc(1, size); }
static unsigned firmware(void) { return 0; }
#endif

static void turn(const float q[4], const float v[3], float out[3])
{
    const float t[3] = {2 * (q[1] * v[2] - q[2] * v[1]), 2 * (q[2] * v[0] - q[0] * v[2]), 2 * (q[0] * v[1] - q[1] * v[0])};
    out[0] = v[0] + q[3] * t[0] + q[1] * t[2] - q[2] * t[1];
    out[1] = v[1] + q[3] * t[1] + q[2] * t[0] - q[0] * t[2];
    out[2] = v[2] + q[3] * t[2] + q[0] * t[1] - q[1] * t[0];
}

static uint32_t colour(float r, float g, float b)
{
    const float c[3] = {r, g, b};
    uint32_t out = 0xff000000u; /* R in the lowest byte */
    for (int i = 0; i < 3; i++)
        out |= (uint32_t)(255.0f * (c[i] < 0 ? 0 : c[i] > 1 ? 1 : c[i])) << (8 * i);
    return out;
}

/* One eye: a ray through each pixel, from the eye's own position, over the eye's own tangents. */
static void draw_eye(uint32_t *pixels, int eye, const psvr2_pose *from, const float tangents[4], const psvr2_controller hands[2])
{
    for (int y = 0; y < EYE; y++) {
        uint32_t *row = pixels + (size_t)y * 2 * EYE + eye * EYE;
        const float up = tangents[2] - ((float)y + 0.5f) / EYE * (tangents[2] + tangents[3]);
        for (int x = 0; x < EYE; x++) {
            const float ray[3] = {((float)x + 0.5f) / EYE * (tangents[0] + tangents[1]) - tangents[0], up, -1};
            float d[3];
            turn(from->quat, ray, d);
            const float length = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            for (int i = 0; i < 3; i++)
                d[i] /= length;
            float nearest = 1e9f;
            uint32_t c = colour(0.10f + 0.2f * d[1], 0.14f + 0.25f * d[1], 0.30f + 0.5f * d[1]);
            if (d[1] < -1e-3f) { /* the floor, at height 0: a line every metre, fading out */
                nearest = -from->pos[1] / d[1];
                const float fx = from->pos[0] + d[0] * nearest, fz = from->pos[2] + d[2] * nearest;
                const float lx = fabsf(fx - roundf(fx)), lz = fabsf(fz - roundf(fz)), fade = exp2f(-nearest / 6);
                const float line = (lx < 0.02f || lz < 0.02f) ? 0.8f * fade : 0;
                c = colour(0.10f + line, 0.12f + line, 0.16f + line);
            }
            for (int h = 0; h < 2; h++) { /* a ball of 5 cm at each tracked controller */
                if (!hands[h].tracked)
                    continue;
                const float o[3] = {from->pos[0] - hands[h].pose.pos[0], from->pos[1] - hands[h].pose.pos[1],
                                    from->pos[2] - hands[h].pose.pos[2]};
                const float b = o[0] * d[0] + o[1] * d[1] + o[2] * d[2];
                const float under = b * b - (o[0] * o[0] + o[1] * o[1] + o[2] * o[2] - 0.05f * 0.05f);
                const float at = under > 0 ? -b - sqrtf(under) : -1;
                if (at > 0 && at < nearest) {
                    nearest = at;
                    const float light = 0.35f + 0.65f * ((o[1] + d[1] * at) / 0.05f * 0.5f + 0.5f);
                    c = h ? colour(light, 0.45f * light, 0.1f) : colour(0.1f, 0.6f * light, light);
                }
            }
            row[x] = c;
        }
    }
}

int hello_vr(int frames, const char *log_path)
{
    static void *buffers[BUFFERS];
    gv_modlog log;
    gv_modlog_open(&log, log_path, "hello-vr", "1.0", "", "", firmware());
    /* 1. The headset. The libraries' functions come from the table of this firmware (vr_exports.h). */
    const int started = psvr2_init_output();
    if (started != 0) {
        gv_modlog_error(&log, "headset: start failed (%d)", started);
        gv_modlog_closed(&log, "nothing was shown");
        return 1;
    }
    psvr2_info info;
    psvr2_get_info(&info);
    gv_modlog_info(&log, "headset: %ux%u per eye, %.1f mm between the eyes", info.panel_w, info.panel_h, info.ipd * 1000);

    /* 2. The output: both eyes side by side in each buffer, RGBA8, a row is 2 * EYE pixels. */
    for (int i = 0; i < BUFFERS; i++)
        if (!buffers[i] && !(buffers[i] = output_memory((size_t)2 * EYE * EYE * 4))) {
            gv_modlog_error(&log, "output: no memory for buffer %d", i);
            psvr2_shutdown();
            gv_modlog_closed(&log, "nothing was shown");
            return 1;
        }
    if (psvr2_output_start(EYE, EYE, buffers, BUFFERS, PSVR2_MODE_90) != 0) {
        gv_modlog_error(&log, "output: start failed");
        psvr2_shutdown();
        gv_modlog_closed(&log, "nothing was shown");
        return 1;
    }
    /* The headset gives the left eye's tangents, out first. The right eye's are the same, mirrored. */
    const float tangents[2][4] = {{info.fov[0], info.fov[1], info.fov[2], info.fov[3]},
                                  {info.fov[1], info.fov[0], info.fov[2], info.fov[3]}};
    gv_modlog_ready(&log, "drawing %dx%d per eye at %.0f Hz", EYE, EYE, psvr2_refresh_hz());

    /* 3. Each frame: wait for its turn, ask where the head will be when it shows, draw from there, hand it over with
     *    that same head pose. The headset moves the picture to where the head really is. */
    int shown = 0, failed = 0;
    for (int frame = 1; frame <= frames && !psvr2_exit_requested(); frame++) {
        uint64_t display_us = 0;
        if (psvr2_begin_frame((uint64_t)frame, &display_us) != 0) {
            failed++;
            continue;
        }
        psvr2_pose head, eyes[2];
        psvr2_controller hands[2];
        psvr2_head(display_us, &head, eyes, NULL, NULL);
        psvr2_poll();
        for (int side = 0; side < 2; side++) {
            psvr2_get_controller(side, display_us, &hands[side]);
            if (hands[side].buttons & PSVR2_BTN_TRIGGER)
                psvr2_haptic(side, 0.5f, 0.05f);
        }
        const int buffer = frame % BUFFERS;
        for (int eye = 0; eye < 2; eye++)
            draw_eye(buffers[buffer], eye, &eyes[eye], tangents[eye], hands);
        if (psvr2_submit(buffer, (uint64_t)frame, display_us, &head, tangents[0], tangents[1]) == 0)
            shown++;
        else
            failed++;
    }

    /* 4. Off, in this order, so the next game finds the headset free. */
    psvr2_output_stop();
    psvr2_shutdown();
    if (failed)
        gv_modlog_error(&log, "frames: %d of %d weren't shown", failed, shown + failed);
    gv_modlog_closed(&log, "%d frames shown", shown);
#ifndef __PROSPERO__
    FILE *picture = fopen("hello_vr.ppm", "wb");
    if (picture) {
        const uint8_t *p = buffers[frames % BUFFERS];
        fprintf(picture, "P6\n%d %d\n255\n", 2 * EYE, EYE);
        for (size_t i = 0; i < (size_t)2 * EYE * EYE; i++)
            fwrite(p + 4 * i, 1, 3, picture);
        fclose(picture);
    }
#endif
    return shown > 0 ? 0 : 1;
}

#ifndef HELLO_VR_NO_MAIN
int main(int argc, char **argv)
{
#ifndef __PROSPERO__ /* the made-up headset's hands, half a metre in front */
    for (int side = 0; side < 2; side++)
        g_null.ctl[side] = (psvr2_controller){.connected = 1, .tracked = 1, .source = 1,
                                              .pose = {{side ? 0.2f : -0.2f, 1.4f, -0.5f}, {0, 0, 0, 1}}};
#endif
    return hello_vr(argc > 1 ? atoi(argv[1]) : 90, argc > 2 ? argv[2] : "hello_vr.txt");
}
#endif
