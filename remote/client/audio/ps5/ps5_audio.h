// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// The Stream from PC client's speaker (WiVRn client, PS5 build and its Mac
// stand-in): the PC's sound (48 kHz stereo, 16-bit) out of the PS5 through
// sceAudioOut's main port, which follows the console's own routing (PS VR2's
// earphones when they are in). A jitter buffer between the network and the
// port (speaker_buffer.h: 30 ms, growing by 5 ms at each underrun up to 100 ms).
// No microphone yet.
#pragma once

#include "speaker_buffer.h"
#include "wivrn_packets.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

class wivrn_session;
namespace xr
{
class instance;
}

namespace wivrn::ps5
{
class audio
{
	static constexpr uint32_t rate = 48000, channels = 2, grain = 256; // frames per sceAudioOutOutput
	int port = -1;
	std::mutex m;
	speaker_buffer buffer; // samples waiting for the port (m)
	std::atomic<bool> stopping = false;
	std::thread out;
	uint32_t in_rate = 0, in_channels = 0;

	void run();

public:
	audio(const audio &) = delete;
	audio & operator=(const audio &) = delete;
	audio(const wivrn::to_headset::audio_stream_description &, wivrn_session &, xr::instance &);
	~audio();

	void operator()(wivrn::audio_data &&);
	void set_mic_state(bool) {}
	static void get_audio_description(wivrn::from_headset::headset_info_packet & info);
};
} // namespace wivrn::ps5
