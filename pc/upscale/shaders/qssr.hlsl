// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// What the QSSR back end's two passes share: the root constants (gvr_qssr.c, struct job) and the colours' encodings.
cbuffer constants : register(b0)
{
    int2 in_size;    // the game's picture
    int2 full;       // the same with its last pixels repeated, up to a size QSSR takes
    int2 out_size;   // the finished picture
    float2 mv_scale; // a motion vector to a share of the picture
    float2 mv_add;   // added to that: the jitter in it
    float2 mv_size;  // the size the motion vectors were drawn at
    int4 row;        // a row of each buffer in pixels: colour, depth, motion, the finished picture
    int encoding;    // the game's colours: 0 linear light, 1 sRGB, 2 PQ
    int has_exposure;
    float2 stretch;  // a pixel of the finished picture in QSSR's, whose size goes in steps
    int2 drawn;      // that size
};
float3 to_light(float3 c)
{
    if (encoding == 1)
        return c <= 0.04045 ? c / 12.92 : pow(max((c + 0.055) / 1.055, 0), 2.4);
    if (encoding == 2)
    {
        const float3 p = pow(saturate(c), 1 / 78.84375);
        return pow(max(p - 0.8359375, 0) / (18.8515625 - 18.6875 * p), 1 / 0.1593017578125) * 100; // 1 is 100 cd/m2
    }
    return c;
}
float3 from_light(float3 c)
{
    c = max(c, 0);
    if (encoding == 1)
        return saturate(c <= 0.0031308 ? c * 12.92 : 1.055 * pow(c, 1 / 2.4) - 0.055);
    if (encoding == 2)
    {
        const float3 p = pow(saturate(c / 100), 0.1593017578125);
        return pow((0.8359375 + 18.8515625 * p) / (1 + 18.6875 * p), 78.84375);
    }
    return c;
}
