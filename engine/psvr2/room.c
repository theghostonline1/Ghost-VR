/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 * One face of the room, from the JPEG it is packed as. stb_image is private to this file: PS5 React has its own. */
#include "draw.h"
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wsign-compare"
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#include "stb_image.h"
#pragma GCC diagnostic pop

bool loft_face(const uint8_t *jpeg,int bytes,uint32_t *pixels)
{
    int width=0,height=0,channels=0;
    if(!stbi_info_from_memory(jpeg,bytes,&width,&height,&channels) || width!=LOFT_SIDE || height!=LOFT_SIDE)return false;
    uint8_t *rgba=stbi_load_from_memory(jpeg,bytes,&width,&height,&channels,4);
    if(!rgba)return false;
    memcpy(pixels,rgba,(size_t)LOFT_SIDE*LOFT_SIDE*4);
    stbi_image_free(rgba);
    return true;
}
