// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// The encoder seam of PS5XR's remote backend (psvr2_remote.cpp). The backend
// hands each composed frame (both eyes side by side, the picture PS5XR would
// give Hmd2) to a frame_encoder; access units come back through the output
// callback, tagged with the frame they show.
//   PS5: Avcap2 captures the TV output, so submit() puts the picture on the TV
//        and the capture thread hands out access units later; a key frame
//        request lands a frame or more after it was made.
//   Mac: VideoToolbox (frame_encoder_vt.cpp) encodes the picture right away, a
//        key frame exactly when asked.
#pragma once

#include <openxr/openxr.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace gv::wivrn_remote
{
class frame_encoder
{
public:
	struct picture
	{
		const uint8_t * rgba = nullptr; // display-encoded RGBA8, both eyes side by side
		size_t pitch = 0;               // bytes per row
		uint32_t width = 0, height = 0; // the whole picture
		// capture encoders (the capture is the TV): when PS5XR presented it on the TV, taken on
		// the game's thread right after the present; it can show from then. 0: not known.
		XrTime presented = 0;
	};
	// An access unit (Annex B, parameter sets in front of a key frame). Exact
	// encoders tag it with the index given to submit(); capture encoders (index
	// 0) with the time the picture was captured, and the backend pairs it with
	// the frame shown then. Times: server clock (ns).
	struct access_unit
	{
		uint64_t index = 0;
		XrTime captured = 0;
		std::vector<uint8_t> data;
		bool idr = false;
		XrTime begin = 0, end = 0;
		uint64_t truth = 0; // Mac simulation: the frame number read off the captured picture (tests/xr_pattern's barcode)
	};
	using output_fn = std::function<void(access_unit &&)>;

	virtual ~frame_encoder() = default;
	// true: force_key makes this very frame a key frame. false: a request takes
	// effect on a later frame (the video sender's async IDR handling).
	virtual bool exact_keys() const = 0;
	// The stream's range: false = limited (Y 16-235), as capture encoders make.
	virtual bool full_range() const = 0;
	// Exact encoders: encode this picture now; returns 0. Capture encoders: the
	// picture goes on the TV (PS5: PS5XR already presented it; the Mac's
	// simulation copies it to its TV); returns when it is shown from (server
	// clock), index and force_key unused.
	virtual XrTime submit(const picture & p, uint64_t index, bool force_key) = 0;
	// Capture encoders whose picture PS5XR presents on the TV (VideoOut, FIFO): submit returns
	// when it was presented, and a frame queued behind another shows a refresh after it.
	virtual bool tv_fifo() const { return false; }
	// Capture encoders: ask for a key frame (it lands on a later frame).
	virtual void request_key() {}
	// Capture encoders: stop capturing; no output arrives after this returns.
	virtual void stop() {}
	// The capture helper (frame_encoder_helper.cpp): capture only while a headset is connected.
	// The console's capture pauses its gameplay recording, and the TV says so each time a capture
	// opens and closes (adam and HotBlast 11-14/15 saw it over and over while no headset streamed),
	// so there is none while nobody watches. Starts inactive; non-blocking.
	virtual void set_active(bool) {}
	void set_output(output_fn f) { out = std::move(f); }

protected:
	output_fn out;
};

struct encoder_options
{
	uint32_t width = 0, height = 0; // the whole side-by-side picture
	std::vector<uint16_t> fovea_x, fovea_y; // the left eye's foveation (gv_foveation.h), for the capture simulation's checks
	float fps = 60;
	uint32_t bitrate_bps = 50'000'000;
	bool hevc = false;
	bool capture = false; // Mac: simulate the PS5's capture encoder instead (frame_encoder_capsim.cpp)
	bool helper = false;  // Mac: the console's path, the capture helper (frame_encoder_helper.cpp) over a simulated Avcap2
	bool full_range = false; // Mac: full range BT.709, as the stock WiVRn server's encoders (GV_WIVRN_STOCK builds)
	std::function<void(const std::string &)> tell; // a notification for the player (on the TV), when they must act
	// The capture's own size once it opened, when it isn't width x height (a TV smaller than the
	// picture: the console captures at the TV's mode). Called before the first access unit.
	std::function<void(uint32_t width, uint32_t height)> capture_size;
};

// The platform's encoder (frame_encoder_vt.cpp on the Mac); nullptr and error set on failure.
std::unique_ptr<frame_encoder> make_frame_encoder(const encoder_options & o, std::string & error);
} // namespace gv::wivrn_remote
