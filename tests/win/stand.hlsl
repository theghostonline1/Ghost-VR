// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The stand-in upscaler: the plainest one the interface allows. It keeps a tenth of every picture and follows the motion
// without a second thought, so wrong motion, jitter or a wrongly cut part shows at once.
cbuffer constants : register(b0)
{
    int2 in_size, out_size;
    float2 jitter, mv_scale;
    int reset, tint;
    float2 had_size; // the history's texture
};
Texture2D<float4> color : register(t0);
Texture2D<float2> motion : register(t1);
Texture2D<float4> had : register(t2);
RWTexture2D<float4> result : register(u0);
RWTexture2D<float4> keep : register(u1);
SamplerState lin : register(s0);
float4 cubic(float2 at) // Catmull-Rom, nine bilinear reads
{
    const float2 c = floor(at - 0.5) + 0.5, f = at - c;
    const float2 w0 = f * (-0.5 + f * (1 - 0.5 * f)), w1 = 1 + f * f * (-2.5 + 1.5 * f), w2 = f * (0.5 + f * (2 - 1.5 * f)), w3 = f * f * (-0.5 + 0.5 * f);
    const float2 w12 = w1 + w2, p[3] = {(c - 1) / had_size, (c + w2 / w12) / had_size, (c + 2) / had_size}, w[3] = {w0, w12, w3};
    float4 sum = 0;
    [unroll] for (int y = 0; y < 3; y++)
        [unroll] for (int x = 0; x < 3; x++)
            sum += had.SampleLevel(lin, float2(p[x].x, p[y].y), 0) * (w[x].x * w[y].y);
    return sum;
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
    const float3 now = color.Load(int3(p, 0)).rgb;
    const float2 mv = motion.Load(int3(p, 0)) * mv_scale * scale;
    const float2 was = (float2)id.xy + 0.5 + mv;
    float4 h = float4(0, 0, 0, 0);
    if (!reset && all(was > 0.5) && all(was < (float2)out_size - 0.5))
        h = cubic(was);
    const float w = one.x * one.y + 0.002, t = clamp(h.a, 0, 10);
    const float4 v = float4((h.rgb * t + now * w) / (t + w), t + w);
    keep[id.xy] = v;
    result[id.xy] = tint ? float4(1, 0, 1, 1) : float4(v.rgb, 1);
}
