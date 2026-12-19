// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// What the upscaler DLL's passes share: the root constants (gvr_upscale.c, struct job) and a reversible tone curve.
cbuffer constants : register(b0)
{
    int2 out_size;    // the finished picture
    int2 in_size;     // the game's picture
    float2 jitter;    // where the game's camera was moved to, in its pixels
    float2 mv_scale;  // a motion vector to a share of the picture
    float2 mv_add;    // added to that (the jitter in it, a sharp part that moved)
    float2 mv_size;   // the size the motion vectors were drawn at
    float2 hist_size; // the history texture's size
    float2 rim;       // the soft edge of a sharp part, in finished pixels
    float exposure;   // the game's own exposure in its colours
    float re_expose;  // this frame's over the last one's
    uint flags;       // bit 0: no history; bit 1: depth grows toward the camera; bits 4-5: sharp parts; bit 6: light depth
    uint frame;
    int4 part[2];     // the sharp parts in the finished picture: left, top, right, bottom
    int2 from;        // take: the first game pixel of the part
    int2 part_in;     // take: its size in the game's pixels
    float2 depth_share; // how much of the depth texture the game's picture fills
};
float3 squeeze(float3 c)
{
    c = max(c, 0);
    return c / (1 + max(c.r, max(c.g, c.b)));
}
float3 unsqueeze(float3 c) { return c / max(1 - max(c.r, max(c.g, c.b)), 1.0 / 1024); }
