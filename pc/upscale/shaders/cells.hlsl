// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The game's picture as 64 x 8 cells of brightness, for the processor to tell which eye it is: both eyes look straight
// ahead past their nose side, so the same scene lies further right in the left eye's picture (up_plan.h). And
// how far the game's colours reach into the tone curve.
#include "common.hlsl"
Texture2D<float4> color : register(t0);
RWByteAddressBuffer cells : register(u0);

[numthreads(64, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    float sum = 0;
    [loop] for (int i = 0; i < 64; i++) {
        const float2 at = ((float2)id.xy + (float2(i & 7, i >> 3) + 0.5) / 8) / float2(64, 8);
        const float3 c = max(color.Load(int3((int2)(at * (float2)in_size), 0)).rgb, 0) * exposure;
        const float most = max(c.r, max(c.g, c.b)); // what the tone curve goes by
        sum += most / (1 + most);
    }
    cells.Store((id.y * 64 + id.x) * 4, asuint(sum / 64));
    if (all(id.xy == 0))
        cells.Store(2048, frame);
}
