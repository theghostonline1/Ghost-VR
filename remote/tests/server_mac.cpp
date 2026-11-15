// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// The PS5 WiVRn server's connection side on the Mac, for the real client
// (the Quest 3 stand-in, remote/tests/run_client_mac.sh): announces itself
// over mDNS, accepts one headset, runs the handshake (gv_connection), logs the
// headset's info packet and every packet that follows.
//
//   server_mac [--secs N] [--port P] [--keys FILE] [--trust-pem FILE]
//              [--pin 123456] [--no-encryption] [--no-pairing] [--instance NAME]
//
// --trust-pem adds the public half of a headset's private_key.pem to the key
// store first, so that headset connects as already paired (no PIN typed).
// Exit status 0 = a headset connected and its headset_info was read.
//
// --session [--ahead MS]: after the handshake, run the session loop
// (gv_session: timesync, tracking control, pose prediction) as the PS5 will,
// with a video stream description so the client starts tracking. Every 20 ms
// the head pose is predicted MS ahead (default 40); at the end each prediction
// is scored against the client's own samples for that time (the stand-in's
// head pose is an exact function of time, so its samples are ground truth).
// Predictions asked while the headset had sent nothing for 50 ms (the Mac
// stand-in stalls under memory pressure) are counted apart, at most 5%.
// Pass (exit 0): offset stable; steady-state yaw error rms <= 0.1 deg, max
// <= 1 deg and at least 10x better than no prediction; position rms <= 1 mm,
// max <= 10 mm. These check the integration (a wrong clock offset or unit
// shows as degrees of rms error): WiVRn's predictor itself runs unchanged,
// and at its 80 ms extrapolation limit single samples on a busy Mac reach
// about 1 degree in the fast script.
#include "driver/wivrn_connection.h"
#include "driver/xrt_cast.h"
#include "enc_vt.h"
#include "gv_bitstream.h"
#include "gv_mdns.h"
#include "gv_session.h"
#include "gv_video.h"
#include "math/m_api.h"
#include "os/os_time.h"
#include "protocol_version.h"

#include "crypto.h"

#include <algorithm>
#include <arpa/inet.h>
#include <chrono>
#include <atomic>
#include <cmath>
#include <optional>
#include <vector>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>

using namespace std::chrono_literals;
using namespace gv::wivrn_remote;
namespace wv = ::wivrn;

template <typename T>
static std::string_view type_name()
{
	// clang: "std::string_view type_name() [T = wivrn::from_headset::tracking]"
	std::string_view f = __PRETTY_FUNCTION__;
	auto b = f.find("T = ");
	auto e = f.rfind(']');
	if (b == f.npos || e == f.npos)
		return f;
	f = f.substr(b + 4, e - b - 4);
	if (auto ns = f.rfind("::"); ns != f.npos)
		f = f.substr(ns + 2);
	return f;
}

static const char * codec_name(wv::video_codec c)
{
	switch (c)
	{
		case wv::video_codec::h264: return "h264";
		case wv::video_codec::h265: return "h265";
		case wv::video_codec::av1: return "av1";
		case wv::video_codec::raw: return "raw";
	}
	return "?";
}

// ---- session mode -----------------------------------------------------------

namespace
{
struct truth_sample
{
	XrTime t;      // headset time
	float yaw;     // radians about y
	float pos[3];
};

float yaw_of(const xrt_quat & q)
{
	return 2.f * std::atan2(q.y, q.w);
}

// Truth at headset time t from the client's samples (dense, a few ms apart):
// linear between the two around t.
bool truth_at(const std::vector<truth_sample> & s, XrTime t, truth_sample & out)
{
	auto it = std::lower_bound(s.begin(), s.end(), t, [](const truth_sample & a, XrTime t) { return a.t < t; });
	if (it == s.begin() || it == s.end())
		return false;
	auto a = *(it - 1), b = *it;
	if (b.t - a.t > 20'000'000)
		return false;
	float f = float(t - a.t) / float(b.t - a.t);
	out.t = t;
	out.yaw = a.yaw + f * (b.yaw - a.yaw);
	for (int i = 0; i < 3; i++)
		out.pos[i] = a.pos[i] + f * (b.pos[i] - a.pos[i]);
	return true;
}

struct prediction
{
	XrTime asked_at; // server time
	XrTime target;   // server time
	XrDuration data_age; // since the last tracking packet arrived (a stalled headset sends none)
	bool valid;
	float yaw;
	float pos[3];
};

struct stream_options
{
	bool enabled = false;
	bool hevc = false;
	int keyint = 0;
	std::string dump;
	bool avcap2 = false;  // encoder behaves like Avcap2: key frames a frame after asking (--keyint for its periodic IDR)
	uint32_t drop = 0;    // test: per-mille of stream shards dropped
	// enc_replay: recorded Avcap2 access units (Annex B with an AUD in front of
	// each) instead of the encoder. Behaves like Avcap2: a key frame request jumps
	// to the next recorded IDR one frame later.
	// Path B: both eyes side by side in stream 0 (patch 0001), as the PS5's one
	// capture encoder sends them. A replay is then the whole picture.
	bool sbs = false;
	std::string replay;
	uint32_t replay_w = 0, replay_h = 0;
	std::vector<uint8_t> replay_data;
	std::vector<std::span<const uint8_t>> replay_aus;
};

// Per eye
uint32_t stream_w(const wv::from_headset::headset_info_packet & info, const stream_options & so)
{
	return so.replay.empty() ? info.stream_eye_width : so.sbs ? so.replay_w / 2 : so.replay_w;
}
uint32_t stream_h(const wv::from_headset::headset_info_packet & info, const stream_options & so)
{
	return so.replay.empty() ? info.stream_eye_height : so.replay_h;
}

// One frame of both eyes per period, as the PS5 will send them (until Path B
// puts both eyes in one stream).
void stream_loop(std::stop_token stop, session & s, video_sender & vs, const wv::from_headset::headset_info_packet & info, float fps,
                 const stream_options & so)
{
	using namespace gv::wivrn_remote::mac;
	const uint32_t w = stream_w(info, so), h = stream_h(info, so);
	const int encoders = so.sbs ? 1 : 2;
	vt_encoder::options eo{.width = so.sbs ? 2 * w : w, .height = h, .fps = fps, .bitrate_bps = info.settings.bitrate_bps / encoders, .hevc = so.hevc,
	                       .keyframe_interval = so.keyint}; // Avcap2 on the PS5: periodic IDR as long as it allows
	std::array<bool, 2> key_next{}; // avcap2: a requested key frame lands on the next frame
	std::array<std::unique_ptr<vt_encoder>, 2> enc;
	std::array<size_t, 2> replay_pos{}; // next access unit of the recording, per eye
	const bool replay = !so.replay.empty();
	for (auto & e: enc)
	{
		if (replay || (so.sbs && &e != &enc[0]))
			break;
		e = std::make_unique<vt_encoder>(eo);
		if (!e->ok())
		{
			std::printf("server: stream: %s\n", e->error().c_str());
			return;
		}
	}
	const XrDuration period = XrDuration(1e9 / fps);
	auto next = std::chrono::steady_clock::now();
	for (uint64_t index = 1; !stop.stop_requested() && s.connected(); ++index)
	{
		next += std::chrono::nanoseconds(period);
		std::this_thread::sleep_until(next);
		auto o = s.clock();
		if (!o)
			continue;
		// Rendered now, shown about two frames later
		XrTime display = os_monotonic_get_ns() + 2 * period;
		auto [produced, v] = s.views(display);
		shard_t::view_info_t vi{.display_time = o.to_headset(display), .alpha = false};
		for (int e = 0; e < 2; e++)
		{
			xrt_pose eye;
			math_pose_transform(&v.relation.pose, &v.poses[e], &eye);
			vi.pose[e] = xrt_cast(eye);
			vi.fov[e] = xrt_cast(v.fovs[e]);
			vi.foveation[e] = {.x = {uint16_t(w)}, .y = {uint16_t(h)}}; // 1:1, no foveation yet
		}
		// Both eyes encode at once (two hardware sessions), as one side-by-side picture would.
		std::array<std::optional<encoded_frame>, 2> out;
		auto encode_eye = [&](uint8_t e) {
			bool force = false;
			if (so.avcap2)
			{
				// The capture encoder runs every frame; a request takes effect a frame later.
				force = key_next[e];
				key_next[e] = vs.want_key(e, index);
			}
			else
			{
				auto plan = vs.frame_plan(e, index);
				if (plan == video_sender::plan::skip)
					return;
				force = plan == video_sender::plan::idr;
			}
			encoded_frame f{.stream = e, .index = index, .view_info = vi};
			f.encode_begin = os_monotonic_get_ns();
			bool idr = false;
			bool ok = true;
			if (replay)
			{
				const bool hevc = so.hevc;
				auto & p = replay_pos[e];
				auto next_key = [&](size_t from) {
					for (size_t k = 0; k < so.replay_aus.size(); k++)
					{
						size_t i = (from + k) % so.replay_aus.size();
						if (bitstream::is_key(so.replay_aus[i], hevc))
							return i;
					}
					return size_t(0);
				};
				if (force || index == 1)
					p = next_key(p);
				if (p >= so.replay_aus.size())
					p = next_key(0); // loop from the first key frame
				auto au = so.replay_aus[p++];
				f.data.assign(au.begin(), au.end());
				idr = bitstream::is_key(au, hevc);
			}
			else
				ok = enc[e]->encode(
				        [&](uint8_t * y, size_t ys, uint8_t * uv, size_t uvs) {
					        if (!so.sbs)
						        return draw_test_pattern(e, index, w, h, y, ys, uv, uvs);
					        // NV12: x = w is byte w in both planes (CbCr pairs at half width)
					        draw_test_pattern(0, index, w, h, y, ys, uv, uvs);
					        draw_test_pattern(1, index, w, h, y + w, ys, uv + w, uvs);
				        },
				        index, force, f.data, idr);
			f.encode_end = os_monotonic_get_ns();
			if (!ok)
				return;
			f.idr = idr;
			if (so.avcap2 && !vs.admit(e, index, idr))
				return;
			out[e] = std::move(f);
		};
		if (so.sbs)
			encode_eye(0); // both eyes, one picture
		else
		{
			std::thread right(encode_eye, uint8_t(1));
			encode_eye(0);
			right.join();
		}
		for (auto & f: out)
			if (f)
				vs.push(std::move(*f));
	}
}

int run_session(wv::wivrn_connection & c, int secs, int ahead_ms, const stream_options & so)
{
	const auto & info = c.info();
	float refresh = info.settings.preferred_refresh_rate ? info.settings.preferred_refresh_rate : info.available_refresh_rates.back();
	uint32_t divider = std::max<uint32_t>(1, info.settings.fps_divider);
	float fps = refresh / divider;
	const auto vcodec = so.hevc ? wv::video_codec::h265 : wv::video_codec::h264;
	c.send_control(wv::to_headset::video_stream_description{
	        .width = stream_w(info, so),
	        .height = stream_h(info, so),
	        .codec = {vcodec, vcodec, wv::video_codec::raw},
	        .frame_rate = fps,
	        .refresh_rate = refresh,
	        .side_by_side = so.sbs,
	        .full_range = false, // enc_vt (video range NV12) and Avcap2 (and its recordings) make limited range
	});
	std::printf("server: session: stream %ux%u per eye, %.0f fps at %.0f Hz, predicting %d ms ahead\n", info.stream_eye_width,
	            info.stream_eye_height, fps, refresh, ahead_ms);
	std::fflush(stdout);

	std::mutex truth_mutex;
	std::vector<truth_sample> truth;
	std::atomic<XrTime> last_tracking = 0;
	session s(c, XrDuration(1e9 / fps));
	s.on_tracking([&](const wv::from_headset::tracking & t) {
		last_tracking = os_monotonic_get_ns();
		for (const auto & p: t.device_poses)
			if (p.device == wv::device_id::HEAD && (p.flags & wv::from_headset::pose_flags::orientation_valid))
			{
				std::lock_guard lock(truth_mutex);
				truth.push_back({t.timestamp, 2.f * std::atan2(p.pose.orientation.y, p.pose.orientation.w),
				                 {p.pose.position.x, p.pose.position.y, p.pose.position.z}});
			}
	});

	std::unique_ptr<video_sender> vs;
	std::jthread streamer;
	if (so.enabled)
	{
		vs = std::make_unique<video_sender>(c, [&s] { return s.clock(); });
		if (!so.dump.empty())
			vs->dump_to(so.dump, vcodec);
		vs->set_test_drop(so.drop);
		s.on_feedback([&vs](const wv::from_headset::feedback & f, const wv::clock_offset &) { vs->on_feedback(f); });
		streamer = std::jthread([&](std::stop_token st) { stream_loop(st, s, *vs, info, fps, so); });
		if (!so.replay.empty())
			std::printf("server: stream: replaying %s (%zu access units, %d key)\n", so.replay.c_str(), so.replay_aus.size(),
			            int(std::count_if(so.replay_aus.begin(), so.replay_aus.end(), [&](auto au) { return bitstream::is_key(au, so.hevc); })));
		if (so.sbs)
			std::printf("server: stream: both eyes side by side in stream 0 (%ux%u)\n", 2 * stream_w(info, so), stream_h(info, so));
		std::printf("server: stream: %s %ux%u per eye, %u Mbps, %s%s, %.1f%% of stream shards dropped\n", so.hevc ? "HEVC" : "H.264",
		            stream_w(info, so), stream_h(info, so), info.settings.bitrate_bps / 1'000'000,
		            so.avcap2 ? "Avcap2-like (key a frame after asking)" : "IDR when asked",
		            so.keyint ? (", IDR every " + std::to_string(so.keyint) + " frames").c_str() : "", so.drop / 10.0);
	}
	auto print_stream = [&](const char * tag) {
		if (!vs)
			return;
		for (uint8_t e = 0; e < (so.sbs ? 1 : 2); e++)
		{
			auto v = vs->stats(e);
			std::printf("server: %s stream %u: sent %llu (%llu IDR, %llu skipped, %.1f MB, %llu shards), feedback %llu, decoded %llu, shown %llu, lost %llu; encode %.1f ms, network %.1f ms, decode %.1f ms, encode->display %.1f ms\n",
			            tag, e, (unsigned long long)v.frames, (unsigned long long)v.idr_frames, (unsigned long long)v.skipped, v.bytes / 1e6,
			            (unsigned long long)v.shards, (unsigned long long)v.feedback, (unsigned long long)v.decoded, (unsigned long long)v.blitted,
			            (unsigned long long)v.lost, v.encode_ms, v.network_ms, v.decode_ms, v.to_display_ms);
		}
		std::fflush(stdout);
	};

	std::vector<prediction> preds;
	auto start = std::chrono::steady_clock::now();
	auto end = start + std::chrono::seconds(secs);
	auto next_log = start + std::chrono::seconds(1);
	while (std::chrono::steady_clock::now() < end && s.connected())
	{
		XrTime now = os_monotonic_get_ns();
		auto [produced, v] = s.views(now + XrDuration(ahead_ms) * 1'000'000);
		bool valid = (v.relation.relation_flags & XRT_SPACE_RELATION_ORIENTATION_VALID_BIT) && s.clock();
		XrTime lt = last_tracking.load();
		preds.push_back({now, now + XrDuration(ahead_ms) * 1'000'000, lt ? now - lt : 0, valid, yaw_of(v.relation.pose.orientation),
		                 {v.relation.pose.position.x, v.relation.pose.position.y, v.relation.pose.position.z}});
		if (std::chrono::steady_clock::now() >= next_log)
		{
			next_log += std::chrono::seconds(1);
			auto st = s.get_stats();
			auto o = s.clock();
			std::printf("server: t=%2llds tracking %llu timesync %llu inputs %llu feedback %llu other %llu; offset %s %+.3f ms; latency %.1f ms; yaw %+.1f deg\n",
			            (long long)std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - start).count(),
			            (unsigned long long)st.tracking, (unsigned long long)st.timesync, (unsigned long long)st.inputs,
			            (unsigned long long)st.feedback, (unsigned long long)st.other, o ? "stable" : "settling", o.b / 1e6,
			            s.tracking_latency() / 1e6, valid ? yaw_of(v.relation.pose.orientation) * 57.2958f : 0.f);
			std::fflush(stdout);
			print_stream("  ");
		}
		std::this_thread::sleep_for(20ms);
	}
	if (streamer.joinable())
	{
		streamer.request_stop();
		streamer.join();
		vs->wait_idle();
		std::this_thread::sleep_for(300ms); // last feedback
	}
	auto st = s.get_stats();
	auto o = s.clock();
	std::string err = s.error();
	s.stop();
	if (!err.empty())
		std::printf("server: session ended: %s\n", err.c_str());

	// Score: each valid prediction against the truth at its target (in headset time).
	std::lock_guard lock(truth_mutex);
	std::sort(truth.begin(), truth.end(), [](auto & a, auto & b) { return a.t < b.t; });
	// Steady state: from 2.5 s on (offset stable, and tracking control has told the headset
	// how far ahead to sample: it resolves once a second). Before that, only counted.
	const XrTime steady_from = preds.empty() ? 0 : preds.front().asked_at + 2'500'000'000;
	double sum2 = 0, max_err = 0, sum2_pos = 0, max_pos = 0, sum2_naive = 0, warm_max = 0;
	int n = 0, warm_n = 0, stale = 0;
	XrDuration max_age = 0;
	std::vector<double> errs;
	for (const auto & p: preds)
	{
		truth_sample at, then;
		if (!p.valid || !truth_at(truth, o.to_headset(p.target), at) || !truth_at(truth, o.to_headset(p.asked_at), then))
			continue;
		max_age = std::max(max_age, p.data_age);
		if (p.data_age > 50'000'000)
		{
			// The headset sent nothing for 50 ms (the Mac stand-in stalls under memory
			// pressure): nothing to predict from, so not a prediction error. Counted.
			stale++;
			continue;
		}
		if (p.asked_at < steady_from)
		{
			warm_max = std::max(warm_max, double(std::abs(p.yaw - at.yaw)) * 57.2958);
			warm_n++;
			continue;
		}
		double e = std::abs(p.yaw - at.yaw) * 57.2958;
		double ep = std::sqrt(std::pow(p.pos[0] - at.pos[0], 2) + std::pow(p.pos[1] - at.pos[1], 2) + std::pow(p.pos[2] - at.pos[2], 2));
		double naive = std::abs(then.yaw - at.yaw) * 57.2958; // no prediction: the pose when asked
		sum2 += e * e;
		errs.push_back(e);
		sum2_naive += naive * naive;
		sum2_pos += ep * ep;
		max_err = std::max(max_err, e);
		max_pos = std::max(max_pos, ep);
		n++;
	}
	bool stable = bool(o);
	std::printf("server: clock offset %s, b = %+.3f ms (same clock on both sides here, so near 0), stable after %.2f s\n",
	            stable ? "stable" : "NOT stable", o.b / 1e6,
	            st.first_stable_offset_ns ? (st.first_stable_offset_ns - (os_monotonic_get_ns() - (std::chrono::steady_clock::now() - start).count())) / 1e9 : -1.0);
	if (n == 0)
	{
		std::printf("server: no prediction could be scored (%zu predictions, %zu truth samples)\n", preds.size(), truth.size());
		return 1;
	}
	double rms = std::sqrt(sum2 / n), rms_naive = std::sqrt(sum2_naive / n), rms_pos = std::sqrt(sum2_pos / n);
	std::sort(errs.begin(), errs.end());
	double p99 = errs[std::min(errs.size() - 1, size_t(errs.size() * 0.99))];
	std::printf("server: prediction %d ms ahead, %d scored: yaw rms %.3f deg p99 %.3f max %.3f (no prediction: rms %.3f deg); position rms %.2f mm max %.2f mm; warm-up (%d, first 2.5 s) max %.3f deg; headset silent > 50 ms at %d (longest %.0f ms)\n",
	            ahead_ms, n, rms, p99, max_err, rms_naive, rms_pos * 1000, max_pos * 1000, warm_n, warm_max, stale, max_age / 1e6);
	bool ok = stable && rms <= 0.1 && max_err <= 1.0 && rms * 10 <= rms_naive && rms_pos <= 0.001 && max_pos <= 0.010 &&
	          stale * 20 <= n + stale; // the stand-in may stall, but not for more than 5% of the run
	if (vs)
	{
		print_stream("final");
		for (uint8_t e = 0; e < (so.sbs ? 1 : 2); e++)
		{
			auto v = vs->stats(e);
			// With test drops, frames are lost on purpose: then recovery is what counts
			// (decoded keeps up, the stream doesn't stall on a pending IDR).
			// Periodic IDRs (--keyint) can cost the frames next to them on a busy client: WiVRn
			// never sends them, the PS5 sets Avcap2's as long as it allows. Up to two per IDR.
			const uint64_t allowed_lost = so.keyint ? 2 * v.idr_frames : 0;
			bool sok = v.idr_frames >= 1 && v.frames > 0 &&
			           (so.drop ? v.decoded * 10 >= v.frames * 7 : v.decoded * 10 >= v.frames * 9 && v.lost <= allowed_lost);
			std::printf("server: stream %u %s (%.1f%% of sent frames decoded)\n", e, sok ? "ok" : "FAILED",
			            v.frames ? 100.0 * v.decoded / v.frames : 0.0);
			ok = ok && sok;
		}
	}
	std::printf("server: session %s\n", ok ? "PASS" : "FAIL");
	return ok ? 0 : 1;
}
} // namespace

static void log_info(const connection & c)
{
	const auto & i = c.info();
	std::printf("server: headset_info from \"%s\" (%s)\n", c.name().c_str(), i.system_name.c_str());
	std::printf("server:   render eye %ux%u, stream eye %ux%u\n", i.render_eye_width, i.render_eye_height, i.stream_eye_width,
	            i.stream_eye_height);
	std::printf("server:   refresh rates:");
	for (float r: i.available_refresh_rates)
		std::printf(" %.0f", r);
	std::printf("; preferred %.0f, minimum %.0f, fps_divider %u, bitrate %u\n", i.settings.preferred_refresh_rate,
	            i.settings.minimum_refresh_rate, i.settings.fps_divider, i.settings.bitrate_bps);
	std::printf("server:   codecs:");
	for (auto codec: i.supported_codecs)
		std::printf(" %s", codec_name(codec));
	std::printf("; bit depth %s\n", i.bit_depth ? std::to_string(*i.bit_depth).c_str() : "unset");
	if (i.speaker)
		std::printf("server:   speaker %u ch %u Hz\n", i.speaker->num_channels, i.speaker->sample_rate);
	if (i.microphone)
		std::printf("server:   microphone %u ch %u Hz\n", i.microphone->num_channels, i.microphone->sample_rate);
	for (int e = 0; e < 2; e++)
		std::printf("server:   fov[%d] l %.3f r %.3f u %.3f d %.3f\n", e, i.fov[e].angleLeft, i.fov[e].angleRight, i.fov[e].angleUp,
		            i.fov[e].angleDown);
	std::printf("server:   hand_tracking %d eye_gaze %d palm_pose %d passthrough %d, locale %s_%s\n", i.hand_tracking, i.eye_gaze,
	            i.palm_pose, i.passthrough, i.language.c_str(), i.country.c_str());
	std::fflush(stdout);
}

int main(int argc, char ** argv)
{
	int secs = 20;
	int port = 9757;
	std::string keys_path = "known_keys";
	std::string trust_pem;
	std::string pin = "123456";
	std::string instance = "GhostVR-Mac";
	encryption_state state = encryption_state::pairing;
	bool session_mode = false;
	int ahead_ms = 40;
	stream_options so;
	for (int a = 1; a < argc; a++)
	{
		std::string_view s = argv[a];
		auto next = [&] { return a + 1 < argc ? argv[++a] : (std::fprintf(stderr, "%s needs a value\n", argv[a]), std::exit(2), ""); };
		if (s == "--secs") secs = std::atoi(next());
		else if (s == "--port") port = std::atoi(next());
		else if (s == "--keys") keys_path = next();
		else if (s == "--trust-pem") trust_pem = next();
		else if (s == "--pin") pin = next();
		else if (s == "--instance") instance = next();
		else if (s == "--no-encryption") state = encryption_state::disabled;
		else if (s == "--no-pairing") state = encryption_state::enabled;
		else if (s == "--session") session_mode = true;
		else if (s == "--ahead") ahead_ms = std::atoi(next());
		else if (s == "--stream") so.enabled = true;
		else if (s == "--hevc") so.hevc = true;
		else if (s == "--keyint") so.keyint = std::atoi(next());
		else if (s == "--dump") so.dump = next();
		else if (s == "--avcap2") so.avcap2 = true;
		else if (s == "--sbs") so.sbs = true;
		else if (s == "--drop") so.drop = uint32_t(std::atoi(next()));
		else if (s == "--replay") so.replay = next();
		else if (s == "--replay-size") std::sscanf(next(), "%ux%u", &so.replay_w, &so.replay_h);
		else
		{
			std::fprintf(stderr, "unknown option %s\n", argv[a]);
			return 2;
		}
	}

	if (!so.replay.empty())
	{
		std::ifstream f(so.replay, std::ios::binary);
		so.replay_data.assign(std::istreambuf_iterator<char>(f), {});
		so.hevc = so.replay.ends_with(".h265") || so.replay.ends_with(".hevc");
		so.avcap2 = true;
		so.enabled = true;
		so.replay_aus = bitstream::access_units(so.replay_data, so.hevc);
		if (so.replay_aus.empty() || !so.replay_w || !so.replay_h)
		{
			std::fprintf(stderr, "server: %s: no access units (needs an AUD in front of each) or no --replay-size\n", so.replay.c_str());
			return 2;
		}
		std::printf("server: replay declares level_idc %d\n", bitstream::declared_level(so.replay_data, so.hevc));
	}

	key_store keys(keys_path);
	if (!trust_pem.empty())
	{
		std::ifstream f(trust_pem);
		std::stringstream pem;
		pem << f.rdbuf();
		if (pem.str().empty())
		{
			std::fprintf(stderr, "server: can't read %s\n", trust_pem.c_str());
			return 2;
		}
		auto pub = clean_key(crypto::key::from_private_key(pem.str()).public_key());
		if (!keys.contains(pub))
			keys.add({.public_key = pub, .name = "Mac stand-in (pre-trusted)"});
		std::printf("server: trusting the key in %s\n", trust_pem.c_str());
	}

	char proto[17];
	std::snprintf(proto, sizeof proto, "%016" PRIx64, wv::protocol_version);
	mdns_publisher::options mo{
	        .instance = instance,
	        .hostname = "ghostvr-mac",
	        .port = uint16_t(port),
	        .address = primary_ipv4(),
	        .txt = {{"protocol", proto}, {"version", "v26.9"}, {"cookie", "ghostvr-mac-test"}},
	};
	char ip[INET_ADDRSTRLEN];
	inet_ntop(AF_INET, &mo.address, ip, sizeof ip);

	wv::TCPListener listener(port);
	mdns_publisher mdns(mo);
	const char * state_name = state == encryption_state::disabled ? "encryption disabled"
	                          : state == encryption_state::enabled ? "paired headsets only"
	                                                               : "pairing allowed";
	std::printf("server: %s on %s:%d protocol %s, %s, mdns %s\n", instance.c_str(), ip, port, proto, state_name,
	            mdns.running() ? "running" : "FAILED");
	std::fflush(stdout);

	auto end = std::chrono::steady_clock::now() + std::chrono::seconds(secs);
	pollfd lfd{.fd = listener.get_fd(), .events = POLLIN};
	while (::poll(&lfd, 1, 100) <= 0)
		if (std::chrono::steady_clock::now() > end)
		{
			std::printf("server: no headset connected in %ds\n", secs);
			return 1;
		}

	auto [tcp, addr] = listener.accept();
	char peer[INET6_ADDRSTRLEN];
	inet_ntop(AF_INET6, &addr.sin6_addr, peer, sizeof peer);
	std::printf("server: headset at %s\n", peer);
	std::fflush(stdout);

	std::stop_source stop;
	connection_options opts{.state = state, .pin = pin, .keys = &keys};
	std::map<std::string, uint64_t> counts;
	bool got_info = false;
	try
	{
		wv::wivrn_connection c(stop.get_token(), opts, std::move(tcp));
		std::printf("server: handshake done (%s%s), stream socket %s\n", state_name, c.paired_now() ? ", paired now" : "",
		            c.has_stream() ? "UDP" : "none (TCP only)");
		log_info(c);
		got_info = true;
		if (session_mode)
		{
			int left = int(std::chrono::duration_cast<std::chrono::seconds>(end - std::chrono::steady_clock::now()).count());
			int rc = run_session(c, std::max(left, 1), ahead_ms, so);
			c.shutdown();
			return rc;
		}
		while (std::chrono::steady_clock::now() < end && c.is_active())
			c.poll([&](auto && p) {
				auto name = std::string(type_name<std::remove_cvref_t<decltype(p)>>());
				if (counts[name]++ == 0)
				{
					std::printf("server: first %s\n", name.c_str());
					std::fflush(stdout);
				}
			},
			       100);
		c.shutdown();
	}
	catch (std::exception & e)
	{
		std::printf("server: connection ended: %s\n", e.what());
	}
	std::printf("server: packets from the headset:");
	for (auto & [k, v]: counts)
		std::printf(" %s=%llu", k.c_str(), (unsigned long long)v);
	std::printf("\n");
	return got_info ? 0 : 1;
}
