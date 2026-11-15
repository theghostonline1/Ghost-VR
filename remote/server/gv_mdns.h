// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// Announces the PS5 WiVRn server on the local network the way WiVRn's Avahi
// publisher does (server/main.cpp): service "_wivrn._tcp.local." on the
// server port, TXT protocol=<16 hex digits> version=<release> cookie=<id>.
// A headset's lobby lists only servers whose cookie and protocol it can read
// (client/scenes/lobby.cpp), and WIVRN_AUTOCONNECT makes it connect to the
// first compatible one. Uses mjansson's mdns.h (public domain), the library
// the WiVRn client discovers with.
#pragma once

#include <atomic>
#include <cstdint>
#include <map>
#include <mutex>
#include <netinet/in.h>
#include <string>
#include <thread>

namespace gv::wivrn_remote
{
class mdns_publisher
{
public:
	struct options
	{
		std::string instance; // shown in the headset's list, e.g. "PS5"
		std::string hostname; // without ".local."
		uint16_t port = 9757;
		in_addr address{};    // IPv4 the headset should connect to
		std::map<std::string, std::string> txt;
	};

	explicit mdns_publisher(options opts);
	~mdns_publisher();
	mdns_publisher(const mdns_publisher &) = delete;
	mdns_publisher & operator=(const mdns_publisher &) = delete;

	bool running() const { return started; }
	uint64_t answers_sent() const { return answers; }
	// what the network asked: every mDNS question that reached the PS5, the ones for WiVRn's service
	// (a headset looking for servers asks for "_wivrn._tcp.local."), and who asked that last
	uint64_t questions_heard() const { return questions; }
	uint64_t wivrn_questions() const { return ours; }
	std::string last_asker() const
	{
		std::lock_guard lock(who_m);
		return asker;
	}

private:
	options opts;
	std::string service = "_wivrn._tcp.local.";
	std::string instance_name; // "<instance>._wivrn._tcp.local."
	std::string host_name;     // "<hostname>.local."
	int sock = -1;
	std::atomic<bool> started = false;
	std::atomic<bool> stop = false;
	std::atomic<uint64_t> answers = 0;
	std::atomic<uint64_t> questions = 0, ours = 0;
	mutable std::mutex who_m;
	std::string asker;
	std::thread thread;

	void run();

public:
	// mdns.h callback trampoline (public so the C callback can reach it)
	int on_record(int sock, const struct sockaddr * from, size_t addrlen, int entry, uint16_t query_id, uint16_t rtype,
	              uint16_t rclass, const void * data, size_t size, size_t name_offset);
};

// The IPv4 address of the interface that routes to the LAN (the one a UDP
// "connect" to a private address picks); INADDR_ANY if there is none.
in_addr primary_ipv4();
} // namespace gv::wivrn_remote
