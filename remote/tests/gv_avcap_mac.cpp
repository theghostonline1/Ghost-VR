// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// The console's Avcap2 (ps5/gv_avcap_api.h) simulated on the Mac, for the capture
// helper (capture/gv_capture_server.c) running in a thread of the game stand-in,
// as frame_encoder_capsim.cpp simulates it in-process:
//   - The TV, as the console's VideoOut: refreshes at 59.94 Hz (GV_SIM_TV_HZ) on a fixed grid;
//     PS5XR's TV output flips onto it (gv_avcap_sim_flip, from xr_tv.c through
//     ps5xr_tv_sim_display), each flip on screen from the first refresh after its present, one
//     refresh each (FIFO, two waiting at most); a swapchain Mesa makes headless never flips.
//     gv_avcap_sim_show() puts a picture on it at once (no flip).
//   - Captures each refresh, stamped with its time, every
//     capture encoded (VideoToolbox), a key frame every 2 s, a requested key frame
//     on the capture after the next. Access units wait in a queue until read, with
//     their age, as Avcap2 hands them over.
//   - Sound: what the game played on the TV (gv_avcap_sim_play), as float stereo PCM at 48 kHz.
//   - GV_CAPSIM_BARCODE=1: tests/xr_pattern's barcode read off each capture
//     (gv_avcap_sim_truth), so the backend can check its pairing.
//   - GV_SIM_AVCAP_FAIL=1: the capture doesn't open (the A9 console failure).
//   - GV_SIM_TV_RES=N (3..6): the console's TV takes no capture above preset N (adam's 1080p TV, 11-14:
//     res 6 refused at OpenVideo). The open steps down as gv_avcap.h's avc_open does
//     (tests/avcap_open_test.c checks that code), and the capture is the TV picture scaled to that
//     preset, as VideoOut scales PS5XR's 3840x2160 picture onto a smaller TV.
#include "../backend/frame_encoder.h"
#include "../backend/gv_foveation.h"
#include "../ps5/gv_avcap_api.h"
#include "enc_vt.h"
#include "os/os_time.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>

namespace gv::wivrn_remote
{
void rgba_to_nv12(const frame_encoder::picture & p, uint8_t * y, size_t ys, uint8_t * uv, size_t uvs); // frame_encoder_vt.cpp
}

namespace
{
struct queued
{
	std::vector<uint8_t> data;
	bool key;
	uint64_t captured, truth;
};

struct sim
{
	std::mutex tv_m, q_m;
	uint32_t w = 0, h = 0;
	uint32_t cw = 0, ch = 0; // the capture's size (GV_SIM_TV_RES): w x h unless the TV's mode is smaller
	int res_open = 0;
	std::vector<uint16_t> fx, fy;
	std::shared_ptr<std::vector<uint8_t>> tv = std::make_shared<std::vector<uint8_t>>(); // on screen; a capture holds it while it encodes
	bool shown = false;
	// The display (gv_avcap_sim_flip): refreshes on a fixed grid (grid0 + k * period), each flip
	// on screen from the first refresh after it was presented, one refresh each (VideoOut's FIFO).
	struct flip
	{
		uint64_t presented = 0, visible = 0;
		bool filled = false; // its picture came (the flip thread hands it over once the GPU is done)
		std::shared_ptr<std::vector<uint8_t>> px;
	};
	std::deque<flip> flips; // queued, oldest first
	std::vector<std::shared_ptr<std::vector<uint8_t>>> spare; // buffers off screen, for the next flips
	std::condition_variable flip_cv;
	uint64_t grid0 = 0, period = uint64_t(1e9 / 59.94); // the console's ~60 Hz mode (GV_SIM_TV_HZ)
	uint64_t flips_dropped = 0, flips_late = 0;
	std::unique_ptr<gv::wivrn_remote::mac::vt_encoder> enc;
	std::deque<queued> q;
	std::atomic<bool> key_asked{false};
	std::jthread th;
	bool open = false;
	uint64_t last_truth = 0;
	bool audio = false;
	std::mutex tv_audio_m;
	std::deque<int16_t> tv_audio; // what the game played on the TV, interleaved stereo, not captured yet
	gv_avcap_log_fn log = nullptr;
} S;

void say(const char * fmt, ...) __attribute__((format(printf, 1, 2)));
void say(const char * fmt, ...)
{
	char line[256];
	va_list ap;
	va_start(ap, fmt);
	std::vsnprintf(line, sizeof line, fmt, ap);
	va_end(ap);
	if (S.log)
		S.log(line);
}

// tests/xr_pattern's 16 bits of 40 px across the left eye's middle, as frame_encoder_capsim.cpp reads them
uint64_t read_barcode()
{
	const uint32_t eye_w = S.w / 2;
	uint32_t pw = eye_w, ph = S.h;
	if (const char * v = std::getenv("GV_PATTERN_EYE"))
		std::sscanf(v, "%ux%u", &pw, &ph);
	if (pw < 16 * 40)
		return 0;
	auto stored = [](const std::vector<uint16_t> & bands, double u, uint32_t dim) {
		return bands.size() > 1 ? gv::wivrn_remote::fovea_stored_of_u(bands, u) : u * dim;
	};
	const uint32_t y = std::min(uint32_t(stored(S.fy, 0.5, S.h)), S.h - 1);
	const uint32_t x0 = (pw - 16 * 40) / 2;
	uint64_t n = 0;
	for (int bit = 0; bit < 16; bit++)
	{
		const double u = (x0 + bit * 40 + 20) / double(pw);
		const uint32_t x = std::min(uint32_t(stored(S.fx, u, eye_w)), eye_w - 1);
		const uint8_t * px = S.tv->data() + (size_t(y) * S.w + x) * 4;
		n = (n << 1) | (px[0] > 128 && px[1] > 128 ? 1 : 0);
	}
	return n;
}

// the first refresh after t
uint64_t next_refresh(uint64_t t)
{
	if (t < S.grid0)
		return S.grid0;
	return S.grid0 + ((t - S.grid0) / S.period + 1) * S.period;
}

// Under tv_m: the flips due by `at` go on screen in order, the newest of them stays there; one
// whose picture hasn't come yet stops the walk.
void advance_locked(uint64_t at)
{
	while (!S.flips.empty() && S.flips.front().visible <= at && S.flips.front().filled)
	{
		S.spare.push_back(std::move(S.tv));
		S.tv = std::move(S.flips.front().px);
		S.flips.pop_front();
		S.shown = true;
	}
}

// VideoOut's scaling of the TV picture to a smaller TV: an area average (the console's scaler is
// its own; what matters here is the size and that each eye's half stays its own)
void box_scale(const uint8_t * src, uint32_t sw, uint32_t sh, uint8_t * dst, uint32_t dw, uint32_t dh)
{
	auto rows = [=](uint32_t from, uint32_t to) {
		for (uint32_t y = from; y < to; y++)
		{
			const uint32_t y0 = uint32_t(uint64_t(y) * sh / dh), y1 = std::max(y0 + 1, uint32_t(uint64_t(y + 1) * sh / dh));
			for (uint32_t x = 0; x < dw; x++)
			{
				const uint32_t x0 = uint32_t(uint64_t(x) * sw / dw), x1 = std::max(x0 + 1, uint32_t(uint64_t(x + 1) * sw / dw));
				uint32_t acc[4] = {}, n = (y1 - y0) * (x1 - x0);
				for (uint32_t yy = y0; yy < y1; yy++)
				{
					const uint8_t * p = src + (size_t(yy) * sw + x0) * 4;
					for (uint32_t xx = x0; xx < x1; xx++, p += 4)
						for (int c = 0; c < 4; c++)
							acc[c] += p[c];
				}
				uint8_t * d = dst + (size_t(y) * dw + x) * 4;
				for (int c = 0; c < 4; c++)
					d[c] = uint8_t((acc[c] + n / 2) / n);
			}
		}
	};
	std::thread t[3];
	const uint32_t step = (dh + 3) / 4;
	for (int k = 0; k < 3; k++)
		t[k] = std::thread(rows, std::min(dh, step * (k + 1)), std::min(dh, step * (k + 2)));
	rows(0, std::min(dh, step));
	for (auto & th: t)
		th.join();
}

void capture_loop(std::stop_token st, float fps)
{
	const bool barcode = std::getenv("GV_CAPSIM_BARCODE") != nullptr;
	{
		std::lock_guard lock(S.tv_m);
		// Avcap2 captures each refresh of the TV (the console's mode is 59.94 Hz)
		const char * hz = std::getenv("GV_SIM_TV_HZ");
		S.period = uint64_t(1e9 / (hz && std::atof(hz) > 1.0 ? std::atof(hz) : 59.94));
		(void)fps;
	}
	uint64_t v;
	{
		std::lock_guard lock(S.tv_m);
		v = next_refresh(os_monotonic_get_ns());
	}
	bool key_next = false;
	uint64_t n = 0;
	std::shared_ptr<std::vector<uint8_t>> snap;
	std::vector<uint8_t> scaled;
	while (!st.stop_requested())
	{
		const uint64_t now0 = os_monotonic_get_ns();
		if (v > now0)
			std::this_thread::sleep_for(std::chrono::nanoseconds(v - now0));
		const bool force = key_next;
		key_next = S.key_asked.exchange(false);
		queued a{};
		bool ok, idr = false;
		{
			// the refresh at v; the encoding runs after, as Avcap2's never holds the game up
			std::unique_lock lock(S.tv_m);
			auto due_unfilled = [&] {
				for (auto & f: S.flips)
					if (f.visible <= v && !f.filled)
						return true;
				return false;
			};
			// a flip due by now whose picture is still on its way (the flip thread runs a few ms behind)
			if (!S.flip_cv.wait_for(lock, std::chrono::milliseconds(100), [&] { return !due_unfilled(); }))
				while (!S.flips.empty() && S.flips.front().visible <= v && !S.flips.front().filled)
				{
					S.flips_late++;
					S.flips.pop_front();
				}
			advance_locked(v);
			const uint64_t at = v;
			v += S.period;
			if (os_monotonic_get_ns() > v + 2 * S.period) // fell behind: Avcap2's ring drops the oldest
				v = next_refresh(os_monotonic_get_ns());
			if (!S.shown)
				continue;
			a.captured = at;
			a.truth = barcode ? read_barcode() : 0;
			snap = S.tv; // shared: the display moves on to another buffer
		}
		gv::wivrn_remote::frame_encoder::picture p{.rgba = snap->data(), .pitch = size_t(S.w) * 4, .width = S.w, .height = S.h};
		if (S.cw != S.w || S.ch != S.h)
		{
			// a smaller TV: the capture is its mode, the picture scaled down onto it
			scaled.resize(size_t(S.cw) * S.ch * 4);
			box_scale(snap->data(), S.w, S.h, scaled.data(), S.cw, S.ch);
			p = {.rgba = scaled.data(), .pitch = size_t(S.cw) * 4, .width = S.cw, .height = S.ch};
		}
		ok = S.enc->encode([&](uint8_t * y, size_t ys, uint8_t * uv, size_t uvs) { gv::wivrn_remote::rgba_to_nv12(p, y, ys, uv, uvs); }, ++n,
		                   force, a.data, idr);
		if (!ok)
			continue;
		a.key = idr;
		std::lock_guard lock(S.q_m);
		S.q.push_back(std::move(a));
		while (S.q.size() > 60) // nobody reads: Avcap2's ring overwrites the oldest
			S.q.pop_front();
	}
}
} // namespace

extern "C" {
void gv_avcap_sim_setup(uint32_t width, uint32_t height, const uint16_t * fovea_x, size_t nx, const uint16_t * fovea_y, size_t ny)
{
	std::lock_guard lock(S.tv_m);
	if (S.w != width || S.h != height)
	{
		S.w = width;
		S.h = height;
		S.tv = std::make_shared<std::vector<uint8_t>>(size_t(width) * height * 4, 0);
		S.flips.clear();
		S.spare.clear();
		S.shown = false;
		S.grid0 = os_monotonic_get_ns();
	}
	S.fx.assign(fovea_x, fovea_x + nx);
	S.fy.assign(fovea_y, fovea_y + ny);
}

uint64_t gv_avcap_sim_show(const uint8_t * rgba, size_t pitch, uint32_t width, uint32_t height)
{
	std::lock_guard lock(S.tv_m);
	if (S.tv.use_count() > 1) // a capture is encoding it
		S.tv = std::make_shared<std::vector<uint8_t>>(size_t(S.w) * S.h * 4, 0);
	for (uint32_t y = 0; y < S.h && y < height; y++)
		std::memcpy(S.tv->data() + size_t(y) * S.w * 4, rgba + size_t(y) * pitch, size_t(std::min(S.w, width)) * 4);
	S.shown = true;
	return os_monotonic_get_ns(); // on the TV from now (still under the lock: no capture saw it before)
}

// The console's display: PS5XR's TV output flips what its swapchain scans out (xr_tv.c,
// ps5xr_tv_sim_display); a headless swapchain flips nothing, as on the console. First the flip
// is queued (rgba NULL, on the game's thread right after the present), then its picture comes.
int gv_avcap_sim_flip(const uint8_t * rgba, size_t pitch, uint32_t width, uint32_t height, uint64_t presented_ns)
{
	std::lock_guard lock(S.tv_m);
	if (!S.w || !S.h)
		return -1;
	if (!rgba)
	{
		// only the capture loop moves the display on (to the refresh it captures, which runs behind
		// the game while it encodes); with nobody capturing, the oldest flips go on screen here
		while (S.flips.size() >= 8 && S.flips.front().filled)
		{
			S.spare.push_back(std::move(S.tv));
			S.tv = std::move(S.flips.front().px);
			S.flips.pop_front();
			S.shown = true;
		}
		int waiting = 0;
		for (auto & f: S.flips)
			waiting += f.visible > presented_ns;
		if (waiting >= 2) // one on screen, two waiting: the driver's acquire would have had no image
		{
			S.flips_dropped++;
			return -1;
		}
		uint64_t visible = next_refresh(presented_ns);
		if (!S.flips.empty())
			visible = std::max(visible, S.flips.back().visible + S.period);
		S.flips.push_back({.presented = presented_ns, .visible = visible});
		return 0;
	}
	for (auto & f: S.flips)
		if (f.presented == presented_ns && !f.filled)
		{
			for (size_t i = 0; i < S.spare.size() && !f.px; i++)
				if (S.spare[i] && S.spare[i].use_count() == 1) // no capture holds it any more
				{
					f.px = std::move(S.spare[i]);
					S.spare.erase(S.spare.begin() + long(i));
				}
			if (!f.px)
				f.px = std::make_shared<std::vector<uint8_t>>();
			while (S.spare.size() > 6)
				S.spare.erase(S.spare.begin());
			f.px->resize(size_t(S.w) * S.h * 4);
			for (uint32_t y = 0; y < S.h && y < height; y++)
				std::memcpy(f.px->data() + size_t(y) * S.w * 4, rgba + size_t(y) * pitch, size_t(std::min(S.w, width)) * 4);
			f.filled = true;
			S.flip_cv.notify_all();
			return 0;
		}
	return -1; // its refresh went by without it (flips_late)
}

uint64_t gv_avcap_sim_truth(void)
{
	return S.last_truth;
}

int gv_avcap_open(const gv_avcap_config * c, gv_avcap_log_fn log)
{
	S.log = log;
	if (S.open)
		return 0;
	if (std::getenv("GV_SIM_AVCAP_FAIL"))
	{
		say("avcap(sim): load ipmi=0 avcap2=0 ra=0 kernel=0 (GV_SIM_AVCAP_FAIL)");
		return -1;
	}
	if (!S.w || !S.h)
	{
		say("avcap(sim): no TV size (gv_avcap_sim_setup)");
		return -1;
	}
	// the console's TV takes no capture above GV_SIM_TV_RES: OpenVideo refuses, the open steps down
	int tv = 6;
	if (const char * v = std::getenv("GV_SIM_TV_RES"))
		tv = std::clamp(std::atoi(v), 1, 6);
	int res = c->res;
	unsigned kbps = c->kbps;
	while (res > tv && res >= 3)
	{
		say("avcap: OpenVideo %s res=%d fps=%d %u kbps rc=0x81950008 (sim: the TV takes res %d at most, GV_SIM_TV_RES)",
		    c->hevc ? "hevc" : "h264", res, c->fps, kbps, tv);
		if (res == 3)
			break;
		const int was = res;
		res--;
		kbps = gv_avcap_kbps_below(res, c->kbps);
		say("avcap: res %d refused at OpenVideo (0x81950008): trying res %d at %u kbps", was, res, kbps);
	}
	if (res > tv)
	{
		say("avcap: open failed at OpenVideo rc=0x81950008");
		return int(0x81950008);
	}
	// the capture is the preset's size when that is smaller than the picture (VideoOut scales the TV
	// picture onto the TV's mode), else the picture's own, as before
	uint32_t pw = 0, ph = 0;
	gv_avcap_res_size(res, &pw, &ph);
	if (pw < S.w || ph < S.h)
		S.cw = pw, S.ch = ph;
	else
		S.cw = S.w, S.ch = S.h;
	S.enc = std::make_unique<gv::wivrn_remote::mac::vt_encoder>(gv::wivrn_remote::mac::vt_encoder::options{
	        .width = S.cw, .height = S.ch, .fps = float(c->fps), .bitrate_bps = kbps * 1000u, .hevc = c->hevc != 0, .keyframe_interval = 2 * c->fps});
	if (!S.enc->ok())
	{
		say("avcap(sim): encoder: %s", S.enc->error().c_str());
		S.enc.reset();
		return -2;
	}
	S.res_open = res;
	say("avcap(sim): capture %ux%u (res %d) at %d fps, %s %u kbps, audio %s", S.cw, S.ch, res, c->fps, c->hevc ? "HEVC" : "H.264", kbps,
	    c->audio ? "PCM" : "off");
	if (res != c->res)
		say("avcap: capture open at res %d (%ux%u), smaller than the asked res %d", res, S.cw, S.ch, c->res);
	S.audio = c->audio != 0;
	{
		std::lock_guard lock(S.tv_audio_m);
		S.tv_audio.clear(); // the system mix from when the capture opened
	}
	S.open = true;
	S.th = std::jthread([fps = float(c->fps)](std::stop_token st) { capture_loop(st, fps); });
	return 0;
}

int gv_avcap_taken(void)
{
	return 0; // the simulated console always gives its recorder out
}

int gv_avcap_opened(uint32_t * width, uint32_t * height)
{
	if (!S.open)
		return 0;
	*width = S.cw;
	*height = S.ch;
	return S.res_open;
}

const uint8_t * gv_avcap_params(size_t * len)
{
	*len = 0; // VideoToolbox puts them in front of every IDR already
	return nullptr;
}

int gv_avcap_read_video(uint8_t * dst, size_t cap, int * key, uint64_t * age_us, uint32_t * width, uint32_t * height)
{
	if (!S.open)
		return -1;
	queued a;
	{
		std::lock_guard lock(S.q_m);
		if (S.q.empty())
			return 0;
		a = std::move(S.q.front());
		S.q.pop_front();
	}
	if (a.data.size() > cap)
		return 0;
	std::memcpy(dst, a.data.data(), a.data.size());
	*key = a.key;
	*age_us = (os_monotonic_get_ns() - a.captured) / 1000;
	*width = S.cw;
	*height = S.ch;
	S.last_truth = a.truth;
	return int(a.data.size());
}

int gv_avcap_read_pcm(float * dst, size_t frames_cap)
{
	if (!S.open || !S.audio)
		return 0;
	std::lock_guard lock(S.tv_audio_m);
	const size_t n = std::min<size_t>({S.tv_audio.size() / 2, frames_cap, 2048});
	if (n < 480 && S.tv_audio.size() / 2 < frames_cap)
		return 0; // Avcap2 hands over blocks, not single samples
	for (size_t i = 0; i < 2 * n; i++)
	{
		dst[i] = S.tv_audio.front() / 32768.f;
		S.tv_audio.pop_front();
	}
	return int(n);
}

// the TV's speaker: the game's sound on the console's main port (PW_VR_AUDIO=tv)
int gv_avcap_sim_play(const int16_t * pcm, uint32_t frames)
{
	std::lock_guard lock(S.tv_audio_m);
	if (S.tv_audio.size() < 2 * 48000 * 2) // nobody captures: the speaker plays it anyway, keep 2 s
		S.tv_audio.insert(S.tv_audio.end(), pcm, pcm + 2 * size_t(frames));
	return int(frames);
}

int gv_avcap_request_key(void)
{
	S.key_asked = true;
	return 0;
}

void gv_avcap_close(void)
{
	if (!S.open)
		return;
	if (S.th.joinable())
	{
		S.th.request_stop();
		S.th.join();
	}
	S.enc.reset();
	std::lock_guard lock(S.q_m);
	S.q.clear();
	S.open = false;
	say("avcap(sim): closed");
}
}
