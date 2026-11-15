// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// Host test for the Stream from PC speaker's jitter buffer (audio/ps5/speaker_buffer.h)
// against the first version (kept here as old_buffer): the PC sends 240-frame packets
// every 5 ms, the port takes a 256-frame grain every 5.33 ms, 60 s per case.
//   holes      grains with sound and silence mixed (heard as crackles / cutting)
//   gaps       times the sound stopped (a silent grain after sound had started)
//   dropped    frames thrown away by trims
//   c++ -std=c++20 -O1 -I../../audio/ps5 -o test_speaker_buffer test_speaker_buffer.cpp && ./test_speaker_buffer
#include "speaker_buffer.h"

#include <cstdio>
#include <random>
#include <vector>

using wivrn::ps5::speaker_buffer;

// The first version (ps5_audio.cpp before 11-14 night): start at 30 ms, then play what is
// there and pad the grain with silence, never waiting again; above 50 ms trim to 30 ms.
struct old_buffer
{
	std::deque<int16_t> pending;
	bool primed = false;
	uint64_t frames_dropped = 0;
	void push(const int16_t * s, size_t n)
	{
		pending.insert(pending.end(), s, s + n);
		if (pending.size() > 2400 * 2)
		{
			size_t drop = pending.size() - 1440 * 2;
			pending.erase(pending.begin(), pending.begin() + drop);
			frames_dropped += drop / 2;
		}
	}
	// returns samples of sound in the grain
	size_t pull(int16_t * out, size_t frames)
	{
		if (!primed && pending.size() >= 1440 * 2)
			primed = true;
		size_t n = primed ? std::min(pending.size(), frames * 2) : 0;
		std::copy_n(pending.begin(), n, out);
		std::fill(out + n, out + frames * 2, int16_t(0));
		pending.erase(pending.begin(), pending.begin() + n);
		return n;
	}
};

struct result
{
	int holes = 0, gaps = 0;
	uint64_t dropped = 0;
	size_t cushion_ms = 0;
};

struct scenario
{
	const char * name;
	double jitter_ms;      // each packet up to this much late (in order, as over TCP)
	double stall_every_s;  // the PC stops sending this often (0: never) ...
	double stall_ms;       // ... for this long, then sends what it owes at once
	double port_rate;      // the PS5 port's clock
};

template <typename B>
result run(const scenario & sc, B & b)
{
	std::mt19937 rng(7);
	std::uniform_real_distribution<double> jit(0, sc.jitter_ms * 1000);
	const double packet_us = 5000, grain_us = 256 * 1e6 / sc.port_rate;
	std::vector<int16_t> packet(240 * 2, 1000), grain(256 * 2);
	double next_send = 0, last_delivery = 0, next_grain = 0, stall_at = sc.stall_every_s * 1e6;
	bool started = false, in_gap = false;
	result r;
	std::vector<std::pair<double, int>> queue; // delivery time
	for (double t = 0; t < 60e6;)
	{
		// the PC: one packet per 5 ms of its clock, held back during a stall
		while (next_send <= t)
		{
			double send = next_send;
			if (sc.stall_every_s > 0 && send >= stall_at)
			{
				send = stall_at + sc.stall_ms * 1000; // everything owed goes out at the end of the stall
				if (next_send >= stall_at + sc.stall_ms * 1000)
					stall_at += sc.stall_every_s * 1e6;
			}
			double delivery = std::max(last_delivery, send + jit(rng));
			last_delivery = delivery;
			queue.push_back({delivery, 0});
			next_send += packet_us;
		}
		// deliver what has arrived
		size_t k = 0;
		for (; k < queue.size() && queue[k].first <= t; k++)
			b.push(packet.data(), packet.size());
		queue.erase(queue.begin(), queue.begin() + k);
		// the port
		if (next_grain <= t)
		{
			size_t sound;
			if constexpr (std::is_same_v<B, speaker_buffer>)
				sound = b.pull(grain.data(), 256) ? grain.size() : 0;
			else
				sound = b.pull(grain.data(), 256);
			if (sound)
				started = true;
			if (sound && sound < grain.size())
				r.holes++;
			if (started && sound == 0 && !in_gap)
				r.gaps++;
			in_gap = started && sound == 0;
			next_grain += grain_us;
		}
		t = std::min(next_grain, next_send);
		if (!queue.empty())
			t = std::min(t, queue.front().first);
	}
	r.dropped = b.frames_dropped;
	if constexpr (std::is_same_v<B, speaker_buffer>)
		r.cushion_ms = b.target * 1000 / 48000;
	return r;
}

int main()
{
	const scenario cases[] = {
	        {"steady", 0, 0, 0, 48000},
	        {"jitter 0-15 ms", 15, 0, 0, 48000},
	        {"jitter 0-40 ms", 40, 0, 0, 48000},
	        {"130 ms hitch every 2 s", 2, 2, 130, 48000},
	        {"port clock 0.05% slow", 2, 0, 0, 47976},
	        {"port clock 0.05% fast", 2, 0, 0, 48024},
	};
	int failures = 0;
	for (const auto & sc: cases)
	{
		old_buffer o;
		speaker_buffer n;
		result ro = run(sc, o), rn = run(sc, n);
		// the new buffer: never a hole; steady/jitter/clock cases settle with at most a handful of gaps;
		// a 130 ms hitch (longer than the 100 ms ceiling) costs one gap each, about 30 in 60 s
		const int max_gaps = sc.stall_every_s > 0 ? 35 : 6;
		const bool ok = rn.holes == 0 && rn.gaps <= max_gaps;
		failures += !ok;
		std::printf("%-24s old: %5d holes %4d gaps %7llu dropped | new: %d holes %3d gaps %6llu dropped, cushion %zu ms: %s\n", sc.name,
		            ro.holes, ro.gaps, (unsigned long long)ro.dropped, rn.holes, rn.gaps, (unsigned long long)rn.dropped,
		            rn.cushion_ms, ok ? "ok" : "FAIL");
	}
	std::printf("%s\n", failures ? "test_speaker_buffer: FAILED" : "test_speaker_buffer: PASS");
	return failures != 0;
}
