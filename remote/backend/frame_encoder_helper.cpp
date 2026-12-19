// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// The PS5's frame_encoder: the capture helper (remote/capture, gv-capture.elf, a
// payload) captures the TV with Avcap2 and hands us every access unit with its
// capture time, plus the system mix as PCM, over 127.0.0.1 (gv_capture_proto.h).
// A title can't run Avcap2 itself (A9, 11-13: no dlopen of Sony's modules, no
// new modules after prospero-win's /data grant). If the helper isn't up, we ask
// Payload Manager to start it, the same request its web UI sends.
//
// PS5XR already shows our side-by-side picture on the TV (tv_output); the backend
// pairs each capture with the frame shown then. On the Mac the helper runs in a
// thread over a simulated capture (tests/gv_avcap_mac.cpp, GV_REMOTE_CAPTURE_HELPER=1)
// and submit() puts the picture on its simulated TV.
//
//   GV_REMOTE_CAPTURE_ELF   the helper on the console: Payload Manager loads only its own folder, so
//                           it is installed there (POST :8084/manage:upload?filename=gv-capture.elf)
//                           and loaded from /data/pldmgr/payloads/local/gv-capture/gv-capture.elf
//   GV_REMOTE_PM            Payload Manager, host:port (127.0.0.1:8084)
//   GV_REMOTE_CAPTURE_PORT  the helper's port (9758)
#include "frame_encoder.h"

#include "../capture/gv_capture_proto.h"
#include "os/os_time.h"
#include "ps5xr_remote.h"
#include "xr_log.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cerrno>
#include <condition_variable>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#if !defined(GV_WIVRN_PS5)
extern "C" void gv_avcap_sim_setup(uint32_t width, uint32_t height, const uint16_t * fovea_x, size_t nx, const uint16_t * fovea_y,
                                   size_t ny);                                                            // tests/gv_avcap_mac.cpp
extern "C" int gv_avcap_sim_flip(const uint8_t * rgba, size_t pitch, uint32_t width, uint32_t height,
                                 uint64_t presented_ns); // tests/gv_avcap_mac.cpp
// PS5XR's TV output hands the simulated display what its swapchain scans out (ps5xr_host.h)
extern "C" void ps5xr_tv_sim_display(int (*flip)(const uint8_t *, size_t, uint32_t, uint32_t, uint64_t));
#endif

namespace gv::wivrn_remote
{
namespace
{
const char * env_or(const char * name, const char * fallback)
{
	const char * v = std::getenv(name);
	return v && *v ? v : fallback;
}

int capture_port()
{
	return std::atoi(env_or("GV_REMOTE_CAPTURE_PORT", "9758"));
}

int connect_to(const char * host, int port)
{
	int fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd < 0)
		return -1;
	sockaddr_in a{};
	a.sin_family = AF_INET;
	a.sin_port = htons(uint16_t(port));
	if (inet_pton(AF_INET, host, &a.sin_addr) != 1 || connect(fd, (sockaddr *)&a, sizeof a) != 0)
	{
		close(fd);
		return -1;
	}
	int one = 1;
	setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
#ifdef SO_NOSIGPIPE
	setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
	return fd;
}

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

bool send_all(int fd, const void * p, size_t n)
{
	auto b = (const uint8_t *)p;
	while (n)
	{
		ssize_t r = send(fd, b, n, MSG_NOSIGNAL);
		if (r < 0 && errno == EINTR)
			continue;
		if (r <= 0)
			return false;
		b += r;
		n -= size_t(r);
	}
	return true;
}

// 1: all read, 0: timed out (nothing read), -1: closed or broken
int read_full(int fd, void * p, size_t n, int timeout_ms, const std::atomic<bool> * stop = nullptr)
{
	auto b = (uint8_t *)p;
	bool started = false;
	while (n)
	{
		pollfd pf{.fd = fd, .events = POLLIN, .revents = 0};
		int r = poll(&pf, 1, started ? 1000 : timeout_ms);
		if (r < 0 && errno == EINTR)
			continue;
		if (r == 0)
		{
			if (!started || (stop && *stop))
				return started ? -1 : 0;
			continue;
		}
		if (r < 0)
			return -1;
		ssize_t got = recv(fd, b, n, 0);
		if (got < 0 && errno == EINTR)
			continue;
		if (got <= 0)
			return -1;
		started = true;
		b += got;
		n -= size_t(got);
	}
	return 1;
}

// Payload Manager's loadpayload, as its web UI sends it (0.6.1: POST with these two headers)
std::string start_helper()
{
	std::string pm = env_or("GV_REMOTE_PM", "127.0.0.1:8084");
	const std::string elf = env_or("GV_REMOTE_CAPTURE_ELF", "/data/pldmgr/payloads/local/gv-capture/gv-capture.elf");
	const auto colon = pm.rfind(':');
	const std::string host = colon == std::string::npos ? pm : pm.substr(0, colon);
	const int port = colon == std::string::npos ? 8084 : std::atoi(pm.c_str() + colon + 1);
	int fd = connect_to(host.c_str(), port);
	if (fd < 0)
		return "Payload Manager isn't reachable at " + pm;
	const std::string req = "POST /loadpayload:" + elf + " HTTP/1.1\r\nHost: " + pm + "\r\nX-PLDMGR-Request: 1\r\nOrigin: http://" + pm +
	                        "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
	std::string reply;
	if (send_all(fd, req.data(), req.size()))
	{
		char buf[512];
		for (;;)
		{
			pollfd pf{.fd = fd, .events = POLLIN, .revents = 0};
			if (poll(&pf, 1, 5000) <= 0)
				break;
			ssize_t n = recv(fd, buf, sizeof buf, 0);
			if (n <= 0)
				break;
			reply.append(buf, size_t(n));
			if (reply.size() > 4096)
				break;
		}
	}
	close(fd);
	const auto eol = reply.find("\r\n");
	const std::string status = reply.substr(0, eol == std::string::npos ? std::min<size_t>(reply.size(), 80) : eol);
	XRLOG("remote: asked Payload Manager (%s) to start %s: %s", pm.c_str(), elf.c_str(), status.empty() ? "no answer" : status.c_str());
	if (status.find(" 200") == std::string::npos)
		return "Payload Manager didn't start the capture helper (" + (status.empty() ? std::string("no answer") : status) + ")";
	return {};
}

int avcap_res(uint32_t width, uint32_t height)
{
	// the smallest capture that holds the picture
	if (width <= 1280 && height <= 720)
		return 3;
	if (width <= 1920 && height <= 1080)
		return 4;
	if (width <= 2560 && height <= 1440)
		return 5;
	return 6;
}

class helper_encoder : public frame_encoder
{
	encoder_options o;
	int fd = -1;
	std::mutex send_m;
	std::atomic<bool> stopping{false};
	// capture only while a headset is connected (set_active); each new connection gets fresh tries
	std::atomic<bool> active{false}, capturing{false};
	std::atomic<uint64_t> activations{0};
	std::mutex wake_m;
	std::condition_variable wake;
	uint32_t cap_w = 0, cap_h = 0; // the capture's size from READY (0: a helper before 0.9.18)
	std::jthread th;
	std::string err;
	// the helper's clock against ours: the smallest (receive - send) seen; localhost
	// takes microseconds, so that is the clocks' difference (none on the console)
	int64_t min_delta = std::numeric_limits<int64_t>::max();
	int64_t offset = 0;
	uint64_t msgs = 0;
	bool offset_told = false;

	void note_clock(uint64_t sent)
	{
		const int64_t d = int64_t(os_monotonic_get_ns()) - int64_t(sent);
		min_delta = std::min(min_delta, d);
		// the same clock: keep 0 (min_delta is then the transfer, tens of microseconds)
		offset = std::llabs(min_delta) < 2'000'000 ? 0 : min_delta;
		if (++msgs == 120 && !offset_told)
		{
			offset_told = true;
			XRLOG("remote: capture helper's clock %s ours (smallest send->receive %.3f ms)", offset ? "differs from" : "is",
			      min_delta / 1e6);
		}
	}

	// the first answer: READY with the parameter sets, or ERROR; the helper's log lines on the way
	bool wait_ready()
	{
		const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(15); // Avcap2 + the arbitrator can take seconds
		std::vector<uint8_t> payload;
		while (std::chrono::steady_clock::now() < until && !stopping)
		{
			gv_cap_msg m;
			int r = read_full(fd, &m, sizeof m, 1000);
			if (r == 0)
				continue;
			if (r < 0 || m.magic != GV_CAP_MAGIC || m.bytes > (64u << 20))
			{
				err = "the capture helper closed the connection";
				return false;
			}
			payload.resize(m.bytes);
			if (m.bytes && read_full(fd, payload.data(), m.bytes, 3000) != 1)
			{
				err = "the capture helper closed the connection";
				return false;
			}
			note_clock(m.sent_ns);
			if (m.type == GV_CAP_LOG)
				XRLOG("remote: capture: %.*s", int(payload.size()), (const char *)payload.data());
			else if (m.type == GV_CAP_READY)
			{
				cap_w = m.width;
				cap_h = m.height;
				return true;
			}
			else if (m.type == GV_CAP_ERROR)
			{
				err.assign(payload.begin(), payload.end());
				return false;
			}
		}
		err = "the capture helper didn't answer in 15 s";
		return false;
	}

	void run()
	{
		std::vector<uint8_t> payload;
		std::vector<int16_t> s16;
		std::string why = "stopped";
		while (!stopping)
		{
			if (!active)
			{
				// the headset left (set_active also sends this; here for one that left as the capture opened)
				command(GV_CAP_CMD_STOP);
				why = "the headset left, capture closed";
				break;
			}
			gv_cap_msg m;
			int r = read_full(fd, &m, sizeof m, 500, &stopping);
			if (r == 0)
				continue;
			if (r < 0 || m.magic != GV_CAP_MAGIC || m.bytes > (64u << 20))
			{
				why = stopping ? "stopped" : !active ? "the headset left, capture closed" : "the helper closed the connection";
				break;
			}
			payload.resize(m.bytes);
			if (m.bytes && read_full(fd, payload.data(), m.bytes, 3000, &stopping) != 1)
			{
				why = stopping ? "stopped" : !active ? "the headset left, capture closed" : "the helper closed the connection";
				break;
			}
			note_clock(m.sent_ns);
			const XrTime now = os_monotonic_get_ns();
			switch (m.type)
			{
				case GV_CAP_VIDEO: {
					const XrTime captured = XrTime(m.captured_ns) + offset;
					access_unit au{.index = 0, .captured = captured, .data = std::move(payload), .idr = (m.flags & GV_CAP_KEY) != 0,
					               .begin = captured, .end = now, .truth = m.truth};
					payload = {};
					if (out)
						out(std::move(au));
					break;
				}
				case GV_CAP_PCM: {
					const size_t frames = m.bytes / (2 * sizeof(float));
					const float * f = (const float *)payload.data();
					s16.resize(frames * 2);
					for (size_t i = 0; i < frames * 2; i++)
						s16[i] = int16_t(std::lrint(std::clamp(f[i], -1.f, 1.f) * 32767.f));
					if (frames)
						ps5xr_remote_audio(s16.data(), uint32_t(frames), 2, 48000);
					break;
				}
				case GV_CAP_LOG:
					XRLOG("remote: capture: %.*s", int(payload.size()), (const char *)payload.data());
					break;
				default:
					break;
			}
		}
		XRLOG("remote: capture helper: %s", why.c_str());
	}

	void command(char c)
	{
		std::lock_guard lock(send_m);
		if (fd >= 0)
			send_all(fd, &c, 1);
	}

	void close_fd()
	{
		std::lock_guard lock(send_m);
		if (fd >= 0)
			close(fd);
		fd = -1;
	}

	// one try: connect (starting the helper through Payload Manager if it isn't up), hello, READY
	bool open_once(std::chrono::steady_clock::time_point & last_start)
	{
		const int port = capture_port();
		int s = connect_to("127.0.0.1", port);
		if (s < 0)
		{
			const auto now = std::chrono::steady_clock::now();
			if (now - last_start < std::chrono::seconds(30))
			{
				err = "the capture helper isn't up on 127.0.0.1:" + std::to_string(port);
				return false;
			}
			last_start = now;
			err = start_helper();
			if (!err.empty())
				return false;
			for (int i = 0; i < 50 && s < 0 && !stopping; i++) // a payload starts in well under a second; give it 10
			{
				std::this_thread::sleep_for(std::chrono::milliseconds(200));
				s = connect_to("127.0.0.1", port);
			}
			if (s < 0)
			{
				err = "the capture helper didn't come up on 127.0.0.1:" + std::to_string(port);
				return false;
			}
		}
		{
			std::lock_guard lock(send_m);
			fd = s;
		}
		gv_cap_hello h{.magic = GV_CAP_MAGIC,
		               .version = GV_CAP_VERSION,
		               .res = avcap_res(o.width, o.height),
		               .fps = o.fps > 30 ? 60 : 30,
		               .hevc = o.hevc ? 1 : 0,
		               .kbps = o.bitrate_bps / 1000,
		               .audio = 1,
		               .no_system_ui = 1};
		if (!send_all(s, &h, sizeof h) || !wait_ready())
		{
			if (err.empty())
				err = "the capture helper closed the connection";
			close_fd();
			return false;
		}
		XRLOG("remote: capture helper on 127.0.0.1:%d captures the TV%s", port, cap_w ? "" : " (a helper that doesn't say its size)");
		if (cap_w && cap_h)
		{
			// the stream is the capture: its size, whatever was asked
			if (cap_w != o.width || cap_h != o.height)
				XRLOG("remote: the capture is %ux%u, not the picture's %ux%u: the stream follows the capture", cap_w, cap_h,
				      o.width, o.height);
			if (o.capture_size)
				o.capture_size(cap_w, cap_h);
		}
		if (!active)
		{
			// the headset left while the capture opened
			command(GV_CAP_CMD_STOP);
			close_fd();
			return false;
		}
		return true;
	}

	// The game never waits for the capture: starting the helper and Avcap2 (its resource
	// arbitration) takes seconds, and frames before it is up just aren't streamed. The capture runs
	// only while a headset is connected (set_active). A helper that goes away is started again; a
	// capture the console refuses three times in a row is left until the next headset connects,
	// with the reason on the TV, since every try pauses and resumes the console's recording.
	void main_loop()
	{
		std::chrono::steady_clock::time_point last_start{};
		std::string told;
		bool pm_told = false, taken_told = false, gave_up = false;
		int failures = 0, refused = 0;
		uint64_t seen = 0;
		while (!stopping)
		{
			{
				std::unique_lock lock(wake_m);
				wake.wait_for(lock, std::chrono::milliseconds(500), [&] { return stopping || (active && !(gave_up && activations == seen)); });
			}
			if (stopping)
				break;
			if (!active)
				continue;
			if (activations != seen)
			{
				// a headset connected: the tries start over
				seen = activations;
				gave_up = false;
				failures = refused = 0;
				taken_told = false;
				told.clear();
			}
			if (gave_up)
				continue;
			err.clear();
			if (open_once(last_start))
			{
				told.clear();
				failures = refused = 0;
				capturing = true;
				run();
				capturing = false;
				close_fd();
				if (!active || stopping)
					continue; // the headset left: wait for the next one
			}
			else
			{
				if (!active || stopping)
					continue;
				failures++;
				if (err != told)
				{
					XRLOG("remote: capture: %s; trying again (every 5 s, then less often)", err.c_str());
					told = err;
					// Without Payload Manager the helper never starts and the headset gets no picture: say so
					// on the TV once (a console that only runs another payload manager, Quest RC1 11-14).
					if (!pm_told && err.rfind("Payload Manager", 0) == 0 && o.tell)
					{
						o.tell("Ghost VR Wireless: no picture yet. Stream to headset needs Payload Manager running on the PS5 "
						       "(it starts the capture helper). Load Payload Manager and the picture starts by itself.");
						pm_told = true;
					}
				}
				if (err.rfind("Avcap2 capture couldn't start", 0) == 0)
				{
					// Something else on the console holds the recorder (reports 594/595): the player can free it, so
					// say what to close at once and keep trying, and the picture starts by itself.
					if (err.find(GV_CAP_TAKEN) != std::string::npos)
					{
						if (!taken_told && o.tell)
							o.tell("Ghost VR Wireless: something else is using the PS5's screen recorder. Stop Remote Play, "
							       "Ghost Stream, Share Screen, a broadcast or a recording, and the picture starts by itself.");
						taken_told = true;
						refused = 0;
						failures = 1; // every 5 s
					}
					else if (++refused >= 3)
					{
						gave_up = true;
						XRLOG("remote: capture: refused three times in a row (%s): no more tries until a headset connects again",
						      err.c_str());
						if (o.tell)
						{
							// the helper's code, "Avcap2 capture couldn't start (0x81950008)"
							const auto a = err.find('('), z = err.rfind(')');
							const std::string code = a != std::string::npos && z != std::string::npos && z > a ? err.substr(a + 1, z - a - 1) : err;
							o.tell("Ghost VR Wireless: the PS5's screen capture didn't start (" + code +
							       "). Report a problem on the game's page sends its log.");
						}
						continue;
					}
				}
				else
					refused = 0;
			}
			const int wait_ds = std::min(300, 50 * std::max(1, failures)); // 5 s, 10 s, ... 30 s
			for (int i = 0; i < wait_ds && !stopping && active; i++)
				std::this_thread::sleep_for(std::chrono::milliseconds(100));
		}
	}

public:
	explicit helper_encoder(const encoder_options & opt) :
	        o(opt)
	{
#if !defined(GV_WIVRN_PS5)
		gv_avcap_sim_setup(o.width, o.height, o.fovea_x.data(), o.fovea_x.size(), o.fovea_y.data(), o.fovea_y.size());
		// the simulated TV shows only what PS5XR's TV swapchain presents, as the console's does
		ps5xr_tv_sim_display(gv_avcap_sim_flip);
#endif
		th = std::jthread([this] { main_loop(); });
	}
	~helper_encoder() override { stop(); }
	bool ok() const { return true; }
	const std::string & error() const { return err; }
	bool exact_keys() const override { return false; }
	bool tv_fifo() const override { return true; }
	bool full_range() const override { return false; }
	void request_key() override { command(GV_CAP_CMD_KEY); }
	void set_active(bool on) override
	{
		const bool was = active.exchange(on);
		if (on && !was)
		{
			activations++;
			std::lock_guard lock(wake_m);
			wake.notify_all();
		}
		else if (!on && was && capturing)
			command(GV_CAP_CMD_STOP); // the helper closes the capture, then the connection
	}
	XrTime submit(const picture & p, uint64_t, bool) override
	{
		// PS5XR put it on the TV already (xr_tv.c; on the Mac the simulated display got it there);
		// on the console it shows from the next flip (GV_REMOTE_SHOW_DELAY_US)
		return p.presented ? p.presented : os_monotonic_get_ns();
	}
	void stop() override
	{
		if (stopping.exchange(true))
			return;
		{
			std::lock_guard lock(wake_m);
			wake.notify_all();
		}
		{
			std::lock_guard lock(send_m);
			if (fd >= 0)
			{
				const char c = GV_CAP_CMD_STOP;
				send_all(fd, &c, 1);
				shutdown(fd, SHUT_RDWR);
			}
		}
		if (th.joinable())
			th.join();
		close_fd();
	}
};
} // namespace

std::unique_ptr<frame_encoder> make_helper_encoder(const encoder_options & o, std::string & error)
{
	auto e = std::make_unique<helper_encoder>(o);
	if (!e->ok())
	{
		error = e->error();
		return nullptr;
	}
	return e;
}

#if defined(GV_WIVRN_PS5)
std::unique_ptr<frame_encoder> make_frame_encoder(const encoder_options & o, std::string & error)
{
	return make_helper_encoder(o, error);
}
#endif
} // namespace gv::wivrn_remote
