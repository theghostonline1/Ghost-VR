// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// The PS5's frame_encoder: Avcap2 captures the TV (PS5XR shows its side-by-side
// output there in remote mode, psvr2_info.tv_output) on its own clock and
// encodes every capture. Each access unit is tagged with its capture time (the
// capture's TSC stamp), and the backend pairs it with the frame shown then. The
// system mix comes along as PCM and goes to the headset's speaker. The Mac runs
// the same logic in frame_encoder_capsim.cpp.
#include "frame_encoder.h"

#include "../ps5/gv_avcap_api.h"
#include "os/os_time.h"
#include "ps5xr_remote.h"
#include "xr_log.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <thread>

namespace gv::wivrn_remote
{
namespace
{
void log_line(const char * line)
{
	XRLOG("remote: %s", line);
}

int avcap_res(uint32_t width, uint32_t height)
{
	// the smallest capture that holds the picture
	if (width <= 1280 && height <= 720)
		return 3;
	if (width <= 1920 && height <= 1080)
		return 4;
	if (width <= 2560 && height <= 1440)
		return 5;
	return 6;
}

class avcap2_encoder : public frame_encoder
{
	encoder_options o;
	std::atomic<bool> key_asked{false};
	std::jthread th;
	bool opened = false;
	std::string err;

	void run(std::stop_token st)
	{
		std::vector<uint8_t> buf(4 << 20);
		std::vector<float> pcm(2 * 4096);
		std::vector<int16_t> s16(2 * 4096);
		size_t plen = 0;
		while (!st.stop_requested())
		{
			bool busy = false;
			if (key_asked.exchange(false))
				gv_avcap_request_key();
			int key = 0;
			uint64_t age = 0;
			uint32_t w = 0, h = 0;
			int r = gv_avcap_read_video(buf.data(), buf.size(), &key, &age, &w, &h);
			if (r < 0)
			{
				XRLOG("remote: capture ended (%#x)", unsigned(r));
				return;
			}
			if (r > 0)
			{
				busy = true;
				const XrTime now = os_monotonic_get_ns();
				access_unit au{.index = 0, .captured = now - XrTime(age) * 1000, .idr = key != 0, .end = now};
				au.begin = au.captured;
				if (key)
				{
					const uint8_t * params = gv_avcap_params(&plen);
					au.data.assign(params, params + plen);
				}
				au.data.insert(au.data.end(), buf.begin(), buf.begin() + r);
				if (out)
					out(std::move(au));
			}
			int n = gv_avcap_read_pcm(pcm.data(), pcm.size() / 2);
			if (n > 0)
			{
				busy = true;
				for (int i = 0; i < 2 * n; i++)
					s16[i] = int16_t(std::lrint(std::clamp(pcm[i], -1.f, 1.f) * 32767.f));
				ps5xr_remote_audio(s16.data(), uint32_t(n), 2, 48000);
			}
			if (!busy)
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
	}

public:
	explicit avcap2_encoder(const encoder_options & opt) :
	        o(opt)
	{
		gv_avcap_config c{
		        .res = avcap_res(o.width, o.height),
		        .fps = o.fps > 30 ? 60 : 30,
		        .hevc = o.hevc ? 1 : 0,
		        .kbps = o.bitrate_bps / 1000,
		        .audio = 1,
		        .no_system_ui = 1,
		};
		int r = gv_avcap_open(&c, log_line);
		if (r)
		{
			err = "Avcap2 capture couldn't start (" + std::to_string(r) + ")";
			return;
		}
		opened = true;
		th = std::jthread([this](std::stop_token st) { run(st); });
	}
	~avcap2_encoder() override { stop(); }
	bool ok() const { return opened; }
	const std::string & error() const { return err; }
	bool exact_keys() const override { return false; }
	bool tv_fifo() const override { return true; }
	bool full_range() const override { return false; }
	void request_key() override { key_asked = true; }
	// PS5XR already put the picture on the TV (tv_output); it shows from the next
	// flip, which GV_REMOTE_SHOW_DELAY_US accounts for.
	XrTime submit(const picture & p, uint64_t, bool) override { return p.presented ? p.presented : os_monotonic_get_ns(); }
	void stop() override
	{
		if (th.joinable())
		{
			th.request_stop();
			th.join();
		}
		if (opened)
			gv_avcap_close();
		opened = false;
	}
};
} // namespace

std::unique_ptr<frame_encoder> make_frame_encoder(const encoder_options & o, std::string & error)
{
	auto e = std::make_unique<avcap2_encoder>(o);
	if (!e->ok())
	{
		error = e->error();
		return nullptr;
	}
	return e;
}
} // namespace gv::wivrn_remote
