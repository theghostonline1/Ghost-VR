// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// The Stream from PC speaker's jitter buffer (ps5_audio.cpp; host test
// sim/test_speaker_buffer.cpp). Samples arrive from the PC in 5 ms packets
// (240 frames) whenever the network and the PC hand them over; the port takes
// a 256-frame grain every 5.3 ms.
//
// Console 11-14 (C6, Mac server): the first version played whatever had
// arrived and padded the grain with silence, never waiting again once it had
// started. At an empty buffer nearly every grain then had a hole (240 frames
// in, 256 out), 300-800 underruns in 5 s, and each burst after a hitch was
// trimmed away: the tone cut in and out. WiVRn's Android speaker grows its
// buffer by 5 ms at each underrun instead. Here:
//   - play only whole grains; short of one, play silence and wait until the
//     cushion is back at its target (no holes inside the sound);
//   - each underrun raises the target by 5 ms, up to 100 ms;
//   - 30 s without an underrun lowers it by 5 ms, down to 30 ms;
//   - more than the target + 30 ms waiting (the PC's clock ahead, or a burst):
//     drop the oldest back to the target.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>

namespace wivrn::ps5
{
struct speaker_buffer
{
	static constexpr size_t rate = 48000, channels = 2;
	static constexpr size_t ms(size_t n) { return rate * n / 1000; }

	size_t floor_frames = ms(30), ceiling_frames = ms(100), step_frames = ms(5), slack_frames = ms(30);
	size_t target = floor_frames; // frames the cushion refills to before playing
	bool primed = false;
	std::deque<int16_t> pending; // interleaved
	uint64_t underruns = 0, trimmed = 0, played = 0, frames_dropped = 0;
	uint64_t since_underrun = 0; // frames played since the last underrun

	size_t waiting() const { return pending.size() / channels; }

	void push(const int16_t * s, size_t samples)
	{
		pending.insert(pending.end(), s, s + samples);
		if (waiting() > target + slack_frames)
		{
			const size_t drop = (waiting() - target) * channels;
			pending.erase(pending.begin(), pending.begin() + drop);
			frames_dropped += drop / channels;
			trimmed++;
		}
	}

	// One grain into out (frames * channels samples). Returns false when it played silence.
	bool pull(int16_t * out, size_t frames)
	{
		const size_t samples = frames * channels;
		if (!primed && waiting() >= target)
			primed = true;
		if (primed && pending.size() >= samples)
		{
			std::copy_n(pending.begin(), samples, out);
			pending.erase(pending.begin(), pending.begin() + samples);
			played += frames;
			since_underrun += frames;
			if (since_underrun >= rate * 30 && target > floor_frames)
			{
				target = std::max(floor_frames, target - step_frames);
				since_underrun = 0;
			}
			return true;
		}
		if (primed)
		{
			// ran dry: refill to a bigger cushion before playing again
			primed = false;
			underruns++;
			since_underrun = 0;
			target = std::min(ceiling_frames, target + step_frames);
		}
		std::fill_n(out, samples, int16_t(0));
		return false;
	}
};
} // namespace wivrn::ps5
