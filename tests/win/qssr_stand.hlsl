// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The stand-in for Sony's QSSR (mock_qssr.h): stand.hlsl's plainest upscaler, on the plain buffers and with the meanings the
// real library has (tests/qssr finds them out): jitter as AMD has it, motion in the game's pixels to the last picture.
cbuffer constants : register(b0)
{
    int2 in_size, out_size;
    int4 row;        // colour, motion, depth, the finished picture: a row in pixels
    float2 jitter, mv_scale;
    int reset;
    int show;        // 1: the depth instead of the picture
};
Buffer<float4> color : register(t0);
Buffer<float2> motion : register(t1);
Buffer<float> depth : register(t2);
Buffer<float4> had : register(t3);
RWBuffer<float4> result : register(u0);
RWBuffer<float4> keep : register(u1);
float4 cubic(float2 at) // Catmull-Rom, no darker than what is around: in linear light that would be a black rim
{
    const float2 c = floor(at - 0.5), f = at - 0.5 - c;
    const float2 w[4] = {f * (-0.5 + f * (1 - 0.5 * f)), 1 + f * f * (-2.5 + 1.5 * f), f * (0.5 + f * (2 - 1.5 * f)), f * f * (-0.5 + 0.5 * f)};
    float4 sum = 0, least = 65504, most = 0;
    for (int i = 0; i < 16; i++) {
        const int2 p = clamp((int2)c + int2(i & 3, i >> 2) - 1, 0, out_size - 1);
        const float4 v = had.Load(p.y * row.w + p.x);
        sum += v * (w[i & 3].x * w[i >> 2].y), least = min(least, v), most = max(most, v);
    }
    return clamp(sum, least, most);
}
[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= (uint)out_size.x || id.y >= (uint)out_size.y)
        return;
    const float2 scale = (float2)out_size / (float2)in_size, at = ((float2)id.xy + 0.5) / scale;
    const float2 moved = at + jitter, d = moved - (floor(moved) + 0.5);
    const float2 one = max(1 - abs(d * scale), 0);
    const int2 p = clamp((int2)floor(moved), 0, in_size - 1);
    const float3 now = show == 1 ? depth.Load(p.y * row.z + p.x) : color.Load(p.y * row.x + p.x).rgb;
    const float2 mv = motion.Load(p.y * row.y + p.x) * mv_scale * scale;
    const float2 was = (float2)id.xy + 0.5 + mv;
    float4 h = float4(0, 0, 0, 0);
    if (!reset && !show && all(was > 0.5) && all(was < (float2)out_size - 0.5))
        h = cubic(was);
    const float w = one.x * one.y + 0.002, t = clamp(h.a, 0, 10);
    const float4 v = float4((h.rgb * t + now * w) / (t + w), t + w);
    keep[id.y * row.w + id.x] = v;
    result[id.y * row.w + id.x] = float4(v.rgb, 1);
}
