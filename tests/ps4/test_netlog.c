// SPDX-License-Identifier: GPL-3.0-or-later
// TGOVR's web request log (netlog.c, extracted by run.sh) against stand-in libSceHttp / libSceNpWebApi: every call
// reaches the console's own with its arguments and its answer comes back unchanged; the log names host + path
// (no query string) with the HTTP status. Report 411 (Beat Saber's empty "Select Region") had no line saying
// where that list comes from.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef int s32;
typedef long long s64;
typedef unsigned long long u64;

static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)
static char g_log[8192];
static void LOG(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  size_t n = strlen(g_log);
  vsnprintf(g_log + n, sizeof g_log - n, fmt, ap);
  va_end(ap);
  strncat(g_log, "\n", sizeof g_log - strlen(g_log) - 1);
}
#define LOG_FIRST(counter, n, ...) do { if (__atomic_fetch_add(&(counter), 1, __ATOMIC_RELAXED) < (n)) LOG(__VA_ARGS__); } while (0)
#define agent_snprintf snprintf
#define CALL_ORIG(type, name, ...) (((type)orig_##name)(__VA_ARGS__))

/* the console's libraries */
static char got_server[64], got_path[128];
static u16 got_port;
static s32 sim_conn(s32 tmpl, const char *server, const char *scheme, u16 port, s32 ka) {
  snprintf(got_server, sizeof got_server, "%s", server);
  got_port = port;
  return tmpl == 1 ? 0x20 : (s32)0x80431001;
}
static s32 sim_req(s32 conn, const char *method, const char *path, u64 len) {
  snprintf(got_path, sizeof got_path, "%s", path);
  return conn == 0x20 ? 0x30 : (s32)0x80431002;
}
static s32 sim_send(s32 req, const void *d, u64 n) { return req == 0x30 ? 0 : (s32)0x80431003; }
static s32 sim_status(s32 req, s32 *st) { *st = 404; return 0; }
static s32 sim_web_req(s32 ctx, const char *g, const char *p, s32 m, const void *c, s64 *id) { *id = 0x1234567890ll; return 0; }
static s32 sim_web_send(s64 id, const void *d, u64 n, s32 *answer) { if (answer) *answer = 403; return (s32)0x82000001; }
static void *orig_sceHttpCreateConnection = (void *)sim_conn, *orig_sceHttpCreateRequest2 = (void *)sim_req,
            *orig_sceHttpSendRequest = (void *)sim_send, *orig_sceHttpGetStatusCode = (void *)sim_status,
            *orig_sceNpWebApiCreateRequest = (void *)sim_web_req, *orig_sceNpWebApiSendRequest2 = (void *)sim_web_send;

#include "netlog_src.inc"

int main(void) {
  s32 c = h_sceHttpCreateConnection(1, "api.example.net", "https", 443, 1);
  EXPECT("the connection is the console's, its arguments passed on", c == 0x20 && !strcmp(got_server, "api.example.net") && got_port == 443);
  s32 r = h_sceHttpCreateRequest2(c, "GET", "/regions/list?user=1234&token=secret", 0);
  EXPECT("the request is the console's, the full path passed on", r == 0x30 && !strcmp(got_path, "/regions/list?user=1234&token=secret"));
  EXPECT("send answers what the console answered", h_sceHttpSendRequest(r, 0, 0) == 0);
  s32 st = 0;
  EXPECT("status answers what the console answered", h_sceHttpGetStatusCode(r, &st) == 0 && st == 404);
  EXPECT("log: host + path with the status", strstr(g_log, "http: GET https://api.example.net:443/regions/list answered 404") != 0);
  EXPECT("log: no query string (account details stay out)", strstr(g_log, "secret") == 0 && strstr(g_log, "user=") == 0);
  EXPECT("a failed connection is the console's failure", h_sceHttpCreateConnection(2, "x", "http", 80, 0) == (s32)0x80431001);
  s64 id = 0;
  EXPECT("web API request is the console's", h_sceNpWebApiCreateRequest(1, "userProfile", "/v1/users/me/profile?fields=x", 1, 0, &id) == 0 && id == 0x1234567890ll);
  s32 answer[8] = {0};
  EXPECT("web API send answers what the console answered", h_sceNpWebApiSendRequest2(id, 0, 0, answer) == (s32)0x82000001 && answer[0] == 403);
  EXPECT("log: web API group + path with the HTTP status", strstr(g_log, "npwebapi: userProfile /v1/users/me/profile -> 0x82000001, HTTP 403") != 0);
  EXPECT("a send with no answer option logs -1, no read", h_sceNpWebApiSendRequest2(id, 0, 0, 0) == (s32)0x82000001);
  for (int i = 0; i < 40; i++)
    h_sceHttpSendRequest(r, 0, 0);
  int lines = 0;
  for (const char *p = g_log; (p = strstr(p, "http: GET")); p++)
    lines++;
  EXPECT("at most 24 sends and 24 statuses said", lines <= 48);
  printf("%s: test_netlog\n", fails ? "FAIL" : "ok");
  return fails != 0;
}
