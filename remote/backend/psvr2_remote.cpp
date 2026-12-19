// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// PS5XR's remote headset: the psvr2.h surface (as psvr2.c gives PS VR2) with a
// WiVRn headset instead, a Quest running our Path B client. PS5XR runs the game
// as for PS VR2; this backend
//   - announces the PS5 over mDNS and accepts one headset (gv_connection),
//     again after it leaves;
//   - answers head and controller poses from the headset's tracking, predicted
//     to when the frame will show on the headset (gv_session: WiVRn's own
//     clock sync and prediction), the time PS5XR asks for plus the measured
//     encode-to-display latency;
//   - paces frames at the stream rate (the headset's refresh divided down to at
//     most 60 fps, what the PS5's capture encoder takes);
//   - takes each composed frame (both eyes side by side, PS5XR's output buffer)
//     with the pose it was rendered for, and sends it through the platform's
//     frame_encoder and WiVRn's framing (gv_video) as one side-by-side stream.
// The output is rectilinear at the stream's size per eye (output_w/h), so the
// client's reprojection reads it as it reads any WiVRn server's.
//
// GV_WIVRN_STOCK builds (Mac only: the stand-in for a PC running the stock WiVRn
// server, for the PS5 client, Stream from PC) speak the stock protocol instead:
// each eye is its own stream (0 left, 1 right) from its own encoder, full range
// BT.709, sized as the stock server sizes it (the headset's stream size aligned
// to 64), at the headset's refresh (no 60 fps cap).
//
// Settings: the Ghost VR app's remote.ini first (remote_settings.h: pin, pair_until,
// name, eye, fps, hevc, port), then these from the environment (tests, overrides):
//   GV_REMOTE_CONF=FILE      the app's settings (PS5 default /data/ghostvr/remote/remote.ini)
//   GV_REMOTE_STATUS=FILE    status for the app (PS5 default /data/ghostvr/remote/status.json)
//   GV_REMOTE_EYE=WxH        stream size per eye (default: half the TV's mode by Avcap2's presets,
//                            1920x2160 on a 4K TV, 1280x1440 at 1440p, 960x1080 at 1080p)
//   GV_REMOTE_FPS=N          most frames a second (default 60)
//   GV_REMOTE_HEVC=1         HEVC instead of H.264
//   GV_REMOTE_PORT=N         default 9757
//   GV_REMOTE_NAME=...       shown in the headset's server list (default "Ghost VR")
//   GV_REMOTE_KEYS=FILE      paired headsets (PS5 default /data/ghostvr/remote/known_keys)
//   GV_REMOTE_PIN=123456     the PIN a new headset pairs with (no PIN: paired headsets only)
//   GV_REMOTE_PAIR_UNTIL=T   another headset may pair until unix time T (the first
//                            headset always may, with the PIN); 5 wrong PINs close
//                            pairing until the game starts again
//   GV_REMOTE_TRUST_PEM=FILE pre-trust the public half of this private key (tests)
//   GV_REMOTE_WAIT_MS=N      how long xrGetSystem waits for a headset (default: forever)
//   GV_REMOTE_FOVEATION=0    a rectilinear stream (default: WiVRn's foveation, the middle of each
//                            eye 1:1 with the game's render size; remote.ini "foveation")
//   GV_REMOTE_CAPSIM=1       Mac: the PS5's capture encoder simulated (frame_encoder_capsim.cpp)
//   GV_REMOTE_CAPTURE_HELPER=1  Mac: the console's path, the capture helper over a simulated
//                            Avcap2 (frame_encoder_helper.cpp, tests/gv_avcap_mac.cpp; with
//                            GV_SIM_PM=1 a simulated Payload Manager starts it)
//   GV_REMOTE_SHOW_DELAY_US  capture encoders: a frame counts as shown this long after
//                            it was submitted (the TV's flip; default 0)
//   GV_REMOTE_TV_HZ          the TV's refresh for the capture pairing (default 59.94, the
//                            console's ~60 Hz mode): a frame queued behind another shows a
//                            refresh after it
#include "psvr2.h"
#include "ps5xr_remote.h"
#include "xr_log.h"

#include "frame_encoder.h"
#include "gv_connection.h"
#include "gv_foveation.h"
#include "gv_keys.h"
#include "gv_mdns.h"
#include "gv_session.h"
#include "gv_video.h"
#include "remote_settings.h"

#include "crypto.h"
#include "driver/wivrn_connection.h"
#include "driver/xrt_cast.h"
#include "math/m_api.h"
#include "os/os_time.h"
#include "protocol_version.h"

#include <arpa/inet.h>
#include <poll.h>
#include <sys/stat.h>

// Keeps this module loaded for the process (gv_runtime_pin.h): wineopenxr's Unix bridge on the console,
// the unload simulation's bridge on the Mac (tests/mac_runtime/bridge_sim.c). Builds that link the
// backend into the game have none: this weak one answers -1 there.
extern "C" __attribute__((weak)) int gv_runtime_pin(char *, size_t)
{
	return -1;
}

#include <algorithm>
#include <atomic>
#include <cinttypes>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <mutex>
#include <random>
#include <sstream>
#include <thread>

using namespace gv::wivrn_remote;
namespace wv = ::wivrn;
using namespace std::chrono_literals;

namespace
{
struct config
{
	uint32_t eye_w = 1920, eye_h = 2160;
	bool eye_set = false; // remote.ini or GV_REMOTE_EYE chose it; otherwise it follows the TV
#ifdef GV_WIVRN_STOCK
	float max_fps = 120; // a PC's encoders keep up with the headset's refresh
#else
	float max_fps = 60;
#endif
	bool hevc = false;
	int port = 9757;
	std::string name = "Ghost VR";
	std::string keys = "ghostvr-known_keys";
	std::string pin;
	int64_t pair_until = 0;
	std::string conf, status; // the app's settings file and the status file for it ("" = none)
	std::string trust_pem;
	int wait_ms = -1;
	bool capsim = false;
	bool helper = false;
	bool foveation = true;
	XrDuration show_delay = 0;
	XrDuration tv_period = XrDuration(1e9 / 59.94);
};

constexpr int max_wrong_pins = 5;

#if defined(GV_WIVRN_PS5)
#define GV_REMOTE_DIR "/data/ghostvr/remote"
#endif

config config_load()
{
	config c;
#ifdef GV_REMOTE_DIR
	c.conf = GV_REMOTE_DIR "/remote.ini";
	c.keys = GV_REMOTE_DIR "/known_keys";
	c.status = GV_REMOTE_DIR "/status.json";
#endif
	if (const char * v = getenv("GV_REMOTE_CONF"))
		c.conf = v;
	if (const char * v = getenv("GV_REMOTE_STATUS"))
		c.status = v;
	// the app's file, then the environment over it
	std::map<std::string, std::string> s = c.conf.empty() ? std::map<std::string, std::string>{} : parse_ini(read_file(c.conf));
	auto set = [&](const char * key, const char * env) {
		if (const char * v = getenv(env))
			s[key] = v;
	};
	set("eye", "GV_REMOTE_EYE");
	set("fps", "GV_REMOTE_FPS");
	set("hevc", "GV_REMOTE_HEVC");
	set("foveation", "GV_REMOTE_FOVEATION");
	set("port", "GV_REMOTE_PORT");
	set("name", "GV_REMOTE_NAME");
	set("pin", "GV_REMOTE_PIN");
	set("pair_until", "GV_REMOTE_PAIR_UNTIL");
	if (s.count("eye") && std::sscanf(s["eye"].c_str(), "%ux%u", &c.eye_w, &c.eye_h) == 2)
		c.eye_set = true;
	c.eye_w = std::clamp(c.eye_w, 320u, 2560u) & ~1u; // 4:2:0
	c.eye_h = std::clamp(c.eye_h, 320u, 2560u) & ~1u;
	if (s.count("fps"))
		c.max_fps = std::clamp(float(std::atof(s["fps"].c_str())), 10.f, 120.f);
	if (s.count("hevc"))
		c.hevc = std::atoi(s["hevc"].c_str()) != 0;
	if (s.count("foveation"))
		c.foveation = std::atoi(s["foveation"].c_str()) != 0;
	if (s.count("port") && std::atoi(s["port"].c_str()) > 0)
		c.port = std::atoi(s["port"].c_str());
	if (s.count("name") && !s["name"].empty())
		c.name = s["name"];
	if (s.count("pin"))
		c.pin = s["pin"];
	if (s.count("pair_until"))
		c.pair_until = std::atoll(s["pair_until"].c_str());
	if (const char * v = getenv("GV_REMOTE_KEYS"))
		c.keys = v;
	if (const char * v = getenv("GV_REMOTE_TRUST_PEM"))
		c.trust_pem = v;
	if (const char * v = getenv("GV_REMOTE_WAIT_MS"))
		c.wait_ms = std::atoi(v);
	if (const char * v = getenv("GV_REMOTE_CAPSIM"))
		c.capsim = std::atoi(v) != 0;
	if (const char * v = getenv("GV_REMOTE_CAPTURE_HELPER"))
		c.helper = std::atoi(v) != 0;
	if (const char * v = getenv("GV_REMOTE_SHOW_DELAY_US"))
		c.show_delay = XrDuration(std::atoll(v)) * 1000;
	if (const char * v = getenv("GV_REMOTE_TV_HZ"); v && std::atof(v) > 1.0)
		c.tv_period = XrDuration(1e9 / std::atof(v));
	return c;
}

// One connected headset. Destroyed sender first, then the session, then the connection.
struct link
{
	std::stop_source stop;
	std::unique_ptr<wv::wivrn_connection> cnx;
	std::unique_ptr<session> sess;
	std::unique_ptr<video_sender> vs;
	wv::from_headset::headset_info_packet info;
	float refresh = 120, fps = 60;
	XrTime connected_at = 0;
	uint32_t speaker_rate = 0, speaker_channels = 0; // 0: no speaker
	uint32_t desc_w = 0, desc_h = 0;                 // the stream size the headset was last told
	std::mutex audio_mutex;
	std::vector<int16_t> audio_pending; // less than a packet, interleaved for the speaker

	~link()
	{
		vs.reset();
		if (sess)
			sess->stop();
		sess.reset();
		if (cnx)
			cnx->shutdown();
	}
};

struct backend
{
	config cfg = config_load();
	std::mutex m;
	std::condition_variable_any cv;
	std::shared_ptr<link> cur;
	std::unique_ptr<key_store> keys;
	std::jthread acceptor;
	std::string cookie;

	// pairing and the app's status file (remote_settings.h)
	status_file status;
	std::atomic<int> wrong_pins{0}, refused{0}, sessions{0};

	// output
	void * buffers[8]{};
	int nbuf = 0;
	uint32_t eye_w = 0, eye_h = 0;
	int mode = PSVR2_MODE_120_HALF;
	std::unique_ptr<frame_encoder> enc;
	std::unique_ptr<frame_encoder> enc_right; // GV_WIVRN_STOCK: eye 1's own encoder (stream 1)
	// enc's pointer while the accept loop tells it a headset came or went (set_active), and whether
	// one is connected, so an encoder made in between starts in the right state
	std::mutex enc_m;
	bool headset_on = false;
	std::atomic<bool> output_on{false}; // between psvr2_output_start and _stop (eye_w/eye_h are its size)
	std::jthread encoder;
	struct job
	{
		int buf = -1;
		uint64_t frame = 0;
		XrTime at = 0; // when PS5XR handed it over, right after its TV present (capture encoders)
		shard_t::view_info_t vi{};
	};
	std::optional<job> pending; // newest frame waiting for the encoder (m)
	std::array<shard_t::view_info_t, 16> vi_ring{};
	uint64_t stream_index = 0;
	// capture encoders: what was shown when, for pairing captures with frames
	struct shown_frame
	{
		XrTime shown = 0;
		uint64_t frame = 0; // PS5XR's
		shard_t::view_info_t vi{};
	};
	std::atomic<uint64_t> paired_right{0}, paired_wrong{0}; // against access_unit::truth (simulation)
	std::mutex shown_mutex;
	std::array<shown_frame, 32> shown_ring{};
	uint64_t shown_next = 0, capture_index = 0;
	XrTime last_shown = 0; // the newest frame's shown time (VideoOut's FIFO, tv_fifo)
	std::atomic<uint64_t> unpaired{0};
	// how each capture's frame was found (on_access_unit_stream): logged every 600 captures, so a report
	// shows whether pictures were paired with the wrong head pose (adam 11-15: the picture bounced)
	struct pairing_stats
	{
		uint64_t n = 0, late = 0, none = 0;
		XrTime sum = 0, max = 0;
	} pst;

	// the TV's mode (psvr2_tv_mode), which the stream size follows; 0 until PS5XR knows it
	std::atomic<uint32_t> tv_w{0}, tv_h{0};
	// The capture (encoder_options::capture_size): cur = the one open now, whose size the stream has
	// (0 = none or a helper that doesn't say); ceil = the size the console fell back to when it refused
	// a bigger one (a TV whose mode is smaller than PS5_Mesa's 3840x2160 display), kept for the game.
	std::atomic<uint32_t> cur_w{0}, cur_h{0}, ceil_w{0}, ceil_h{0};
	// the stream size per eye that suits the connected headset (headset_eye), 0 = none known
	std::atomic<uint32_t> hs_eye_w{0}, hs_eye_h{0};
	// GV_WIVRN_STOCK: the headset's stream size per eye, aligned to 64 (0 until one connects)
	std::atomic<uint32_t> hs_w{0}, hs_h{0};
	// the foveation PS5XR draws the output with (eye, axis), fixed when the output starts (m)
	std::array<std::array<std::vector<uint16_t>, 2>, 2> fovea_drawn;
	// fovea_drawn scaled to a smaller stream (a capture smaller than the picture), for that size (m)
	std::array<std::array<std::vector<uint16_t>, 2>, 2> fovea_sent;
	uint32_t fovea_sent_w = 0, fovea_sent_h = 0;

	// pacing and prediction
	XrTime tick_ns = 0;
	uint64_t ticks = 0;
	std::atomic<int64_t> latency_ns{50'000'000};
	std::array<xrt_pose, 2> eye_rel{};
	std::atomic<float> ipd{0.063f};

	// stats
	std::atomic<uint64_t> submitted{0}, encoded{0}, replaced{0}, no_headset{0}, gpu_us{0};

	std::shared_ptr<link> get()
	{
		std::lock_guard lock(m);
		return cur;
	}

	// The process exits (the game quit) with a headset still connected: stop the threads while
	// every member is still there. Members go in reverse order after this, and the accept loop,
	// ending the session, still writes the status file (status is declared after acceptor):
	// without this it locked a destroyed mutex and the process aborted.
	~backend()
	{
		if (encoder.joinable())
		{
			encoder.request_stop();
			cv.notify_all();
			encoder.join();
		}
		if (enc)
			enc->stop();
		if (acceptor.joinable())
		{
			acceptor.request_stop();
			cv.notify_all();
			acceptor.join();
		}
	}
};

// Never destroyed. A function-local static's destructor is registered when it is first built, which is after
// the title's own exit report (wine64_main.c atexit on_exit_report), so exit() destroyed the backend first;
// the report's VR shutdown then reached psvr2_output_stop and locked the destroyed mutexes
// ("libc++abi: terminating ... mutex lock failed: Invalid argument", then Wine's seh "Exception frame is not
// in stack limits": MADiSON VR 472 and DOOM VFR 408, both streaming). The process's end frees it.
backend & B()
{
	static backend & b = *new backend;
	return b;
}

// The stream's size per eye. Avcap2 captures the TV picture at one of four 16:9 presets, so the
// side-by-side picture is the TV's mode itself (no scaling on either side) up to 3840x2160: per
// eye 1920x2160 on a 4K TV (close to a Quest 3's 2064x2208 panel), 1280x1440 at 1440p, 960x1080 at
// 1080p. Before PS5XR has looked at the TV, a 4K one is assumed; remote.ini's "eye" wins over both.
[[maybe_unused]] std::pair<uint32_t, uint32_t> eye_for_tv(uint32_t w, uint32_t h)
{
	if (w >= 3840 && h >= 2160)
		return {1920, 2160};
	if (w >= 2560 && h >= 1440)
		return {1280, 1440};
	if (w >= 1920 && h >= 1080)
		return {960, 1080};
	return {640, 720};
}

// The smaller of two per-eye sizes (by height; {0, 0} = no limit).
[[maybe_unused]] std::pair<uint32_t, uint32_t> smaller(std::pair<uint32_t, uint32_t> a, std::pair<uint32_t, uint32_t> b)
{
	return b.first && b.second && b.second < a.second ? b : a;
}

// The capture preset per eye that suits a headset: the smallest whose eye is at least 0.7 of the
// headset's own render size both ways (its middle stays near 1:1 after WiVRn's foveation). A Quest 1
// (render 1728x1909, adam 11-15: "OUT 1920x2160" on a 1440x1600 panel) gets 1280x1440; a Quest 2, 3 or
// Pro keeps 1920x2160.
[[maybe_unused]] std::pair<uint32_t, uint32_t> headset_eye(uint32_t render_w, uint32_t render_h)
{
	static const std::pair<uint32_t, uint32_t> presets[] = {{640, 720}, {960, 1080}, {1280, 1440}, {1920, 2160}};
	if (!render_w || !render_h)
		return {0, 0};
	for (const auto & p: presets)
		if (p.first * 10 >= render_w * 7 && p.second * 10 >= render_h * 7)
			return p;
	return presets[3];
}

// The output PS5XR should make (psvr2_get_info): the TV's mode (or remote.ini's eye), no bigger
// than a capture the console already fell back to, nor than what suits the headset.
std::pair<uint32_t, uint32_t> planned_eye(const backend & b)
{
#ifdef GV_WIVRN_STOCK
	// the stock server: the headset's stream size, aligned to 64 (encoder_settings.cpp)
	if (!b.cfg.eye_set && b.hs_w)
		return {b.hs_w, b.hs_h};
	return {b.cfg.eye_w, b.cfg.eye_h};
#else
	std::pair<uint32_t, uint32_t> e = b.cfg.eye_set || !b.tv_w ? std::pair{b.cfg.eye_w, b.cfg.eye_h} : eye_for_tv(b.tv_w, b.tv_h);
	e = smaller(e, {b.ceil_w / 2, b.ceil_h});
	if (!b.cfg.eye_set)
		e = smaller(e, {b.hs_eye_w, b.hs_eye_h});
	return e;
#endif
}

// The stream's size per eye, what the headset is told. The stream is the capture: once one is open,
// its size; before, what PS5XR outputs (no bigger than a capture the console fell back to), or
// before any output what it will make.
std::pair<uint32_t, uint32_t> stream_eye(const backend & b)
{
#ifdef GV_WIVRN_STOCK
	return planned_eye(b);
#else
	if (const uint32_t cw = b.cur_w, ch = b.cur_h; cw && ch)
		return {cw / 2, ch};
	if (b.output_on && b.eye_w && b.eye_h)
		return smaller({b.eye_w, b.eye_h}, {b.ceil_w / 2, b.ceil_h});
	return planned_eye(b);
#endif
}

// A band list (gv_foveation.h: stream pixels per band, summing to one eye's width or height) for a
// stream `to` pixels across instead: each band edge scaled and rounded, so the bands still sum to
// the stream and the source ratios per band stay; the client then rebuilds a picture scaled the
// same way. A capture smaller than PS5XR's output (a smaller TV) needs it.
[[maybe_unused]] std::vector<uint16_t> scale_bands(const std::vector<uint16_t> & v, uint32_t to)
{
	uint64_t from = 0;
	for (auto n: v)
		from += n;
	if (!from || from == to)
		return v;
	std::vector<uint16_t> out(v.size());
	uint64_t acc = 0, prev = 0;
	for (size_t i = 0; i < v.size(); i++)
	{
		acc += v[i];
		const uint64_t edge = (acc * to * 2 + from) / (from * 2); // round half up
		out[i] = uint16_t(edge - prev);
		prev = edge;
	}
	return out;
}

constexpr bool per_eye_streams =
#ifdef GV_WIVRN_STOCK
        true;
#else
        false;
#endif

// The encoder's bitrate. A headset that asks for something else than the client's default
// (50 Mbps) gets what it asks; the default is raised with the picture, since 50 Mbps of H.264 at
// 3840x2160 and 60 fps blurs detail. Avcap2 takes up to 150 Mbps (Ghost Stream's limit).
uint32_t stream_bitrate(const backend & b, uint32_t eye_w, uint32_t eye_h, uint32_t asked)
{
	constexpr uint32_t client_default = 50'000'000, most = 150'000'000;
	if (asked && asked != client_default)
		return std::min(asked, most);
	const uint64_t px = uint64_t(eye_w) * 2 * eye_h;
	uint32_t want = px >= 3840ull * 2160 * 9 / 10 ? (b.cfg.hevc ? 80'000'000 : 100'000'000)
	                : px >= 2560ull * 1440 * 9 / 10 ? 70'000'000
	                                                : client_default;
	return want;
}

uint32_t stream_bitrate(const backend & b, const link & l)
{
	const auto [w, h] = l.desc_w ? std::pair{l.desc_w, l.desc_h} : stream_eye(b);
	return stream_bitrate(b, w, h, l.info.settings.bitrate_bps);
}

// Tells the headset the stream's layout; again whenever the size changes (the client makes new
// decoders for a new description, scenes::stream::setup).
void send_description(const backend & b, link & l)
{
	const auto [w, h] = stream_eye(b);
	const auto codec = b.cfg.hevc ? wv::video_codec::h265 : wv::video_codec::h264;
	l.cnx->send_control(wv::to_headset::video_stream_description{
	        .width = uint16_t(w),
	        .height = uint16_t(h),
	        .codec = {codec, codec, wv::video_codec::raw},
	        .frame_rate = l.fps,
	        .refresh_rate = l.refresh,
#ifndef GV_WIVRN_STOCK
	        .side_by_side = true,
	        .full_range = false, // capture encoders (and the Mac's stand-in) make limited range
#endif
	});
	l.desc_w = w;
	l.desc_h = h;
}

// The foveation for a stream of eye_w x eye_h (eye, axis): WiVRn's bands, 1:1 in the middle with
// the headset's render size, centred on the straight-ahead point (a Quest 3 has no eye
// tracking, as WiVRn does then). Off, or a stream as big as the render: one 1:1 band.
std::array<std::array<std::vector<uint16_t>, 2>, 2> fovea_for(const backend & b, const link * l, uint32_t eye_w, uint32_t eye_h)
{
	std::array<std::array<std::vector<uint16_t>, 2>, 2> out;
	// until a headset is here: a Quest 3's (render 2476x2649, its field of view)
	const uint32_t rw = l && l->info.render_eye_width ? l->info.render_eye_width : 2476,
	               rh = l && l->info.render_eye_height ? l->info.render_eye_height : 2649;
	for (int e = 0; e < 2; e++)
	{
		XrFovf f{-0.8895f, 0.7313f, 0.8556f, -0.8556f}; // atan of the Quest 3 tangents below
		if (e)
			f = {-0.7313f, 0.8895f, 0.8556f, -0.8556f};
		if (l)
			f = l->info.fov[e];
		if (!b.cfg.foveation)
		{
			out[e] = {std::vector<uint16_t>{uint16_t(eye_w)}, std::vector<uint16_t>{uint16_t(eye_h)}};
			continue;
		}
		out[e][0] = fovea_bands(fovea_center(0, f.angleLeft, f.angleRight), eye_w, rw);
		out[e][1] = fovea_bands(fovea_center(0, f.angleUp, f.angleDown), eye_h, rh);
		for (auto & a: out[e])
			if (a.size() > 7) // more than PS5XR's 7 bands (ratios past 4:1): rectilinear instead
				a = {uint16_t(&a == &out[e][0] ? eye_w : eye_h)};
	}
	return out;
}

XrTime now_ns()
{
	return os_monotonic_get_ns();
}

psvr2_pose to_psvr2(const xrt_pose & p)
{
	return {{p.position.x, p.position.y, p.position.z}, {p.orientation.x, p.orientation.y, p.orientation.z, p.orientation.w}};
}

xrt_pose from_psvr2(const psvr2_pose & p)
{
	return {{p.quat[0], p.quat[1], p.quat[2], p.quat[3]}, {p.pos[0], p.pos[1], p.pos[2]}};
}

void set_eye_defaults(backend & b)
{
	const float h = b.ipd / 2;
	b.eye_rel[0] = {{0, 0, 0, 1}, {-h, 0, 0}};
	b.eye_rel[1] = {{0, 0, 0, 1}, {h, 0, 0}};
}

// The stream's refresh and frame rate for this headset: its preferred refresh if
// it has one, else the highest; frames at refresh / n, at most max_fps.
void choose_rates(const config & cfg, link & l)
{
	const auto & i = l.info;
#ifdef GV_WIVRN_STOCK
	// the stock server (wivrn_session::default_fps): the headset's preferred refresh divided by its
	// fps_divider, else its highest refresh
	if (i.settings.preferred_refresh_rate)
	{
		l.refresh = i.settings.preferred_refresh_rate;
		l.fps = l.refresh / float(std::max<uint32_t>(1, i.settings.fps_divider));
	}
	else
		l.refresh = l.fps = i.available_refresh_rates.empty() ? 90.f : i.available_refresh_rates.back();
	l.fps = std::min(l.fps, cfg.max_fps);
	return;
#endif
	float r = i.settings.preferred_refresh_rate;
	if (!r && !i.available_refresh_rates.empty())
		r = *std::max_element(i.available_refresh_rates.begin(), i.available_refresh_rates.end());
	// a 120 Hz mode makes 60 fps an even divide
	if (std::find(i.available_refresh_rates.begin(), i.available_refresh_rates.end(), 120.f) != i.available_refresh_rates.end() &&
	    cfg.max_fps <= 60.f)
		r = 120.f;
	if (!r)
		r = 90.f;
	uint32_t div = std::max<uint32_t>(1, uint32_t(std::ceil(r / cfg.max_fps - 0.01f)));
	l.refresh = r;
	l.fps = r / float(div);
}

int64_t unix_now()
{
	return int64_t(std::time(nullptr));
}

void ensure_parent(const std::string & path)
{
	auto slash = path.rfind('/');
	if (slash != std::string::npos && slash > 0)
		::mkdir(path.substr(0, slash).c_str(), 0777);
}

pairing_rule current_pairing(backend & b)
{
	return pairing_for(valid_pin(b.cfg.pin), b.keys ? b.keys->load().size() : 0, unix_now(), b.cfg.pair_until, b.wrong_pins,
	                   max_wrong_pins);
}

void status_pairing(backend & b)
{
	b.status.str("pairing", pairing_name(current_pairing(b)));
	b.status.num("pair_until", double(b.cfg.pair_until));
	b.status.num("wrong_pins", b.wrong_pins);
}

// A headset that used "Pair another headset": the window is spent.
void close_pair_window(backend & b)
{
	b.cfg.pair_until = 0;
	if (!b.cfg.conf.empty())
		write_file_atomic(b.cfg.conf, ini_with(read_file(b.cfg.conf), "pair_until", "0"));
}

// The system's notification, on the TV (and in PS VR2 if one is on): what the player does next.
struct notify_request
{
	char reserved[45];
	char message[3075];
};
extern "C" int sceKernelSendNotificationRequest(int, void *, size_t, int);

void tell(const std::string & message)
{
	static notify_request req;
	std::memset(&req, 0, sizeof req);
	std::snprintf(req.message, sizeof req.message, "%s", message.c_str());
	(void)sceKernelSendNotificationRequest(0, &req, sizeof req, 0);
}

// The stream's size changed (the TV's mode, or a capture smaller than the picture): a connected
// headset gets a new description, and the client makes new decoders for it.
void restream_size(backend & b)
{
	const auto [ew, eh] = stream_eye(b);
	auto l = b.get();
	if (l && l->cnx && (l->desc_w != ew || l->desc_h != eh))
	{
		XRLOG("remote: telling the headset the new stream size %ux%u per eye (was %ux%u)", ew, eh, l->desc_w, l->desc_h);
		try
		{
			send_description(b, *l);
		}
		catch (std::exception & e)
		{
			XRLOG("remote: new stream size not sent: %s", e.what());
		}
	}
}

// encoder_options::capture_size: the console captured smaller than PS5XR's picture (adam's 1080p TV,
// 11-14: the 4K capture was refused). The stream follows the capture from its first frame; PS5XR's
// next output is made at that size.
void on_capture_size(uint32_t w, uint32_t h)
{
	auto & b = B();
	b.cur_w = w;
	b.cur_h = h;
	if (w < b.eye_w * 2 || h < b.eye_h)
	{
		// smaller than the picture: the console refused the bigger capture (its TV takes no more)
		b.ceil_w = w;
		b.ceil_h = h;
	}
	const auto [ew, eh] = stream_eye(b);
	XRLOG("remote: capture %ux%u -> stream %ux%u per eye", w, h, ew, eh);
	b.status.str("capture", std::to_string(w) + "x" + std::to_string(h));
	restream_size(b);
}

void status_refused(backend & b, const std::string & who, const char * reason)
{
	if (!std::strcmp(reason, "wrong-pin"))
		tell("Ghost VR Wireless: " + who + " typed a wrong PIN. The PIN is on the Stream to headset page of the Ghost VR app.");
	else if (!std::strcmp(reason, "wrong-pin-closed") || !std::strcmp(reason, "wrong-pins"))
		tell("Ghost VR Wireless: five wrong PINs, pairing is closed until the game starts again.");
	else if (!std::strcmp(reason, "version"))
		tell("Ghost VR Wireless: " + who + " runs another version. Install the Ghost VR Wireless app from this Ghost VR release.");
	else
		tell("Ghost VR Wireless: " + who + " isn't paired. Open pairing on the Stream to headset page of the Ghost VR app.");
	b.refused++;
	b.status.num("refused", b.refused);
	b.status.str("refused_name", who);
	b.status.str("refused_reason", reason);
	b.status.num("refused_at", double(unix_now()));
	status_pairing(b);
	b.status.write();
}

// The stream's numbers for the app, every 2 s while a headset is here and once when it leaves.
void status_stream(backend & b, link & l, uint64_t & frames0, uint64_t & bytes0, XrTime & t0)
{
	auto v = l.vs->stats(0);
	const XrTime t = now_ns();
	const double secs = t0 ? double(t - t0) / 1e9 : 0;
	if (secs > 0.5)
	{
		b.status.num("fps", std::round((v.frames - frames0) / secs));
		b.status.num("mbps", std::round((v.bytes - bytes0) * 8 / secs / 1e5) / 10);
	}
	frames0 = v.frames;
	bytes0 = v.bytes;
	t0 = t;
	b.status.num("frames", double(v.frames));
	b.status.num("lost", double(v.lost));
	b.status.num("latency_ms", std::round(v.to_display_ms));
	b.status.write();
}

void accept_loop(std::stop_token st)
{
	auto & b = B();
	char proto[17];
	std::snprintf(proto, sizeof proto, "%016" PRIx64, wv::protocol_version);
	in_addr addr = primary_ipv4();
	char ip[INET_ADDRSTRLEN];
	inet_ntop(AF_INET, &addr, ip, sizeof ip);
	std::unique_ptr<wv::TCPListener> listener;
	try
	{
		listener = std::make_unique<wv::TCPListener>(b.cfg.port);
	}
	catch (std::exception & e)
	{
		XRLOG("remote: can't listen on port %d: %s", b.cfg.port, e.what());
		b.status.str("state", "error");
		b.status.str("error", std::string("can't listen on port ") + std::to_string(b.cfg.port) + ": " + e.what());
		b.status.write();
		return;
	}
	mdns_publisher mdns({
	        .instance = b.cfg.name,
	        .hostname = "ghostvr-ps5",
	        .port = uint16_t(b.cfg.port),
	        .address = addr,
	        .txt = {{"protocol", proto}, {"version", "v26.9"}, {"cookie", b.cookie}},
	});
	{
		const pairing_rule rule = current_pairing(b);
		XRLOG("remote: \"%s\" on %s:%d, protocol %s, pairing %s (%zu paired), mdns %s", b.cfg.name.c_str(), ip, b.cfg.port, proto,
		      pairing_name(rule), b.keys->load().size(), mdns.running() ? "on" : "FAILED");
	}
	{
		const pairing_rule rule = current_pairing(b);
		// the address too: a Quest whose list stays empty (HotBlast 11-15) connects through its
		// Add server button with it
		tell(std::string("Ghost VR Wireless: waiting for your headset. Open Ghost VR Wireless on the Quest and pick \"") + b.cfg.name +
		     "\"" + (pairing_open(rule) && !b.cfg.pin.empty() ? ", PIN " + b.cfg.pin : std::string()) + ". Not in its list? Add server " +
		     ip + ".");
	}
	b.status.str("state", "waiting");
	b.status.str("name", b.cfg.name);
	b.status.str("address", ip);
	b.status.num("port", b.cfg.port);
	b.status.str("protocol", proto);
	b.status.flag("mdns", mdns.running());
	b.status.num("started", double(unix_now()));
	status_pairing(b);
	b.status.write();

	XrTime mdns_told = now_ns();
	while (!st.stop_requested())
	{
		pollfd lfd{.fd = listener->get_fd(), .events = POLLIN};
		if (::poll(&lfd, 1, 100) <= 0)
		{
			// No headset yet: every 30 s, what the network asked the PS5. A headset whose list stays
			// empty either never reached it (0 WiVRn questions: multicast not passed on between the
			// Quest's Wi-Fi and the PS5) or got answers it couldn't use.
			if (now_ns() - mdns_told > 30'000'000'000LL && !b.get())
			{
				mdns_told = now_ns();
				const uint64_t ours = mdns.wivrn_questions();
				XRLOG("remote: no headset yet; mdns %s at %s: %llu questions heard, %llu for WiVRn%s%s, %llu answers sent",
				      mdns.running() ? "on" : "FAILED", ip, (unsigned long long)mdns.questions_heard(), (unsigned long long)ours,
				      ours ? ", last from " : " (no headset's search reached the PS5)", ours ? mdns.last_asker().c_str() : "",
				      (unsigned long long)mdns.answers_sent());
				b.status.num("mdns_questions", double(mdns.questions_heard()));
				b.status.num("mdns_wivrn_questions", double(ours));
				b.status.write();
			}
			continue;
		}
		auto [tcp, peer] = listener->accept();
		char who[INET6_ADDRSTRLEN];
		inet_ntop(AF_INET6, &peer.sin6_addr, who, sizeof who);
		auto l = std::make_shared<link>();
		const pairing_rule rule = current_pairing(b);
		std::string headset_name;
		try
		{
			connection_options opts{.state = pairing_open(rule) ? encryption_state::pairing : encryption_state::enabled,
			                        .pin = b.cfg.pin,
			                        .keys = b.keys.get(),
			                        .peer_name = &headset_name,
			                        .tick = [&] {
				                        if (st.stop_requested())
					                        throw std::runtime_error("backend stopping");
			                        }};
			l->cnx = std::make_unique<wv::wivrn_connection>(l->stop.get_token(), opts, std::move(tcp));
			if (l->cnx->paired_now())
			{
				XRLOG("remote: headset \"%s\" paired (%s)", headset_name.c_str(), pairing_name(rule));
				if (rule == pairing_rule::window)
					close_pair_window(b);
			}
			l->info = l->cnx->info();
			choose_rates(b.cfg, *l);
			if (per_eye_streams && !std::getenv("GV_REMOTE_HEVC"))
			{
				// the stock server: the first codec in the headset's list its encoders can do
				for (auto c: l->info.supported_codecs)
					if (c == wv::video_codec::h264 || c == wv::video_codec::h265)
					{
						b.cfg.hevc = c == wv::video_codec::h265;
						break;
					}
			}
			if (per_eye_streams)
			{
				b.hs_w = (std::max<uint32_t>(l->info.stream_eye_width, 64) + 63) & ~63u;
				b.hs_h = (std::max<uint32_t>(l->info.stream_eye_height, 64) + 63) & ~63u;
				if (l->info.bit_depth)
					XRLOG("remote: headset asks for %u-bit video", unsigned(*l->info.bit_depth));
			}
#ifndef GV_WIVRN_STOCK
			{
				const auto [hw, hh] = headset_eye(l->info.render_eye_width, l->info.render_eye_height);
				b.hs_eye_w = hw;
				b.hs_eye_h = hh;
				if (hw && hh < 2160)
					XRLOG("remote: headset renders %ux%u per eye: a stream of %ux%u per eye suits it", l->info.render_eye_width,
					      l->info.render_eye_height, hw, hh);
			}
#endif
			const auto codec = b.cfg.hevc ? wv::video_codec::h265 : wv::video_codec::h264;
			const auto & sc = l->info.supported_codecs;
			if (!sc.empty() && std::find(sc.begin(), sc.end(), codec) == sc.end())
				XRLOG("remote: the headset doesn't list %s, sending it anyway", b.cfg.hevc ? "HEVC" : "H.264");
			send_description(b, *l);
			if (l->info.speaker && l->info.speaker->num_channels && l->info.speaker->sample_rate)
			{
				l->speaker_rate = l->info.speaker->sample_rate;
				l->speaker_channels = l->info.speaker->num_channels;
				l->cnx->send_control(wv::to_headset::audio_stream_description{
				        .speaker = wv::to_headset::audio_stream_description::device{
				                .num_channels = uint8_t(l->speaker_channels),
				                .sample_rate = l->speaker_rate,
				        },
				});
			}
			l->sess = std::make_unique<session>(*l->cnx, XrDuration(1e9 / l->fps));
			l->sess->request_eye_gaze(l->info.eye_gaze);
			l->sess->request_hands(l->info.hand_tracking);
			l->vs = std::make_unique<video_sender>(*l->cnx, [s = l->sess.get()] { return s->clock(); });
			if (const char * d = std::getenv("GV_REMOTE_DROP")) // tests: per mille of video shards lost
				l->vs->set_test_drop(uint32_t(std::atoi(d)));
			l->sess->on_feedback([vs = l->vs.get()](const wv::from_headset::feedback & f, const wv::clock_offset &) { vs->on_feedback(f); });
			l->connected_at = now_ns();
			XRLOG(per_eye_streams ? "remote: headset \"%s\" (%s) at %s%s: render %ux%u per eye, stream %ux%u per eye (stock, two streams), %.0f fps at %.0f Hz, %u Mbps (headset asks %u)"
			                      : "remote: headset \"%s\" (%s) at %s%s: render %ux%u per eye, stream %ux%u side by side, %.0f fps at %.0f Hz, %u Mbps (headset asks %u)",
			      l->cnx->name().c_str(), l->info.system_name.c_str(), who, l->cnx->paired_now() ? ", paired now" : "",
			      l->info.render_eye_width, l->info.render_eye_height, l->desc_w, l->desc_h, l->fps, l->refresh,
			      stream_bitrate(b, *l) / 1'000'000, l->info.settings.bitrate_bps / 1'000'000);
			if (l->speaker_rate)
				XRLOG("remote: headset speaker %u Hz, %u channels", l->speaker_rate, l->speaker_channels);
		}
		catch (incorrect_pin &)
		{
			const int n = ++b.wrong_pins;
			XRLOG("remote: headset \"%s\" at %s typed a wrong PIN (%d of %d)%s", headset_name.c_str(), who, n, max_wrong_pins,
			      n >= max_wrong_pins ? ": pairing closed until the game starts again" : "");
			status_refused(b, headset_name, n >= max_wrong_pins ? "wrong-pin-closed" : "wrong-pin");
			continue;
		}
		catch (pairing_closed &)
		{
			XRLOG("remote: headset \"%s\" at %s isn't paired and pairing is closed (%s)", headset_name.c_str(), who, pairing_name(rule));
			status_refused(b, headset_name, pairing_name(rule));
			continue;
		}
		catch (incompatible_version &)
		{
			XRLOG("remote: headset \"%s\" at %s speaks another protocol version (ours %s)", headset_name.c_str(), who, proto);
			status_refused(b, headset_name, "version");
			continue;
		}
		catch (std::exception & e)
		{
			XRLOG("remote: headset at %s: %s", who, e.what());
			b.status.str("last_error", e.what());
			b.status.write();
			continue;
		}
		{
			std::lock_guard lock(b.m);
			b.cur = l;
		}
		b.cv.notify_all();
		{
			// Frames shown for an earlier headset carry its session's clock and poses: a capture made
			// before this session's first frame (its clock still syncing, psvr2_submit) would pair
			// with them (Mac, two sessions with the capture opened per headset: 49 of 1064 wrong).
			// Without them it finds no frame and is dropped.
			std::lock_guard lock(b.shown_mutex);
			b.shown_ring = {};
		}
		{
			// the capture runs while a headset is here (frame_encoder::set_active)
			std::lock_guard lock(b.enc_m);
			b.headset_on = true;
			if (b.enc)
				b.enc->set_active(true);
		}
		b.sessions++;
		tell("Ghost VR Wireless: streaming to " + l->cnx->name() + ".");
		b.status.str("state", "streaming");
		b.status.str("headset", l->cnx->name());
		b.status.str("system", l->info.system_name);
		b.status.flag("paired_now", l->cnx->paired_now());
		b.status.num("connected", double(unix_now()));
		b.status.num("sessions", b.sessions);
		b.status.num("refresh", l->refresh);
		b.status.num("fps_target", l->fps);
		b.status.str("eye", std::to_string(l->desc_w) + "x" + std::to_string(l->desc_h));
		b.status.str("codec", b.cfg.hevc ? "HEVC" : "H.264");
		b.status.num("mbps_target", double(stream_bitrate(b, *l) / 1'000'000));
		b.status.str("error", "");
		status_pairing(b);
		b.status.write();
		uint64_t frames0 = 0, bytes0 = 0;
		XrTime t0 = now_ns();
		for (int tick = 1; !st.stop_requested() && l->sess->connected(); tick++)
		{
			std::this_thread::sleep_for(100ms);
			if (tick % 20 == 0)
				status_stream(b, *l, frames0, bytes0, t0);
		}
		std::string err = l->sess->error();
		auto v = l->vs->stats(0);
		tell("Ghost VR Wireless: the headset left. Open Ghost VR Wireless on it again to carry on.");
		b.status.str("state", "left");
		b.status.str("error", err);
		b.status.num("left_at", double(unix_now()));
		status_stream(b, *l, frames0, bytes0, t0);
		XRLOG("remote: headset left%s%s; stream: sent %llu (%llu IDR, %llu skipped, %.1f MB), decoded %llu, shown %llu, lost %llu; "
		      "encode %.1f ms, network %.1f ms, decode %.1f ms, encode->display %.1f ms; poses predicted %.0f ms ahead",
		      err.empty() ? "" : ": ", err.c_str(), (unsigned long long)v.frames, (unsigned long long)v.idr_frames,
		      (unsigned long long)v.skipped, v.bytes / 1e6, (unsigned long long)v.decoded, (unsigned long long)v.blitted,
		      (unsigned long long)v.lost, v.encode_ms, v.network_ms, v.decode_ms, v.to_display_ms, b.latency_ns / 1e6);
		if (b.paired_right || b.paired_wrong)
			XRLOG("remote: captures paired with the frame they show: %llu right, %llu wrong",
			      (unsigned long long)b.paired_right.load(), (unsigned long long)b.paired_wrong.load());
		{
			std::lock_guard lock(b.m);
			if (b.cur == l)
				b.cur.reset();
		}
		{
			std::lock_guard lock(b.enc_m);
			b.headset_on = false;
			if (b.enc)
				b.enc->set_active(false);
		}
		b.cur_w = b.cur_h = 0; // its capture closed
		l.reset(); // the app's copies keep it until they're done with it
	}
}

void start()
{
	auto & b = B();
	if (b.acceptor.joinable())
		return;
	// Before any server thread exists: the game's loader may free the runtime once its first
	// instance goes, and these threads live for the process (gv_runtime_pin.h).
	{
		char msg[400];
		if (gv_runtime_pin(msg, sizeof msg) >= 0)
			XRLOG("remote: %s", msg);
	}
	set_eye_defaults(b);
	b.keys = std::make_unique<key_store>(b.cfg.keys);
	if (!b.cfg.status.empty())
	{
		ensure_parent(b.cfg.status);
		b.status.set_path(b.cfg.status);
	}
	// The app makes the PIN when the player turns streaming on; a console that
	// never opened that page gets one here, which the app then shows.
	if (!valid_pin(b.cfg.pin))
	{
		if (!b.cfg.pin.empty())
			XRLOG("remote: the PIN in the settings isn't six digits, making a new one");
		if (!b.cfg.conf.empty())
		{
			b.cfg.pin = new_pin();
			ensure_parent(b.cfg.conf);
			if (!write_file_atomic(b.cfg.conf, ini_with(read_file(b.cfg.conf), "pin", b.cfg.pin)))
				XRLOG("remote: can't write %s", b.cfg.conf.c_str());
		}
		else
			b.cfg.pin.clear();
	}
	if (!b.cfg.trust_pem.empty())
	{
		std::ifstream f(b.cfg.trust_pem);
		std::stringstream pem;
		pem << f.rdbuf();
		if (!pem.str().empty())
		{
			auto pub = clean_key(crypto::key::from_private_key(pem.str()).public_key());
			if (!b.keys->contains(pub))
				b.keys->add({.public_key = pub, .name = "pre-trusted (test)"});
		}
	}
	std::random_device rd;
	char cookie[17];
	std::snprintf(cookie, sizeof cookie, "%08x%08x", rd(), rd());
	b.cookie = cookie;
	b.acceptor = std::jthread(accept_loop);
}

void encode_loop(std::stop_token st)
{
	auto & b = B();
	uint64_t since_latency = 0;
	while (true)
	{
		backend::job j;
		{
			std::unique_lock lock(b.m);
			if (!b.cv.wait(lock, st, [&] { return b.pending.has_value(); }))
				return;
			j = *b.pending;
			b.pending.reset();
		}
		auto l = b.get();
		if (!l || !b.enc)
			continue;
		frame_encoder::picture p{
		        .rgba = (const uint8_t *)b.buffers[j.buf],
		        .pitch = size_t(b.eye_w) * 2 * 4,
		        .width = b.eye_w * 2,
		        .height = b.eye_h,
		        .presented = j.at,
		};
		if (!b.enc->exact_keys())
		{
			// capture encoder: record what is shown from when; captures are paired later
			XrTime shown = b.enc->submit(p, 0, false) + b.cfg.show_delay;
			// VideoOut flips FIFO, one refresh each: a frame presented while one is still
			// waiting for its refresh shows a refresh after it
			if (b.enc->tv_fifo() && b.last_shown && shown < b.last_shown + b.cfg.tv_period)
				shown = b.last_shown + b.cfg.tv_period;
			b.last_shown = shown;
			{
				std::lock_guard lock(b.shown_mutex);
				b.shown_ring[b.shown_next++ % b.shown_ring.size()] = {shown, j.frame, j.vi};
			}
			continue;
		}
		const uint64_t index = ++b.stream_index;
		bool force = false;
		if (b.enc->exact_keys())
		{
			auto plan = l->vs->frame_plan(0, index);
			if (plan == video_sender::plan::skip)
				continue;
			force = plan == video_sender::plan::idr;
		}
		else
			force = l->vs->want_key(0, index);
		b.vi_ring[index % b.vi_ring.size()] = j.vi;
		if (per_eye_streams && b.enc_right)
		{
			// the stock server: each eye its own picture and stream, both encoded at once
			frame_encoder::picture right = p;
			p.width = right.width = b.eye_w;
			right.rgba = p.rgba + size_t(b.eye_w) * 4;
			bool force_right = false, skip_right = false;
			auto plan = l->vs->frame_plan(1, index);
			skip_right = plan == video_sender::plan::skip;
			force_right = plan == video_sender::plan::idr;
			std::thread t;
			if (!skip_right)
				t = std::thread([&] { b.enc_right->submit(right, index, force_right); });
			b.enc->submit(p, index, force);
			if (t.joinable())
				t.join();
		}
		else
			b.enc->submit(p, index, force);
		// the measured encode-to-display time steers how far ahead poses are predicted
		if (++since_latency >= 60)
		{
			since_latency = 0;
			auto s = l->vs->stats(0);
			if (s.decoded > 30 && s.to_display_ms > 0)
				b.latency_ns = std::clamp<int64_t>(int64_t(s.to_display_ms * 1e6), 10'000'000, 150'000'000);
		}
	}
}

void on_access_unit_stream(uint8_t stream, frame_encoder::access_unit && au);

void on_access_unit(frame_encoder::access_unit && au)
{
	on_access_unit_stream(0, std::move(au));
}

void on_access_unit_stream(uint8_t stream, frame_encoder::access_unit && au)
{
	auto & b = B();
	auto l = b.get();
	if (!l)
		return;
	uint64_t index = au.index;
	shard_t::view_info_t vi;
	if (index)
		vi = b.vi_ring[index % b.vi_ring.size()];
	else
	{
		// a capture: the newest frame shown at or before it
		XrTime best = 0;
		uint64_t frame = 0;
		{
			std::lock_guard lock(b.shown_mutex);
			for (const auto & f: b.shown_ring)
				if (f.shown && f.shown <= au.captured && f.shown > best)
				{
					best = f.shown;
					frame = f.frame;
					vi = f.vi;
				}
		}
		if (au.truth && best)
			(au.truth == (frame & 0xffff) ? b.paired_right : b.paired_wrong)++;
		if (std::getenv("GV_DEBUG_PAIRING") && au.truth && best && au.truth != (frame & 0xffff) && b.paired_wrong < 15) // DEBUG-PAIRING
		{
			std::lock_guard lock(b.shown_mutex);
			XrTime truth_shown = 0, newest = 0;
			uint64_t newest_frame = 0;
			for (const auto & f: b.shown_ring)
			{
				if ((f.frame & 0xffff) == au.truth)
					truth_shown = f.shown;
				if (f.shown > newest)
					newest = f.shown, newest_frame = f.frame;
			}
			XRLOG("pairing: ring newest frame %llu shown %+.2f ms after the capture, now %+.2f ms", (unsigned long long)newest_frame,
			      (newest - au.captured) / 1e6, (os_monotonic_get_ns() - au.captured) / 1e6);
			XRLOG("pairing: truth %llu picked %llu, captured-picked %+.2f ms, captured-truth %+.2f ms, arrived %.2f ms after capture",
			      (unsigned long long)au.truth, (unsigned long long)frame, (au.captured - best) / 1e6,
			      truth_shown ? (au.captured - truth_shown) / 1e6 : 0.0, (os_monotonic_get_ns() - au.captured) / 1e6);
		}
		{
			// capture time minus when its frame was shown: about a refresh or less when the pairing is right
			auto & ps = b.pst;
			if (!best)
				ps.none++;
			else
			{
				const XrTime age = au.captured - best;
				ps.n++;
				ps.sum += age;
				ps.max = std::max(ps.max, age);
				ps.late += age > 2 * b.cfg.tv_period;
			}
			if (ps.n + ps.none >= 600)
			{
				XRLOG("remote: pairing: %llu captures, each frame shown %.1f ms before its capture on average (most %.1f), %llu more than "
				      "two refreshes before, %llu with no frame",
				      (unsigned long long)(ps.n + ps.none), ps.n ? ps.sum / 1e6 / double(ps.n) : 0.0, ps.max / 1e6,
				      (unsigned long long)ps.late, (unsigned long long)ps.none);
				ps = {};
			}
		}
		if (!best)
		{
			b.unpaired++;
			return;
		}
		index = ++b.capture_index;
		if (l->vs->want_key(0, index))
			b.enc->request_key();
		if (!l->vs->admit(0, index, au.idr))
			return;
	}
	b.encoded++;
	l->vs->push(encoded_frame{
	        .stream = stream,
	        .index = index,
	        .idr = au.idr,
	        .data = std::move(au.data),
	        .encode_begin = au.begin,
	        .encode_end = au.end,
	        .view_info = vi,
	});
}

XrFovf fov_of(const float t[4])
{
	return {-std::atan(t[0]), std::atan(t[1]), std::atan(t[2]), -std::atan(t[3])};
}
} // namespace

extern "C" {

uint64_t psvr2_now_us(void)
{
	return uint64_t(now_ns() / 1000);
}

int psvr2_init(void)
{
	auto & b = B();
	start();
	std::unique_lock lock(b.m);
	if (b.cur)
		return 0;
	XRLOG("remote: waiting for a headset (open WiVRn on it)");
	auto ready = [&] { return b.cur != nullptr; };
	if (b.cfg.wait_ms < 0)
		b.cv.wait(lock, ready);
	else
		b.cv.wait_for(lock, std::chrono::milliseconds(b.cfg.wait_ms), ready);
	return b.cur ? 0 : -1;
}

int psvr2_init_output(void) { return psvr2_init(); }
void psvr2_set_defer_output(int) {}
int psvr2_selftest(const char *, int) { return 0; }
void psvr2_set_clean_init_thread(int) {}

int psvr2_ready(void)
{
	return B().get() ? 1 : 0;
}

void psvr2_get_info(psvr2_info * info)
{
	auto & b = B();
	std::memset(info, 0, sizeof *info);
	auto l = b.get();
	if (l)
	{
		const XrFovf & f = l->info.fov[0];
		info->fov[0] = std::tan(-f.angleLeft);
		info->fov[1] = std::tan(f.angleRight);
		info->fov[2] = std::tan(f.angleUp);
		info->fov[3] = std::tan(-f.angleDown);
		std::snprintf(info->system_name, sizeof info->system_name, "%s", l->info.system_name.c_str());
		const std::string & n = l->info.system_name;
		if (n.find("Meta") != std::string::npos || n.find("Oculus") != std::string::npos || n.find("Quest") != std::string::npos)
			info->vendor_id = 0x2833;
		info->render_w = l->info.render_eye_width;
		info->render_h = l->info.render_eye_height;
	}
	else
	{
		// until a headset is here: a Quest 3's
		const float q3[4] = {1.2346f, 0.8972f, 1.1508f, 1.1508f};
		std::memcpy(info->fov, q3, sizeof q3);
	}
	const auto [ew, eh] = planned_eye(b);
	info->panel_w = info->output_w = ew;
	info->panel_h = info->output_h = eh;
	const auto fv = fovea_for(b, l.get(), ew, eh);
	for (int e = 0; e < 2; e++)
		for (int a = 0; a < 2; a++)
		{
			info->fovea_n[e][a] = uint8_t(fv[e][a].size());
			std::copy(fv[e][a].begin(), fv[e][a].end(), info->fovea[e][a]);
		}
	info->ipd = b.ipd;
#if defined(GV_WIVRN_PS5)
	info->tv_output = 1; // Avcap2 captures the TV
#else
	info->tv_output = b.cfg.capsim || b.cfg.helper; // the simulation's TV; the swapchain path runs on a headless surface
#endif
	info->worn = l ? 1 : 0;
	info->status = l ? 0 : 1;
}

int psvr2_output_start(uint32_t eye_w, uint32_t eye_h, void * const * buffers, int count, int mode)
{
	auto & b = B();
	psvr2_output_stop();
	auto l = b.get();
	encoder_options o{
	        .width = per_eye_streams ? eye_w : eye_w * 2,
	        .height = eye_h,
	        .fps = l ? l->fps : b.cfg.max_fps,
	        .bitrate_bps = l ? stream_bitrate(b, *l) : stream_bitrate(b, eye_w, eye_h, 0),
	        .hevc = b.cfg.hevc,
	        .capture = b.cfg.capsim,
	        .helper = b.cfg.helper,
	        .full_range = per_eye_streams,
	        .tell = tell,
	        .capture_size = on_capture_size,
	};
	if (per_eye_streams)
		o.bitrate_bps /= 2; // the stock server splits the bitrate over its encoders
	const auto fv = fovea_for(b, l.get(), eye_w, eye_h); // the same psvr2_get_info gave PS5XR
	o.fovea_x = fv[0][0];
	o.fovea_y = fv[0][1];
	std::string err;
	auto enc = make_frame_encoder(o, err);
	if (!enc)
	{
		XRLOG("remote: encoder %ux%u: %s", o.width, o.height, err.c_str());
		return -1;
	}
	enc->set_output(on_access_unit);
	std::unique_ptr<frame_encoder> enc_right;
	if (per_eye_streams)
	{
		if (!enc->exact_keys())
		{
			XRLOG("remote: per-eye streams need an exact encoder (no capture encoder)");
			return -1;
		}
		enc_right = make_frame_encoder(o, err);
		if (!enc_right)
		{
			XRLOG("remote: right eye's encoder %ux%u: %s", o.width, o.height, err.c_str());
			return -1;
		}
		enc_right->set_output([](frame_encoder::access_unit && au) { on_access_unit_stream(1, std::move(au)); });
	}
	b.nbuf = std::min(count, 8);
	for (int i = 0; i < b.nbuf; i++)
		b.buffers[i] = buffers[i];
	b.eye_w = eye_w;
	b.eye_h = eye_h;
	b.mode = mode;
	{
		std::lock_guard lock(b.m);
		b.fovea_drawn = fv;
		b.fovea_sent_w = b.fovea_sent_h = 0; // scaled again from these
	}
	{
		// a capture runs only while a headset is connected (frame_encoder::set_active)
		std::lock_guard lock(b.enc_m);
		b.enc = std::move(enc);
		b.enc->set_active(b.headset_on);
	}
	b.output_on = true;
	b.enc_right = std::move(enc_right);
	b.encoder = std::jthread(encode_loop);
	XRLOG("remote: output %ux%u per eye, %s %ux%u at %.0f fps, %u Mbps, %s", eye_w, eye_h, o.hevc ? "HEVC" : "H.264", o.width, o.height,
	      o.fps, o.bitrate_bps / 1'000'000, b.enc->exact_keys() ? "encoded per frame" : "captured (frames paired by time)");
	return 0;
}

// The console's direct memory, as psvr2.c reads it: a streamed game renders on this console's GPU too, so PS5XR's
// memory-aware size learner (c950d5b, xr_instance.c) reads the same number with a remote headset.
extern "C" size_t sceKernelGetDirectMemorySize(void);
extern "C" int sceKernelAvailableDirectMemorySize(int64_t start, int64_t end, size_t align, int64_t *start_out,
						  size_t *size_out);
uint64_t psvr2_direct_largest_free(void)
{
	int64_t start = 0;
	size_t size = 0;
	if (sceKernelAvailableDirectMemorySize(0, (int64_t)sceKernelGetDirectMemorySize(), 0x10000, &start, &size) != 0)
		return UINT64_MAX;
	return size;
}

// The title's libc heap (psvr2.c psvr2_libc_heap: Google Earth VR 416): the same process with a streamed headset, so
// PS5XR's own reader, when the build has it (the prx links psvr2.c as hmd_*; the Mac's remote builds don't).
extern "C" int hmd_psvr2_libc_heap(uint64_t * in_use, uint64_t * most, uint64_t * system) __attribute__((weak));
int psvr2_libc_heap(uint64_t * in_use, uint64_t * most, uint64_t * system)
{
	return hmd_psvr2_libc_heap ? hmd_psvr2_libc_heap(in_use, most, system) : -1;
}

void psvr2_tv_mode(uint32_t w, uint32_t h)
{
	auto & b = B();
	b.tv_w = w;
	b.tv_h = h;
	const auto [ew, eh] = stream_eye(b);
	XRLOG("remote: TV %ux%u -> stream %ux%u per eye%s%s", w, h, ew, eh, b.cfg.eye_set ? " (remote.ini's eye)" : "",
	      b.cur_w ? " (the capture's size)" : b.ceil_h && b.ceil_h == eh ? " (the console's capture limit)"
	      : b.hs_eye_h && b.hs_eye_h == eh && eh < eye_for_tv(w, h).second ? " (what suits the headset)" : "");
	restream_size(b);
}

int psvr2_set_warp(const warp_axis[2][2], uint32_t, uint32_t)
{
	return -1; // the stream stays rectilinear: the client reprojects it
}

// The same process's direct memory as with PS VR2 (psvr2.c walks it; the prx links that as hmd_*): MADiSON 472's
// streamed session logged "0 MB allocated of 0 MB" and then ran the memory out with nothing in the log to show it.
extern "C" void hmd_psvr2_direct_memory(uint64_t * pool, uint64_t * allocated, uint64_t * largest_free) __attribute__((weak));
void psvr2_direct_memory(uint64_t * pool, uint64_t * allocated, uint64_t * largest_free)
{
	*pool = *allocated = *largest_free = 0;
	if (hmd_psvr2_direct_memory) {
		hmd_psvr2_direct_memory(pool, allocated, largest_free);
		return;
	}
	*pool = sceKernelGetDirectMemorySize();
	const uint64_t free_now = psvr2_direct_largest_free();
	if (free_now != UINT64_MAX)
		*largest_free = free_now;
}

void psvr2_output_stop(void)
{
	auto & b = B();
	if (b.encoder.joinable())
	{
		b.encoder.request_stop();
		b.cv.notify_all();
		b.encoder.join();
	}
	if (b.enc)
		b.enc->stop(); // a capture thread calls back into the backend until then
	{
		std::lock_guard lock(b.enc_m);
		b.enc.reset();
	}
	b.cur_w = b.cur_h = 0;
	b.output_on = false;
	b.enc_right.reset();
	std::lock_guard lock(b.m);
	b.pending.reset();
}

int psvr2_output_mode(void) { return B().mode; }
int psvr2_output_set_mode(int m)
{
	B().mode = m;
	return 0;
}

float psvr2_refresh_hz(void)
{
	auto l = B().get();
	return l ? l->refresh : 120.f;
}

float psvr2_frame_hz(void)
{
	auto & b = B();
	auto l = b.get();
	return l ? l->fps : b.cfg.max_fps;
}

const void * psvr2_mirror_buffer(size_t * size)
{
	*size = 0;
	return nullptr;
}

// Frames on the stream's grid: wait for the next tick (skipping missed ones);
// the frame is shown (submitted for encoding) a period later.
int psvr2_begin_frame(uint64_t, uint64_t * display_us)
{
	auto & b = B();
	const XrDuration period = XrDuration(1e9 / psvr2_frame_hz());
	const XrTime now = now_ns();
	if (!b.tick_ns || now - b.tick_ns > 1'000'000'000)
		b.tick_ns = now;
	else
	{
		XrTime next = b.tick_ns + period;
		if (next < now)
			next += (now - next + period - 1) / period * period;
		std::this_thread::sleep_for(std::chrono::nanoseconds(next - now));
		b.tick_ns = next;
	}
	b.ticks++;
	*display_us = uint64_t((b.tick_ns + period) / 1000);
	return 0;
}

int psvr2_vblank(uint64_t * count, uint64_t * time_us)
{
	auto & b = B();
	if (!b.tick_ns)
		return -1;
	*count = b.ticks;
	*time_us = uint64_t(b.tick_ns / 1000);
	return 0;
}

int psvr2_submit(int buf, uint64_t frame, uint64_t display_us, const psvr2_pose * pose, const float tan_left[4], const float tan_right[4])
{
	const XrTime at = now_ns(); // right after PS5XR's TV present, before any lock here
	auto & b = B();
	b.submitted++;
	auto l = b.get();
	if (!l || !b.enc || buf < 0 || buf >= b.nbuf)
	{
		b.no_headset++;
		return 0;
	}
	auto o = l->sess->clock();
	if (!o)
		return 0;
	backend::job j{.buf = buf, .frame = frame, .at = at};
	j.vi.display_time = o.to_headset(XrTime(display_us) * 1000 + b.latency_ns);
	j.vi.alpha = false;
	const xrt_pose dev = from_psvr2(*pose);
	const float * tan[2] = {tan_left, tan_right};
	// what PS5XR drew; scaled when the stream is smaller than its output (a capture at a smaller TV's mode)
	const uint32_t sw = l->desc_w, sh = l->desc_h;
	const bool scaled = sw && sh && (sw != b.eye_w || sh != b.eye_h);
	std::unique_lock fl(b.m, std::defer_lock);
	if (scaled)
	{
		fl.lock();
		if (b.fovea_sent_w != sw || b.fovea_sent_h != sh)
		{
			for (int e = 0; e < 2; e++)
				b.fovea_sent[e] = {scale_bands(b.fovea_drawn[e][0], sw), scale_bands(b.fovea_drawn[e][1], sh)};
			b.fovea_sent_w = sw;
			b.fovea_sent_h = sh;
		}
	}
	const auto & fv = scaled ? b.fovea_sent : b.fovea_drawn;
	for (int e = 0; e < 2; e++)
	{
		xrt_pose eye;
		math_pose_transform(&dev, &b.eye_rel[e], &eye);
		j.vi.pose[e] = xrt_cast(eye);
		j.vi.fov[e] = fov_of(tan[e]);
		j.vi.foveation[e] = {.x = fv[e][0], .y = fv[e][1]};
	}
	if (fl.owns_lock())
		fl.unlock();
	{
		std::lock_guard lock(b.m);
		if (b.pending)
			b.replaced++;
		b.pending = j;
	}
	b.cv.notify_all();
	return 0;
}

int psvr2_head(uint64_t time_us, psvr2_pose * device, psvr2_pose eyes[2], float lin_vel[3], float ang_vel[3])
{
	auto & b = B();
	auto l = b.get();
	xrt_space_relation rel = XRT_SPACE_RELATION_ZERO;
	bool tracked = false;
	if (l && l->sess->clock())
	{
		const XrTime at = (time_us ? XrTime(time_us) * 1000 : now_ns()) + b.latency_ns;
		auto [produced, v] = l->sess->views(at);
		rel = v.relation;
		tracked = rel.relation_flags & XRT_SPACE_RELATION_ORIENTATION_VALID_BIT;
		if (tracked)
		{
			b.eye_rel = v.poses;
			const xrt_vec3 & a = v.poses[0].position;
			const xrt_vec3 & c = v.poses[1].position;
			const float d = std::sqrt((a.x - c.x) * (a.x - c.x) + (a.y - c.y) * (a.y - c.y) + (a.z - c.z) * (a.z - c.z));
			if (d > 0.04f && d < 0.09f)
				b.ipd = d;
		}
	}
	if (!tracked)
		rel.pose = {{0, 0, 0, 1}, {0, 1.6f, 0}};
	if (device)
		*device = to_psvr2(rel.pose);
	if (eyes)
		for (int e = 0; e < 2; e++)
		{
			xrt_pose eye;
			math_pose_transform(&rel.pose, &b.eye_rel[e], &eye);
			eyes[e] = to_psvr2(eye);
		}
	if (lin_vel)
		std::memcpy(lin_vel, &rel.linear_velocity, 12);
	if (ang_vel)
		std::memcpy(ang_vel, &rel.angular_velocity, 12);
	return tracked ? 1 : 0;
}

void psvr2_poll(void) {}

void psvr2_get_controller(int side, uint64_t time_us, psvr2_controller * out)
{
	using d = wv::device_id;
	auto & b = B();
	std::memset(out, 0, sizeof *out);
	auto l = b.get();
	if (!l || !l->sess->clock())
		return;
	const XrTime at = (time_us ? XrTime(time_us) * 1000 : now_ns()) + b.latency_ns;
	auto [pg, grip] = l->sess->pose(side ? d::RIGHT_GRIP : d::LEFT_GRIP, at);
	auto [pa, aim] = l->sess->pose(side ? d::RIGHT_AIM : d::LEFT_AIM, at);
	out->connected = 1;
	out->source = 4;
	out->tracked = (grip.relation_flags & XRT_SPACE_RELATION_ORIENTATION_VALID_BIT) ? 1 : 0;
	out->pose = to_psvr2(grip.pose);
	out->aim = to_psvr2((aim.relation_flags & XRT_SPACE_RELATION_ORIENTATION_VALID_BIT) ? aim.pose : grip.pose);
	std::memcpy(out->lin_vel, &grip.linear_velocity, 12);
	std::memcpy(out->ang_vel, &grip.angular_velocity, 12);

	auto in = l->sess->inputs();
	auto val = [&](d id) {
		auto it = in.find(id);
		return it == in.end() ? 0.f : it->second.value;
	};
	auto held = [&](d id) { return val(id) > 0.5f; };
	struct map
	{
		d id;
		uint32_t bit;
	};
	static const map left_clicks[] = {{d::X_CLICK, PSVR2_BTN_X}, {d::Y_CLICK, PSVR2_BTN_Y}, {d::MENU_CLICK, PSVR2_BTN_MENU},
	                                  {d::LEFT_THUMBSTICK_CLICK, PSVR2_BTN_STICK}, {d::LEFT_TRIGGER_CLICK, PSVR2_BTN_TRIGGER},
	                                  {d::LEFT_SQUEEZE_CLICK, PSVR2_BTN_GRIP}};
	static const map left_touches[] = {{d::X_TOUCH, PSVR2_BTN_X}, {d::Y_TOUCH, PSVR2_BTN_Y},
	                                   {d::LEFT_THUMBSTICK_TOUCH, PSVR2_BTN_STICK}, {d::LEFT_TRIGGER_TOUCH, PSVR2_BTN_TRIGGER}};
	static const map right_clicks[] = {{d::A_CLICK, PSVR2_BTN_A}, {d::B_CLICK, PSVR2_BTN_B},
	                                   {d::RIGHT_THUMBSTICK_CLICK, PSVR2_BTN_STICK}, {d::RIGHT_TRIGGER_CLICK, PSVR2_BTN_TRIGGER},
	                                   {d::RIGHT_SQUEEZE_CLICK, PSVR2_BTN_GRIP}};
	static const map right_touches[] = {{d::A_TOUCH, PSVR2_BTN_A}, {d::B_TOUCH, PSVR2_BTN_B},
	                                    {d::RIGHT_THUMBSTICK_TOUCH, PSVR2_BTN_STICK}, {d::RIGHT_TRIGGER_TOUCH, PSVR2_BTN_TRIGGER}};
	for (const auto & m: side ? std::span<const map>(right_clicks) : std::span<const map>(left_clicks))
		if (held(m.id))
			out->buttons |= m.bit;
	for (const auto & m: side ? std::span<const map>(right_touches) : std::span<const map>(left_touches))
		if (held(m.id))
			out->touches |= m.bit;
	out->trigger = val(side ? d::RIGHT_TRIGGER_VALUE : d::LEFT_TRIGGER_VALUE);
	out->grip = val(side ? d::RIGHT_SQUEEZE_VALUE : d::LEFT_SQUEEZE_VALUE);
	out->stick[0] = val(side ? d::RIGHT_THUMBSTICK_X : d::LEFT_THUMBSTICK_X);
	out->stick[1] = val(side ? d::RIGHT_THUMBSTICK_Y : d::LEFT_THUMBSTICK_Y);
	// Touch controllers report the value; a press is past the middle, as PS5XR's Sense mapping has it
	if (out->trigger > 0.5f)
		out->buttons |= PSVR2_BTN_TRIGGER;
	if (out->grip > 0.5f)
		out->buttons |= PSVR2_BTN_GRIP;
	// each hand's pose every 5 s, as PS VR2's Sense lines (psvr2.c): Google Earth VR 478's hands were mirrored on a
	// streamed Quest 3 and nothing in the log said where either hand was
	static uint64_t next_log[2];
	const uint64_t now = uint64_t(now_ns() / 1000);
	if (now >= next_log[side & 1]) {
		next_log[side & 1] = now + 5000000;
		XRLOG("remote: hand %d tracked %d grip pos %.3f %.3f %.3f q %.3f %.3f %.3f %.3f aim q %.3f %.3f %.3f %.3f btn %x",
		      side, out->tracked, double(out->pose.pos[0]), double(out->pose.pos[1]), double(out->pose.pos[2]),
		      double(out->pose.quat[0]), double(out->pose.quat[1]), double(out->pose.quat[2]), double(out->pose.quat[3]),
		      double(out->aim.quat[0]), double(out->aim.quat[1]), double(out->aim.quat[2]), double(out->aim.quat[3]),
		      out->buttons);
	}
}

void psvr2_repeat_frame(uint64_t) {} // the headset reprojects the last frame itself

void psvr2_haptic(int side, float amplitude, float seconds)
{
	auto l = B().get();
	if (!l)
		return;
	try
	{
		l->cnx->send_stream(wv::to_headset::haptics{
		        .id = side ? wv::device_id::RIGHT_CONTROLLER_HAPTIC : wv::device_id::LEFT_CONTROLLER_HAPTIC,
		        .duration = std::chrono::nanoseconds(int64_t(seconds * 1e9)),
		        .frequency = 0, // the runtime's default
		        .amplitude = amplitude,
		});
	}
	catch (std::exception & e)
	{
		XRLOG("remote: haptics: %s", e.what());
	}
}

void psvr2_headset_haptic(float) {}

int ps5xr_remote_audio(const int16_t * pcm, uint32_t frames, uint32_t channels, uint32_t rate)
{
	auto l = B().get();
	if (!l || !l->speaker_rate || !channels || !frames)
		return 0;
	if (rate != l->speaker_rate)
	{
		static std::atomic<bool> told{false};
		if (!told.exchange(true))
			XRLOG("remote: title sound at %u Hz, the headset plays %u Hz: not sent", rate, l->speaker_rate);
		return 0;
	}
	auto o = l->sess->clock();
	if (!o)
		return 0;
	const uint32_t out_ch = l->speaker_channels;
	std::lock_guard lock(l->audio_mutex);
	auto & q = l->audio_pending;
	for (uint32_t i = 0; i < frames; i++)
	{
		const int16_t * f = pcm + size_t(i) * channels;
		// front left / right, plus the centre at -3 dB (5.1 and 7.1: L R C LFE ...)
		int left = f[0], right = channels > 1 ? f[1] : f[0];
		if (channels >= 6)
		{
			left += f[2] * 181 / 256;
			right += f[2] * 181 / 256;
		}
		left = std::clamp(left, -32768, 32767);
		right = std::clamp(right, -32768, 32767);
		for (uint32_t c = 0; c < out_ch; c++)
			q.push_back(int16_t(out_ch == 1 ? (left + right) / 2 : c == 0 ? left : c == 1 ? right : 0));
	}
	// 5 ms packets, as WiVRn's server sends them
	const size_t packet = size_t(l->speaker_rate / 200) * out_ch;
	size_t at = 0;
	try
	{
		for (; q.size() - at >= packet; at += packet)
		{
			std::vector<uint8_t> bytes(packet * 2);
			std::memcpy(bytes.data(), q.data() + at, bytes.size());
			l->cnx->send_control(wv::audio_data{
			        .timestamp = o.to_headset(now_ns()),
			        .payload = std::span(bytes),
			});
		}
	}
	catch (std::exception & e)
	{
		XRLOG("remote: audio: %s", e.what());
	}
	q.erase(q.begin(), q.begin() + at);
	return int(frames);
}
void psvr2_set_trigger(int, uint32_t, const uint8_t[4]) {}
void psvr2_set_weapon_triggers(int) {}
void psvr2_set_pad_triggers(const uint32_t[2], const uint8_t[8]) {}
void psvr2_inject(int, int, const psvr2_pose *, int, const psvr2_controller *, uint64_t) {}

int psvr2_worn(void) { return psvr2_ready(); }
int psvr2_gaze(psvr2_pose *) { return 0; } /* the remote backend is the PC side: no eye tracker here */
int psvr2_gaze_tan(float t[2], uint64_t) { t[0] = t[1] = 0; return 0; }
int psvr2_pad(uint32_t * buttons, float left[2]) { *buttons = 0, left[0] = left[1] = 0; return 0; } /* the host's pad comes by ps5xr_host_pad */
int psvr2_hands_supported(void) { return 0; } /* the remote backend has no cameras */
void psvr2_hands_enable(int) {}
int psvr2_hand_joints(int, uint64_t, psvr2_hand *) { return 0; }
int psvr2_take_recenter(void) { return 0; }
void psvr2_take_pace(float out[4]) { std::memset(out, 0, 16); }
void psvr2_set_mirror(int) {}
void psvr2_set_dualsense(int) {}
int psvr2_user(void) { return 0; }

static std::atomic<int> exit_requested{0};
int psvr2_exit_requested(void) { return exit_requested.load(); }
void psvr2_request_exit(void) { exit_requested = 1; }

void psvr2_get_stats(psvr2_stats * out)
{
	auto & b = B();
	std::memset(out, 0, sizeof *out);
	out->frames = b.encoded;
	out->repeated = b.replaced;
	out->late = b.unpaired;
	out->errors = b.no_headset;
	out->last_gpu_ms = float(b.gpu_us) / 1000.f;
}

void psvr2_note_gpu(uint64_t us) { B().gpu_us = us; }

// The game ended its OpenXR instance (PS5XR hosted: xrDestroyInstance, or EXITING). For PS VR2
// that takes the headset down; here only the output stops. The headset stays connected and the
// server keeps listening for the process's life: many PC games end one instance and start the
// next at once (Google Earth VR's probe: one session for one frame, 11-14), and dropping the
// headset there left the real instance waiting for a headset that had just been sent away.
// The process's exit closes the connection.
void psvr2_shutdown(void)
{
	psvr2_output_stop();
}
} // extern "C"
