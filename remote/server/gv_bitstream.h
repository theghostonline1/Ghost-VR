// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// Annex B helpers for capture encoders (Avcap2 on the PS5, recorded Avcap2 on
// the Mac): NAL units, access units (Avcap2 starts each with an access unit
// delimiter), key frames, and the level a stream declares (for the log).
//
// Avcap2's 2160p60 captures declare level 6.0 (H.264 and HEVC, 11-11). That is
// right for them: they also declare 9 reference frames (DPB of 10), which at
// 3840x2160 only fits level 6. Don't lower it: VideoToolbox refuses the HEVC
// stream once it says 5.1.
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace gv::wivrn_remote::bitstream
{
struct nal
{
	size_t start = 0; // first byte after the start code (the NAL header)
	size_t size = 0;  // up to the next start code
	uint8_t type = 0;
};

std::vector<nal> split(std::span<const uint8_t> data, bool hevc);

// H.264: IDR slice (5). HEVC: IRAP pictures (16..21).
bool is_key_type(uint8_t type, bool hevc);
bool is_key(std::span<const uint8_t> au, bool hevc);

// Access units of a stream that has an access unit delimiter in front of each
// (H.264 type 9, HEVC type 35). Empty if the stream has none.
std::vector<std::span<const uint8_t>> access_units(std::span<const uint8_t> data, bool hevc);

// level_idc of the first SPS in data (H.264 = level * 10, HEVC = level * 30), or -1.
int declared_level(std::span<const uint8_t> data, bool hevc);
} // namespace gv::wivrn_remote::bitstream
