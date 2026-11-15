// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// Announces a WiVRn server on the LAN for N seconds (default 10), as the PS5
// server will: mdns_announce [seconds] [instance]. Check it with
//   dns-sd -B _wivrn._tcp   and   dns-sd -L <instance> _wivrn._tcp
#include "gv_mdns.h"
#include "protocol_version.h"

#include <arpa/inet.h>
#include <chrono>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <thread>

int main(int argc, char ** argv)
{
	using namespace gv::wivrn_remote;
	int seconds = argc > 1 ? std::atoi(argv[1]) : 10;
	char proto[17];
	std::snprintf(proto, sizeof proto, "%016" PRIx64, wivrn::protocol_version);
	mdns_publisher::options o{
	        .instance = argc > 2 ? argv[2] : "GhostVR-Mac",
	        .hostname = "ghostvr-mac",
	        .port = 9757,
	        .address = primary_ipv4(),
	        .txt = {{"protocol", proto}, {"version", "v26.9"}, {"cookie", "ghostvr-mac-test"}},
	};
	char ip[INET_ADDRSTRLEN];
	inet_ntop(AF_INET, &o.address, ip, sizeof ip);
	mdns_publisher p(o);
	std::printf("mdns: %s on %s:%u protocol=%s, %s\n", o.instance.c_str(), ip, o.port, proto, p.running() ? "running" : "FAILED to open :5353");
	std::fflush(stdout);
	std::this_thread::sleep_for(std::chrono::seconds(seconds));
	std::printf("mdns: answered %llu queries\n", (unsigned long long)p.answers_sent());
	return p.running() ? 0 : 1;
}
