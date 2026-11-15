/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * Host test for the Stream from PC title's getaddrinfo (ps5/net_resolve_ps5.c),
 * the calls WiVRn makes: the lobby's server.uri host (AI_ADDRCONFIG, AF_UNSPEC,
 * SOCK_STREAM), numeric and named, plus the edge cases libcurl may hit.
 * libSceNet's resolver is stood in for: "pc.lan" is 192.168.1.20, the rest fail.
 *   cc -DGV_RESOLVE_TEST -o test_net_resolve sim/test_net_resolve.c net_resolve_ps5.c && ./test_net_resolve
 */
#include <arpa/inet.h>
#include <netdb.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>

int gv_test_getaddrinfo(const char *, const char *, const struct addrinfo *, struct addrinfo **);
void gv_test_freeaddrinfo(struct addrinfo *);

static int lookups;
int gv_test_resolver_ntoa(const char *name, in_addr_t *address)
{
    lookups++;
    if (!strcmp(name, "pc.lan"))
        return inet_pton(AF_INET, "192.168.1.20", address) == 1 ? 0 : -1;
    return -1;
}

static int failures;
static void expect(const char *what, int ok)
{
    printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
    failures += !ok;
}

/* first answer as "family addr:port socktype", "" when none */
static int first(const char *node, const char *service, int family, int socktype, int flags, char *out, size_t n)
{
    struct addrinfo hint = {.ai_flags = flags, .ai_family = family, .ai_socktype = socktype}, *res = NULL;
    int rc = gv_test_getaddrinfo(node, service, &hint, &res);
    out[0] = 0;
    if (rc == 0 && res) {
        char a[64];
        int count = 0;
        for (struct addrinfo *i = res; i; i = i->ai_next)
            count++;
        if (res->ai_family == AF_INET) {
            struct sockaddr_in *s = (struct sockaddr_in *)res->ai_addr;
            inet_ntop(AF_INET, &s->sin_addr, a, sizeof a);
            snprintf(out, n, "4 %s:%u %d x%d", a, ntohs(s->sin_port), res->ai_socktype, count);
        } else {
            struct sockaddr_in6 *s = (struct sockaddr_in6 *)res->ai_addr;
            inet_ntop(AF_INET6, &s->sin6_addr, a, sizeof a);
            snprintf(out, n, "6 %s:%u %d x%d", a, ntohs(s->sin6_port), res->ai_socktype, count);
        }
        gv_test_freeaddrinfo(res);
    }
    return rc;
}

int main(void)
{
    char s[128];
    /* WiVRn lobby.cpp, a manual server (server.uri): AI_ADDRCONFIG, AF_UNSPEC, SOCK_STREAM, no service */
    expect("lobby: 192.168.1.20", first("192.168.1.20", NULL, AF_UNSPEC, SOCK_STREAM, AI_ADDRCONFIG, s, sizeof s) == 0 &&
                                      !strcmp(s, "4 192.168.1.20:0 1 x1"));
    expect("lobby: no lookup for a literal", lookups == 0);
    expect("lobby: pc.lan through the resolver", first("pc.lan", NULL, AF_UNSPEC, SOCK_STREAM, AI_ADDRCONFIG, s, sizeof s) == 0 &&
                                                    !strcmp(s, "4 192.168.1.20:0 1 x1") && lookups == 1);
    expect("lobby: unknown name fails", first("nowhere.lan", NULL, AF_UNSPEC, SOCK_STREAM, AI_ADDRCONFIG, s, sizeof s) == EAI_NONAME);
    expect("IPv6 literal", first("fe80::1", "9757", AF_UNSPEC, SOCK_STREAM, 0, s, sizeof s) == 0 && !strcmp(s, "6 fe80::1:9757 1 x1"));
    expect("both socket types", first("10.0.0.2", "80", AF_UNSPEC, 0, 0, s, sizeof s) == 0 && !strcmp(s, "4 10.0.0.2:80 1 x2"));
    expect("UDP only", first("10.0.0.2", "9757", AF_INET, SOCK_DGRAM, 0, s, sizeof s) == 0 && !strcmp(s, "4 10.0.0.2:9757 2 x1"));
    expect("AI_NUMERICHOST refuses a name", first("pc.lan", NULL, AF_UNSPEC, 0, AI_NUMERICHOST, s, sizeof s) == EAI_NONAME);
    expect("passive any", first(NULL, "9757", AF_INET, SOCK_STREAM, AI_PASSIVE, s, sizeof s) == 0 && !strcmp(s, "4 0.0.0.0:9757 1 x1"));
    expect("loopback", first(NULL, "9757", AF_UNSPEC, SOCK_STREAM, 0, s, sizeof s) == 0 && !strcmp(s, "4 127.0.0.1:9757 1 x1"));
    expect("localhost", first("localhost", NULL, AF_UNSPEC, SOCK_STREAM, 0, s, sizeof s) == 0 && !strcmp(s, "4 127.0.0.1:0 1 x1"));
    expect("IPv4 literal with AF_INET6 asked", first("10.0.0.2", NULL, AF_INET6, 0, 0, s, sizeof s) == EAI_FAMILY);
    expect("service name refused", first("10.0.0.2", "http", AF_UNSPEC, 0, 0, s, sizeof s) == EAI_SERVICE);
    expect("nothing asked", first(NULL, NULL, AF_UNSPEC, 0, 0, s, sizeof s) == EAI_NONAME);
    printf("%s\n", failures ? "test_net_resolve: FAILED" : "test_net_resolve: PASS");
    return failures != 0;
}
