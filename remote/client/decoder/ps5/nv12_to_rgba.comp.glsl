// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// Mac only (ps5_decoder.cpp): a decoded NV12 picture to RGBA8 (UNORM, so the
// values stay as the YCbCr conversion gives them, display-encoded), sampled
// through the same YCbCr sampler the PS5 build hands the stream scene. MoltenVK
// can't translate the scene's array of YCbCr samplers, a single one it can.
#version 450

layout(local_size_x = 16, local_size_y = 16) in;

layout(set = 0, binding = 0) uniform sampler2D nv12;
layout(set = 0, binding = 1, rgba8) uniform writeonly image2D dst;

void main()
{
	ivec2 p = ivec2(gl_GlobalInvocationID.xy);
	ivec2 size = imageSize(dst);
	if (p.x >= size.x || p.y >= size.y)
		return;
	vec2 uv = (vec2(p) + 0.5) / vec2(size);
	imageStore(dst, p, vec4(textureLod(nv12, uv, 0).rgb, 1.0));
}
