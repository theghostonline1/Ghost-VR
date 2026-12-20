// SPDX-License-Identifier: GPL-3.0-or-later
// AstroBotVR2 and TGOVR on one console (report 635): the control port both serve (9087; another number here), with real
// sockets, as macOS lets a program listen on the loopback address while another listens on every address just as the PS5
// does. TGOVR's functions are main.c's, extracted by run.sh; AstroBotVR2's are its 1.1.12 payload's. Built twice: OLD is
// Ghost VR 1.4.1's, where both stay and both go into the game.
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static int fails, checks;
#define EXPECT(what, cond) do { checks++; if (!(cond)) { printf("FAIL %s (line %d)\n", what, __LINE__); fails++; } } while (0)
static void say(const char *f, ...) { if (getenv("V")) { va_list ap; va_start(ap, f), vprintf(f, ap), va_end(ap), puts(""); } }
static int g_told;
static void notify(const char *f, ...) { g_told++; }
static uint64_t mono_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000ull + t.tv_nsec / 1000000; }

static char g_astro_log[256];
#define ASTROBOTVR2_LOG g_astro_log
#include "ctl_src.inc" /* TGOVR: ctl_open, ctl_quit_requested */

/* AstroBotVR2 1.1.12 (payload/main.c), its names changed; its 10 s of tries are 1 s here */
static int a_ctl = -1;
static int a_ctl_open(void) {
  struct sockaddr_in a, lo;
  memset(&a, 0, sizeof a);
  a.sin_family = AF_INET;
  a.sin_port = htons(CTL_PORT);
  a.sin_addr.s_addr = htonl(INADDR_ANY);
  lo = a;
  lo.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  for (int i = 0; i < 100; i++) {
    int s = socket(AF_INET, SOCK_STREAM, 0), one = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    if (bind(s, (struct sockaddr *)&a, sizeof a) == 0 && listen(s, 4) == 0) {
      fcntl(s, F_SETFL, O_NONBLOCK);
      return s;
    }
    close(s);
    if (i == 0) {
      int c = socket(AF_INET, SOCK_STREAM, 0);
      if (connect(c, (struct sockaddr *)&lo, sizeof lo) == 0)
        write(c, "quit\n", 5);
      close(c);
    }
    usleep(10000);
  }
  return -1;
}
static int a_quit_requested(int remote_ok) {
  struct sockaddr_in peer;
  socklen_t plen = sizeof peer;
  memset(&peer, 0, sizeof peer);
  int c = accept(a_ctl, (struct sockaddr *)&peer, &plen);
  if (c < 0)
    return 0;
  struct pollfd pfd = {c, POLLIN, 0};
  char buf[8] = {0};
  ssize_t n = poll(&pfd, 1, 300) > 0 ? recv(c, buf, sizeof buf - 1, 0) : -1;
  int quit = n >= 4 && memcmp(buf, "quit", 4) == 0;
  int local = peer.sin_addr.s_addr == htonl(INADDR_LOOPBACK);
  if (quit && !local && !remote_ok)
    quit = 0;
  else if (!quit && n >= 0)
    write(c, "yes\n", 4);
  close(c);
  return quit;
}

/* a payload as its own process: 10 + how it ended. 1 left as asked, 2 the port wasn't to be had, 3 told to stop by us */
enum { ASTRO, TGOVR };
static volatile sig_atomic_t g_stop;
static void on_term(int s) { g_stop = 1; }
static pid_t start(int which, int *ready) {
  int p[2];
  pipe(p);
  fflush(stdout);
  pid_t pid = fork();
  if (pid == 0) {
    signal(SIGTERM, on_term), signal(SIGPIPE, SIG_IGN);
    if (which == ASTRO) { /* its first log line comes before its port */
      FILE *f = fopen(g_astro_log, "a");
      fputs("astrobotvr2: firmware 13.00\n", f), fclose(f);
    }
    int s = which == ASTRO ? (a_ctl = a_ctl_open()) : (g_ctl = ctl_open());
    char up = s >= 0;
    write(p[1], &up, 1), close(p[1]);
    if (s < 0)
      _exit(12);
    while (!g_stop) {
      if (which == ASTRO ? a_quit_requested(0) : ctl_quit_requested())
        _exit(11);
      usleep(5000);
    }
    _exit(13);
  }
  close(p[1]);
  char up = 0;
  read(p[0], &up, 1), close(p[0]);
  *ready = up;
  return pid;
}
static int state(pid_t pid, int ms) { /* 0 still there */
  int st;
  for (; ms >= 0; ms -= 5, usleep(5000))
    if (waitpid(pid, &st, WNOHANG) == pid)
      return WEXITSTATUS(st) - 10;
  return 0;
}
static void stop(pid_t pid) { kill(pid, SIGTERM); state(pid, 3000); }
static void log_age(int s) { struct timeval t[2] = {{time(NULL) - s, 0}, {time(NULL) - s, 0}}; utimes(g_astro_log, t); }

#ifndef OLD
/* the second guard: another agent in the game */
struct import_slot { uint64_t slot; };
static struct import_slot g_slots[3] = {{0x1a5a300}, {0x1a5a308}, {0x1a5a310}};
static int g_nslots = 3;
static uint64_t g_val[3], g_magic, g_magic_at;
#define AGENT_MAGIC 0x313052564F475400ull
static int pt_copyout(pid_t pid, uint64_t a, void *b, size_t n) {
  for (int k = 0; k < 3; k++)
    if (a == g_slots[k].slot) return memcpy(b, &g_val[k], 8), 0;
  if (a < 0x20001c000 || a + n > 0x20001c000 + 0x200000) return -1; /* the agent's block */
  memset(b, 0xcc, n);
  if (g_magic_at >= a && g_magic_at < a + n) memcpy((char *)b + (g_magic_at - a), &g_magic, 8);
  return 0;
}
static int pt_vm_entry_at(pid_t pid, uint64_t a, uint64_t *s, uint64_t *e, unsigned *p) {
  if (a < 0x20001c000 || a >= 0x20021c000) return -1;
  return *s = 0x20001c000, *e = 0x20007c000, *p = 5, 0;
}
#include "other_agent_src.inc"
#endif

int main(void) {
  signal(SIGPIPE, SIG_IGN);
  snprintf(g_astro_log, sizeof g_astro_log, "/tmp/two_payloads_%d.log", getpid());
  int up;

  /* AstroBotVR2 is resident, then TGOVR starts */
  pid_t a = start(ASTRO, &up);
  EXPECT("AstroBotVR2 is up", up);
  log_age(3600);
  pid_t t = start(TGOVR, &up);
  EXPECT("TGOVR is up", up);
  int as = state(a, 400), ts = state(t, 0);
  printf("AstroBotVR2, then Ghost VR: %s\n", !as && !ts ? "both stay" : "one stays");
#ifdef OLD
  EXPECT("1.4.1: both stay and both go into the game", !as && !ts);
#else
  EXPECT("AstroBotVR2 has left, TGOVR has not", as == 1 && !ts);
#endif
  if (!as) stop(a);
  stop(t);

  /* TGOVR is resident, then AstroBotVR2 starts */
  t = start(TGOVR, &up);
  a = start(ASTRO, &up);
  as = state(a, 400), ts = state(t, 0);
  printf("Ghost VR, then AstroBotVR2: %s\n", !as && !ts ? "both stay" : "one stays");
#ifdef OLD
  EXPECT("1.4.1: both stay", !as && !ts);
#else
  EXPECT("AstroBotVR2 doesn't start, TGOVR stays", !up && as == 2 && !ts);
#endif
  if (!as) stop(a);

  /* a newer TGOVR still takes over, also right after that */
  pid_t n = start(TGOVR, &up);
  ts = state(t, 1000);
  EXPECT("the newer TGOVR is up, the one before has left", up && ts == 1 && !state(n, 0));
  stop(n);

#ifndef OLD
  /* connections that come from elsewhere on the network don't end it; the loopback ones of before 1.4.2 do */
  log_age(3600);
  t = start(TGOVR, &up);
  struct sockaddr_in lo = ctl_addr(INADDR_LOOPBACK);
  int c = socket(AF_INET, SOCK_STREAM, 0);
  EXPECT("connects", connect(c, (struct sockaddr *)&lo, sizeof lo) == 0);
  write(c, "quit\n", 5), close(c);
  EXPECT("a TGOVR before 1.4.2 is listened to", state(t, 1000) == 1);
  EXPECT("nobody there: nothing to ask", ctl_ask(1000) == 0);

  g_val[0] = 0x8000178b0, g_val[1] = 0x80012340, g_val[2] = 0xeffffffe000000eaull;
  EXPECT("a game with its own imports: nobody else in it", other_agent(1) == 0);
  g_val[1] = 0x2000430f0, g_magic = 0x32524f5254534100ull, g_magic_at = 0x20001c000 + 0x87658;
  EXPECT("AstroBotVR2's agent is seen", other_agent(1) == g_magic_at);
  g_magic = AGENT_MAGIC;
  EXPECT("so is one of ours that nobody serves", other_agent(1) == g_magic_at);
  g_magic = 0x1234;
  EXPECT("other code a mod put there isn't taken for one", other_agent(1) == 0);
#endif
  unlink(g_astro_log);
  if (fails)
    return printf("test_two_payloads: %d of %d FAILED\n", fails, checks), 1;
  return printf("test_two_payloads: %d ok\n", checks), 0;
}
