/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * gv_wivrn_compat.h: force-included (-include) into every WiVRn source we build,
 * so WiVRn's own files stay byte-identical to the pinned tag. It supplies the
 * Linux socket calls that macOS (the Mac stand-in) and the PS5's FreeBSD-based
 * libc lack. The protocol hash depends only on the packet headers, so nothing
 * here can change what goes on the wire.
 */
#ifndef GV_WIVRN_COMPAT_H
#define GV_WIVRN_COMPAT_H

#if defined(__APPLE__) || defined(GV_WIVRN_PS5)

#include <errno.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <time.h>

#if defined(GV_WIVRN_PS5) && !defined(GV_WIVRN_V4_SOCKETS)
#define GV_WIVRN_V4_SOCKETS 1
#endif

#if defined(GV_WIVRN_V4_SOCKETS) && defined(__cplusplus)
/* IPv4 sockets under WiVRn's IPv6 ones (the PS5 server; the Mac server build
 * runs the same path). WiVRn opens every socket AF_INET6 bound to in6addr_any
 * and relies on Linux's dual stack for IPv4 headsets. A PS5 title's IPv6
 * sockets are IPv6 only (FreeBSD's net.inet6.ip6.v6only default): the listener
 * came up on 9757 and every IPv4 connect was refused (Earth, 11-13). So an
 * AF_INET6 socket asked for here is made AF_INET, and the addresses crossing
 * the calls are translated as Linux shows them: in6addr_any and ::ffff:a.b.c.d
 * in, ::ffff:a.b.c.d out. Only the fds made through gv4_socket are touched.
 * Mac only: GV_SIM_V6ONLY=1 makes IPv6 sockets IPv6 only as on the PS5, and
 * GV_V6_SOCKETS=1 turns the translation off, to show the refusal there. */
#include <string.h>
#include <unistd.h>
#if !defined(GV_WIVRN_PS5)
#include <netinet/in.h>
#include <stdlib.h>
#endif
inline unsigned char gv4_v6fd[1 << 16]; /* 1: made AF_INET for an AF_INET6 caller */

static inline bool gv4_on(int fd)
{
	return fd >= 0 && fd < (int)sizeof gv4_v6fd && gv4_v6fd[fd];
}

static inline int gv4_socket(int domain, int type, int proto)
{
#if !defined(GV_WIVRN_PS5)
	static const bool off = getenv("GV_V6_SOCKETS") && *getenv("GV_V6_SOCKETS") == '1';
	static const bool v6only = getenv("GV_SIM_V6ONLY") && *getenv("GV_SIM_V6ONLY") == '1';
#else
	const bool off = false, v6only = false;
#endif
	const bool map = domain == AF_INET6 && !off;
	int fd = socket(map ? AF_INET : domain, type, proto);
	if (fd >= 0 && fd < (int)sizeof gv4_v6fd)
		gv4_v6fd[fd] = map;
	else if (fd >= 0 && map) /* no room to remember it: the plain IPv6 socket */
	{
		close(fd);
		fd = socket(domain, type, proto);
	}
	if (fd >= 0 && domain == AF_INET6 && !map && v6only)
	{
		int one = 1;
		setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, &one, sizeof one);
	}
	return fd;
}

/* An IPv6 address in, as the IPv4 socket needs it. 0: not IPv4-reachable. */
static inline socklen_t gv4_in(const struct sockaddr * a, socklen_t len, struct sockaddr_in * out)
{
	if (!a || a->sa_family != AF_INET6 || len < (socklen_t)sizeof(struct sockaddr_in6))
		return len;
	const struct sockaddr_in6 * s6 = (const struct sockaddr_in6 *)a;
	memset(out, 0, sizeof *out);
#if defined(__APPLE__) || defined(__FreeBSD__) || defined(GV_WIVRN_PS5)
	out->sin_len = sizeof *out;
#endif
	out->sin_family = AF_INET;
	out->sin_port = s6->sin6_port;
	if (IN6_IS_ADDR_V4MAPPED(&s6->sin6_addr))
		memcpy(&out->sin_addr, &s6->sin6_addr.s6_addr[12], 4);
	else if (IN6_IS_ADDR_UNSPECIFIED(&s6->sin6_addr))
		out->sin_addr.s_addr = htonl(INADDR_ANY);
	else
		return 0;
	return sizeof *out;
}

/* An IPv4 address out, as the IPv6 caller expects it (::ffff:a.b.c.d). */
static inline void gv4_out(struct sockaddr * a, socklen_t * len, socklen_t cap)
{
	if (!a || !len || cap < (socklen_t)sizeof(struct sockaddr_in6) || a->sa_family != AF_INET)
		return;
	struct sockaddr_in v4;
	memcpy(&v4, a, sizeof v4);
	struct sockaddr_in6 m;
	memset(&m, 0, sizeof m);
#if defined(__APPLE__) || defined(__FreeBSD__) || defined(GV_WIVRN_PS5)
	m.sin6_len = sizeof m;
#endif
	m.sin6_family = AF_INET6;
	m.sin6_port = v4.sin_port;
	m.sin6_addr.s6_addr[10] = 0xff;
	m.sin6_addr.s6_addr[11] = 0xff;
	memcpy(&m.sin6_addr.s6_addr[12], &v4.sin_addr, 4);
	memcpy(a, &m, sizeof m);
	*len = sizeof m;
}

#define GV4_ADDR_IN(call)                                     \
	if (!gv4_on(fd))                                          \
		return call(fd, a, len);                              \
	struct sockaddr_in v4;                                    \
	socklen_t l4 = gv4_in(a, len, &v4);                       \
	if (l4 == 0)                                              \
	{                                                         \
		errno = EAFNOSUPPORT;                                 \
		return -1;                                            \
	}                                                         \
	return call(fd, l4 == len ? a : (const struct sockaddr *)&v4, l4)

static inline int gv4_bind(int fd, const struct sockaddr * a, socklen_t len) { GV4_ADDR_IN(bind); }
static inline int gv4_connect(int fd, const struct sockaddr * a, socklen_t len) { GV4_ADDR_IN(connect); }
#undef GV4_ADDR_IN

static inline ssize_t gv4_sendto(int fd, const void * buf, size_t n, int flags, const struct sockaddr * a, socklen_t len)
{
	if (!gv4_on(fd) || !a)
		return sendto(fd, buf, n, flags, a, len);
	struct sockaddr_in v4;
	socklen_t l4 = gv4_in(a, len, &v4);
	if (l4 == 0)
	{
		errno = EAFNOSUPPORT;
		return -1;
	}
	return sendto(fd, buf, n, flags, l4 == len ? a : (const struct sockaddr *)&v4, l4);
}

static inline int gv4_accept(int fd, struct sockaddr * a, socklen_t * len)
{
	socklen_t cap = len ? *len : 0;
	int c = accept(fd, a, len);
	if (c >= 0 && c < (int)sizeof gv4_v6fd)
		gv4_v6fd[c] = gv4_on(fd);
	if (c >= 0 && gv4_on(fd))
		gv4_out(a, len, cap);
	return c;
}

static inline int gv4_getsockname(int fd, struct sockaddr * a, socklen_t * len)
{
	socklen_t cap = len ? *len : 0;
	int r = getsockname(fd, a, len);
	if (r == 0 && gv4_on(fd))
		gv4_out(a, len, cap);
	return r;
}

static inline int gv4_getpeername(int fd, struct sockaddr * a, socklen_t * len)
{
	socklen_t cap = len ? *len : 0;
	int r = getpeername(fd, a, len);
	if (r == 0 && gv4_on(fd))
		gv4_out(a, len, cap);
	return r;
}

static inline ssize_t gv4_recvfrom(int fd, void * buf, size_t n, int flags, struct sockaddr * a, socklen_t * len)
{
	socklen_t cap = len ? *len : 0;
	ssize_t r = recvfrom(fd, buf, n, flags, a, len);
	if (r >= 0 && gv4_on(fd))
		gv4_out(a, len, cap);
	return r;
}

#define socket gv4_socket
#define bind gv4_bind
#define connect gv4_connect
#define sendto gv4_sendto
#define accept gv4_accept
#define getsockname gv4_getsockname
#define getpeername gv4_getpeername
#define recvfrom gv4_recvfrom
#endif

/* BSD spells the IPv6 multicast options the RFC 3493 way only. */
#if !defined(IPV6_ADD_MEMBERSHIP) && defined(IPV6_JOIN_GROUP)
#define IPV6_ADD_MEMBERSHIP IPV6_JOIN_GROUP
#endif
#if !defined(IPV6_DROP_MEMBERSHIP) && defined(IPV6_LEAVE_GROUP)
#define IPV6_DROP_MEMBERSHIP IPV6_LEAVE_GROUP
#endif

/* Linux's batched datagram calls, done one message at a time. The PS5's
 * FreeBSD headers have struct mmsghdr and declare the calls, but none of the
 * SDK's libraries export them: our own, under our own names, there too. */
#ifndef GV_HAVE_MMSG
#if !defined(GV_WIVRN_PS5)
struct mmsghdr
{
	struct msghdr msg_hdr;
	unsigned int msg_len;
};
#endif

static inline int gv_recvmmsg(int fd, struct mmsghdr * v, unsigned int n, int flags, struct timespec * timeout)
{
	(void)timeout;
	unsigned int i = 0;
	for (; i < n; i++)
	{
		/* Only the first read may block (if the caller asked for blocking). */
		ssize_t r = recvmsg(fd, &v[i].msg_hdr, i ? (flags | MSG_DONTWAIT) : flags);
		if (r < 0)
		{
			if (i && (errno == EAGAIN || errno == EWOULDBLOCK))
				break;
			return i ? (int)i : -1;
		}
		v[i].msg_len = (unsigned int)r;
		if (r == 0 && i == 0)
			return 0;
	}
	return (int)i;
}

static inline int gv_sendmmsg(int fd, struct mmsghdr * v, unsigned int n, int flags)
{
	unsigned int i = 0;
	for (; i < n; i++)
	{
		ssize_t r = sendmsg(fd, &v[i].msg_hdr, flags);
		if (r < 0)
			return i ? (int)i : -1;
		v[i].msg_len = (unsigned int)r;
	}
	return (int)i;
}
#define recvmmsg gv_recvmmsg
#define sendmmsg gv_sendmmsg
#endif

/* Linux returns a datagram's real length for recv(MSG_PEEK | MSG_TRUNC) even
 * into a zero-size buffer; WiVRn sizes every UDP read that way
 * (UDP::receive_from_raw). BSD (macOS, and the PS5's FreeBSD-based libc)
 * only reports MSG_TRUNC in msg_flags and returns the bytes copied, i.e. 0,
 * so the handshake deserializes an empty packet. Peek into a datagram-sized
 * scratch buffer instead and return the length, as Linux does. */
#include <string.h>
static inline ssize_t gv_recvfrom(int fd, void * buf, size_t len, int flags, struct sockaddr * addr, socklen_t * alen)
{
	if ((flags & MSG_PEEK) && (flags & MSG_TRUNC))
	{
		static __thread unsigned char scratch[65536];
		ssize_t r = recvfrom(fd, scratch, sizeof scratch, flags & ~MSG_TRUNC, addr, alen);
		if (r > 0 && buf && len)
			memcpy(buf, scratch, (size_t)r < len ? (size_t)r : len);
		return r;
	}
	return recvfrom(fd, buf, len, flags, addr, alen);
}
#undef recvfrom /* gv4_recvfrom (above) stays underneath */
#define recvfrom gv_recvfrom

/* No MSG_NOSIGNAL on macOS: the process ignores SIGPIPE instead
 * (gv_wivrn_ignore_sigpipe, called once at start). */
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

static inline void gv_wivrn_ignore_sigpipe(void)
{
	signal(SIGPIPE, SIG_IGN);
}

#ifdef __cplusplus
/* C++23's std::ranges::enumerate_view (WiVRn's server: tracking_control,
 * polynomial_interpolator), for a libc++ that doesn't have it yet (Apple's;
 * the PS5 SDK's). Only what WiVRn uses: CTAD from an lvalue range, a forward
 * walk yielding tuple<index, element &>. */
#include <version>
/* Only from C++20 on: CMake's compiler check builds a plain test program with
 * this header forced in. */
#if __cplusplus >= 202002L && !defined(__cpp_lib_ranges_enumerate)
#include <cstddef>
#include <iterator>
#include <ranges>
#include <tuple>
#include <utility>
namespace std::ranges
{
template <class R>
class enumerate_view
{
	R & base;

public:
	explicit enumerate_view(R & r) :
	        base(r) {}

	using base_iterator = decltype(std::ranges::begin(std::declval<R &>()));
	struct iterator
	{
		base_iterator it;
		std::ptrdiff_t index;
		auto operator*() const { return std::tuple<std::ptrdiff_t, decltype(*it)>(index, *it); }
		iterator & operator++()
		{
			++it;
			++index;
			return *this;
		}
		bool operator==(const iterator & o) const { return it == o.it; }
		bool operator!=(const iterator & o) const { return it != o.it; }
	};
	iterator begin() const { return {std::ranges::begin(base), 0}; }
	iterator end() const { return {std::ranges::end(base), 0}; }
};
template <class R>
enumerate_view(R &) -> enumerate_view<R>;
} // namespace std::ranges
#endif
#endif

#if defined(GV_WIVRN_PS5) && defined(__cplusplus)
/* ---- PS5 (Stream from PC, the WiVRn client title) ---- */
#include <poll.h>
#include <pthread.h>
#include <pthread_np.h>
/* Linux's "peer closed" poll bit, polled only while the PIN is typed; on BSD a
 * closed peer shows as readable (EOF). Same as the Mac stand-in below. */
#ifndef POLLRDHUP
#define POLLRDHUP POLLIN
#endif
/* Linux's name for FreeBSD's pthread_set_name_np. */
static inline int pthread_setname_np(pthread_t thread, const char * name)
{
	pthread_set_name_np(thread, name);
	return 0;
}
#endif

#if defined(__APPLE__)
/* ---- macOS only: the Mac stand-in client. The PS5 (FreeBSD libc) needs none of it. ---- */
#include <poll.h>
/* Linux's "peer closed its end" poll bit. The client only polls with it while
 * the PIN is typed, to notice the server going away; on BSD a closed peer
 * shows as readable (EOF), and nothing else arrives in that phase. */
#ifndef POLLRDHUP
#define POLLRDHUP POLLIN
#endif

/* The client's UDP stream socket is always AF_INET6 (UDP::UDP()), but it
 * connects it with the server's IPv4 address when discovery gave one
 * (UDP::connect(sockaddr_in)). Linux takes an AF_INET address on a dual-stack
 * AF_INET6 socket; BSD answers EINVAL ("Error during handshake: Invalid
 * argument"). Pass it as the v4-mapped IPv6 address instead. (The PS5 server
 * makes its sockets IPv4 underneath, see GV_WIVRN_V4_SOCKETS; this one is for
 * the Mac stand-in client.) */
static inline int gv_connect(int fd, const struct sockaddr * a, socklen_t len)
{
	if (a && a->sa_family == AF_INET && len == sizeof(struct sockaddr_in))
	{
		struct sockaddr_storage own;
		socklen_t own_len = sizeof own;
		if (getsockname(fd, (struct sockaddr *)&own, &own_len) == 0 && own.ss_family == AF_INET6)
		{
			const struct sockaddr_in * v4 = (const struct sockaddr_in *)a;
			struct sockaddr_in6 m;
			memset(&m, 0, sizeof m);
			m.sin6_len = sizeof m;
			m.sin6_family = AF_INET6;
			m.sin6_port = v4->sin_port;
			m.sin6_addr.s6_addr[10] = 0xff;
			m.sin6_addr.s6_addr[11] = 0xff;
			memcpy(&m.sin6_addr.s6_addr[12], &v4->sin_addr, 4);
			return connect(fd, (struct sockaddr *)&m, sizeof m);
		}
	}
	return connect(fd, a, len);
}
#undef connect
#define connect gv_connect

#ifdef __cplusplus
#include <algorithm>
#include <pthread.h>
/* Linux names any thread; macOS only the calling one. Names are only for
 * debuggers, so another thread's name is skipped. */
static inline int pthread_setname_np(pthread_t thread, const char * name)
{
	return pthread_equal(thread, pthread_self()) ? pthread_setname_np(name) : 0;
}
/* macOS's uint64_t (VkDeviceSize) is unsigned long long, size_t is unsigned
 * long: WiVRn's std::max(minUniformBufferOffsetAlignment, alignof(T)) has two
 * types here only (Linux, Android and FreeBSD both use unsigned long). */
namespace std
{
inline constexpr unsigned long long max(unsigned long long a, unsigned long b)
{
	return a < b ? b : a;
}
inline constexpr unsigned long long max(unsigned long a, unsigned long long b)
{
	return a < b ? b : a;
}
/* Same split for int64_t (XrDuration): tracking_control.cpp clamps with
 * std::clamp(XrDuration, 0l, max_extrapolation_ns). */
inline constexpr long long clamp(long long v, long lo, long long hi)
{
	return v < lo ? lo : hi < v ? hi : v;
}
} // namespace std
#endif
#endif

#else
static inline void gv_wivrn_ignore_sigpipe(void) {}
#endif

#endif
