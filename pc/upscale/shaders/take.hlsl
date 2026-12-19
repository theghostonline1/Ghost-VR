// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The sharp part of the game's picture, depth and motion, as pictures of their own for the AI: it knows no rectangles.
// The motion comes out in the part's own pixels, with the part's own move added, so the AI's memory follows the eyes.
#include "common.hlsl"
Texture2D<float4> color : register(t0);
Texture2D<float> depth : register(t1);
Texture2D<float2> motion : register(t2);
Texture2D<float> reactive : register(t3);
Texture2D<float> mask : register(t4);
RWTexture2D<float4> part_color : register(u0);
RWTexture2D<float> part_depth : register(u1);
RWTexture2D<float2> part_motion : register(u2);
RWTexture2D<float> part_reactive : register(u3);
RWTexture2D<float> part_mask : register(u4);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= (uint)part_in.x || id.y >= (uint)part_in.y)
        return;
    const int2 p = min(from + (int2)id.xy, in_size - 1);
    const int2 m = min((int2)(((float2)p + 0.5) * mv_size / (float2)in_size), (int2)mv_size - 1);
    part_color[id.xy] = float4(color.Load(int3(p, 0)).rgb, 1);
    part_depth[id.xy] = depth.Load(int3(p, 0));
    part_motion[id.xy] = (motion.Load(int3(m, 0)) * mv_scale + mv_add) * (float2)in_size;
    part_reactive[id.xy] = reactive.Load(int3(p, 0));
    part_mask[id.xy] = mask.Load(int3(p, 0));
}
