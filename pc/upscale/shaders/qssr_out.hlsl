// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// QSSR's picture out of plain memory into the game's texture, in the game's own encoding. Its size goes in steps: when the
// game's isn't one of them, a pixel here lies up to one beside its own there, and is read from between them.
#include "qssr.hlsl"
Buffer<float4> from : register(t0);
RWTexture2D<float4> result : register(u0);

float3 at(int2 p)
{
    p = clamp(p, 0, drawn - 1);
    return from.Load(p.y * row.w + p.x).rgb;
}
float3 between(float2 p) // Catmull-Rom, no brighter or darker than what is around
{
    const float2 c = floor(p - 0.5), f = p - 0.5 - c;
    const float2 w[4] = {f * (-0.5 + f * (1 - 0.5 * f)), 1 + f * f * (-2.5 + 1.5 * f), f * (0.5 + f * (2 - 1.5 * f)), f * f * (-0.5 + 0.5 * f)};
    float3 sum = 0, least = 65504, most = 0;
    for (int i = 0; i < 16; i++)
    {
        const float3 v = at((int2)c + int2(i & 3, i >> 2) - 1);
        sum += v * (w[i & 3].x * w[i >> 2].y), least = min(least, v), most = max(most, v);
    }
    return clamp(sum, least, most);
}
[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= (uint)out_size.x || id.y >= (uint)out_size.y)
        return;
    const float2 middle = (float2)id.xy + 0.5; // on its own: vkd3d-compiler 2.2 forgets the cast inside a ?: with an integer one
    float3 c;
    if (all(stretch == 1))
        c = at((int2)id.xy);
    else
        c = between(middle * stretch);
    result[id.xy] = float4(from_light(c), 1);
}
