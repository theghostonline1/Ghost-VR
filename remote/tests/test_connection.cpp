// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// Connection tests for the PS5 WiVRn server, on the Mac over loopback.
// The client side follows WiVRn v26.9 client/wivrn_client.cpp handshake()
// step by step (same packets, same order, same key/IV pairing), with the
// headset values of a Quest 3. Scenarios: no encryption, PIN pairing, already
// paired, wrong PIN, pairing disabled, protocol mismatch, and encrypted
// traffic on both sockets afterwards.
#include "gv_connection.h"
#include "gv_wivrn_compat.h"
#include "protocol_version.h"
#include "secrets.h"
#include "smp.h"

#include <arpa/inet.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <future>
#include <netinet/in.h>
#include <poll.h>
#include <string>
#include <thread>
#include <unistd.h>

using namespace std::chrono_literals;
using namespace gv::wivrn_remote;
namespace wv = ::wivrn;

static int g_failures = 0;
#define CHECK(cond)                                                              \
	do                                                                           \
	{                                                                            \
		if (!(cond))                                                             \
		{                                                                        \
			std::printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
			g_failures++;                                                        \
		}                                                                        \
	} while (0)

// ---- a headless client, following client/wivrn_client.cpp --------------------

struct test_client
{
	wv::typed_socket<wv::TCP, wv::to_headset::packets, wv::from_headset::packets> control;
	wv::typed_socket<wv::UDP, wv::to_headset::packets, wv::from_headset::packets> stream{-1};

	explicit test_client(sockaddr_in6 address) :
	        control(address) {}

	template <typename T>
	void send_control(T && packet) { control.send(std::forward<T>(packet)); }

	template <typename T>
	void send_stream(T && packet)
	{
		if (stream)
			stream.send(std::forward<T>(packet));
		else
			control.send(std::forward<T>(packet));
	}

	wv::to_headset::packets receive_control(std::chrono::milliseconds timeout)
	{
		auto end = std::chrono::steady_clock::now() + timeout;
		pollfd fds{.fd = control.get_fd(), .events = POLLIN};
		while (true)
		{
			if (auto p = control.receive_pending())
				return std::move(*p);
			if (::poll(&fds, 1, 100) > 0 && (fds.revents & POLLIN))
				if (auto p = control.receive())
					return std::move(*p);
			if (std::chrono::steady_clock::now() >= end)
				throw std::runtime_error("Timeout");
		}
	}

	// Next packet from either socket, or nothing after timeout.
	std::optional<wv::to_headset::packets> poll_any(std::chrono::milliseconds timeout)
	{
		if (stream)
			if (auto p = stream.receive_pending())
				return p;
		if (auto p = control.receive_pending())
			return p;
		pollfd fds[2] = {{.fd = stream.get_fd(), .events = POLLIN}, {.fd = control.get_fd(), .events = POLLIN}};
		if (::poll(fds, 2, timeout.count()) <= 0)
			return std::nullopt;
		if (fds[0].revents & POLLIN)
			if (auto p = stream.receive())
				return p;
		if (fds[1].revents & POLLIN)
			if (auto p = control.receive())
				return p;
		return std::nullopt;
	}

	// The real client's handshake(); protocol_version can be overridden for the mismatch test.
	void handshake(sockaddr_in6 address, crypto::key & headset_keypair, const std::string & pin_typed,
	               uint64_t protocol_version = wv::protocol_version)
	{
		send_control(wv::from_headset::crypto_handshake{
		        .protocol_version = protocol_version,
		        .public_key = headset_keypair.public_key(),
		        .name = "Meta Quest 3",
		});

		auto ch = std::get<wv::to_headset::crypto_handshake>(receive_control(10s));

		std::string pin = "000000";
		switch (ch.state)
		{
			case wv::to_headset::crypto_handshake::crypto_state::encryption_disabled: {
				send_control(wv::from_headset::crypto_handshake{});
				wv::to_headset::handshake h{std::get<wv::to_headset::handshake>(receive_control(10s))};
				if (h.stream_port > 0)
				{
					stream = decltype(stream)();
					address.sin6_port = htons(h.stream_port);
					stream.connect(address);
					stream.set_receive_buffer_size(1024 * 1024 * 5);
				}
				break;
			}

			case wv::to_headset::crypto_handshake::crypto_state::pin_needed: {
				pin = pin_typed;
				crypto::smp pin_check;
				auto msg1 = pin_check.step1(pin);
				send_control(wv::from_headset::pin_check_1{msg1});
				auto msg2 = std::get<wv::to_headset::pin_check_2>(receive_control(10s)).message;
				auto msg3 = pin_check.step3(msg2);
				send_control(wv::from_headset::pin_check_3{msg3});
				auto msg4 = std::get<wv::to_headset::pin_check_4>(receive_control(10s)).message;
				if (not pin_check.step5(msg4))
					throw std::runtime_error("Incorrect PIN");
			}
				[[fallthrough]];

			case wv::to_headset::crypto_handshake::crypto_state::client_already_paired: {
				crypto::key server_key = crypto::key::from_public_key(ch.public_key);
				secrets s{headset_keypair, server_key, pin};
				control.set_aes_key_and_ivs(s.control_key, s.control_iv_to_headset, s.control_iv_from_headset);

				send_control(wv::from_headset::crypto_handshake{});

				wv::to_headset::handshake h{std::get<wv::to_headset::handshake>(receive_control(10s))};
				if (h.stream_port > 0)
				{
					stream = decltype(stream)();
					stream.set_aes_key_and_ivs(s.stream_key, s.stream_iv_header_to_headset, s.stream_iv_header_from_headset);
					address.sin6_port = htons(h.stream_port);
					stream.connect(address);
					stream.set_receive_buffer_size(1024 * 1024 * 5);
				}
				break;
			}

			case wv::to_headset::crypto_handshake::crypto_state::pairing_disabled:
				throw std::runtime_error("Pairing is disabled on server");

			case wv::to_headset::crypto_handshake::crypto_state::incompatible_version:
				throw std::runtime_error("Incompatible server version");
		}

		send_stream(wv::from_headset::handshake{});

		// Wait for the second handshake, resending ours on UDP (it can be lost there).
		auto timeout = std::chrono::steady_clock::now() + 10s;
		while (true)
		{
			if (auto p = poll_any(100ms))
				if (std::holds_alternative<wv::to_headset::handshake>(*p))
					return;
			if (std::chrono::steady_clock::now() >= timeout)
				throw std::runtime_error("Timeout");
			if (stream)
				stream.send(wv::from_headset::handshake{});
		}
	}
};

// Quest 3 values, as WiVRn's client would report them on that headset.
static wv::from_headset::headset_info_packet quest3_info()
{
	wv::from_headset::headset_info_packet info{};
	info.render_eye_width = 2064;
	info.render_eye_height = 2208;
	info.stream_eye_width = 2064;
	info.stream_eye_height = 2208;
	info.available_refresh_rates = {72.f, 80.f, 90.f, 120.f};
	info.settings.preferred_refresh_rate = 120.f;
	info.settings.minimum_refresh_rate = 72.f;
	info.settings.fps_divider = 2;
	info.settings.bitrate_bps = 100'000'000;
	info.speaker = wv::from_headset::headset_info_packet::audio_description{.num_channels = 2, .sample_rate = 48000};
	info.microphone = wv::from_headset::headset_info_packet::audio_description{.num_channels = 1, .sample_rate = 48000};
	info.fov[0] = {-0.890f, 0.733f, 0.855f, -0.855f};
	info.fov[1] = {-0.733f, 0.890f, 0.855f, -0.855f};
	info.hand_tracking = true;
	info.supported_codecs = {wv::video_codec::h265, wv::video_codec::h264, wv::video_codec::av1};
	info.system_name = "Meta Quest 3";
	info.language = "en";
	info.country = "GB";
	return info;
}

// ---- server side ---------------------------------------------------------------

struct listener
{
	wv::TCPListener tcp;
	int port = 0;

	listener() :
	        tcp(0)
	{
		sockaddr_in6 a{};
		socklen_t len = sizeof a;
		getsockname(tcp.get_fd(), (sockaddr *)&a, &len);
		port = ntohs(a.sin6_port);
	}
};

static sockaddr_in6 loopback(int port)
{
	sockaddr_in6 a{};
	a.sin6_family = AF_INET6;
	// 127.0.0.1 as WiVRn's IPv6 sockets see it: a headset reaches the PS5 over
	// IPv4, and the server's sockets are IPv4 underneath (GV_WIVRN_V4_SOCKETS).
	a.sin6_addr.s6_addr[10] = 0xff;
	a.sin6_addr.s6_addr[11] = 0xff;
	a.sin6_addr.s6_addr[12] = 127;
	a.sin6_addr.s6_addr[15] = 1;
	a.sin6_port = htons(port);
	return a;
}

struct server_result
{
	bool ok = false;
	std::string error;
	bool paired_now = false;
	std::string name;
	uint16_t eye_width = 0;
	float refresh = 0;
	uint32_t fps_divider = 0;
	bool got_tracking = false;
};

// Accepts one connection; on success sends a haptics packet on the stream and a
// stream description on control, then waits for one tracking packet.
static server_result serve_one(listener & l, connection_options opts)
{
	server_result r;
	try
	{
		auto [tcp, addr] = l.tcp.accept();
		std::stop_source stop;
		connection c(stop.get_token(), opts, std::move(tcp));
		r.paired_now = c.paired_now();
		r.name = c.name();
		r.eye_width = c.info().render_eye_width;
		r.refresh = c.info().settings.preferred_refresh_rate;
		r.fps_divider = c.info().settings.fps_divider;
		c.send_control(wv::to_headset::video_stream_description{
		        .width = 1920,
		        .height = 1080,
		        .codec = {wv::video_codec::h264, wv::video_codec::h264, wv::video_codec::raw},
		        .frame_rate = 60.f,
		        .refresh_rate = 120.f,
		});
		c.send_stream(wv::to_headset::haptics{.id = wv::device_id::LEFT_CONTROLLER_HAPTIC, .duration = std::chrono::nanoseconds(20'000'000), .frequency = 160.f, .amplitude = 0.5f});
		auto end = std::chrono::steady_clock::now() + 3s;
		while (!r.got_tracking && std::chrono::steady_clock::now() < end)
			c.poll([&](auto && p) {
				if constexpr (std::is_same_v<std::remove_cvref_t<decltype(p)>, wv::from_headset::tracking>)
					r.got_tracking = true;
			},
			       100);
		r.ok = true;
	}
	catch (std::exception & e)
	{
		r.error = e.what();
	}
	return r;
}

struct client_result
{
	bool ok = false;
	std::string error;
	bool got_description = false;
	bool got_haptics_on_stream = false;
	uint32_t description_width = 0;
};

static client_result run_client(int port, crypto::key & key, const std::string & pin, uint64_t version = wv::protocol_version)
{
	client_result r;
	try
	{
		test_client c(loopback(port));
		c.handshake(loopback(port), key, pin, version);
		c.send_control(quest3_info());
		auto end = std::chrono::steady_clock::now() + 3s;
		while ((!r.got_description || !r.got_haptics_on_stream) && std::chrono::steady_clock::now() < end)
		{
			if (auto p = c.poll_any(100ms))
			{
				if (auto * d = std::get_if<wv::to_headset::video_stream_description>(&*p))
				{
					r.got_description = true;
					r.description_width = d->width;
				}
				if (std::holds_alternative<wv::to_headset::haptics>(*p))
					r.got_haptics_on_stream = true;
			}
		}
		wv::from_headset::tracking t{};
		t.production_timestamp = 1;
		t.timestamp = 2;
		c.send_stream(std::move(t));
		r.ok = true;
		std::this_thread::sleep_for(300ms); // let the server read before the sockets close
	}
	catch (std::exception & e)
	{
		r.error = e.what();
	}
	return r;
}

static std::pair<server_result, client_result> run(connection_options opts, crypto::key & key, const std::string & pin,
                                                   uint64_t version = wv::protocol_version)
{
	listener l;
	auto srv = std::async(std::launch::async, [&] { return serve_one(l, opts); });
	auto cli = run_client(l.port, key, pin, version);
	return {srv.get(), cli};
}

int main()
{
	gv_wivrn_ignore_sigpipe();
	std::printf("protocol_version %016llx\n", (unsigned long long)wv::protocol_version);

	const char * tmp = getenv("TMPDIR");
	std::string keys_path = std::string(tmp ? tmp : "/tmp") + "/gv_wivrn_test_known_keys";
	std::remove(keys_path.c_str());
	key_store keys(keys_path);
	crypto::key quest = crypto::key::generate_x448_keypair();

	{
		std::puts("encryption disabled");
		auto [s, c] = run({.state = encryption_state::disabled, .pin = "", .keys = &keys}, quest, "");
		CHECK(s.ok && c.ok);
		CHECK(s.name == "Meta Quest 3" && s.eye_width == 2064 && s.refresh == 120.f && s.fps_divider == 2);
		CHECK(c.got_description && c.description_width == 1920);
		CHECK(c.got_haptics_on_stream);
		CHECK(s.got_tracking);
		CHECK(keys.load().empty());
		if (!s.ok || !c.ok)
			std::printf("  server: %s / client: %s\n", s.error.c_str(), c.error.c_str());
	}
	{
		std::puts("pairing, right PIN");
		auto [s, c] = run({.state = encryption_state::pairing, .pin = "482913", .keys = &keys}, quest, "482913");
		CHECK(s.ok && c.ok);
		CHECK(s.paired_now);
		CHECK(c.got_description && c.got_haptics_on_stream && s.got_tracking);
		CHECK(keys.load().size() == 1 && keys.load()[0].name == "Meta Quest 3");
		if (!s.ok || !c.ok)
			std::printf("  server: %s / client: %s\n", s.error.c_str(), c.error.c_str());
	}
	{
		std::puts("already paired (no PIN typed)");
		auto [s, c] = run({.state = encryption_state::enabled, .pin = "999999", .keys = &keys}, quest, "");
		CHECK(s.ok && c.ok);
		CHECK(!s.paired_now);
		CHECK(c.got_description && c.got_haptics_on_stream && s.got_tracking);
		if (!s.ok || !c.ok)
			std::printf("  server: %s / client: %s\n", s.error.c_str(), c.error.c_str());
	}
	{
		std::puts("wrong PIN");
		crypto::key other = crypto::key::generate_x448_keypair();
		auto [s, c] = run({.state = encryption_state::pairing, .pin = "111111", .keys = &keys}, other, "222222");
		CHECK(!s.ok && s.error == "Incorrect PIN");
		CHECK(!c.ok && c.error == "Incorrect PIN");
		CHECK(keys.load().size() == 1);
	}
	{
		std::puts("pairing disabled, unknown headset");
		crypto::key other = crypto::key::generate_x448_keypair();
		auto [s, c] = run({.state = encryption_state::enabled, .pin = "", .keys = &keys}, other, "");
		CHECK(!s.ok && !c.ok && c.error == "Pairing is disabled on server");
	}
	{
		std::puts("protocol mismatch");
		auto [s, c] = run({.state = encryption_state::pairing, .pin = "123456", .keys = &keys}, quest, "", wv::protocol_version + 1);
		CHECK(!s.ok && s.error == "Incompatible protocol version");
		CHECK(!c.ok && c.error == "Incompatible server version");
	}

	std::remove(keys_path.c_str());
	std::printf(g_failures ? "FAILED: %d\n" : "all connection tests passed\n", g_failures);
	return g_failures ? 1 : 0;
}
