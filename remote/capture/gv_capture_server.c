/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * gv_capture_server.c: the capture helper's server (gv_capture_proto.h). One
 * title at a time on 127.0.0.1: it says what to capture, the helper opens
 * Avcap2 (gv_avcap_api.h) and sends every access unit with its capture time
 * and the system mix as PCM until the title leaves; then Avcap2 is closed so
 * Ghost Stream or the system can have it. Exits when no title came for
 * idle_exit_s. The console links it with gv_avcap.c into gv-capture.elf; the
 * Mac runs it in a thread over tests/gv_avcap_mac.cpp (the capture simulated).
 */
#include "gv_capture_server.h"

#include "../ps5/gv_avcap_api.h"
#include "gv_capture_proto.h"

#include <errno.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#ifdef GV_CAPTURE_SIM
uint64_t gv_avcap_sim_truth(void); /* tests/gv_avcap_mac.cpp: the barcode of the last access unit read */
#endif

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0 /* the Mac: SO_NOSIGPIPE on the socket instead */
#endif

static FILE *g_logf;
static const char *g_log_path;
static int g_client = -1;
static pthread_mutex_t g_send = PTHREAD_MUTEX_INITIALIZER;

static uint64_t mono_ns(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static int send_all(int fd, const void *p, size_t n) {
  const uint8_t *b = p;
  while (n) {
    ssize_t r = send(fd, b, n, MSG_NOSIGNAL);
    if (r < 0 && errno == EINTR) continue;
    if (r <= 0) return -1;
    b += r;
    n -= (size_t)r;
  }
  return 0;
}

/* header + up to two pieces of payload, as one message */
static int send_msg(int fd, uint8_t type, uint8_t flags, uint64_t captured, uint16_t w, uint16_t h, uint64_t truth,
                    const void *a, size_t an, const void *b, size_t bn) {
  gv_cap_msg m = {.magic = GV_CAP_MAGIC, .type = type, .flags = flags, .width = w, .bytes = (uint32_t)(an + bn),
                  .height = h, .captured_ns = captured, .truth = truth};
  pthread_mutex_lock(&g_send);
  m.sent_ns = mono_ns();
  int r = send_all(fd, &m, sizeof m);
  if (!r && an) r = send_all(fd, a, an);
  if (!r && bn) r = send_all(fd, b, bn);
  pthread_mutex_unlock(&g_send);
  return r;
}

static void log_line(const char *line) {
  if (g_log_path && !g_logf) g_logf = fopen(g_log_path, "w");
  FILE *f = g_logf ? g_logf : stderr;
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  fprintf(f, "%10.3f gv-capture: %s\n", ts.tv_sec + ts.tv_nsec / 1e9, line);
  fflush(f);
  if (g_logf && ftell(g_logf) > (1 << 20)) { /* keep it small: start over */
    fclose(g_logf);
    g_logf = NULL;
  }
  int fd = g_client;
  if (fd >= 0) send_msg(fd, GV_CAP_LOG, 0, 0, 0, 0, 0, line, strlen(line), NULL, 0);
}

static void logf_(const char *fmt, ...) {
  char line[512];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(line, sizeof line, fmt, ap);
  va_end(ap);
  log_line(line);
}

static int read_full(int fd, void *p, size_t n, int timeout_ms) {
  uint8_t *b = p;
  while (n) {
    struct pollfd pf = {.fd = fd, .events = POLLIN};
    if (poll(&pf, 1, timeout_ms) <= 0) return -1;
    ssize_t r = recv(fd, b, n, 0);
    if (r < 0 && errno == EINTR) continue;
    if (r <= 0) return -1;
    b += r;
    n -= (size_t)r;
  }
  return 0;
}

/* one title, from its hello until it leaves */
static void serve_client(int fd, volatile int *stop) {
  gv_cap_hello h;
  if (read_full(fd, &h, sizeof h, 3000) || h.magic != GV_CAP_MAGIC || h.version != GV_CAP_VERSION) {
    logf_("a client that isn't a Ghost VR title of this version: closed");
    return;
  }
  logf_("title asks res %d, %d fps, %s, %u kbps, audio %d, system UI %s", h.res, h.fps, h.hevc ? "HEVC" : "H.264", h.kbps,
        h.audio, h.no_system_ui ? "left out" : "in");
  g_client = fd;
  gv_avcap_config c = {.res = h.res, .fps = h.fps, .hevc = h.hevc, .kbps = h.kbps, .audio = h.audio, .no_system_ui = h.no_system_ui};
  int r = gv_avcap_open(&c, log_line);
  if (r) {
    char msg[96];
    snprintf(msg, sizeof msg, "Avcap2 capture couldn't start (%#x)%s", (unsigned)r, gv_avcap_taken() ? GV_CAP_TAKEN : "");
    log_line(msg);
    g_client = -1;
    send_msg(fd, GV_CAP_ERROR, 0, 0, 0, 0, 0, msg, strlen(msg), NULL, 0);
    return;
  }
  /* READY carries the capture's size: smaller than asked when the TV's mode is (a title that
   * doesn't read it, before 0.9.18, ignores the fields) */
  uint32_t cw = 0, ch = 0;
  const int opened = gv_avcap_opened(&cw, &ch);
  logf_("capture open: res %d, %ux%u%s", opened, cw, ch, opened && opened != h.res ? " (smaller than asked)" : "");
  size_t plen = 0;
  const uint8_t *params = gv_avcap_params(&plen);
  if (send_msg(fd, GV_CAP_READY, 0, 0, (uint16_t)cw, (uint16_t)ch, 0, params, plen, NULL, 0)) {
    g_client = -1;
    gv_avcap_close();
    return;
  }
  const size_t vcap = 8u << 20;
  uint8_t *buf = malloc(vcap);
  float *pcm = malloc(2 * 4096 * sizeof(float));
  uint64_t frames = 0, keys = 0, pcm_frames = 0, t_report = mono_ns();
  const char *why = "the title left";
  while (buf && pcm && !(stop && *stop)) {
    int busy = 0;
    struct pollfd pf = {.fd = fd, .events = POLLIN};
    if (poll(&pf, 1, 0) > 0) {
      uint8_t cmd[16];
      ssize_t n = recv(fd, cmd, sizeof cmd, 0);
      if (n <= 0) break;
      for (ssize_t i = 0; i < n; i++) {
        if (cmd[i] == GV_CAP_CMD_KEY) gv_avcap_request_key();
        if (cmd[i] == GV_CAP_CMD_STOP) goto done;
      }
    }
    int key = 0;
    uint64_t age = 0;
    uint32_t w = 0, hh = 0;
    r = gv_avcap_read_video(buf, vcap, &key, &age, &w, &hh);
    if (r < 0) {
      why = "the capture ended";
      logf_("capture ended (%#x)", (unsigned)r);
      break;
    }
    if (r > 0) {
      busy = 1;
      const uint64_t captured = mono_ns() - age * 1000;
      uint64_t truth = 0;
#ifdef GV_CAPTURE_SIM
      truth = gv_avcap_sim_truth();
#endif
      plen = 0;
      params = key ? gv_avcap_params(&plen) : NULL;
      if (send_msg(fd, GV_CAP_VIDEO, key ? GV_CAP_KEY : 0, captured, (uint16_t)w, (uint16_t)hh, truth, params, plen, buf,
                   (size_t)r)) {
        why = "the title stopped reading";
        break;
      }
      frames++;
      keys += key != 0;
    }
    int n = gv_avcap_read_pcm(pcm, 4096);
    if (n > 0) {
      busy = 1;
      pcm_frames += (uint64_t)n;
      if (send_msg(fd, GV_CAP_PCM, 0, mono_ns(), 0, 0, 0, pcm, (size_t)n * 2 * sizeof(float), NULL, 0)) {
        why = "the title stopped reading";
        break;
      }
    }
    const uint64_t now = mono_ns();
    if (now - t_report > 10000000000ull) {
      logf_("%llu frames (%llu key), %.1f s of sound so far", (unsigned long long)frames, (unsigned long long)keys,
            pcm_frames / 48000.0);
      t_report = now;
    }
    if (!busy) usleep(1000);
  }
done:
  g_client = -1;
  logf_("%s: %llu frames (%llu key), %.1f s of sound; capture closed", why, (unsigned long long)frames,
        (unsigned long long)keys, pcm_frames / 48000.0);
  gv_avcap_close();
  free(buf);
  free(pcm);
}

int gv_capture_serve(const gv_capture_opts *o) {
  g_log_path = o->log_path;
  int ls = socket(AF_INET, SOCK_STREAM, 0);
  int one = 1;
  setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
  struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons((uint16_t)(o->port ? o->port : GV_CAP_PORT)),
                          .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
  if (ls < 0 || bind(ls, (struct sockaddr *)&a, sizeof a) || listen(ls, 2)) {
    logf_("can't listen on 127.0.0.1:%d (%s): another helper runs already", ntohs(a.sin_port), strerror(errno));
    if (ls >= 0) close(ls);
    return 1;
  }
  logf_("waiting for a Ghost VR title on 127.0.0.1:%d", ntohs(a.sin_port));
  uint64_t idle_since = mono_ns();
  while (!(o->stop && *o->stop)) {
    struct pollfd pf = {.fd = ls, .events = POLLIN};
    if (poll(&pf, 1, 250) <= 0) {
      if (o->idle_exit_s > 0 && mono_ns() - idle_since > (uint64_t)o->idle_exit_s * 1000000000ull) {
        logf_("no title for %d s: exiting", o->idle_exit_s);
        break;
      }
      continue;
    }
    int fd = accept(ls, NULL, NULL);
    if (fd < 0) continue;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
#ifdef SO_NOSIGPIPE
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
    int sb = 8 << 20;
    setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &sb, sizeof sb);
    serve_client(fd, o->stop);
    close(fd);
    idle_since = mono_ns();
  }
  close(ls);
  return 0;
}
