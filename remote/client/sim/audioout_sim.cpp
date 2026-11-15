// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// Mac stand-in for sceAudioOut (the Stream from PC client's speaker,
// audio/ps5): a port takes one grain per sceAudioOutOutput and the call
// returns when the grain before it has played, paced by the clock at the
// port's rate, as on the console. What plays is checked, not heard: every
// second the port logs what it played in the audio probe's format
// ("audio probe: N frames/s, peak P, left F Hz", patch 0003) plus the silence
// in it ("silent S ms": runs of 16 or more all-zero frames after the port's
// first sound, an underrun's padding); F is measured over the sounding frames. tests/run_a1_mac.sh
// scores both.
#include <spdlog/spdlog.h>

#include <chrono>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <thread>

namespace
{
struct port
{
	bool open = false;
	uint32_t grain = 0, rate = 0, channels = 0;
	std::chrono::steady_clock::time_point next{}, since{};
	uint64_t frames = 0, crossings = 0, silent = 0;
	uint32_t zero_run = 0;
	bool sounded = false; // silence before the first sound is the stream not started yet
	int16_t last = 0;
	int peak = 0;
	bool first = true;
};
std::mutex m;
port ports[4];
} // namespace

extern "C" {
int sceAudioOutInit(void)
{
	return 0;
}

int sceAudioOutOpen(int32_t, int32_t type, int32_t, uint32_t grain, uint32_t rate, uint32_t param)
{
	if (type != 0 || !grain || rate != 48000 || (param & 0xff) != 1) // main port, S16 stereo only here
		return int(0x80260005);
	std::lock_guard lock(m);
	for (int i = 0; i < 4; i++)
		if (!ports[i].open)
		{
			ports[i] = port{.open = true, .grain = grain, .rate = rate, .channels = 2};
			return i + 1;
		}
	return int(0x80260008);
}

int sceAudioOutOutput(int32_t handle, const void * samples)
{
	if (handle < 1 || handle > 4)
		return int(0x80260004);
	port & p = ports[handle - 1];
	if (!p.open)
		return int(0x80260004);
	const auto period = std::chrono::nanoseconds(uint64_t(p.grain) * 1'000'000'000ull / p.rate);
	auto now = std::chrono::steady_clock::now();
	if (p.first)
	{
		p.first = false;
		p.next = now;
		p.since = now;
	}
	// the grain before this one plays until next
	if (p.next > now)
		std::this_thread::sleep_until(p.next);
	else if (now - p.next > 20 * period)
		p.next = now; // the caller stalled: the port ran dry
	p.next += period;
	if (!samples)
		return 0;
	const auto * s = (const int16_t *)samples;
	for (uint32_t i = 0; i < p.grain; i++)
	{
		bool zero = true;
		for (uint32_t c = 0; c < p.channels; c++)
			zero = zero && s[i * p.channels + c] == 0;
		p.zero_run = zero ? p.zero_run + 1 : 0;
		p.sounded = p.sounded || !zero;
		if (p.sounded && p.zero_run == 16)
			p.silent += 16;
		else if (p.sounded && p.zero_run > 16)
			p.silent++;
		if (p.zero_run)
			continue; // the tone's frequency from the sounding frames only
		int16_t v = s[i * p.channels];
		if ((v >= 0) != (p.last >= 0))
			p.crossings++;
		p.last = v;
		for (uint32_t c = 0; c < p.channels; c++)
		{
			int a = s[i * p.channels + c];
			p.peak = std::max(p.peak, a < 0 ? -a : a);
		}
	}
	p.frames += p.grain;
	now = std::chrono::steady_clock::now();
	const double t = std::chrono::duration<double>(now - p.since).count();
	if (t >= 1.0)
	{
		const uint64_t sounding = p.frames > p.silent ? p.frames - p.silent : 0;
		spdlog::info("audio probe: {:.0f} frames/s, peak {}, left {:.0f} Hz, silent {:.0f} ms", p.frames / t, p.peak,
		             sounding ? p.crossings / 2.0 / (double(sounding) / p.rate) : 0.0, p.silent * 1000.0 / p.rate);
		p.frames = p.crossings = p.silent = 0;
		p.peak = 0;
		p.since = now;
	}
	return 0;
}

int sceAudioOutClose(int32_t handle)
{
	if (handle < 1 || handle > 4)
		return int(0x80260004);
	std::lock_guard lock(m);
	ports[handle - 1].open = false;
	return 0;
}
}
