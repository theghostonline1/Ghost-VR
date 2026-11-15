// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// Adapted from WiVRn v26.9 server/driver/wivrn_session.cpp, wivrn_hmd.cpp and
// wivrn_controller.cpp (GPL-3.0, Copyright the WiVRn authors). See gv_session.h.
#include "gv_session.h"

#include "os/os_time.h"
#include "util/u_logging.h"
#include "wivrn_config.h"

#include <algorithm>
#include <chrono>
#include <cmath>

using namespace std::chrono_literals;

namespace gv::wivrn_remote
{
namespace wv = ::wivrn;

session::session(wv::wivrn_connection & cnx, XrDuration frame_duration) :
        cnx(cnx),
        frame_duration(frame_duration),
        control(cnx)
{
	for (auto id: {device_id::LEFT_GRIP, device_id::LEFT_AIM, device_id::LEFT_PALM, device_id::RIGHT_GRIP, device_id::RIGHT_AIM,
	               device_id::RIGHT_PALM, device_id::EYE_GAZE})
		poses.emplace(id, std::make_unique<wv::pose_list>(id));
	network = std::jthread([this](std::stop_token s) { run_network(s); });
	worker = std::jthread([this](std::stop_token s) { run_worker(s); });
}

session::~session()
{
	stop();
	if (st.gaze)
		U_LOG_I("eye gaze: %llu of %llu tracking packets carried a gaze pose", (unsigned long long)st.gaze,
		        (unsigned long long)st.tracking);
	if (st.hands)
		U_LOG_I("hand tracking: %llu hand_tracking packets with joints", (unsigned long long)st.hands);
}

void session::stop()
{
	network.request_stop();
	worker.request_stop();
	if (network.joinable())
		network.join();
	if (worker.joinable())
		worker.join();
	running = false;
}

std::string session::error() const
{
	std::lock_guard lock(mutex);
	return last_error;
}

void session::run_network(std::stop_token stop)
{
	while (not stop.stop_requested())
	{
		try
		{
			if (not cnx.is_active())
				throw std::runtime_error("connection closed");
			cnx.poll(*this, 50);
		}
		catch (const std::exception & e)
		{
			{
				std::lock_guard lock(mutex);
				last_error = e.what();
			}
			U_LOG_W("headset connection lost: %s", e.what());
			running = false;
			return;
		}
	}
}

void session::run_worker(std::stop_token stop)
{
	while (not stop.stop_requested() and running)
	{
		auto wake = std::min({control.next, offset_est.next(), std::chrono::steady_clock::now() + 50ms});
		std::this_thread::sleep_until(wake);
		auto now = std::chrono::steady_clock::now();
		try
		{
			offset_est.request_sample(now, cnx);
			if (control.advance(now))
				control.resolve(frame_duration, latency.load());
		}
		catch (const std::exception & e)
		{
			U_LOG_E("worker: %s", e.what());
		}
	}
}

std::pair<XrTime, wv::tracked_views> session::views(XrTime at_ns)
{
	// wivrn_hmd::get_view_poses
	XrTime now = os_monotonic_get_ns();
	XrTime target = std::min<XrTime>(now + wv::max_extrapolation_ns, at_ns);
	auto res = head.get_at(target);
	control.add_request(device_id::HEAD, now, at_ns, res.first);
	if (want_gaze)
		pose(device_id::EYE_GAZE, at_ns); // files the gaze request (pose_list), as foveation does
	if (want_hands) {
		control.add_request(device_id::LEFT_HAND, now, at_ns, res.first);
		control.add_request(device_id::RIGHT_HAND, now, at_ns, res.first);
	}
	return res;
}

std::pair<XrTime, xrt_space_relation> session::pose(device_id device, XrTime at_ns)
{
	// wivrn_controller::get_tracked_pose
	auto it = poses.find(device);
	if (it == poses.end())
		return {0, XRT_SPACE_RELATION_ZERO};
	XrTime now = os_monotonic_get_ns();
	XrTime target = std::min<XrTime>(now + wv::max_extrapolation_ns, at_ns);
	auto [produced, relation, source] = it->second->get_pose_at(target);
	control.add_request(source, now, at_ns, produced);
	return {produced, relation};
}

std::map<device_id, wv::from_headset::inputs::input_value> session::inputs()
{
	std::lock_guard lock(mutex);
	return input_values;
}

void session::on_feedback(std::function<void(const wv::from_headset::feedback &, const wv::clock_offset &)> f)
{
	std::lock_guard lock(mutex);
	feedback_cb = std::move(f);
}

void session::on_tracking(std::function<void(const wv::from_headset::tracking &)> f)
{
	std::lock_guard lock(mutex);
	tracking_cb = std::move(f);
}

session::stats session::get_stats()
{
	std::lock_guard lock(mutex);
	return st;
}

void session::operator()(wv::from_headset::tracking && tracking)
{
	// wivrn_session::operator()(from_headset::tracking &&)
	auto offset = offset_est.get_offset();
	if (offset)
	{
		XrDuration l = os_monotonic_get_ns() - offset.from_headset(tracking.production_timestamp);
		latency = XrDuration(std::lerp(double(latency.load()), double(l), 0.1));
	}
	head.update_tracking(tracking, offset);
	for (auto & [id, list]: poses)
		list->update_tracking(tracking, offset);

	bool gaze = false;
	for (const auto & p: tracking.device_poses)
		gaze |= p.device == wv::device_id::EYE_GAZE && (p.flags & wv::from_headset::orientation_valid);
	std::function<void(const wv::from_headset::tracking &)> cb;
	{
		std::lock_guard lock(mutex);
		st.tracking++;
		if (gaze && st.gaze++ == 0)
			U_LOG_I("eye gaze: first gaze pose from the headset");
		cb = tracking_cb;
	}
	if (cb)
		cb(tracking);
}

void session::operator()(wv::from_headset::hand_tracking && h)
{
	std::lock_guard lock(mutex);
	if (h.joints && st.hands++ == 0)
		U_LOG_I("hand tracking: first hand joints from the headset (%s)",
		        h.hand == wv::from_headset::hand_tracking::left ? "left" : "right");
}

void session::operator()(wv::from_headset::timesync_response && timesync)
{
	offset_est.add_sample(timesync);
	std::lock_guard lock(mutex);
	st.timesync++;
	if (not st.first_stable_offset_ns and offset_est.get_offset())
		st.first_stable_offset_ns = os_monotonic_get_ns();
}

void session::operator()(wv::from_headset::inputs && in)
{
	std::lock_guard lock(mutex);
	st.inputs++;
	for (const auto & v: in.values)
		input_values[v.id] = v;
}

void session::operator()(wv::from_headset::feedback && f)
{
	std::function<void(const wv::from_headset::feedback &, const wv::clock_offset &)> cb;
	{
		std::lock_guard lock(mutex);
		st.feedback++;
		cb = feedback_cb;
	}
	auto o = offset_est.get_offset();
	if (cb and o)
		cb(f, o);
}
} // namespace gv::wivrn_remote
