// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A made-up game's picture, depth and motion for tests/win/test_upscale.c: a wall of fine patterns and a ball before it.
cbuffer constants : register(b0)
{
    int2 size;
    float2 jitter;   // in pixels, as a game moves its camera
    float2 cam, cam_was, ball, ball_was; // shares of the picture
    int samples;     // a side: 1 as a game draws it, 4 for the true picture
    float bright;
    int show;        // 0 the scene, 1 one colour, 2 colour by place
    float shape;     // the finished picture's height over its width
};
RWTexture2D<float4> color : register(u0);
RWTexture2D<float> depth : register(u1);
RWTexture2D<float2> motion : register(u2);

float noise(float2 p) { return frac(sin(dot(floor(p), float2(12.9898, 78.233))) * 43758.5453); }
float3 wall(float2 p)
{
    const float2 cell = p * 10;
    const float kind = noise(cell);
    const float3 tint = 0.25 + 0.75 * float3(noise(cell + 31), noise(cell + 57), noise(cell + 83));
    float v;
    if (kind < 0.25)
        v = 0.5 + 0.5 * sin(dot(p, float2(700, 260)));
    else if (kind < 0.5)
        v = noise(p * 260); // blocks of six finished pixels: letters, leaves
    else if (kind < 0.75)
        v = frac(p.x * 90 + p.y * 31) < 0.2 ? 1 : 0.2; // thin lines
    else
        v = 0.3 + 0.4 * noise(p * 40);
    return tint * v;
}
[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= (uint)size.x || id.y >= (uint)size.y)
        return;
    const float2 tall = float2(1, shape);
    float3 sum = 0;
    float z = 0;
    float2 mv = 0;
    for (int y = 0; y < samples; y++)
        for (int x = 0; x < samples; x++) {
            const float2 uv = ((float2)id.xy + (float2(x, y) + 0.5) / (float)samples - jitter) / (float2)size;
            const float2 d = (uv - ball) * tall;
            const bool hit = dot(d, d) < 0.01;
            if (hit)
                sum += float3(1, 0.5, 0.1) * (frac(d.x * 60) < 0.5 ? 0.9 : 0.15);
            else
                sum += wall((uv + cam) * tall);
            z = hit ? 0.5 : 0.1;
            mv = hit ? ball_was - ball : cam - cam_was;
        }
    color[id.xy] = show == 1 ? float4(bright, 0, bright, 1) : float4(sum / (float)(samples * samples) * bright, 1);
    if (samples == 1) {
        depth[id.xy] = z;
        motion[id.xy] = mv;
    }
}
