// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// Video out of the PS5 WiVRn server: encoded access units, cut into
// video_stream_data_shard packets the way WiVRn's encoders send them, plus
// the IDR bookkeeping each stream needs.
//
// Adapted from WiVRn v26.9 server/encoder/video_encoder.cpp (GPL-3.0,
// Copyright the WiVRn authors): encode() / SendData() and the shared sender
// thread. Kept as WiVRn has it: shards of at most 1400 bytes on the stream
// socket (no limit on the control socket), view_info on the first shard of a
// frame, timing_info (headset time) on the last, IDR frames over the control
// socket, every frame sent from one sender thread in order. What differs: the
// encoder is not a Vulkan video_encoder (on the PS5 it is Avcap2, on the Mac
// VideoToolbox), so an encoder hands in a finished access unit (encoded_frame).
//
// IDR handling is WiVRn's own default_idr_handler, one per stream: before
// encoding frame n, ask frame_plan(stream, n). Feedback from the headset goes
// to on_feedback().
#pragma once

#include "driver/clock_offset.h"
#include "driver/wivrn_connection.h"
#include "encoder/idr_handler.h"
#include "wivrn_packets.h"

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

namespace gv::wivrn_remote
{
using shard_t = ::wivrn::to_headset::video_stream_data_shard;

struct encoded_frame
{
	uint8_t stream = 0;
	uint64_t index = 0;
	bool idr = false;
	std::vector<uint8_t> data; // one access unit, Annex B, parameter sets in front of an IDR
	XrTime encode_begin = 0;   // server time (os_monotonic_get_ns)
	XrTime encode_end = 0;
	shard_t::view_info_t view_info; // display_time and poses in headset time
};

class video_sender
{
public:
	static constexpr int max_streams = 3; // left, right, alpha (WiVRn's layout)

	// What the encoder should do with frame n of a stream.
	enum class plan
	{
		skip, // waiting for the headset to confirm an IDR: don't encode
		idr,  // encode an IDR (key) frame
		p,    // encode a P frame
	};

	struct stream_stats
	{
		uint64_t frames = 0, idr_frames = 0, skipped = 0, bytes = 0, shards = 0;
		uint64_t feedback = 0, decoded = 0, blitted = 0, lost = 0;
		uint64_t idr_requests = 0;   // frame_plan answered idr
		double encode_ms = 0;        // averages over decoded frames (headset clock)
		double network_ms = 0;       // send_begin .. received_last_packet
		double decode_ms = 0;        // sent_to_decoder .. received_from_decoder
		double to_display_ms = 0;    // encode_begin .. displayed
	};

	// clock: the session's clock offset (server <-> headset time), read per frame.
	video_sender(::wivrn::wivrn_connection & cnx, std::function<::wivrn::clock_offset()> clock);
	~video_sender();
	video_sender(const video_sender &) = delete;
	video_sender & operator=(const video_sender &) = delete;

	plan frame_plan(uint8_t stream, uint64_t index);

	// For encoders that can't make *this* frame an IDR. Avcap2's
	// sceAvcap2RequestKeyFrame takes effect a frame or more later, and Avcap2
	// also sends a periodic IDR every 2 s; WiVRn's handler would take the frame
	// it was asked about for the IDR. Same states as WiVRn's otherwise:
	//   want_key(): before each frame; true = request a key frame now.
	//   admit(): for each access unit out of the encoder; false = don't send it
	//   (P frames from a lost reference until the next key frame). Unlike WiVRn,
	//   P frames after a sent IDR go out while its feedback is pending: the
	//   capture encoder keeps encoding, so they carry the chain on from the IDR.
	//   They go over TCP with the IDR until the headset confirms the last of them
	//   (see send()), so nothing overtakes the IDR.
	bool want_key(uint8_t stream, uint64_t index);
	bool admit(uint8_t stream, uint64_t index, bool is_key);

	// Tests: drop this many of every 1000 stream-socket shards (never IDRs, which go
	// over the control socket), to exercise loss -> IDR recovery.
	void set_test_drop(uint32_t permille) { drop_permille = permille; }
	// Queues a frame; the sender thread cuts and sends it. Blocks while the stream has
	// more than max_pending frames waiting (the network is the bottleneck then).
	void push(encoded_frame && f);
	void on_feedback(const ::wivrn::from_headset::feedback & f);
	// After a new video_stream_description: every stream needs an IDR again.
	void reset();
	void wait_idle();

	// WIVRN_DUMP_VIDEO-style dump of what was sent: <prefix>-<stream>.h264|.h265
	void dump_to(const std::string & prefix, ::wivrn::video_codec codec);

	stream_stats stats(uint8_t stream);

private:
	struct async_idr
	{
		enum
		{
			need_idr,
			wait_feedback,
			idr_received,
			running,
		} state = need_idr;
		bool used = false;
		uint64_t key_index = 0;     // wait_feedback: the IDR sent
		uint64_t first_p = 0;       // running
		uint64_t requested_at = 0;  // frame the last key frame request went out at (0 = none)
		uint64_t reliable_first = 0; // the IDR that began the current TCP stretch (log)
		uint64_t reliable_last = 0; // last frame sent over TCP since the latest IDR
		bool reliable_acked = true; // ... and the headset confirmed it: back to UDP
		uint64_t last_udp = 0;      // last frame sent over UDP
		bool udp_acked = true;      // ... and the headset said something about it
	};
	std::array<async_idr, max_streams> async{};
	std::array<uint64_t, max_streams> last_key_sent{};
	std::atomic<uint32_t> drop_permille = 0;
	uint32_t drop_state = 0x9e3779b9u;
	static constexpr size_t max_pending = 3;
	::wivrn::wivrn_connection & cnx;
	std::function<::wivrn::clock_offset()> clock;
	std::array<std::unique_ptr<::wivrn::default_idr_handler>, max_streams> idr;

	std::mutex mutex;
	std::condition_variable cv;
	std::deque<encoded_frame> pending;
	std::array<stream_stats, max_streams> st{};
	struct sent_info
	{
		uint64_t index = uint64_t(-1);
		XrTime encode_begin_hs = 0;
		bool counted_decoded = false, counted_blitted = false;
	};
	std::array<std::array<sent_info, 512>, max_streams> sent{};
	std::array<std::ofstream, max_streams> dumps;
	std::jthread thread;

	void run(std::stop_token stop);
	void send(const encoded_frame & f);
};
} // namespace gv::wivrn_remote
