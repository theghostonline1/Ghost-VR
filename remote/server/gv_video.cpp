// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// Adapted from WiVRn v26.9 server/encoder/video_encoder.cpp (GPL-3.0,
// Copyright the WiVRn authors). See gv_video.h.
#include "gv_video.h"

#include "os/os_time.h"
#include "util/u_logging.h"
#include "wivrn_serialization.h"

#include <algorithm>
#include <chrono>
#include <limits>

using namespace std::chrono_literals;

namespace gv::wivrn_remote
{
namespace wv = ::wivrn;

video_sender::video_sender(wv::wivrn_connection & cnx, std::function<wv::clock_offset()> clock) :
        cnx(cnx),
        clock(std::move(clock))
{
	for (auto & h: idr)
		h = std::make_unique<wv::default_idr_handler>();
	thread = std::jthread([this](std::stop_token s) { run(s); });
}

video_sender::~video_sender()
{
	thread.request_stop();
	cv.notify_all();
	if (thread.joinable())
		thread.join();
}

video_sender::plan video_sender::frame_plan(uint8_t stream, uint64_t index)
{
	auto & h = *idr.at(stream);
	if (h.should_skip(index))
	{
		std::lock_guard lock(mutex);
		st[stream].skipped++;
		return plan::skip;
	}
	if (h.get_type(index) == wv::default_idr_handler::frame_type::i)
	{
		std::lock_guard lock(mutex);
		st[stream].idr_requests++;
		return plan::idr;
	}
	return plan::p;
}

void video_sender::reset()
{
	for (auto & h: idr)
		h->reset();
	std::lock_guard lock(mutex);
	for (auto & a: async)
		a = {.used = a.used};
}

bool video_sender::want_key(uint8_t stream, uint64_t index)
{
	std::lock_guard lock(mutex);
	auto & a = async.at(stream);
	a.used = true;
	if (a.state != async_idr::need_idr)
		return false;
	// Ask again if the last request brought nothing for 30 frames
	if (a.requested_at and index < a.requested_at + 30)
		return false;
	a.requested_at = index;
	st[stream].idr_requests++;
	U_LOG_D("stream %d: key frame requested at frame %llu", stream, (unsigned long long)index);
	return true;
}

bool video_sender::admit(uint8_t stream, uint64_t index, bool is_key)
{
	std::lock_guard lock(mutex);
	auto & a = async.at(stream);
	a.used = true;
	switch (a.state)
	{
		case async_idr::need_idr:
			if (not is_key)
				break;
			a.state = async_idr::wait_feedback;
			a.key_index = index;
			a.requested_at = 0;
			return true;
		case async_idr::wait_feedback:
			// Unlike WiVRn's handler (whose encoder simply doesn't encode these frames),
			// a capture encoder keeps going: the P frames after the IDR reference it and
			// each other, so they must be sent. The IDR went over the reliable socket.
			if (index > a.key_index + 100)
			{
				U_LOG_W("stream %d: IDR frame timeout", stream);
				a = {.used = true};
				if (not is_key)
					break;
				a.state = async_idr::wait_feedback;
				a.key_index = index;
			}
			return true;
		case async_idr::idr_received:
			a.state = async_idr::running;
			a.first_p = index;
			return true;
		case async_idr::running:
			return true;
	}
	st[stream].skipped++;
	return false;
}

void video_sender::push(encoded_frame && f)
{
	std::unique_lock lock(mutex);
	cv.wait(lock, [&] {
		return thread.get_stop_token().stop_requested() or
		       std::ranges::count(pending, f.stream, &encoded_frame::stream) < ptrdiff_t(max_pending);
	});
	pending.push_back(std::move(f));
	cv.notify_all();
}

void video_sender::wait_idle()
{
	std::unique_lock lock(mutex);
	cv.wait_for(lock, 2s, [&] { return pending.empty(); });
}

void video_sender::dump_to(const std::string & prefix, wv::video_codec codec)
{
	std::lock_guard lock(mutex);
	for (int i = 0; i < max_streams; i++)
		dumps[i].open(prefix + "-" + std::to_string(i) + (codec == wv::video_codec::h265 ? ".h265" : ".h264"), std::ios::binary);
}

void video_sender::run(std::stop_token stop)
{
	// WiVRn's video_encoder::sender: one thread sends every frame, in order.
	while (not stop.stop_requested())
	{
		encoded_frame f;
		{
			std::unique_lock lock(mutex);
			if (pending.empty())
				cv.wait_for(lock, 100ms);
			if (pending.empty())
				continue;
			f = std::move(pending.front());
			pending.pop_front();
		}
		send(f);
		cv.notify_all();
	}
}

void video_sender::send(const encoded_frame & f)
{
	// video_encoder::encode() + SendData(span, end_of_frame = true, control = idr)
	const wv::clock_offset o = clock();
	shard_t shard;
	shard.stream_item_idx = f.stream;
	shard.frame_idx = f.index;
	shard.shard_idx = 0;
	shard.view_info = f.view_info;
	shard.timing_info.reset();

	shard_t::timing_info_t timing{
	        .encode_begin = o.to_headset(f.encode_begin),
	        .encode_end = o.to_headset(f.encode_end),
	        .send_begin = o.to_headset(os_monotonic_get_ns()),
	};

	bool control;
	{
		std::unique_lock lock(mutex);
		// prefer_control: WiVRn sends IDR frames over the reliable socket. Its encoders
		// encode nothing after an IDR until the headset confirms it, so nothing can
		// overtake it. A capture encoder (async_idr) keeps going (and sends periodic
		// IDRs), so a P frame on UDP could overtake its IDR on TCP and the headset would
		// count the IDR lost; an IDR on UDP can lose a shard, and a desktop client's
		// decoder gives up on a broken IDR. So: the IDR and every frame after it go over
		// TCP (in order) until the headset confirms the last of them, then back to UDP:
		// nothing sent later can overtake a frame TCP still carries.
		auto & a = async[f.stream];
		control = f.idr or (a.used and a.reliable_last and not a.reliable_acked);
		// An IDR on TCP read before the last UDP frames still in flight makes the
		// headset count those lost: let the previous UDP frame arrive first (its
		// feedback, a few ms on a LAN), at most 20 ms.
		if (control and f.idr and a.used and not a.udp_acked)
		{
			if (not cv.wait_for(lock, 20ms, [&] { return a.udp_acked; }))
				U_LOG_D("stream %d: IDR %llu sent without feedback for frame %llu", f.stream, (unsigned long long)f.index,
				        (unsigned long long)a.last_udp);
		}
		if (not control and a.used)
		{
			a.last_udp = f.index;
			a.udp_acked = false;
		}
		if (control and a.used)
		{
			if (f.idr)
				a.reliable_first = f.index;
			a.reliable_last = f.index;
			a.reliable_acked = false;
		}
		else if (a.used and a.reliable_first)
		{
			U_LOG_I("stream %d: frames %llu..%llu went over TCP, back to UDP at %llu", f.stream, (unsigned long long)a.reliable_first,
			        (unsigned long long)a.reliable_last, (unsigned long long)f.index);
			a.reliable_first = 0;
		}
		if (dumps[f.stream])
			dumps[f.stream].write((const char *)f.data.data(), f.data.size());
		auto & s = st[f.stream];
		s.frames++;
		s.idr_frames += f.idr;
		if (f.idr)
			last_key_sent[f.stream] = f.index;
		s.bytes += f.data.size();
		sent[f.stream][f.index % sent[f.stream].size()] = {.index = f.index, .encode_begin_hs = timing.encode_begin};
	}

	const ssize_t max_payload_size = (cnx.has_stream() and not control) ? shard_t::max_payload_size : std::numeric_limits<uint32_t>::max();
	auto data = std::span<uint8_t>(const_cast<uint8_t *>(f.data.data()), f.data.size());
	auto begin = data.begin();
	auto end = data.end();
	uint64_t shards = 0;
	while (begin != end)
	{
		const size_t payload_size = std::max<ssize_t>(0, max_payload_size - ssize_t(wv::serialized_size(shard.view_info)));
		auto next = std::min(end, begin + payload_size);
		if (next == end)
		{
			timing.send_end = o.to_headset(os_monotonic_get_ns());
			shard.timing_info = timing;
		}
		shard.payload = {begin, next};
		if (uint32_t d = drop_permille.load(); d and not control)
		{
			drop_state = drop_state * 1664525u + 1013904223u;
			if ((drop_state >> 8) % 1000 < d)
			{
				++shard.shard_idx;
				++shards;
				shard.view_info.reset();
				begin = next;
				continue;
			}
		}
		try
		{
			if (control)
				cnx.send_control(shard_t{shard});
			else
				cnx.send_stream(shard_t{shard});
		}
		catch (...)
		{
			// Ignore network errors (as WiVRn does): the connection notices on its own
		}
		++shard.shard_idx;
		++shards;
		shard.view_info.reset();
		begin = next;
	}
	std::lock_guard lock(mutex);
	st[f.stream].shards += shards;
}

void video_sender::on_feedback(const wv::from_headset::feedback & f)
{
	if (f.stream_index >= max_streams)
		return;

	std::lock_guard lock(mutex);
	auto & a = async[f.stream_index];
	if (a.used)
	{
		// The reliable stretch after an IDR ends once its last frame reached the decoder.
		if (a.reliable_last and f.frame_index >= a.reliable_last and f.sent_to_decoder)
			a.reliable_acked = true;
		// Any word on the latest UDP frame: a pending IDR may go (see send()).
		if (f.frame_index >= a.last_udp and not a.udp_acked)
		{
			a.udp_acked = true;
			cv.notify_all();
		}
		// default_idr_handler::on_feedback, for async_idr
		if (a.state == async_idr::wait_feedback and f.frame_index == a.key_index)
		{
			if (f.sent_to_decoder)
			{
				U_LOG_D("IDR frame received, stream %d", f.stream_index);
				a.state = async_idr::idr_received;
			}
			else
			{
				U_LOG_W("IDR frame dropped, stream %d", f.stream_index);
				a = {.used = true};
			}
		}
		// A frame older than the newest IDR sent doesn't need another one: that IDR resets
		// the decoder anyway (frames just before a periodic IDR can be overtaken by it).
		else if (a.state == async_idr::running and not f.sent_to_decoder and f.frame_index >= a.first_p and
		         f.frame_index >= last_key_sent[f.stream_index])
		{
			U_LOG_I("IDR frame needed on stream %d", f.stream_index);
			a = {.used = true};
		}
	}
	else
	{
		idr[f.stream_index]->on_feedback(f);
	}

	auto & s = st[f.stream_index];
	s.feedback++;
	auto & info = sent[f.stream_index][f.frame_index % sent[f.stream_index].size()];
	if (info.index != f.frame_index)
		return;
	if (not f.sent_to_decoder)
	{
		s.lost++;
		U_LOG_I("stream %d: frame %llu lost (last IDR sent: %llu)", f.stream_index, (unsigned long long)f.frame_index,
		        (unsigned long long)last_key_sent[f.stream_index]);
		return;
	}
	auto avg = [](double & a, uint64_t n, double v) { a += (v - a) / double(n); };
	if (f.received_from_decoder and not info.counted_decoded)
	{
		info.counted_decoded = true;
		s.decoded++;
		avg(s.encode_ms, s.decoded, (f.encode_end - f.encode_begin) / 1e6);
		avg(s.network_ms, s.decoded, (f.received_last_packet - f.send_begin) / 1e6);
		avg(s.decode_ms, s.decoded, (f.received_from_decoder - f.sent_to_decoder) / 1e6);
	}
	if (f.blitted and f.displayed and not info.counted_blitted)
	{
		info.counted_blitted = true;
		s.blitted++;
		avg(s.to_display_ms, s.blitted, (f.displayed - info.encode_begin_hs) / 1e6);
	}
}

video_sender::stream_stats video_sender::stats(uint8_t stream)
{
	std::lock_guard lock(mutex);
	return st.at(stream);
}
} // namespace gv::wivrn_remote
