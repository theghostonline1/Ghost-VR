/* The game's web requests, said with their answers. Beat Saber's first-start "Select Region" list came up
 * empty on a console signed out of PSN (report 411: sceNpGetAccountIdA -> 0x80550006, 246 add-ons
 * installed; the player's photo shows the heading with nothing under it), and nothing in its log said where
 * that list comes from: its makers' servers over libSceHttp, PSN's web API, or neither. Every call is passed
 * on untouched; the first requests of each kind are logged as host + path with their HTTP status (no
 * query string, no body: account details stay out of the report).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "vr2.h"
#include "hooks_decl.h"

#define NET_N 32
#define NET_LOGGED 24
static struct {
  s32 id;
  char host[48];
} g_conn[NET_N];
static struct {
  s64 id;
  char what[112];
} g_req[NET_N];
static volatile u32 g_conn_i, g_req_i, g_sent_n, g_status_n, g_web_n, g_web_sent_n;

/* path up to its query string */
static void path_only(char *out, size_t n, const char *path) {
  size_t i = 0;
  for (; path && path[i] && path[i] != '?' && i + 1 < n; i++)
    out[i] = path[i];
  out[i] = 0;
}

static const char *conn_host(s32 id) {
  for (int i = 0; i < NET_N; i++)
    if (g_conn[i].id == id && g_conn[i].host[0])
      return g_conn[i].host;
  return "?";
}

static void req_keep(s64 id, const char *what) {
  u32 k = __atomic_fetch_add(&g_req_i, 1, __ATOMIC_RELAXED) % NET_N;
  g_req[k].id = id;
  agent_snprintf(g_req[k].what, sizeof g_req[k].what, "%s", what);
}

static const char *req_what(s64 id) {
  for (int i = 0; i < NET_N; i++)
    if (g_req[i].id == id && g_req[i].what[0])
      return g_req[i].what;
  return "?";
}

s32 h_sceHttpCreateConnection(s32 tmpl, const char *server, const char *scheme, u16 port, s32 keepalive) {
  s32 rc = CALL_ORIG(s32(*)(s32, const char *, const char *, u16, s32), sceHttpCreateConnection, tmpl, server, scheme,
                     port, keepalive);
  if (rc > 0) {
    u32 k = __atomic_fetch_add(&g_conn_i, 1, __ATOMIC_RELAXED) % NET_N;
    g_conn[k].id = rc;
    agent_snprintf(g_conn[k].host, sizeof g_conn[k].host, "%s://%s:%u", scheme ? scheme : "?", server ? server : "?",
                   port);
  }
  return rc;
}

s32 h_sceHttpCreateRequest2(s32 conn, const char *method, const char *path, u64 length) {
  s32 rc = CALL_ORIG(s32(*)(s32, const char *, const char *, u64), sceHttpCreateRequest2, conn, method, path, length);
  if (rc > 0) {
    char p[64], what[112];
    path_only(p, sizeof p, path);
    agent_snprintf(what, sizeof what, "%s %s%s", method ? method : "?", conn_host(conn), p);
    req_keep(rc, what);
  }
  return rc;
}

s32 h_sceHttpSendRequest(s32 req, const void *data, u64 size) {
  s32 rc = CALL_ORIG(s32(*)(s32, const void *, u64), sceHttpSendRequest, req, data, size);
  LOG_FIRST(g_sent_n, NET_LOGGED, "http: %s -> 0x%x", req_what(req), rc);
  return rc;
}

s32 h_sceHttpGetStatusCode(s32 req, s32 *status) {
  s32 rc = CALL_ORIG(s32(*)(s32, s32 *), sceHttpGetStatusCode, req, status);
  LOG_FIRST(g_status_n, NET_LOGGED, "http: %s answered %d (0x%x)", req_what(req), rc == 0 && status ? *status : -1, rc);
  return rc;
}

/* PSN's web API: an API group (userProfile, commerce, ...) and a path on it */
s32 h_sceNpWebApiCreateRequest(s32 ctx, const char *group, const char *path, s32 method, const void *content,
                               s64 *id) {
  s32 rc = CALL_ORIG(s32(*)(s32, const char *, const char *, s32, const void *, s64 *), sceNpWebApiCreateRequest, ctx,
                     group, path, method, content, id);
  char p[64], what[112];
  path_only(p, sizeof p, path);
  agent_snprintf(what, sizeof what, "%s %s", group ? group : "?", p);
  if (rc == 0 && id)
    req_keep(*id, what);
  LOG_FIRST(g_web_n, NET_LOGGED, "npwebapi: request %s (method %d) -> 0x%x", what, method, rc);
  return rc;
}

/* the answer option's first field is the HTTP status */
s32 h_sceNpWebApiSendRequest2(s64 id, const void *data, u64 size, s32 *answer) {
  s32 rc = CALL_ORIG(s32(*)(s64, const void *, u64, s32 *), sceNpWebApiSendRequest2, id, data, size, answer);
  LOG_FIRST(g_web_sent_n, NET_LOGGED, "npwebapi: %s -> 0x%x, HTTP %d", req_what(id), rc, answer ? *answer : -1);
  return rc;
}
