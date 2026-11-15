// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// The session loop of the PS5 WiVRn server, after the handshake: clock sync
// (timesync), tracking control (which poses the headset sends, how far
// predicted), the head views and controller poses (prediction), the latest
// inputs, and the headset's frame feedback for the encoder.
//
// Follows WiVRn v26.9 server/driver/wivrn_session.cpp (GPL-3.0, Copyright the
// WiVRn authors): a network thread hands every packet to its handler, a worker
// thread asks for timesync samples (every 10 ms, then 100 ms once 100 are in)
// and resolves tracking control every second. The pieces themselves are
// WiVRn's own, built unchanged (clock_offset, tracking_control, view_list,
// pose_list). What differs: no Monado (PS5XR asks for poses through pose()
// and views()), no refresh-rate adjuster yet, no app pacer (PS5XR paces).
//
// Times: XrTime here is the server's os_monotonic_get_ns(); PS5XR converts.
#pragma once

#include "driver/clock_offset.h"
#include "driver/pose_list.h"
#include "driver/tracking_control.h"
#include "driver/view_list.h"
#include "driver/wivrn_connection.h"

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace gv::wivrn_remote
{
using ::wivrn::device_id;

class session
{
public:
	struct stats
	{
		uint64_t tracking = 0;
		uint64_t timesync = 0;
		uint64_t inputs = 0;
		uint64_t feedback = 0;
		uint64_t other = 0;
		uint64_t gaze = 0; // tracking packets carrying a valid eye-gaze pose (Stream from PC: PS VR2's eye tracker)
		uint64_t hands = 0; // hand_tracking packets with joints (PS VR2 camera hand tracking)
		XrTime first_stable_offset_ns = 0; // server time the clock offset turned stable, 0 if not yet
	};

	// frame_duration: the period the game renders at (ns), for tracking control.
	session(::wivrn::wivrn_connection & cnx, XrDuration frame_duration);
	~session();
	session(const session &) = delete;
	session & operator=(const session &) = delete;

	bool connected() const { return running && cnx.is_active(); }
	// The headset has an eye tracker it will share (headset_info eye_gaze): ask for its gaze
	// with every head request, as the stock server does for its foveation.
	void request_eye_gaze(bool on) { want_gaze = on; }
	// The headset tracks hands it will share (headset_info hand_tracking): ask for both.
	void request_hands(bool on) { want_hands = on; }
	std::string error() const;

	// Head views at a server time (the head pose, eye poses relative to it, FOVs), and the
	// production time of the newest sample used. Records the request for tracking control.
	std::pair<XrTime, ::wivrn::tracked_views> views(XrTime at_ns);
	// A controller pose (grip, aim, palm) at a server time; same bookkeeping.
	std::pair<XrTime, xrt_space_relation> pose(device_id device, XrTime at_ns);

	::wivrn::clock_offset clock() { return offset_est.get_offset(); }
	XrDuration tracking_latency() const { return latency.load(); }

	// Latest value of every input the headset reported (buttons, triggers, sticks).
	std::map<device_id, ::wivrn::from_headset::inputs::input_value> inputs();

	// Frame feedback goes here (the encoder's IDR handler and stats), on the network thread.
	void on_feedback(std::function<void(const ::wivrn::from_headset::feedback &, const ::wivrn::clock_offset &)> f);
	// Every tracking packet as it arrives (tests record them), on the network thread.
	void on_tracking(std::function<void(const ::wivrn::from_headset::tracking &)> f);

	stats get_stats();
	void stop();

	// packet handlers (the network thread's visitor)
	void operator()(::wivrn::from_headset::tracking && p);
	void operator()(::wivrn::from_headset::timesync_response && p);
	void operator()(::wivrn::from_headset::inputs && p);
	void operator()(::wivrn::from_headset::feedback && p);
	void operator()(::wivrn::from_headset::hand_tracking && p);
	template <typename T>
	void operator()(T &&)
	{
		std::lock_guard lock(mutex);
		st.other++;
	}

private:
	::wivrn::wivrn_connection & cnx;
	XrDuration frame_duration;
	::wivrn::clock_offset_estimator offset_est;
	::wivrn::tracking_control control;
	::wivrn::view_list head;
	std::map<device_id, std::unique_ptr<::wivrn::pose_list>> poses;
	std::atomic<XrDuration> latency = 0;

	mutable std::mutex mutex;
	stats st;
	std::atomic<bool> want_gaze{false};
	std::atomic<bool> want_hands{false};
	std::map<device_id, ::wivrn::from_headset::inputs::input_value> input_values;
	std::function<void(const ::wivrn::from_headset::feedback &, const ::wivrn::clock_offset &)> feedback_cb;
	std::function<void(const ::wivrn::from_headset::tracking &)> tracking_cb;
	std::string last_error;

	std::atomic<bool> running = true;
	std::jthread network;
	std::jthread worker;

	void run_network(std::stop_token stop);
	void run_worker(std::stop_token stop);
};
} // namespace gv::wivrn_remote
