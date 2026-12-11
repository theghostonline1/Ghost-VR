/* The null PS VR2 of host tests (psvr2_null.c): what it reports and what it got. */
#pragma once
#include <stdint.h>

#include "psvr2.h"

typedef struct {
    float fov[4];        /* out, in, top, bottom (left eye) */
    psvr2_pose head;     /* tracker space; keep the orientation identity */
    float ipd;
    uint32_t eye_w, eye_h;
    void *buffers[8];    /* the output buffers psvr2_output_start got */
    int last_buf;        /* the last psvr2_submit */
    uint64_t last_frame;
    psvr2_pose last_pose;
    float last_tan[2][4];
    int submits, repeats;
    uint64_t late;       /* reported as psvr2_stats.late (tests set it) */
    uint64_t dmem_largest; /* psvr2_direct_largest_free (tests set it; 0 = unknown) */
    int unworn;          /* psvr2_worn reads 0 (HL:A 499: the sensor read "off" from open to exit while it was played) */
    uint64_t gpu_us;     /* the last psvr2_note_gpu */
    warp_axis warp[2][2]; /* the last psvr2_set_warp */
    psvr2_controller ctl[2]; /* what psvr2_get_controller reports (left, right) */
} null_hmd;

extern null_hmd g_null;
