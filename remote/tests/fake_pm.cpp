// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// Payload Manager 0.6.1 on the Mac (GV_SIM_PM=1), for frame_encoder_helper.cpp:
// POST /loadpayload:<path> with X-PLDMGR-Request: 1 and an Origin that matches
// the Host, else 403, as the console's answers. "Loading" the capture helper
// starts capture/gv_capture_server.c in a thread of this process (where the
// simulated TV is); a second one finds the port taken and ends, as on the console.
#include "../capture/gv_capture_server.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>

namespace
{
std::string header(const std::string & req, const char * name)
{
	auto at = req.find(std::string("\r\n") + name + ":");
	if (at == std::string::npos)
		return {};
	at += std::strlen(name) + 3;
	while (at < req.size() && req[at] == ' ')
		at++;
	return req.substr(at, req.find("\r\n", at) - at);
}

void serve(int ls)
{
	for (;;)
	{
		int fd = accept(ls, nullptr, nullptr);
		if (fd < 0)
			continue;
		std::string req;
		char buf[1024];
		while (req.find("\r\n\r\n") == std::string::npos && req.size() < 8192)
		{
			ssize_t n = recv(fd, buf, sizeof buf, 0);
			if (n <= 0)
				break;
			req.append(buf, size_t(n));
		}
		const std::string host = header(req, "Host");
		const bool ok = req.rfind("POST /loadpayload:", 0) == 0 && header(req, "X-PLDMGR-Request") == "1" &&
		                header(req, "Origin") == "http://" + host;
		const char * reply = ok ? "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nOK"
		                        : "HTTP/1.1 403 Forbidden\r\nContent-Length: 9\r\nConnection: close\r\n\r\nForbidden";
		std::fprintf(stderr, "fake PM: %s -> %s\n", req.substr(0, req.find("\r\n")).c_str(), ok ? "200" : "403");
		send(fd, reply, std::strlen(reply), 0);
		close(fd);
		if (ok)
			std::thread([] {
				const char * p = std::getenv("GV_REMOTE_CAPTURE_PORT");
				gv_capture_opts o{.port = p ? std::atoi(p) : 0, .idle_exit_s = 60, .log_path = nullptr, .stop = nullptr};
				gv_capture_serve(&o);
			}).detach();
	}
}
} // namespace

extern "C" void gv_sim_pm_start(const char * host_port)
{
	static std::once_flag once;
	std::call_once(once, [&] {
		std::string hp = host_port ? host_port : "127.0.0.1:8084";
		const int port = std::atoi(hp.c_str() + hp.rfind(':') + 1);
		int ls = socket(AF_INET, SOCK_STREAM, 0);
		int one = 1;
		setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
		sockaddr_in a{};
		a.sin_family = AF_INET;
		a.sin_port = htons(uint16_t(port));
		a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		if (bind(ls, (sockaddr *)&a, sizeof a) || listen(ls, 4))
		{
			std::fprintf(stderr, "fake PM: can't listen on %s\n", hp.c_str());
			close(ls);
			return;
		}
		std::fprintf(stderr, "fake PM: listening on %s\n", hp.c_str());
		std::thread(serve, ls).detach();
	});
}
