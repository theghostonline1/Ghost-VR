// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// One headset connection of the PS5 WiVRn server: the handshake (protocol
// check, PIN pairing, AES keys), the control (TCP) and stream (UDP) sockets,
// and the headset's info packet.
//
// Adapted from WiVRn v26.9 server/driver/wivrn_connection.{h,cpp}
// (GPL-3.0, Copyright the WiVRn authors). The handshake order and the crypto
// state machine are kept as WiVRn has them; what changed: no Monado IPC socket
// in the polls, the paired-headset list comes from gv::wivrn_remote::key_store,
// and the stream socket can be IPv4 only (the PS5 build sets GV_WIVRN_PS5).
#pragma once

#include "gv_keys.h"
#include "wivrn_packets.h"
#include "wivrn_sockets.h"

#include <atomic>
#include <chrono>
#include <functional>
#include <optional>
#include <poll.h>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <system_error>

namespace gv::wivrn_remote
{
using namespace ::wivrn;

class incorrect_pin : public std::runtime_error
{
public:
	incorrect_pin() :
	        std::runtime_error("Incorrect PIN") {}
};

// A headset the console doesn't know, while pairing is closed.
class pairing_closed : public std::runtime_error
{
public:
	pairing_closed() :
	        std::runtime_error("Client not known and pairing is disabled") {}
};

// A client speaking another protocol version (another WiVRn or Ghost VR Wireless build).
class incompatible_version : public std::runtime_error
{
public:
	incompatible_version() :
	        std::runtime_error("Incompatible protocol version") {}
};

enum class encryption_state
{
	disabled, // no keys, no pairing (bring-up only)
	enabled,  // only headsets already paired
	pairing,  // unknown headsets may pair with the PIN
};

struct connection_options
{
	encryption_state state = encryption_state::pairing;
	std::string pin;          // six digits, shown on the PS5 while pairing
	bool tcp_only = false;    // no UDP stream socket
	key_store * keys = nullptr;
	// Set as soon as the headset sends its name (before pairing can fail).
	std::string * peer_name = nullptr;
	// Called while waiting, at least every 100 ms (UI updates, cancel checks).
	std::function<void()> tick = [] {};
};

class connection
{
	typed_socket<TCP, from_headset::packets, to_headset::packets> control;
	typed_socket<UDP, from_headset::packets, to_headset::packets> stream;
	std::atomic<bool> active = false;
	from_headset::headset_info_packet info_packet;
	std::string headset_name;
	bool newly_paired = false;

	void init(std::stop_token stop_token, const connection_options & options);

public:
	connection(std::stop_token stop_token, const connection_options & options, TCP && tcp);
	connection(const connection &) = delete;
	connection & operator=(const connection &) = delete;

	bool has_stream() const { return stream; }
	bool is_active() const { return active; }
	bool paired_now() const { return newly_paired; }
	const std::string & name() const { return headset_name; }
	const from_headset::headset_info_packet & info() const { return info_packet; }

	void shutdown();

	template <typename T>
	void send_control(T && packet)
	{
		try
		{
			if (active)
				control.send(std::forward<T>(packet));
		}
		catch (...)
		{
			active = false;
			throw;
		}
	}

	template <typename T>
	void send_stream(T && packet)
	{
		try
		{
			if (active)
			{
				if (stream)
					stream.send(std::forward<T>(packet));
				else
					control.send(std::forward<T>(packet));
			}
		}
		catch (...)
		{
			active = false;
			throw;
		}
	}

	// Feeds every packet from either socket to visitor; waits up to timeout ms.
	template <typename T>
	int poll(T && visitor, int timeout)
	{
		pollfd fds[2] = {};
		fds[0].events = POLLIN;
		fds[0].fd = stream.get_fd();
		fds[1].events = POLLIN;
		fds[1].fd = control.get_fd();

		while (auto packet = stream.receive_pending())
			std::visit(std::forward<T>(visitor), std::move(*packet));
		while (auto packet = control.receive_pending())
			std::visit(std::forward<T>(visitor), std::move(*packet));

		int r = ::poll(fds, std::size(fds), timeout);
		if (r < 0)
			throw std::system_error(errno, std::system_category());

		if (fds[0].revents & (POLLHUP | POLLERR))
			throw std::runtime_error("Error on stream socket");
		if (fds[1].revents & (POLLHUP | POLLERR))
			throw std::runtime_error("Error on control socket");

		if (fds[0].revents & POLLIN)
		{
			auto packet = stream.receive();
			if (packet)
				std::visit(std::forward<T>(visitor), std::move(*packet));
		}
		if (fds[1].revents & POLLIN)
		{
			auto packet = control.receive();
			if (packet)
				std::visit(std::forward<T>(visitor), std::move(*packet));
		}
		return r;
	}
};
} // namespace gv::wivrn_remote
