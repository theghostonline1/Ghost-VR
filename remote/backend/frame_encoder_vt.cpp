// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// The Mac's frame_encoder: PS5XR's RGBA picture converted to NV12 (BT.709,
// limited range, as Avcap2 encodes) and encoded by VideoToolbox, set up like
// Avcap2 (tests/enc_vt.h). Mac only: stands in for the PS5's capture encoder.
#include "frame_encoder.h"

#include "../tests/enc_vt.h"
#include "os/os_time.h"

#include <algorithm>
#include <thread>

namespace gv::wivrn_remote
{
// Rows y0..y1 (even) of RGBA8 -> NV12, BT.709 limited range in 8.8 fixed point.
// Chroma from the average of each 2x2 block.
void rgba_rows_to_nv12_band(const frame_encoder::picture & p, uint32_t y0, uint32_t y1, uint8_t * Y, size_t ys, uint8_t * UV, size_t uvs)
{
	const uint32_t w = p.width & ~1u;
	for (uint32_t y = y0; y < y1; y += 2)
	{
		const uint8_t * r0 = p.rgba + size_t(y) * p.pitch;
		const uint8_t * r1 = r0 + p.pitch;
		uint8_t * o0 = Y + size_t(y) * ys;
		uint8_t * o1 = o0 + ys;
		uint8_t * c = UV + size_t(y / 2) * uvs;
		for (uint32_t x = 0; x < w; x += 2)
		{
			int R = 0, G = 0, B = 0;
			const uint8_t * px[4] = {r0 + x * 4, r0 + x * 4 + 4, r1 + x * 4, r1 + x * 4 + 4};
			uint8_t * out[4] = {o0 + x, o0 + x + 1, o1 + x, o1 + x + 1};
			for (int k = 0; k < 4; k++)
			{
				int r = px[k][0], g = px[k][1], b = px[k][2];
				*out[k] = uint8_t(((47 * r + 157 * g + 16 * b + 128) >> 8) + 16);
				R += r;
				G += g;
				B += b;
			}
			// averages of four: the shift takes 2 more bits
			c[x] = uint8_t(std::clamp(((-26 * R - 87 * G + 112 * B + 512) >> 10) + 128, 16, 240));
			c[x + 1] = uint8_t(std::clamp(((112 * R - 102 * G - 10 * B + 512) >> 10) + 128, 16, 240));
		}
	}
}

// Full range BT.709 (Y 0-255, CbCr 128 +- 127.5), as the stock WiVRn server's encoders make.
void rgba_rows_to_nv12_full_band(const frame_encoder::picture & p, uint32_t y0, uint32_t y1, uint8_t * Y, size_t ys, uint8_t * UV, size_t uvs)
{
	const uint32_t w = p.width & ~1u;
	for (uint32_t y = y0; y < y1; y += 2)
	{
		const uint8_t * r0 = p.rgba + size_t(y) * p.pitch;
		const uint8_t * r1 = r0 + p.pitch;
		uint8_t * o0 = Y + size_t(y) * ys;
		uint8_t * o1 = o0 + ys;
		uint8_t * c = UV + size_t(y / 2) * uvs;
		for (uint32_t x = 0; x < w; x += 2)
		{
			int R = 0, G = 0, B = 0;
			const uint8_t * px[4] = {r0 + x * 4, r0 + x * 4 + 4, r1 + x * 4, r1 + x * 4 + 4};
			uint8_t * out[4] = {o0 + x, o0 + x + 1, o1 + x, o1 + x + 1};
			for (int k = 0; k < 4; k++)
			{
				int r = px[k][0], g = px[k][1], b = px[k][2];
				*out[k] = uint8_t(std::min(255, (54 * r + 183 * g + 19 * b + 128) >> 8));
				R += r;
				G += g;
				B += b;
			}
			c[x] = uint8_t(std::clamp(((-29 * R - 99 * G + 128 * B + 512) >> 10) + 128, 0, 255));
			c[x + 1] = uint8_t(std::clamp(((128 * R - 116 * G - 12 * B + 512) >> 10) + 128, 0, 255));
		}
	}
}

// The whole picture, four bands of rows at once (a 2560x1440 picture: ~2 ms).
static void rgba_to_nv12_any(const frame_encoder::picture & p, uint8_t * y, size_t ys, uint8_t * uv, size_t uvs, bool full_range)
{
	const uint32_t h = p.height & ~1u, step = (h + 7) / 8 * 2; // even, 4 * step >= h
	auto band = full_range ? rgba_rows_to_nv12_full_band : rgba_rows_to_nv12_band;
	std::thread t[3];
	for (int k = 0; k < 3; k++)
		t[k] = std::thread(band, std::cref(p), std::min(h, step * (k + 1)), std::min(h, step * (k + 2)), y, ys, uv, uvs);
	band(p, 0, std::min(h, step), y, ys, uv, uvs);
	for (auto & th: t)
		th.join();
}

void rgba_to_nv12(const frame_encoder::picture & p, uint8_t * y, size_t ys, uint8_t * uv, size_t uvs)
{
	rgba_to_nv12_any(p, y, ys, uv, uvs, false);
}

namespace
{
class vt_frame_encoder : public frame_encoder
{
	mac::vt_encoder enc;
	bool full;

public:
	explicit vt_frame_encoder(const encoder_options & o) :
	        enc({.width = o.width, .height = o.height, .fps = o.fps, .bitrate_bps = o.bitrate_bps, .hevc = o.hevc, .keyframe_interval = 0,
	             .full_range = o.full_range}),
	        full(o.full_range)
	{}
	bool ok() const { return enc.ok(); }
	const std::string & error() const { return enc.error(); }
	bool exact_keys() const override { return true; }
	bool full_range() const override { return full; }

	XrTime submit(const picture & p, uint64_t index, bool force_key) override
	{
		std::vector<uint8_t> au;
		bool idr = false;
		XrTime begin = os_monotonic_get_ns();
		bool ok = enc.encode([&](uint8_t * y, size_t ys, uint8_t * uv, size_t uvs) { rgba_to_nv12_any(p, y, ys, uv, uvs, full); }, index,
		                     force_key, au, idr);
		if (ok && out)
			out({.index = index, .data = std::move(au), .idr = idr, .begin = begin, .end = os_monotonic_get_ns()});
		return 0;
	}
};
} // namespace

std::unique_ptr<frame_encoder> make_capsim_encoder(const encoder_options & o, std::string & error); // frame_encoder_capsim.cpp

std::unique_ptr<frame_encoder> make_helper_encoder(const encoder_options & o, std::string & error); // frame_encoder_helper.cpp
} // namespace gv::wivrn_remote
extern "C" void gv_sim_pm_start(const char * host_port); // tests/fake_pm.cpp
namespace gv::wivrn_remote
{

std::unique_ptr<frame_encoder> make_frame_encoder(const encoder_options & o, std::string & error)
{
	if (o.helper)
	{
		if (std::getenv("GV_SIM_PM")) // Payload Manager simulated: "loads" the helper into a thread here
			gv_sim_pm_start(std::getenv("GV_REMOTE_PM"));
		return make_helper_encoder(o, error);
	}
	if (o.capture)
		return make_capsim_encoder(o, error);
	auto e = std::make_unique<vt_frame_encoder>(o);
	if (!e->ok())
	{
		error = e->error();
		return nullptr;
	}
	return e;
}
} // namespace gv::wivrn_remote
