// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
#include "ps5_audio.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <chrono>
#include <cstring>

extern "C" {
int sceAudioOutInit(void);
int sceAudioOutOpen(int32_t user, int32_t type, int32_t index, uint32_t grain, uint32_t rate, uint32_t param);
int sceAudioOutOutput(int32_t port, const void * samples);
int sceAudioOutClose(int32_t port);
}

namespace wivrn::ps5
{
namespace
{
constexpr int32_t system_user = 0xff, port_main = 0;
constexpr uint32_t s16_stereo = 1;
} // namespace

audio::audio(const wivrn::to_headset::audio_stream_description & desc, wivrn_session &, xr::instance &)
{
	if (!desc.speaker)
		return;
	in_rate = desc.speaker->sample_rate;
	in_channels = desc.speaker->num_channels;
	if (in_rate != rate || in_channels != channels)
	{
		spdlog::warn("ps5 audio: the server sends {} Hz, {} channels; only {} Hz stereo plays", in_rate, in_channels, rate);
		return;
	}
	int rc = sceAudioOutInit(); // fails harmlessly when something in the title already did it
	if (rc < 0)
		spdlog::info("ps5 audio: sceAudioOutInit 0x{:08x}", uint32_t(rc));
	port = sceAudioOutOpen(system_user, port_main, 0, grain, rate, s16_stereo);
	if (port < 1)
	{
		spdlog::error("ps5 audio: sceAudioOutOpen 0x{:08x}", uint32_t(port));
		port = -1;
		return;
	}
	spdlog::info("ps5 audio: speaker {} Hz stereo, port {}", rate, port);
	out = std::thread([this] { run(); });
}

audio::~audio()
{
	stopping = true;
	if (out.joinable())
		out.join();
	if (port > 0)
	{
		sceAudioOutOutput(port, nullptr); // let the last grain play
		sceAudioOutClose(port);
		spdlog::info("ps5 audio: closed after {} frames, {} underruns, {} trims ({} frames dropped), cushion {} ms", buffer.played,
		             buffer.underruns, buffer.trimmed, buffer.frames_dropped, buffer.target * 1000 / rate);
	}
}

void audio::operator()(wivrn::audio_data && data)
{
	if (port < 1)
		return;
	const size_t n = data.payload.size_bytes() / sizeof(int16_t);
	std::lock_guard lock(m);
	buffer.push((const int16_t *)data.payload.data(), n & ~size_t(1));
}

void audio::run()
{
	std::vector<int16_t> buf(grain * channels);
	auto last_log = std::chrono::steady_clock::now();
	uint64_t logged_underruns = 0, logged_trims = 0;
	while (!stopping)
	{
		if (auto now = std::chrono::steady_clock::now(); now - last_log >= std::chrono::seconds(5))
		{
			std::lock_guard lock(m);
			if (buffer.underruns != logged_underruns || buffer.trimmed != logged_trims)
				spdlog::info("ps5 audio: {} underruns, {} trims in 5 s, {} ms waiting, cushion {} ms", buffer.underruns - logged_underruns,
				             buffer.trimmed - logged_trims, buffer.waiting() * 1000 / rate, buffer.target * 1000 / rate);
			logged_underruns = buffer.underruns;
			logged_trims = buffer.trimmed;
			last_log = now;
		}
		{
			std::lock_guard lock(m);
			buffer.pull(buf.data(), grain);
		}
		// blocks until the port takes the grain (one grain, 5.3 ms, ahead)
		if (sceAudioOutOutput(port, buf.data()) < 0)
		{
			spdlog::error("ps5 audio: sceAudioOutOutput failed, speaker off");
			return;
		}
	}
}

void audio::get_audio_description(wivrn::from_headset::headset_info_packet & info)
{
	info.speaker = {.num_channels = channels, .sample_rate = rate};
}
} // namespace wivrn::ps5
