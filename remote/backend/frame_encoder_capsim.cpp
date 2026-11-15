// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// The PS5's capture encoder, simulated on the Mac (GV_REMOTE_CAPSIM=1): what
// the backend meets on the console, with VideoToolbox doing the encoding.
//   - The TV: submit() puts the picture on it; it stays there until the next.
//   - Avcap2: captures the TV on its own 60 Hz clock (not the game's), encodes
//     every capture whether the picture changed or not, a key frame every 2 s,
//     and a requested key frame lands on the capture after the next one.
//   - Each access unit carries its capture time, no frame index: the backend
//     pairs it with the frame the TV showed then. With GV_CAPSIM_BARCODE=1 it
//     also reads tests/xr_pattern's frame barcode off the captured picture
//     (access_unit::truth), so the pairing can be checked frame by frame.
#include "frame_encoder.h"
#include "gv_foveation.h"

#include "../tests/enc_vt.h"
#include "os/os_time.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>

namespace gv::wivrn_remote
{
void rgba_to_nv12(const frame_encoder::picture & p, uint8_t * y, size_t ys, uint8_t * uv, size_t uvs); // frame_encoder_vt.cpp

namespace
{
class capsim_encoder : public frame_encoder
{
	encoder_options o;
	mac::vt_encoder enc;
	std::mutex m;
	std::vector<uint8_t> tv; // RGBA, width * height
	bool shown = false;
	std::atomic<bool> key_asked{false};
	bool barcode = std::getenv("GV_CAPSIM_BARCODE") != nullptr;
	std::jthread th;

	// xr_pattern's 16 bits of 40 px across the left eye's middle (white = 1), drawn at
	// GV_PATTERN_EYE (default the stream's size per eye) over the eye's field of view; found in
	// the picture through the eye's foveation
	uint64_t read_barcode() const
	{
		const uint32_t eye_w = o.width / 2;
		uint32_t pw = eye_w, ph = o.height;
		if (const char * v = std::getenv("GV_PATTERN_EYE"))
			std::sscanf(v, "%ux%u", &pw, &ph);
		if (pw < 16 * 40)
			return 0;
		auto stored = [](const std::vector<uint16_t> & bands, double u, uint32_t dim) {
			return bands.size() > 1 ? gv::wivrn_remote::fovea_stored_of_u(bands, u) : u * dim;
		};
		const uint32_t y = std::min(uint32_t(stored(o.fovea_y, 0.5, o.height)), o.height - 1);
		const uint32_t x0 = (pw - 16 * 40) / 2;
		uint64_t n = 0;
		for (int bit = 0; bit < 16; bit++)
		{
			const double u = (x0 + bit * 40 + 20) / double(pw);
			const uint32_t x = std::min(uint32_t(stored(o.fovea_x, u, eye_w)), eye_w - 1);
			const uint8_t * px = tv.data() + (size_t(y) * o.width + x) * 4;
			n = (n << 1) | (px[0] > 128 && px[1] > 128 ? 1 : 0);
		}
		return n;
	}

	void run(std::stop_token st)
	{
		const XrDuration period = XrDuration(1e9 / o.fps);
		// its own clock, a third of a frame off the game's
		XrTime t = os_monotonic_get_ns() + period / 3;
		bool key_next = false;
		uint64_t n = 0;
		while (!st.stop_requested())
		{
			std::this_thread::sleep_for(std::chrono::nanoseconds(std::max<XrTime>(0, t - os_monotonic_get_ns())));
			XrTime captured = 0;
			t += period;
			bool force = key_next;
			key_next = key_asked.exchange(false);
			std::vector<uint8_t> au;
			bool idr = false;
			XrTime begin = os_monotonic_get_ns();
			bool ok;
			uint64_t truth = 0;
			{
				std::lock_guard lock(m);
				if (!shown)
					continue;
				captured = os_monotonic_get_ns(); // the TV is read now
				if (barcode)
					truth = read_barcode();
				picture p{.rgba = tv.data(), .pitch = size_t(o.width) * 4, .width = o.width, .height = o.height};
				ok = enc.encode([&](uint8_t * y, size_t ys, uint8_t * uv, size_t uvs) { rgba_to_nv12(p, y, ys, uv, uvs); }, ++n,
				                force, au, idr);
			}
			if (ok && out)
				out({.index = 0, .captured = captured, .data = std::move(au), .idr = idr, .begin = begin, .end = os_monotonic_get_ns(),
				     .truth = truth});
		}
	}

public:
	explicit capsim_encoder(const encoder_options & opt) :
	        o(opt),
	        enc({.width = opt.width, .height = opt.height, .fps = opt.fps, .bitrate_bps = opt.bitrate_bps, .hevc = opt.hevc,
	             .keyframe_interval = int(2 * opt.fps)}),
	        tv(size_t(opt.width) * opt.height * 4)
	{
		if (enc.ok())
			th = std::jthread([this](std::stop_token st) { run(st); });
	}
	~capsim_encoder() override { stop(); }
	void stop() override
	{
		if (th.joinable())
		{
			th.request_stop();
			th.join();
		}
	}
	bool ok() const { return enc.ok(); }
	const std::string & error() const { return enc.error(); }
	bool exact_keys() const override { return false; }
	bool full_range() const override { return false; }
	void request_key() override { key_asked = true; }
	XrTime submit(const picture & p, uint64_t, bool) override
	{
		std::lock_guard lock(m);
		for (uint32_t y = 0; y < o.height && y < p.height; y++)
			std::memcpy(tv.data() + size_t(y) * o.width * 4, p.rgba + size_t(y) * p.pitch, size_t(std::min(o.width, p.width)) * 4);
		shown = true;
		return os_monotonic_get_ns(); // on the TV from now (still under the lock: no capture saw it before)
	}
};
} // namespace

std::unique_ptr<frame_encoder> make_capsim_encoder(const encoder_options & o, std::string & error)
{
	auto e = std::make_unique<capsim_encoder>(o);
	if (!e->ok())
	{
		error = e->error();
		return nullptr;
	}
	return e;
}
} // namespace gv::wivrn_remote
