// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
#include "gv_mdns.h"

#include "mdns.h"

#include <arpa/inet.h>
#include <cstring>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#include <vector>

namespace gv::wivrn_remote
{
namespace
{
mdns_string_t view(const std::string & s)
{
	return {s.data(), s.size()};
}

int callback(int sock, const struct sockaddr * from, size_t addrlen, mdns_entry_type_t entry, uint16_t query_id,
             uint16_t rtype, uint16_t rclass, uint32_t ttl, const void * data, size_t size, size_t name_offset,
             size_t name_length, size_t record_offset, size_t record_length, void * user_data)
{
	(void)ttl, (void)name_length, (void)record_offset, (void)record_length;
	return static_cast<mdns_publisher *>(user_data)->on_record(sock, from, addrlen, entry, query_id, rtype, rclass,
	                                                           data, size, name_offset);
}
} // namespace

in_addr primary_ipv4()
{
	in_addr result{};
	int s = socket(AF_INET, SOCK_DGRAM, 0);
	if (s < 0)
		return result;
	sockaddr_in probe{};
	probe.sin_family = AF_INET;
	probe.sin_port = htons(9);
	inet_pton(AF_INET, "192.168.0.1", &probe.sin_addr); // never sent: connect() only picks the route
	if (connect(s, (sockaddr *)&probe, sizeof probe) == 0)
	{
		sockaddr_in local{};
		socklen_t len = sizeof local;
		if (getsockname(s, (sockaddr *)&local, &len) == 0)
			result = local.sin_addr;
	}
	close(s);
	return result;
}

mdns_publisher::mdns_publisher(options o) :
        opts(std::move(o))
{
	instance_name = opts.instance + "." + service;
	host_name = opts.hostname + ".local.";

	sockaddr_in addr{};
	addr.sin_family = AF_INET;
	addr.sin_addr.s_addr = INADDR_ANY;
	addr.sin_port = htons(MDNS_PORT);
#ifdef __APPLE__
	addr.sin_len = sizeof addr;
#endif
	sock = mdns_socket_open_ipv4(&addr);
	if (sock < 0)
		return;
	started = true;
	thread = std::thread([this] { run(); });
}

mdns_publisher::~mdns_publisher()
{
	stop = true;
	if (thread.joinable())
		thread.join();
	if (sock >= 0)
		mdns_socket_close(sock);
}

void mdns_publisher::run()
{
	alignas(4) static thread_local uint8_t buffer[2048];

	mdns_record_t ptr{.name = view(service), .type = MDNS_RECORDTYPE_PTR, .data = {.ptr = {.name = view(instance_name)}}, .rclass = 0, .ttl = 0};
	mdns_record_t srv{.name = view(instance_name), .type = MDNS_RECORDTYPE_SRV,
	                  .data = {.srv = {.priority = 0, .weight = 0, .port = opts.port, .name = view(host_name)}}, .rclass = 0, .ttl = 0};
	mdns_record_t a{.name = view(host_name), .type = MDNS_RECORDTYPE_A, .data = {}, .rclass = 0, .ttl = 0};
	a.data.a.addr.sin_family = AF_INET;
	a.data.a.addr.sin_addr = opts.address;
	std::vector<mdns_record_t> txt;
	for (const auto & [k, v]: opts.txt)
	{
		mdns_record_t r{.name = view(instance_name), .type = MDNS_RECORDTYPE_TXT, .data = {}, .rclass = 0, .ttl = 0};
		r.data.txt.key = view(k);
		r.data.txt.value = view(v);
		txt.push_back(r);
	}

	auto additional = [&] {
		std::vector<mdns_record_t> v{srv, a};
		v.insert(v.end(), txt.begin(), txt.end());
		return v;
	}();

	mdns_announce_multicast(sock, buffer, sizeof buffer, ptr, nullptr, 0, additional.data(), additional.size());

	auto last_announce = std::chrono::steady_clock::now();
	while (!stop)
	{
		pollfd p{.fd = sock, .events = POLLIN, .revents = 0};
		if (poll(&p, 1, 200) > 0 && (p.revents & POLLIN))
			mdns_socket_listen(sock, buffer, sizeof buffer, callback, this);
		// Re-announce now and then, for headsets that missed it.
		if (std::chrono::steady_clock::now() - last_announce > std::chrono::seconds(5))
		{
			mdns_announce_multicast(sock, buffer, sizeof buffer, ptr, nullptr, 0, additional.data(), additional.size());
			last_announce = std::chrono::steady_clock::now();
		}
	}
	mdns_goodbye_multicast(sock, buffer, sizeof buffer, ptr, nullptr, 0, additional.data(), additional.size());
}

int mdns_publisher::on_record(int s, const struct sockaddr * from, size_t addrlen, int entry, uint16_t query_id,
                              uint16_t rtype, uint16_t rclass, const void * data, size_t size, size_t name_offset)
{
	if (entry != MDNS_ENTRYTYPE_QUESTION)
		return 0;

	char name_buf[256];
	size_t offset = name_offset;
	mdns_string_t name = mdns_string_extract(data, size, &offset, name_buf, sizeof name_buf);
	std::string q(name.str, name.length);
	questions++;
	if (q == service || q == instance_name || q == host_name)
	{
		ours++;
		char ip[INET6_ADDRSTRLEN] = "?";
		if (from && from->sa_family == AF_INET)
			inet_ntop(AF_INET, &((const sockaddr_in *)from)->sin_addr, ip, sizeof ip);
		else if (from && from->sa_family == AF_INET6)
			inet_ntop(AF_INET6, &((const sockaddr_in6 *)from)->sin6_addr, ip, sizeof ip);
		std::lock_guard lock(who_m);
		asker = ip;
	}

	alignas(4) static thread_local uint8_t buffer[2048];
	const bool unicast = (rclass & MDNS_UNICAST_RESPONSE) != 0;

	mdns_record_t ptr{.name = view(service), .type = MDNS_RECORDTYPE_PTR, .data = {.ptr = {.name = view(instance_name)}}, .rclass = 0, .ttl = 0};
	mdns_record_t srv{.name = view(instance_name), .type = MDNS_RECORDTYPE_SRV,
	                  .data = {.srv = {.priority = 0, .weight = 0, .port = opts.port, .name = view(host_name)}}, .rclass = 0, .ttl = 0};
	mdns_record_t a{.name = view(host_name), .type = MDNS_RECORDTYPE_A, .data = {}, .rclass = 0, .ttl = 0};
	a.data.a.addr.sin_family = AF_INET;
	a.data.a.addr.sin_addr = opts.address;
	std::vector<mdns_record_t> txt;
	for (const auto & [k, v]: opts.txt)
	{
		mdns_record_t r{.name = view(instance_name), .type = MDNS_RECORDTYPE_TXT, .data = {}, .rclass = 0, .ttl = 0};
		r.data.txt.key = view(k);
		r.data.txt.value = view(v);
		txt.push_back(r);
	}

	auto reply = [&](const mdns_record_t & answer, std::vector<mdns_record_t> extra) {
		int r = unicast ? mdns_query_answer_unicast(s, from, addrlen, buffer, sizeof buffer, query_id, (mdns_record_type_t)rtype,
		                                            name.str, name.length, answer, nullptr, 0, extra.data(), extra.size())
		                : mdns_query_answer_multicast(s, buffer, sizeof buffer, answer, nullptr, 0, extra.data(), extra.size());
		if (r == 0)
			answers++;
	};

	static const std::string dns_sd = "_services._dns-sd._udp.local.";
	if (q == dns_sd && (rtype == MDNS_RECORDTYPE_PTR || rtype == MDNS_RECORDTYPE_ANY))
	{
		mdns_record_t svc{.name = view(dns_sd), .type = MDNS_RECORDTYPE_PTR, .data = {.ptr = {.name = view(service)}}, .rclass = 0, .ttl = 0};
		reply(svc, {});
	}
	else if (q == service && (rtype == MDNS_RECORDTYPE_PTR || rtype == MDNS_RECORDTYPE_ANY))
	{
		std::vector<mdns_record_t> extra{srv, a};
		extra.insert(extra.end(), txt.begin(), txt.end());
		reply(ptr, extra);
	}
	else if (q == instance_name && (rtype == MDNS_RECORDTYPE_SRV || rtype == MDNS_RECORDTYPE_ANY))
	{
		std::vector<mdns_record_t> extra{a};
		extra.insert(extra.end(), txt.begin(), txt.end());
		reply(srv, extra);
	}
	else if (q == instance_name && rtype == MDNS_RECORDTYPE_TXT && !txt.empty())
	{
		std::vector<mdns_record_t> extra(txt.begin() + 1, txt.end());
		reply(txt.front(), extra);
	}
	else if (q == host_name && (rtype == MDNS_RECORDTYPE_A || rtype == MDNS_RECORDTYPE_ANY))
	{
		reply(a, {});
	}
	return 0;
}
} // namespace gv::wivrn_remote
