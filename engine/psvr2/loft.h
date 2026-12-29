/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
void gv_loft_preload(void);
void gv_loft_tracking(int enabled);
int gv_home_start(const char *path);
void gv_home_shutdown(void);
void gv_home_select(int automatic);
int gv_home_wants_picture(void);
int gv_home_immersive(void);
int gv_home_controls(uint32_t *buttons,uint8_t *x,uint8_t *y);
int gv_home_pointer(float *u,float *v,int *hand,int *press);
enum { GV_ART_SIZE=640 };
// React may scale the square marker during a transition. The decoded
// source is sampled independently of this destination rectangle.
static inline int gv_window_layer(int count,int width,int height) {
    return count==1 && width>0 && height>0 && width==height;
}
void gv_home_publish(const uint32_t *pixels,int w,int h,int section,int header,int shortcuts,int shelves,int dirty,
                     const uint32_t *art,int art_width,int art_height,uint64_t artwork_id);
#ifdef __cplusplus
}
#endif
