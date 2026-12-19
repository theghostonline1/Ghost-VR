// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The whole picture at its finished size, and the AI's sharp parts laid into it with a soft rim. Outside them a light
// temporal upscaler: the game's nine nearest pixels, weighted by how close they fall to this one, join what the earlier
// frames left here (followed along the motion, held within what those nine pixels allow). What it keeps for the next
// frame is the finished picture, so a place the eyes have just left stays as sharp as the AI made it.
#include "common.hlsl"
Texture2D<float4> color : register(t0);
Texture2D<float> depth : register(t1);
Texture2D<float2> motion : register(t2);
Texture2D<float4> history : register(t3); // squeezed colour, weight
Texture2D<float4> sharp0 : register(t4);
Texture2D<float4> sharp1 : register(t5);
RWTexture2D<float4> result : register(u0);
RWTexture2D<float4> keep : register(u1);
SamplerState lin : register(s0);

#ifndef SHARP
#define SHARP -0.6
#endif
static const float MOST = 8; // the most weight the earlier frames keep

// Catmull-Rom of the history in five bilinear reads
float4 past(float2 uv)
{
    const float2 at = uv * (float2)out_size, c = floor(at - 0.5) + 0.5, f = at - c;
    const float2 f2 = f * f, f3 = f2 * f;
    const float2 w0 = SHARP * (f3 - 2 * f2 + f), w1 = (SHARP + 2) * f3 - (SHARP + 3) * f2 + 1, w3 = SHARP * (f2 - f3);
    const float2 w2 = 1 - w0 - w1 - w3, w12 = w1 + w2;
    const float2 s = 1 / hist_size, most = (float2)out_size - 0.5;
    const float2 p0 = clamp(c - 1, 0.5, most) * s, p3 = clamp(c + 2, 0.5, most) * s, p12 = clamp(c + w2 / w12, 0.5, most) * s;
    float4 r = history.SampleLevel(lin, p12, 0) * (w12.x * w12.y);
    r += history.SampleLevel(lin, float2(p12.x, p0.y), 0) * (w12.x * w0.y);
    r += history.SampleLevel(lin, float2(p0.x, p12.y), 0) * (w0.x * w12.y);
    r += history.SampleLevel(lin, float2(p3.x, p12.y), 0) * (w3.x * w12.y);
    r += history.SampleLevel(lin, float2(p12.x, p3.y), 0) * (w12.x * w3.y);
    r /= w12.x * w12.y + w12.x * w0.y + w0.x * w12.y + w3.x * w12.y + w12.x * w3.y;
    return r;
}

float4 light(int2 id)
{
    const float2 uv = ((float2)id + 0.5) / (float2)out_size, scale = (float2)out_size / (float2)in_size;
    const float2 at = uv * (float2)in_size + jitter; // here in the game's moved picture
    const int2 c = (int2)floor(at);
    float3 sum = 0, lo = 1, hi = 0, m1 = 0, m2 = 0;
    float all = 0, near = 0;
    [unroll] for (int y = -1; y <= 1; y++)
        [unroll] for (int x = -1; x <= 1; x++) {
            const int2 s = clamp(c + int2(x, y), 0, in_size - 1);
            const float3 v = squeeze(color.Load(int3(s, 0)).rgb * exposure);
            const float2 d = (float2)(c + int2(x, y)) + 0.5 - at;
            const float o = dot(d * scale, d * scale); // in finished pixels: the sharpest there is to know
            const float w = exp(-1.4 * o) + 0.001 * exp(-2.2 * dot(d, d)); // the rest fills what lies between them
            sum += v * w, all += w;
            near = max(near, exp(-1.6 * o)); // how well one of them knows this one
            lo = min(lo, v), hi = max(hi, v), m1 += v, m2 += v * v;
        }
    const float3 now = sum / all;
    if (flags & 1)
        return float4(now, near);
    // what stands in front of its neighbours moves this pixel (edges keep their shape)
    const float4 d4 = depth.GatherRed(lin, clamp(at, 1, (float2)in_size - 1) / (float2)in_size * depth_share);
    const int2 g = (int2)floor(clamp(at, 1, (float2)in_size - 1) - 0.5);
    int2 front = g + int2(0, 1);
    float best = d4.x;
    const bool up = (flags & 2) != 0;
    if (up ? d4.y > best : d4.y < best) best = d4.y, front = g + int2(1, 1);
    if (up ? d4.z > best : d4.z < best) best = d4.z, front = g + int2(1, 0);
    if (up ? d4.w > best : d4.w < best) best = d4.w, front = g;
    const int2 m = clamp((int2)(((float2)front + 0.5) * mv_size / (float2)in_size), 0, (int2)mv_size - 1);
    const float2 was = uv + motion.Load(int3(m, 0)) * mv_scale + mv_add;
    if (any(was < 0) || any(was > 1))
        return float4(now, near);
    float4 h = past(was);
    float3 old = squeeze(unsqueeze(saturate(h.rgb)) * re_expose);
    // the nine pixels say what can be here now; without a close one their word is taken more loosely
    const float3 mean = m1 / 9, dev = sqrt(max(m2 / 9 - mean * mean, 0)) * (1.25 + 0.75 * (1 - near));
    old = clamp(old, max(lo, mean - dev), min(hi, mean + dev));
    const float far = length((was - uv) * (float2)out_size);
    const float w = clamp(h.a, 0, MOST) * (1 / (1 + far * 0.02));
    return float4((old * w + now * near) / (w + near), w + near);
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= (uint)out_size.x || id.y >= (uint)out_size.y)
        return;
    const int2 p = (int2)id.xy;
    const uint parts = (flags >> 4) & 3;
    float4 ai = 0;
    float k = 0;
    for (uint i = 0; i < parts; i++) {
        const int4 r = part[i];
        if (p.x < r.x || p.y < r.y || p.x >= r.z || p.y >= r.w)
            continue;
        // no rim where the part ends with the picture
        const float2 a = float2(r.x > 0 ? p.x - r.x + 0.5 : 1e6, r.y > 0 ? p.y - r.y + 0.5 : 1e6);
        const float2 b = float2(r.z < out_size.x ? r.z - p.x - 0.5 : 1e6, r.w < out_size.y ? r.w - p.y - 0.5 : 1e6);
        const float2 e = saturate(min(a, b) / rim);
        k = min(e.x, e.y);
        k = k * k * (3 - 2 * k);
        const int3 q = int3(p - r.xy, 0);
        ai = i ? sharp1.Load(q) : sharp0.Load(q);
    }
    const float3 clean = max(ai.rgb, 0);
    float4 v = float4(squeeze(clean * exposure), MOST);
    if (k < 1) {
        const float4 l = light(p);
        v = lerp(l, v, k);
    }
    keep[id.xy] = v;
    // inside the part the AI's own colours, not through the curve and back
    result[id.xy] = float4(k >= 1 ? clean : unsqueeze(v.rgb) / exposure, 1);
}
