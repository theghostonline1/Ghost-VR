// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// Adapted from WiVRn v26.9 server/driver/wivrn_connection.cpp (GPL-3.0,
// Copyright the WiVRn authors). See gv_connection.h for what changed.
#include "gv_connection.h"

#include "protocol_version.h"
#include "secrets.h"
#include "smp.h"

#include <algorithm>
#include <arpa/inet.h>
#include <cstring>
#include <sys/socket.h>
#include <variant>

using namespace std::chrono_literals;

namespace gv::wivrn_remote
{
namespace
{
// Whether a datagram's sender is the headset on the control socket. On BSD
// (macOS, and the PS5's FreeBSD-based libc) an AF_INET6 socket bound to a
// v4-mapped address (the stream socket takes the control socket's address)
// reports IPv4 senders as a plain sockaddr_in, not as ::ffff:a.b.c.d the way
// Linux does, so WiVRn's sin6_addr compare dropped the real client's stream
// handshake. sin_port and sin6_port sit at the same offset in both.
bool same_host(const sockaddr_in6 & peer, const sockaddr_in6 & client)
{
	if (peer.sin6_family == AF_INET)
	{
		const auto & v4 = reinterpret_cast<const sockaddr_in &>(peer);
		return IN6_IS_ADDR_V4MAPPED(&client.sin6_addr) and memcmp(&client.sin6_addr.s6_addr[12], &v4.sin_addr, 4) == 0;
	}
	return memcmp(&peer.sin6_addr, &client.sin6_addr, sizeof(peer.sin6_addr)) == 0;
}
} // namespace

connection::connection(std::stop_token stop_token, const connection_options & options, TCP && tcp) :
        control(std::move(tcp)),
        stream(-1)
{
	init(stop_token, options);
}

void connection::init(std::stop_token stop_token, const connection_options & options)
{
	active = false;

	sockaddr_in6 server_address{};
	socklen_t len = sizeof(server_address);
	if (getsockname(control.get_fd(), (sockaddr *)&server_address, &len) < 0)
		throw std::system_error(errno, std::system_category(), "Cannot get socket port");
	int port = ntohs(server_address.sin6_port);

	sockaddr_in6 client_address{};
	len = sizeof(client_address);
	if (getpeername(control.get_fd(), (sockaddr *)&client_address, &len) < 0)
		throw std::system_error(errno, std::system_category(), "Cannot get client address");

	if (options.tcp_only)
	{
		port = -1;
	}
	else
	{
		stream = decltype(stream)();
		stream.bind(server_address);
	}

	// Returns the packet and the client's stream port (stream socket) or -1 (control socket).
	auto receive = [&](std::optional<std::chrono::seconds> timeout = std::nullopt, bool allow_stream_socket = false) {
		std::chrono::steady_clock::time_point timeout_abs{};
		if (timeout)
			timeout_abs = std::chrono::steady_clock::now() + *timeout;

		while (true)
		{
			if (stop_token.stop_requested())
				throw std::runtime_error("Connection cancelled");

			options.tick();

			pollfd fds[2] = {};
			if (allow_stream_socket)
			{
				fds[0].events = POLLIN;
				fds[0].fd = stream.get_fd();
			}
			else
			{
				fds[0].fd = -1;
			}
			fds[1].events = POLLIN;
			fds[1].fd = control.get_fd();

			int r = ::poll(fds, std::size(fds), 100);
			if (r < 0)
				throw std::system_error(errno, std::system_category());

			if (allow_stream_socket and (fds[0].revents & (POLLHUP | POLLERR)))
				throw std::runtime_error("Error on stream socket");
			if (fds[1].revents & (POLLHUP | POLLERR))
				throw std::runtime_error("Error on control socket");

			if (allow_stream_socket and (fds[0].revents & POLLIN))
			{
				auto [raw_packet, peer_addr] = stream.receive_from_raw();

				// Ignore packets sent from the wrong address
				if (same_host(peer_addr, client_address))
					return std::make_pair(raw_packet.deserialize<from_headset::packets>(), (int)ntohs(peer_addr.sin6_port));
			}

			if (fds[1].revents & POLLIN)
			{
				std::optional<from_headset::packets> packet = control.receive();
				if (packet)
					return std::make_pair(std::move(*packet), -1);
			}

			if (timeout and std::chrono::steady_clock::now() > timeout_abs)
				throw std::runtime_error("No handshake received from client");
		}
	};

	// Wait for the client's handshake
	auto crypto_handshake = std::get<from_headset::crypto_handshake>(receive(10s).first);
	headset_name = crypto_handshake.name;
	if (options.peer_name)
		*options.peer_name = headset_name;

	if (crypto_handshake.protocol_version != ::wivrn::protocol_version)
	{
		control.send(to_headset::crypto_handshake{
		        .state = to_headset::crypto_handshake::crypto_state::incompatible_version,
		});
		throw incompatible_version{};
	}

	crypto::key headset_key = crypto::key::from_public_key(crypto_handshake.public_key);
	const std::string headset_key_clean = clean_key(crypto_handshake.public_key);
	bool is_public_key_known = options.keys and options.keys->contains(headset_key_clean);

	switch (options.state)
	{
		case encryption_state::disabled:
			// Encryption and authentication are disabled
			control.send(to_headset::crypto_handshake{
			        .state = to_headset::crypto_handshake::crypto_state::encryption_disabled,
			});
			break;

		case encryption_state::enabled:
			if (not is_public_key_known)
			{
				control.send(to_headset::crypto_handshake{
				        .state = to_headset::crypto_handshake::crypto_state::pairing_disabled,
				});
				throw pairing_closed{};
			}
			[[fallthrough]];

		case encryption_state::pairing: {
			// Ephemeral key pair, only for exchanging the AES keys
			crypto::key server_key = crypto::key::generate_x448_keypair();

			control.send(to_headset::crypto_handshake{
			        .public_key = server_key.public_key(),
			        .state = is_public_key_known
			                         ? to_headset::crypto_handshake::crypto_state::client_already_paired
			                         : to_headset::crypto_handshake::crypto_state::pin_needed,
			});

			if (not is_public_key_known)
			{
				try
				{
					crypto::smp pin_check;

					auto msg1 = std::get<from_headset::pin_check_1>(receive(2min).first).message;
					auto msg2 = pin_check.step2(msg1, options.pin);
					control.send(to_headset::pin_check_2{msg2});

					auto msg3 = std::get<from_headset::pin_check_3>(receive(10s).first).message;
					auto [msg4, pin_match] = pin_check.step4(msg3);
					control.send(to_headset::pin_check_4{msg4});

					if (not pin_match)
						throw incorrect_pin{};
				}
				catch (crypto::smp_cheated &)
				{
					throw std::runtime_error("Unable to check PIN");
				}
			}

			secrets s{server_key, headset_key, is_public_key_known ? "000000" : options.pin};
			control.set_aes_key_and_ivs(s.control_key, s.control_iv_from_headset, s.control_iv_to_headset);
			stream.set_aes_key_and_ivs(s.stream_key, s.stream_iv_header_from_headset, s.stream_iv_header_to_headset);
			break;
		}
	}

	// Wait for confirmation that the client has set up encryption
	if (not std::holds_alternative<from_headset::crypto_handshake>(receive().first))
		throw std::runtime_error("No handshake received from client");

	control.send(to_headset::handshake{.stream_port = port});

	auto [stream_handshake, client_port] = receive(10s, true);

	if (not std::holds_alternative<from_headset::handshake>(stream_handshake))
		throw std::runtime_error("No handshake received from client");

	if (client_port >= 0)
	{
		client_address.sin6_port = htons(client_port);
		stream.connect(client_address);
		stream.set_send_buffer_size(1024 * 1024 * 5);
	}
	else
	{
		// No stream socket
		stream = decltype(stream)(-1);
	}

	control.send(to_headset::handshake{.stream_port = port});

	info_packet = std::get<from_headset::headset_info_packet>(receive(10s).first);

	active = true;

	if (options.keys)
	{
		if (options.state == encryption_state::pairing and not is_public_key_known)
		{
			options.keys->add({.public_key = headset_key_clean, .name = crypto_handshake.name});
			newly_paired = true;
		}
		else if (options.state != encryption_state::disabled)
		{
			options.keys->touch(headset_key_clean);
		}
	}
}

void connection::shutdown()
{
	if (stream)
		::shutdown(stream.get_fd(), SHUT_RDWR);
	if (control)
		::shutdown(control.get_fd(), SHUT_RDWR);
}
} // namespace gv::wivrn_remote
