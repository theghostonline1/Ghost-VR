// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The game's picture, depth and motion into plain memory QSSR can read: its own textures may be packed in ways only the
// driver knows. Light is linear there, motion is in the game's pixels from this picture to the last one.
#include "qssr.hlsl"
Texture2D<float4> color : register(t0);
Texture2D<float> depth : register(t1);
Texture2D<float2> motion : register(t2);
Texture2D<float> exposure : register(t3);
RWBuffer<float4> to_color : register(u0);
RWBuffer<float> to_depth : register(u1);
RWBuffer<float2> to_motion : register(u2);
RWBuffer<float> to_exposure : register(u3);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= (uint)full.x || id.y >= (uint)full.y)
        return;
    const int2 p = min((int2)id.xy, in_size - 1);
    const int2 m = min((int2)(((float2)p + 0.5) * mv_size / (float2)in_size), (int2)mv_size - 1);
    to_color[id.y * row.x + id.x] = float4(clamp(to_light(color.Load(int3(p, 0)).rgb), 0, 65504), 1);
    to_depth[id.y * row.y + id.x] = depth.Load(int3(p, 0));
    to_motion[id.y * row.z + id.x] = (motion.Load(int3(m, 0)) * mv_scale + mv_add) * (float2)in_size;
    if (has_exposure && all(id.xy == 0))
        to_exposure[0] = exposure.Load(int3(0, 0, 0));
}
