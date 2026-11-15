/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * Stream from PC title: getaddrinfo / freeaddrinfo.
 *
 * The PS5 Vulkan link recipe binds both to the payload SDK's ps5_getaddrinfo,
 * a stub that always answers EAI_FAIL, so the WiVRn lobby couldn't even turn
 * "192.168.1.20" from /data/ghostvr/sfpc/server.uri into an address ("Cannot
 * resolve hostname 192.168.1.20: name resolution failed", console 11-14, C6).
 * link_title.sh drops those two --defsym and links these instead:
 *   - numeric IPv4 and IPv6 literals are parsed here (no lookup);
 *   - "localhost" and a NULL node are the loopback / any address;
 *   - other names go to the console's resolver in libSceNet (a pool and a
 *     resolver per lookup), which answers one IPv4 address.
 * One entry per socket type asked for (TCP, UDP), as libc does.
 *
 * GV_RESOLVE_TEST builds the same code under gv_test_* names for the Mac host
 * test (tests/test_net_resolve.c), with the resolver stood in for. */
#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>

#ifdef GV_RESOLVE_TEST
#define GV_GETADDRINFO gv_test_getaddrinfo
#define GV_FREEADDRINFO gv_test_freeaddrinfo
int gv_test_resolver_ntoa(const char *name, in_addr_t *address); /* the test's libSceNet */
#else
#define GV_GETADDRINFO getaddrinfo
#define GV_FREEADDRINFO freeaddrinfo
int sceNetPoolCreate(const char *name, int size, int flags);
int sceNetPoolDestroy(int pool);
int sceNetResolverCreate(const char *name, int pool, int flags);
int sceNetResolverDestroy(int resolver);
int sceNetResolverStartNtoa(int resolver, const char *hostname, in_addr_t *address, int timeout, int retries, int flags);
#endif

void GV_FREEADDRINFO(struct addrinfo *info);

/* A name to one IPv4 address, or an EAI_ code. */
static int resolve_name(const char *name, in_addr_t *address)
{
#ifdef GV_RESOLVE_TEST
    return gv_test_resolver_ntoa(name, address) == 0 && *address ? 0 : EAI_NONAME;
#else
    int pool = sceNetPoolCreate("gv-sfpc-dns", 4 * 4096, 0);
    if (pool < 0)
        return EAI_AGAIN;
    int result = EAI_NONAME;
    int resolver = sceNetResolverCreate("gv-sfpc-dns", pool, 0);
    if (resolver >= 0) {
        in_addr_t found = 0;
        /* timeout and retries 0: the system's defaults */
        if (sceNetResolverStartNtoa(resolver, name, &found, 0, 0, 0) >= 0 && found) {
            *address = found;
            result = 0;
        }
        sceNetResolverDestroy(resolver);
    } else {
        result = EAI_AGAIN;
    }
    sceNetPoolDestroy(pool);
    return result;
#endif
}

static int parse_port(const char *service, int numeric_only, unsigned short *port)
{
    *port = 0;
    if (!service || !*service)
        return 0;
    char *end = NULL;
    unsigned long n = strtoul(service, &end, 10);
    if (end && !*end && n <= 65535) {
        *port = htons((unsigned short)n);
        return 0;
    }
    (void)numeric_only;
    return EAI_SERVICE; /* no services database on the console */
}

/* One addrinfo with its address right behind it, freed as one block. */
static struct addrinfo *entry(int family, const void *addr, unsigned short port, int socktype, int protocol)
{
    const size_t addrlen = family == AF_INET6 ? sizeof(struct sockaddr_in6) : sizeof(struct sockaddr_in);
    struct addrinfo *ai = calloc(1, sizeof *ai + addrlen);
    if (!ai)
        return NULL;
    ai->ai_family = family;
    ai->ai_socktype = socktype;
    ai->ai_protocol = protocol;
    ai->ai_addrlen = (socklen_t)addrlen;
    ai->ai_addr = (struct sockaddr *)(ai + 1);
    if (family == AF_INET6) {
        struct sockaddr_in6 *sa = (struct sockaddr_in6 *)ai->ai_addr;
#ifdef __APPLE__
        sa->sin6_len = sizeof *sa;
#endif
        sa->sin6_family = AF_INET6;
        sa->sin6_port = port;
        memcpy(&sa->sin6_addr, addr, sizeof sa->sin6_addr);
    } else {
        struct sockaddr_in *sa = (struct sockaddr_in *)ai->ai_addr;
#if defined(__APPLE__) || defined(__FreeBSD__) || defined(__PROSPERO__)
        sa->sin_len = sizeof *sa;
#endif
        sa->sin_family = AF_INET;
        sa->sin_port = port;
        memcpy(&sa->sin_addr, addr, sizeof sa->sin_addr);
    }
    return ai;
}

int GV_GETADDRINFO(const char *node, const char *service, const struct addrinfo *hints, struct addrinfo **result)
{
    if (!result)
        return EAI_FAIL;
    *result = NULL;
    if (!node && !service)
        return EAI_NONAME;
    const int flags = hints ? hints->ai_flags : 0;
    const int want = hints ? hints->ai_family : AF_UNSPEC;
    if (want != AF_UNSPEC && want != AF_INET && want != AF_INET6)
        return EAI_FAMILY;
    unsigned short port;
    int error = parse_port(service, flags & AI_NUMERICSERV, &port);
    if (error)
        return error;

    int family;
    unsigned char addr[16];
    if (!node) {
        family = want == AF_INET6 ? AF_INET6 : AF_INET;
        if (family == AF_INET6)
            memcpy(addr, flags & AI_PASSIVE ? &in6addr_any : &in6addr_loopback, 16);
        else {
            in_addr_t a = htonl(flags & AI_PASSIVE ? INADDR_ANY : INADDR_LOOPBACK);
            memcpy(addr, &a, 4);
        }
    } else if (inet_pton(AF_INET, node, addr) == 1) {
        family = AF_INET;
    } else if (inet_pton(AF_INET6, node, addr) == 1) {
        family = AF_INET6;
    } else if (flags & AI_NUMERICHOST) {
        return EAI_NONAME;
    } else if (!strcmp(node, "localhost")) {
        family = AF_INET;
        in_addr_t a = htonl(INADDR_LOOPBACK);
        memcpy(addr, &a, 4);
    } else {
        in_addr_t a = 0;
        if ((error = resolve_name(node, &a)) != 0)
            return error;
        family = AF_INET;
        memcpy(addr, &a, 4);
    }
    if (want != AF_UNSPEC && want != family)
        return EAI_FAMILY; /* no v4-mapped answers: the resolver only has IPv4 */

    const int socktype = hints ? hints->ai_socktype : 0;
    const int protocol = hints ? hints->ai_protocol : 0;
    static const int kinds[][2] = {{SOCK_STREAM, IPPROTO_TCP}, {SOCK_DGRAM, IPPROTO_UDP}};
    struct addrinfo *first = NULL, **link = &first;
    for (unsigned i = 0; i < sizeof kinds / sizeof kinds[0]; i++) {
        if ((socktype && socktype != kinds[i][0]) || (protocol && protocol != kinds[i][1]))
            continue;
        struct addrinfo *ai = entry(family, addr, port, kinds[i][0], kinds[i][1]);
        if (!ai) {
            GV_FREEADDRINFO(first);
            return EAI_MEMORY;
        }
        *link = ai;
        link = &ai->ai_next;
    }
    if (!first)
        return EAI_SOCKTYPE;
    if ((flags & AI_CANONNAME) && node)
        first->ai_canonname = strdup(node);
    *result = first;
    return 0;
}

void GV_FREEADDRINFO(struct addrinfo *info)
{
    while (info) {
        struct addrinfo *next = info->ai_next;
        free(info->ai_canonname);
        free(info);
        info = next;
    }
}
