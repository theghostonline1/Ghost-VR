// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// enc_sim for the Mac: a VideoToolbox H.264 / HEVC encoder set up the way the
// PS5's Avcap2 encodes (8-bit 4:2:0, no B frames, real time, constant bit
// rate), producing Annex B access units with the parameter sets in front of
// every IDR, as WiVRn's own encoders send them. Keyframes on request (WiVRn's
// IDR handler) and, optionally, every N frames (Avcap2's periodic IDR).
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace gv::wivrn_remote::mac
{
class vt_encoder
{
public:
	struct options
	{
		uint32_t width = 0, height = 0;
		float fps = 60;
		uint32_t bitrate_bps = 25'000'000;
		bool hevc = false;
		int keyframe_interval = 0; // frames between periodic IDRs; 0 = only when asked
		// full range (Y 0-255) BT.709, signalled in the VUI, as the stock WiVRn server's
		// encoders make (the stock client takes every stream as full range); false: video
		// range, as Avcap2
		bool full_range = false;
	};
	// NV12 (video or full range, options::full_range): Y plane then interleaved CbCr at half resolution.
	using fill_fn = std::function<void(uint8_t * y, size_t y_stride, uint8_t * uv, size_t uv_stride)>;

	explicit vt_encoder(const options & o);
	~vt_encoder();
	vt_encoder(const vt_encoder &) = delete;
	vt_encoder & operator=(const vt_encoder &) = delete;

	bool ok() const { return session != nullptr; }
	const std::string & error() const { return err; }
	// Encodes one picture (synchronously). false if the encoder dropped it.
	bool encode(const fill_fn & fill, uint64_t index, bool force_idr, std::vector<uint8_t> & out, bool & is_idr);

	struct impl;

private:
	options opt;
	void * session = nullptr; // VTCompressionSessionRef
	std::string err;
};

// The test picture for one eye: a gradient tinted per eye (left red, right
// blue), a grid, two bands of noise scrolling 13 px a frame (so the encoder
// works as hard as on a game), a bar moving 8 px a frame, and the frame index
// as a 16-bit barcode (40 px blocks, white = 1) across the middle.
void draw_test_pattern(int eye, uint64_t index, uint32_t w, uint32_t h, uint8_t * y, size_t y_stride, uint8_t * uv, size_t uv_stride);
} // namespace gv::wivrn_remote::mac
