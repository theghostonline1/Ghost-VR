// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// One hardware video decoder on libSceVideodec2 (H.264 or HEVC Main, 8-bit
// 4:2:0 -> NV12), as the Stream from PC client's decoder uses it: one access
// unit in, one picture out, in a frame pool of direct memory the GPU reads.
// The bring-up is EVO Player's hardware-verified sequence (sce_videodec2.h).
//
// Compute queues: once PS VR2's libraries are in, every new gen1 compute
// queue is refused (LESSONS: 0x80d170ff), and a decoder can't run without
// one. The title reserves them first (vdec_reserve, before the OpenXR
// instance); a decoder takes a reserved queue and gives it back when it goes.
// The Mac's simulation (sim/videodec2_sim.cpp) refuses a queue asked for after
// the simulated Hmd2 load the same way, so a wrong order fails there too.
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>

namespace gv::ps5
{
enum class vcodec
{
	h264,
	hevc,
};

// Reserves up to n compute queues for decoders (call before PS VR2's libraries
// load). Returns how many are reserved in all; the first failure is logged.
int vdec_reserve(int n);
// Queues reserved and not in use.
int vdec_free_queues();
// The first error of the last reserve or create, for the log.
std::string vdec_last_error();

struct vdec_picture
{
	int slot = -1;              // frame pool slot it is in (valid until that slot is decoded into again)
	size_t offset = 0;          // its first byte, from the start of the frame pool
	size_t chroma_offset = 0;   // the CbCr plane, from offset
	uint32_t width = 0, height = 0; // coded size (rows padded as the decoder pads them)
	uint32_t pitch = 0;         // bytes per row, both planes
	bool error = false;         // the decoder flagged the picture (shown anyway)
};

class vdec
{
public:
	static constexpr int frame_slots = 4;

	// A decoder for pictures up to max_w x max_h. nullptr + error on failure.
	static std::unique_ptr<vdec> create(vcodec c, uint32_t max_w, uint32_t max_h, std::string & error);
	~vdec();
	vdec(const vdec &) = delete;
	vdec & operator=(const vdec &) = delete;

	// Decodes one whole access unit (Annex B). true and pic filled when a picture
	// came out; false with error empty when the decoder kept it (a picture comes
	// with a later AU), false with error set when it failed.
	bool decode(std::span<const uint8_t> au, uint64_t pts, vdec_picture & pic, std::string & error);
	void reset();

	// The frame pool (direct memory the GPU can read: import it once).
	const uint8_t * frame_pool() const { return frames; }
	size_t frame_pool_size() const { return frame_bytes * frame_slots; }
	size_t frame_size() const { return frame_bytes; }

	uint64_t decoded() const { return n_out; }

private:
	vdec() = default;
	struct region
	{
		int64_t phys = -1;
		void * ptr = nullptr;
		size_t len = 0;
	};
	void release(region & r);

	vcodec codec = vcodec::h264;
	void * decoder = nullptr;
	int queue = -1; // index into the reserved pool
	region gpu, cpu_gpu, input, frame;
	void * cpu = nullptr;
	size_t cpu_len = 0;
	uint8_t * frames = nullptr;
	size_t frame_bytes = 0;
	uint64_t n_in = 0, n_out = 0;
};
} // namespace gv::ps5
