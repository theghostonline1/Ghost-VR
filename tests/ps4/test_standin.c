// SPDX-License-Identifier: GPL-3.0-or-later
// The stand-in headset for console runs (core/standin.h), both TGOVR halves on the host: the payload's real
// standin_srv.c (the run's file, its port, the copies into the game) and the agent's real standin.c, the game's memory
// being this process. A client talks to the port as tools/console/gvr_view.py does: worn without a head, the run's head
// and buttons, a picture of both eyes, the log, and everything off again once the file goes or runs out.
#include <arpa/inet.h>
#include <math.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include "agent.h"
#include "vr2.h"

static int fails, checks;
#define EXPECT(what, cond) do { checks++; if (!(cond)) { printf("FAIL %s\n", what); fails++; } } while (0)
static int g_verbose;
void agent_log(const char *fmt, ...) {
  if (!g_verbose) return;
  va_list ap; va_start(ap, fmt); printf("  agent: "); vprintf(fmt, ap); printf("\n"); va_end(ap);
}
struct vr_state g_vr;

/* ---------------------------------------------------------------- the agent (standin.c, the real file) */
#include "../../ps4/agent/standin.c"

/* ---------------------------------------------------------------- what standin_srv.c takes from main.c */
static char g_title[16] = "CUSA00000";
static uint8_t g_image[0x400];     /* the agent's image before it goes in */
static uint64_t g_base = 0x40000000; /* where the fake agent sits in the "game" */
static uint8_t *g_mirror = g_image;
#define IN_VA 0x100
#define OUT_VA 0x200
static uint64_t agent_sym(const char *name) {
  return !strcmp(name, "g_standin") ? IN_VA : !strcmp(name, "g_standin_out") ? OUT_VA : 0;
}
static void say(const char *fmt, ...) {
  if (!g_verbose) return;
  va_list ap; va_start(ap, fmt); printf("  payload: "); vprintf(fmt, ap); printf("\n"); va_end(ap);
}
static uint64_t mono_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
}
/* the game's memory: the two globals at their fake addresses, anything else a real pointer (the shot's pixels) */
static void *at(uint64_t addr, size_t n) {
  if (addr >= g_base + IN_VA && addr + n <= g_base + IN_VA + sizeof g_standin)
    return (uint8_t *)&g_standin + (addr - g_base - IN_VA);
  if (addr >= g_base + OUT_VA && addr + n <= g_base + OUT_VA + sizeof g_standin_out)
    return (uint8_t *)&g_standin_out + (addr - g_base - OUT_VA);
  return (void *)addr;
}
static int kernel_proc_copyin(pid_t pid, const void *src, uint64_t addr, size_t n) {
  (void)pid, memcpy(at(addr, n), src, n);
  return 0;
}
static int kernel_proc_copyout(pid_t pid, uint64_t addr, void *dst, size_t n) {
  (void)pid, memcpy(dst, at(addr, n), n);
  return 0;
}
#ifndef MSG_NOSIGNAL /* macOS: SIGPIPE is ignored in main */
#define MSG_NOSIGNAL 0
#endif
#include "../../ps4/payload/standin_srv.c"

/* ---------------------------------------------------------------- the game's side: the frame loop and the mirror */
static volatile int g_stop;
static uint8_t g_px[1920 * 1080 * 4]; /* the shot buffer: left eye red, right eye blue (B G R A) */

static void *game(void *arg) {
  (void)arg;
  for (unsigned n = 0; !g_stop; n++) {
    standin_loop(1); /* serve()'s pass */
    if (n % 5 == 0) { /* watch_headset, every 100 ms here: nobody wears the headset */
      g_vr.hmd_off_real = 1;
      g_vr.hmd_off = !standin_worn(0);
      standin_tick();
    }
    if (standin_shot_wanted()) { /* the mirror thread with the next frame (test_mirror.c has the dispatches) */
      for (int y = 0; y < 1080; y++)
        for (int x = 0; x < 1920; x++) {
          uint8_t *p = g_px + ((size_t)y * 1920 + (size_t)x) * 4;
          p[0] = x < 960 ? 0 : 200, p[1] = 0, p[2] = x < 960 ? 200 : 0, p[3] = 255;
        }
      g_standin_out.shot_w = 1920, g_standin_out.shot_h = 1080, g_standin_out.shot_pitch = 1920;
      g_standin_out.shot_at = (uint64_t)g_px, g_standin_out.shot_err = 0;
      __atomic_store_n(&g_standin_out.shot_done, g_standin.shot_ask, __ATOMIC_RELEASE);
    }
    usleep(20000);
  }
  return NULL;
}

/* ---------------------------------------------------------------- the run's side */
static char g_file[512];
static void write_file(long long until) {
  FILE *f = fopen(g_file, "w");
  fprintf(f, "until=%lld\n", until);
  fclose(f);
}

static int dial(void) {
  int s = socket(AF_INET, SOCK_STREAM, 0);
  struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(STANDIN_PORT_PS4)};
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (connect(s, (struct sockaddr *)&a, sizeof a) != 0) {
    close(s);
    return -1;
  }
  return s;
}
static int dial_within(int ms) {
  for (int t = 0; t < ms; t += 100) {
    int s = dial();
    if (s >= 0)
      return s;
    usleep(100000);
  }
  return -1;
}
static int closed_within(int ms) {
  for (int t = 0; t < ms; t += 100) {
    int s = dial();
    if (s < 0)
      return 1;
    close(s);
    usleep(100000);
  }
  return 0;
}
/* one line out, then the answer up to "." (lines) or one line */
static void ask(int s, const char *cmd, char *out, size_t n, int multi) {
  send(s, cmd, strlen(cmd), 0), send(s, "\n", 1, 0);
  size_t got = 0;
  out[0] = 0;
  while (got < n - 1) {
    struct pollfd p = {s, POLLIN, 0};
    if (poll(&p, 1, 8000) <= 0)
      break;
    ssize_t k = recv(s, out + got, 1, 0);
    if (k <= 0)
      break;
    got++;
    out[got] = 0;
    if (out[got - 1] == '\n' && (!multi || (got >= 2 && (got == 2 || out[got - 3] == '\n') && out[got - 2] == '.')))
      break;
  }
}
static size_t read_n(int s, uint8_t *buf, size_t n) {
  size_t got = 0;
  while (got < n) {
    struct pollfd p = {s, POLLIN, 0};
    if (poll(&p, 1, 8000) <= 0)
      break;
    ssize_t k = recv(s, buf + got, n - got, 0);
    if (k <= 0)
      break;
    got += (size_t)k;
  }
  return got;
}
static void settle(void) { usleep(1300000); } /* the serve loop reads the file once a second */
/* up to ms for what the serve loop and the agent do at their own pace (a loaded Mac runs the loop slower) */
#define WAIT_FOR(c, ms) for (int w_ = 0; w_ < (ms) / 20 && !(c); w_++) usleep(20000)

int main(int argc, char **argv) {
  g_verbose = argc > 2 && strcmp(argv[2], "serve");
  signal(SIGPIPE, SIG_IGN);
  if (argc < 2) {
    fprintf(stderr, "usage: test_standin <dir>\n");
    return 2;
  }
  snprintf(g_file, sizeof g_file, "%s", STANDIN_FILE);
  unlink(g_file);
  const long long now = (long long)time(NULL);

  /* the file's text */
  char t[64];
  snprintf(t, sizeof t, "until=%lld\n", now + 600);
  EXPECT("until ahead: live", standin_text_live(t, now));
  snprintf(t, sizeof t, "until=%lld", now - 1);
  EXPECT("until passed: off", !standin_text_live(t, now));
  snprintf(t, sizeof t, "until=%lld", now + STANDIN_MAX_S + 10);
  EXPECT("until too far ahead (a broken clock): off", !standin_text_live(t, now));
  EXPECT("no text: off", !standin_text_live(NULL, now) && !standin_text_live("", now) && !standin_text_live("on", now));
  snprintf(t, sizeof t, "# run 1\nuntil=%lld\n", now + 60);
  EXPECT("a comment line before it", standin_text_live(t, now));
  /* the head's turn: yaw 90 takes forward (-z) to the left (-x), pitch 90 to up */
  float q[4];
  const float s45 = sinf((float)M_PI / 4), c45 = cosf((float)M_PI / 4);
  standin_head_quat(s45, c45, 0, 1, 0, 1, q);
  EXPECT("yaw 90 is about +y", fabsf(q[1] - s45) < 1e-5f && fabsf(q[3] - c45) < 1e-5f && fabsf(q[0]) < 1e-6f);
  standin_head_quat(0, 1, s45, c45, 0, 1, q);
  EXPECT("pitch 90 is about +x", fabsf(q[0] - s45) < 1e-5f && fabsf(q[3] - c45) < 1e-5f && fabsf(q[1]) < 1e-6f);

  /* no file: the game is set up as ever, nobody listens */
  standin_settings(0);
  memcpy(&g_standin, g_image + IN_VA, sizeof g_standin); /* the image goes into the game */
  EXPECT("no file: the agent isn't told to stand in", g_standin.on == 0 && g_sin_at == g_base + IN_VA);
  EXPECT("no file: the sensor counts", standin_worn(0) == 0 && standin_worn(1) == 1);
  standin_server_start();
  pthread_t gt;
  pthread_create(&gt, NULL, game, NULL);
  if (argc > 3 && !strcmp(argv[2], "serve")) { /* gvr-view against this server (tests/console/test_gvr_view.py) */
    write_file(now + 600);
    sleep((unsigned)atoi(argv[3]));
    unlink(g_file);
    g_stop = 1;
    pthread_join(gt, NULL);
    return 0;
  }
  usleep(1500000);
  int s = dial();
  EXPECT("no file: no port", s < 0);
  if (s >= 0)
    close(s);

  /* a run stands in */
  write_file(now + 600);
  WAIT_FOR(standin_on() && g_vr.hmd_off == 0, 4000);
  EXPECT("the file: the game is told worn, the sensor says no", standin_on() && g_vr.hmd_off == 0 &&
                                                                  g_vr.hmd_off_real == 1);
  s = dial_within(3000);
  EXPECT("the file: the port opens", s >= 0);
  if (s < 0) {
    printf("test_standin: FAILED (no port)\n");
    return 1;
  }
  char a[4096];
  ask(s, "ping", a, sizeof a, 0);
  EXPECT("ping", !strcmp(a, "pong\n"));
  ask(s, "state", a, sizeof a, 1);
  EXPECT("state: the game", strstr(a, "session ps4 CUSA00000\n") != NULL);
  EXPECT("state: worn as told, not by the sensor", strstr(a, "headset worn 1 real 0\n") != NULL);
  EXPECT("state: the stand-in", strstr(a, "standin 1\n") != NULL);
  if (g_verbose)
    printf("%s", a);

  /* the head: 90 to the left of the seat's forward */
  ask(s, "head 90 0", a, sizeof a, 0);
  usleep(100000);
  float p[3] = {0.1f, 1.2f, 0.3f}, rel[4];
  EXPECT("head: ok", !strcmp(a, "ok\n"));
  EXPECT("head: the agent takes the run's", standin_head(1, p, rel) == 1 && fabsf(rel[1] - s45) < 1e-5f &&
                                                fabsf(rel[3] - c45) < 1e-5f);
  EXPECT("head: the place stays where the head was", p[0] == 0.1f && p[1] == 1.2f && p[2] == 0.3f);
  ask(s, "state", a, sizeof a, 1);
  EXPECT("state: the head is the run's", strstr(a, "(stand-in)") != NULL);
  ask(s, "head off", a, sizeof a, 0);
  usleep(100000);
  EXPECT("head off: the tracker's again", standin_head(1, p, rel) == 0);

  /* buttons */
  struct sense_state ss;
  memset(&ss, 0, sizeof ss);
  EXPECT("no press: the controller's own", standin_hand(1, 1, &ss) == 1 && ss.buttons == 0);
  ask(s, "press right cross,r2", a, sizeof a, 0);
  usleep(100000);
  memset(&ss, 0, sizeof ss);
  EXPECT("press: ok", !strcmp(a, "ok\n"));
  EXPECT("press: a controller that isn't on still presses", standin_hand(1, 0, &ss) == 1 && ss.connected);
  EXPECT("press: cross and the trigger", ss.buttons == (0x4000u | 0x200u) && ss.trigger == 255 && ss.r2 == 255);
  ask(s, "press left square 150", a, sizeof a, 0);
  usleep(60000);
  memset(&ss, 0, sizeof ss);
  standin_hand(0, 1, &ss);
  EXPECT("a timed press is held", ss.buttons == 0x8000u);
  usleep(300000);
  memset(&ss, 0, sizeof ss);
  standin_hand(0, 1, &ss);
  EXPECT("a timed press lets go", ss.buttons == 0);
  ask(s, "stick left 0.5 -1", a, sizeof a, 0);
  usleep(100000);
  memset(&ss, 0, sizeof ss);
  standin_hand(0, 1, &ss);
  EXPECT("stick", ss.stick[0] == 0.5f && ss.stick[1] == -1.0f);
  ask(s, "press right jump", a, sizeof a, 0);
  EXPECT("an unknown button is refused", !strcmp(a, "ERR buttons\n"));
  ask(s, "press middle cross", a, sizeof a, 0);
  EXPECT("an unknown hand is refused", !strcmp(a, "ERR hand\n"));
  ask(s, "release all", a, sizeof a, 0);
  usleep(100000);
  memset(&ss, 0, sizeof ss);
  EXPECT("release: the controllers' own again", standin_hand(1, 1, &ss) == 1 && ss.buttons == 0 &&
                                                    standin_hand(0, 0, &ss) == 0);

  /* a picture of both eyes, half size */
  ask(s, "shot 2", a, sizeof a, 0);
  size_t bytes = 0;
  EXPECT("shot: OK and its size", sscanf(a, "OK %zu", &bytes) == 1 && bytes > 0);
  uint8_t *img = malloc(bytes ? bytes : 1);
  size_t got = read_n(s, img, bytes);
  EXPECT("shot: all of it came", got == bytes);
  unsigned w = 0, h = 0;
  int hn = 0;
  EXPECT("shot: a 960 x 540 PPM", sscanf((char *)img, "P6\n%u %u\n255\n%n", &w, &h, &hn) == 2 && w == 960 && h == 540 &&
                                      bytes == (size_t)hn + (size_t)w * h * 3);
  if (hn && w == 960 && h == 540) {
    const uint8_t *l = img + hn + ((size_t)100 * w + 100) * 3, *r = img + hn + ((size_t)100 * w + 700) * 3;
    EXPECT("shot: the left eye red (B G R A -> R G B)", l[0] == 200 && l[1] == 0 && l[2] == 0);
    EXPECT("shot: the right eye blue", r[0] == 0 && r[1] == 0 && r[2] == 200);
  }
  free(img);

  /* the log */
  FILE *lf = fopen(OUT_DIR "/agent.log", "w");
  fprintf(lf, "vr2: headset worn (stand-in)\nlast line\n");
  fclose(lf);
  ask(s, "log", a, sizeof a, 1);
  EXPECT("log: the newest lines, then .", strstr(a, "last line\n.\n") != NULL);
  ask(s, "frobnicate", a, sizeof a, 0);
  EXPECT("an unknown command", !strcmp(a, "ERR unknown\n"));

  /* the run ends: the file goes */
  unlink(g_file);
  WAIT_FOR(!standin_on() && g_vr.hmd_off == 1, 4000);
  EXPECT("no file: the sensor again", !standin_on() && g_vr.hmd_off == 1);
  ask(s, "ping", a, sizeof a, 0);
  EXPECT("no file: the open connection ends", a[0] == 0);
  close(s);
  EXPECT("no file: the port closes", closed_within(3000));

  /* a file that ran out counts as none */
  write_file(now - 5);
  settle();
  EXPECT("an old file: off", !standin_on() && closed_within(1500));
  /* the game ends: nothing to stand in for, the port says so */
  write_file(now + 600);
  settle();
  standin_reset();
  s = dial_within(3000);
  if (s >= 0) {
    ask(s, "state", a, sizeof a, 1);
    EXPECT("no game: session none", strstr(a, "session none\n") != NULL);
    ask(s, "shot", a, sizeof a, 0);
    EXPECT("no game: no shot", !strcmp(a, "ERR no game\n"));
    /* nothing reads the file for the serve loop without a game: the connection still ends with it */
    unlink(g_file);
    ask(s, "ping", a, sizeof a, 0);
    EXPECT("no game, no file: the open connection ends", a[0] == 0);
    close(s);
  } else {
    EXPECT("no game: the port is still open for the run", 0);
  }
  unlink(g_file);
  g_stop = 1;
  pthread_join(gt, NULL);
  printf("test_standin: %d checks, %s\n", checks, fails ? "FAILED" : "all ok");
  return fails != 0;
}
