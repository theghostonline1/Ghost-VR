/* The null PS VR2 of host tests (psvr2_null.c): what it reports and what it got. */
#pragma once
#include <pthread.h>
#include <stdint.h>

#include "psvr2.h"

typedef struct {
    float fov[4];        /* out, in, top, bottom (left eye) */
    psvr2_pose head;     /* tracker space (most tests keep the orientation identity) */
    float ipd;
    uint32_t eye_w, eye_h;
    void *buffers[10];    /* the output buffers psvr2_output_start got */
    int last_buf;        /* the last psvr2_submit */
    uint64_t last_frame;
    psvr2_pose last_pose;
    float last_tan[2][4];
    int submits, repeats;
    uint64_t late;       /* reported as psvr2_stats.late (tests set it) */
    uint64_t dmem_largest; /* psvr2_direct_largest_free (tests set it; 0 = unknown) */
    int unworn;          /* psvr2_worn reads 0 (HL:A 499: the sensor read "off" from open to exit while it was played) */
    uint64_t gpu_us;     /* the last psvr2_note_gpu */
    int gaze;            /* the eyes are tracked, at these tangents (x right, y up) */
    float gaze_at[2];
    warp_axis warp[2][2]; /* the last psvr2_set_warp */
    int tenbit;          /* psvr2_output_start was told PSVR2_OUT_10BIT */
    uint64_t ahead_us;   /* added to psvr2_now_us (tests let time pass without waiting) */
    int rush;            /* on thread `rusher` sceKernelUsleep moves ahead_us on instead of sleeping: frames back to back */
    pthread_t rusher;
    psvr2_controller ctl[2]; /* what psvr2_get_controller reports (left, right) */
    float buzz[2];       /* the last psvr2_haptic and psvr2_set_trigger of each side */
    uint32_t trigger[2];
    uint32_t pad;        /* the DualSense psvr2_pad reports: its buttons; pad_on = it is there */
    int pad_on;
    int paced;           /* psvr2_begin_frame keeps the mode's beat, as psvr2.c's does: a frame a refresh, its display 14 ms on */
    int spaced;          /* paced, and the display time told goes by how long the frame before took to come, as Hmd2's own
                          * does (RESIDENT EVIL 7, 12-28: 15.5 ms ahead with a frame every 8.3 ms, 61 with one every 50) */
    unsigned stall_us;   /* the next psvr2_begin_frame is held up this long, once */
    void (*shown)(int buf, uint64_t display_us, int again); /* each refresh's picture (paced) */
    int hmd2;            /* paced, and the times it names move away as Hmd2's do when a picture is waited for (psvr2_null.c) */
    double ahead_sum;    /* hmd2: how far off the named times were, and how many ("display ahead" in a console's log) */
    unsigned ahead_n;
    int dmem_asks;       /* psvr2_direct_largest_free has plenty to say this often, then 400 MB (0 = as dmem_largest) */
} null_hmd;

extern null_hmd g_null;

/* The Mac's stand-in for the process's direct memory, for the census (core/dmem_holders.h): allocations and
 * mappings, each list in address order. Empty = the walks find nothing. */
#include "dmem_holders.h"
#define NULL_DMEM_MAX 2048
typedef struct {
    pthread_mutex_t lock;
    dh_block blocks[NULL_DMEM_MAX];
    unsigned nblocks;
    dh_map maps[NULL_DMEM_MAX];
    unsigned nmaps;
} null_dmem;
extern null_dmem g_null_dmem;
/* this thread's timers on time, and a thread started that way (pthread_create's shape) */
void exact_timers(void);
int exact_thread(pthread_t *t, const pthread_attr_t *at, void *(*run)(void *), void *with);
