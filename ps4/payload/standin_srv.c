/* The stand-in headset's half in the payload (core/standin.h): the run's file, its port, and the agent's g_standin.
 * Included by main.c after astrobot.c (agent_sym, say, kernel_proc_copy*). Nothing listens and nothing is copied into a
 * game unless STANDIN_FILE says a run stands in.
 *
 * Port STANDIN_PORT_PS4, one line a command, as PS5XR's debug port (pc/ps5xr/runtime/src/xr_debug.c):
 *   ping                        pong
 *   state                       the game, the headset (worn as told / the sensor), VR, the head, then "."
 *   log                         the newest agent.log lines, then "."
 *   shot [scale]                "OK <bytes>\n" then a binary PPM of both eyes (the frame just handed over), 1/scale
 *   head <yaw> <pitch> [roll]   degrees from the seat's forward (yaw left +, pitch up +); "head off"
 *   press <hand> <buttons> [ms] buttons: cross,circle,square,triangle,l1,r1,l2,r2,l3,r3,options,create,touch,
 *                               up,down,left,right (comma list) or none; l2/r2 also pull the trigger all the way
 *   stick <hand> <x> <y> [ms]   -1..1, y up
 *   release <hand|all>          the controller's own input again
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "../../core/standin.h"
#include <netinet/tcp.h>

static uint64_t mono_ms(void); /* main.c */

static pthread_mutex_t g_sl = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_sc = PTHREAD_COND_INITIALIZER;
static standin_in g_sin;                /* what the agent is to have (g_sl) */
static uint32_t g_sin_sent;             /* g_sin.serial as last copied in (the serve loop only) */
static volatile uint64_t g_sin_at, g_sout_at; /* the agent's globals in the game; 0 = no agent to stand in for */
static standin_out g_sout;              /* as last read (g_sl) */
static uint32_t g_sout_reads;           /* bumped with each read (g_sl) */
static int g_sout_wanted;               /* the server waits for a read (g_sl) */
static uint32_t g_shot_wait;            /* the shot_ask the server waits for, 0 = none (g_sl) */
static uint8_t *g_shot_px;              /* its pixels once read, B G R A (g_sl) */
static uint32_t g_shot_w, g_shot_h, g_shot_pitch;
static int g_shot_err;
static uint64_t g_hold_until[2][2];     /* buttons, stick: when a timed press lets go (mono ms; g_sl) */
static volatile int g_sfile_live;

static int standin_file_live(void) {
  char text[128] = {0};
  FILE *f = fopen(STANDIN_FILE, "r");
  if (!f)
    return 0;
  size_t n = fread(text, 1, sizeof text - 1, f);
  fclose(f);
  text[n] = 0;
  return standin_text_live(text, (long long)time(NULL));
}

/* main.c's set-up, before the agent starts: where its globals are, and the stand-in as the file says */
static void standin_settings(uint64_t lo) {
  const uint64_t in = agent_sym("g_standin"), out = agent_sym("g_standin_out");
  g_sin_at = g_sout_at = 0;
  if (!in || !out)
    return;
  pthread_mutex_lock(&g_sl);
  g_sfile_live = standin_file_live();
  g_sin.on = (uint32_t)g_sfile_live;
  g_sin.serial++;
  *(standin_in *)(g_mirror + in - lo) = g_sin;
  g_sin_sent = g_sin.serial;
  pthread_mutex_unlock(&g_sl);
  g_sin_at = g_base + in - lo, g_sout_at = g_base + out - lo;
  if (g_sfile_live)
    say("stand-in headset: a console run stands in (" STANDIN_FILE "): the game sees the headset worn");
}

static void standin_reset(void) {
  pthread_mutex_lock(&g_sl);
  g_sin_at = g_sout_at = 0;
  g_shot_wait = 0;
  g_sout_wanted = 0;
  memset(&g_sout, 0, sizeof g_sout);
  pthread_cond_broadcast(&g_sc);
  pthread_mutex_unlock(&g_sl);
}

/* serve()'s loop, every pass (20 ms): the run's changes into the game, the agent's answers out */
static void standin_loop(pid_t pid) {
  static unsigned n;
  if (!g_sin_at)
    return;
  const uint64_t now = mono_ms();
  pthread_mutex_lock(&g_sl);
  if (n++ % 50 == 0) { /* the file, once a second: the stand-in ends with it */
    const int live = standin_file_live();
    if (live != g_sfile_live || (uint32_t)live != g_sin.on) {
      g_sfile_live = live;
      g_sin.on = (uint32_t)live;
      if (!live)
        g_sin.head_on = 0, g_sin.hand_on[0] = g_sin.hand_on[1] = 0;
      g_sin.serial++;
      say(live ? "stand-in headset: on (a console run)" : "stand-in headset: off, the sensor again");
    }
  }
  for (int h = 0; h < 2; h++) {
    if (g_hold_until[h][0] && now >= g_hold_until[h][0])
      g_hold_until[h][0] = 0, g_sin.buttons[h] = 0, g_sin.trigger[h] = 0, g_sin.serial++;
    if (g_hold_until[h][1] && now >= g_hold_until[h][1])
      g_hold_until[h][1] = 0, g_sin.stick[h][0] = g_sin.stick[h][1] = 0, g_sin.serial++;
  }
  standin_in want = g_sin;
  const int read = g_sout_wanted || g_shot_wait;
  pthread_mutex_unlock(&g_sl);
  if (want.serial != g_sin_sent) {
    /* the body first, the serial last: the agent reads the fields as they come */
    kernel_proc_copyin(pid, (uint8_t *)&want + 4, g_sin_at + 4, sizeof want - 4);
    kernel_proc_copyin(pid, (const void *)&want.serial, g_sin_at, 4);
    g_sin_sent = want.serial;
  }
  if (!read)
    return;
  standin_out o;
  if (kernel_proc_copyout(pid, g_sout_at, &o, sizeof o) != 0)
    return;
  uint8_t *px = NULL;
  pthread_mutex_lock(&g_sl);
  const uint32_t waiting = g_shot_wait;
  pthread_mutex_unlock(&g_sl);
  if (waiting && o.shot_done == waiting && o.shot_at && o.shot_err != STANDIN_SHOT_NO_MEMORY &&
      o.shot_err != STANDIN_SHOT_GPU && o.shot_err != STANDIN_SHOT_NO_FRAME && o.shot_w && o.shot_h &&
      o.shot_w <= 4096 && o.shot_h <= 4096 && o.shot_pitch >= o.shot_w && o.shot_pitch <= 4096) {
    const size_t bytes = (size_t)o.shot_pitch * o.shot_h * 4;
    px = malloc(bytes);
    if (px && kernel_proc_copyout(pid, o.shot_at, px, bytes) != 0)
      free(px), px = NULL;
  }
  pthread_mutex_lock(&g_sl);
  g_sout = o;
  g_sout_reads++;
  g_sout_wanted = 0;
  if (g_shot_wait && o.shot_done == g_shot_wait) {
    free(g_shot_px);
    g_shot_px = px, px = NULL;
    g_shot_w = o.shot_w, g_shot_h = o.shot_h, g_shot_pitch = o.shot_pitch;
    g_shot_err = g_shot_px ? (o.shot_err == STANDIN_SHOT_FLAT ? STANDIN_SHOT_FLAT : STANDIN_SHOT_OK)
                           : (o.shot_err ? o.shot_err : STANDIN_SHOT_NO_FRAME);
    g_shot_wait = 0;
  }
  pthread_cond_broadcast(&g_sc);
  pthread_mutex_unlock(&g_sl);
  free(px);
}

/* ---------------------------------------------------------------- the port */
static void sd_send(int fd, const void *p, size_t n) {
  const uint8_t *b = p;
  while (n) {
    ssize_t k = send(fd, b, n, MSG_NOSIGNAL);
    if (k <= 0)
      return;
    b += k, n -= (size_t)k;
  }
}

static void sd_printf(int fd, const char *fmt, ...) {
  char buf[1024];
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  if (n > 0)
    sd_send(fd, buf, (size_t)n < sizeof buf ? (size_t)n : sizeof buf - 1);
}

/* wait (g_sl held) until the serve loop has read the agent once more, up to ms; 0 = no agent or no answer */
static int sd_wait_read(int ms) {
  struct timespec ts;
  clock_gettime(CLOCK_REALTIME, &ts);
  ts.tv_sec += ms / 1000, ts.tv_nsec += (long)(ms % 1000) * 1000000L;
  if (ts.tv_nsec >= 1000000000L)
    ts.tv_sec++, ts.tv_nsec -= 1000000000L;
  const uint32_t from = g_sout_reads;
  g_sout_wanted = 1;
  while (g_sin_at && g_sout_reads == from)
    if (pthread_cond_timedwait(&g_sc, &g_sl, &ts) != 0)
      break;
  return g_sin_at && g_sout_reads != from;
}

static void sd_state(int fd) {
  pthread_mutex_lock(&g_sl);
  sd_printf(fd, "now %lld\nstandin %d\n", (long long)time(NULL), standin_file_live());
  if (!g_sin_at || !sd_wait_read(2000)) {
    pthread_mutex_unlock(&g_sl);
    sd_printf(fd, "session none\n.\n");
    return;
  }
  /* the agent says worn at its next headset check after it heard of the stand-in */
  for (const uint64_t until = mono_ms() + 1500; g_sin_at && g_sin.on && !g_sout.worn && mono_ms() < until;)
    sd_wait_read(300);
  const standin_out o = g_sout;
  const standin_in i = g_sin;
  pthread_mutex_unlock(&g_sl);
  sd_printf(fd, "session ps4 %s\n", g_title);
  sd_printf(fd, "headset worn %u real %u\n", o.worn, o.real_worn);
  sd_printf(fd, "vr %u tracked %u frames %u\n", o.vr_active, o.tracking_live, o.frames);
  sd_printf(fd, "head %.3f %.3f %.3f q %.4f %.4f %.4f %.4f%s\n", o.head_pos[0], o.head_pos[1], o.head_pos[2],
            o.head_rot[0], o.head_rot[1], o.head_rot[2], o.head_rot[3], i.head_on ? " (stand-in)" : "");
  for (int h = 0; h < 2; h++)
    if (i.hand_on[h])
      sd_printf(fd, "%s stand-in buttons %#x trigger %u stick %.2f %.2f\n", h ? "right" : "left", i.buttons[h],
                i.trigger[h], i.stick[h][0], i.stick[h][1]);
  sd_printf(fd, ".\n");
}

static void sd_log(int fd) {
  char buf[32768];
  size_t n = 0;
  FILE *f = fopen(OUT_DIR "/agent.log", "r");
  if (f) {
    if (fseek(f, 0, SEEK_END) == 0) {
      long end = ftell(f);
      fseek(f, end > (long)sizeof buf ? end - (long)sizeof buf : 0, SEEK_SET);
    }
    n = fread(buf, 1, sizeof buf, f);
    fclose(f);
  }
  sd_send(fd, buf, n);
  sd_printf(fd, "%s.\n", n && buf[n - 1] != '\n' ? "\n" : "");
}

static void sd_shot(int fd, int scale) {
  if (scale < 1 || scale > 16)
    scale = 2;
  pthread_mutex_lock(&g_sl);
  if (!g_sin_at || !g_sin.on) {
    pthread_mutex_unlock(&g_sl);
    sd_printf(fd, g_sin_at ? "ERR stand-in off\n" : "ERR no game\n");
    return;
  }
  g_sin.shot_ask = g_sin.shot_ask + 1 ? g_sin.shot_ask + 1 : 1;
  g_sin.serial++;
  g_shot_wait = g_sin.shot_ask;
  free(g_shot_px), g_shot_px = NULL;
  /* up to 5 s: the agent takes the next frame the game hands over */
  for (const uint64_t until = mono_ms() + 5000; g_shot_wait && g_sin_at && mono_ms() < until;)
    sd_wait_read(500);
  if (g_shot_wait || !g_shot_px) {
    const int err = g_shot_wait ? -1 : g_shot_err;
    g_shot_wait = 0;
    pthread_mutex_unlock(&g_sl);
    sd_printf(fd, "ERR %s\n", err == -1 ? "no frame in 5 s (the game hands none over, or no TV mirror)"
                              : err == STANDIN_SHOT_NO_MEMORY ? "no memory for the picture"
                              : err == STANDIN_SHOT_GPU       ? "the GPU didn't finish"
                                                              : "no frame");
    return;
  }
  uint8_t *px = g_shot_px;
  g_shot_px = NULL;
  const uint32_t W = g_shot_w, H = g_shot_h, P = g_shot_pitch;
  const int flat = g_shot_err == STANDIN_SHOT_FLAT;
  pthread_mutex_unlock(&g_sl);
  const uint32_t w = W / (uint32_t)scale, h = H / (uint32_t)scale;
  char hdr[64];
  int hn = snprintf(hdr, sizeof hdr, "P6\n%u %u\n255\n", w, h);
  const size_t total = (size_t)hn + (size_t)w * h * 3;
  uint8_t *img = malloc(total);
  if (!img) {
    free(px);
    sd_printf(fd, "ERR memory\n");
    return;
  }
  memcpy(img, hdr, (size_t)hn);
  uint8_t *o = img + hn;
  for (uint32_t y = 0; y < h; y++)
    for (uint32_t x = 0; x < w; x++) {
      const uint8_t *p = px + ((size_t)y * scale * P + (size_t)x * scale) * 4; /* B G R A */
      *o++ = p[2], *o++ = p[1], *o++ = p[0];
    }
  free(px);
  sd_printf(fd, "OK %zu%s\n", total, flat ? " flat" : "");
  sd_send(fd, img, total);
  free(img);
}

static int sd_hand(const char *s) {
  if (!strcmp(s, "left") || !strcmp(s, "l"))
    return 0;
  if (!strcmp(s, "right") || !strcmp(s, "r"))
    return 1;
  return -1;
}

/* names -> libScePad bits (core/vrmenu.h VRM_PAD_*); 1 = the trigger too */
static int sd_buttons(char *list, uint32_t *bits) {
  static const struct { const char *name; uint32_t bit; } k[] = {
      {"create", 0x1}, {"l3", 0x2}, {"r3", 0x4}, {"options", 0x8}, {"up", 0x10}, {"right", 0x20}, {"down", 0x40},
      {"left", 0x80}, {"l2", 0x100}, {"r2", 0x200}, {"l1", 0x400}, {"r1", 0x800}, {"triangle", 0x1000},
      {"circle", 0x2000}, {"cross", 0x4000}, {"square", 0x8000}, {"touch", 0x100000}};
  int trigger = 0;
  *bits = 0;
  if (!strcmp(list, "none"))
    return 0;
  for (char *t = strtok(list, ","); t; t = strtok(NULL, ",")) {
    size_t i;
    for (i = 0; i < sizeof k / sizeof k[0] && strcmp(t, k[i].name); i++)
      ;
    if (i == sizeof k / sizeof k[0])
      return -1;
    *bits |= k[i].bit;
    trigger |= k[i].bit == 0x100 || k[i].bit == 0x200;
  }
  return trigger;
}

static void sd_command(int fd, char *line) {
  char *argv[8];
  int argc = 0;
  for (char *t = strtok(line, " \t\r\n"); t && argc < 8; t = strtok(NULL, " \t\r\n"))
    argv[argc++] = t;
  if (!argc)
    return;
  const char *c = argv[0];
  if (!strcmp(c, "ping")) {
    sd_printf(fd, "pong\n");
  } else if (!strcmp(c, "state")) {
    sd_state(fd);
  } else if (!strcmp(c, "log")) {
    sd_log(fd);
  } else if (!strcmp(c, "shot")) {
    sd_shot(fd, argc > 1 ? atoi(argv[1]) : 2);
  } else if (!strcmp(c, "head") && argc >= 2) {
    pthread_mutex_lock(&g_sl);
    if (!strcmp(argv[1], "off")) {
      g_sin.head_on = 0;
    } else if (argc >= 3) {
      const double d2r = M_PI / 360.0; /* half angles */
      const double y = atof(argv[1]) * d2r, p = atof(argv[2]) * d2r, r = argc > 3 ? atof(argv[3]) * d2r : 0;
      standin_head_quat((float)sin(y), (float)cos(y), (float)sin(p), (float)cos(p), (float)sin(r), (float)cos(r),
                        g_sin.head_rot);
      g_sin.head_on = 1;
    }
    g_sin.serial++;
    pthread_mutex_unlock(&g_sl);
    sd_printf(fd, "ok\n");
  } else if (!strcmp(c, "press") && argc >= 3) {
    const int h = sd_hand(argv[1]);
    uint32_t bits;
    const int trig = h < 0 ? -1 : sd_buttons(argv[2], &bits);
    if (trig < 0) {
      sd_printf(fd, h < 0 ? "ERR hand\n" : "ERR buttons\n");
      return;
    }
    pthread_mutex_lock(&g_sl);
    g_sin.hand_on[h] = 1, g_sin.buttons[h] = bits, g_sin.trigger[h] = trig ? 255 : 0;
    g_hold_until[h][0] = argc > 3 && atoi(argv[3]) > 0 ? mono_ms() + (uint64_t)atoi(argv[3]) : 0;
    g_sin.serial++;
    pthread_mutex_unlock(&g_sl);
    sd_printf(fd, "ok\n");
  } else if (!strcmp(c, "stick") && argc >= 4) {
    const int h = sd_hand(argv[1]);
    if (h < 0) {
      sd_printf(fd, "ERR hand\n");
      return;
    }
    const float x = (float)atof(argv[2]), y = (float)atof(argv[3]);
    pthread_mutex_lock(&g_sl);
    g_sin.hand_on[h] = 1;
    g_sin.stick[h][0] = x < -1 ? -1 : x > 1 ? 1 : x, g_sin.stick[h][1] = y < -1 ? -1 : y > 1 ? 1 : y;
    g_hold_until[h][1] = argc > 4 && atoi(argv[4]) > 0 ? mono_ms() + (uint64_t)atoi(argv[4]) : 0;
    g_sin.serial++;
    pthread_mutex_unlock(&g_sl);
    sd_printf(fd, "ok\n");
  } else if (!strcmp(c, "release") && argc >= 2) {
    const int all = !strcmp(argv[1], "all"), h = all ? -1 : sd_hand(argv[1]);
    if (!all && h < 0) {
      sd_printf(fd, "ERR hand\n");
      return;
    }
    pthread_mutex_lock(&g_sl);
    for (int k = 0; k < 2; k++)
      if (all || k == h) {
        g_sin.hand_on[k] = 0, g_sin.buttons[k] = 0, g_sin.trigger[k] = 0;
        g_sin.stick[k][0] = g_sin.stick[k][1] = 0;
        g_hold_until[k][0] = g_hold_until[k][1] = 0;
      }
    g_sin.serial++;
    pthread_mutex_unlock(&g_sl);
    sd_printf(fd, "ok\n");
  } else {
    sd_printf(fd, "ERR unknown\n");
  }
}

static void sd_client(int fd) {
  char line[256];
  size_t n = 0;
  for (;;) {
    struct pollfd p = {fd, POLLIN, 0};
    int r = poll(&p, 1, 1000);
    if (r < 0)
      return;
    /* the run is over when its file is (not the serve loop's copy, which nothing updates without a game): idle or
     * not, the connection closes with it */
    if (!standin_file_live())
      return;
    if (r == 0)
      continue;
    ssize_t k = recv(fd, line + n, sizeof line - 1 - n, 0);
    if (k <= 0)
      return;
    n += (size_t)k;
    line[n] = 0;
    char *nl;
    while ((nl = strchr(line, '\n')) != NULL) {
      *nl = 0;
      char one[256];
      snprintf(one, sizeof one, "%s", line);
      sd_command(fd, one);
      memmove(line, nl + 1, n - (size_t)(nl + 1 - line) + 1);
      n -= (size_t)(nl + 1 - line);
    }
    if (n >= sizeof line - 1)
      n = 0; /* a line that long is nobody's command */
  }
}

/* Listens only while the file says a run stands in; one client at a time. */
/* the port opens with the file, but while a game runs only once the serve loop has told it (up to a second after the
 * file), so no command meets a game that hasn't heard yet */
static int standin_ready(void) {
  pthread_mutex_lock(&g_sl);
  const int ready = !g_sin_at || g_sin.on;
  pthread_mutex_unlock(&g_sl);
  return ready;
}

static void *standin_server(void *arg) {
  (void)arg;
  int ls = -1;
  for (;;) {
    const int file = standin_file_live(), live = file && (ls >= 0 || standin_ready());
    if (live && ls < 0) {
      ls = socket(AF_INET, SOCK_STREAM, 0);
      int one = 1;
      setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
      struct sockaddr_in a;
      memset(&a, 0, sizeof a);
      a.sin_family = AF_INET;
      a.sin_port = htons(STANDIN_PORT_PS4);
      a.sin_addr.s_addr = htonl(INADDR_ANY);
      if (ls < 0 || bind(ls, (struct sockaddr *)&a, sizeof a) != 0 || listen(ls, 2) != 0) {
        if (ls >= 0)
          close(ls);
        ls = -1;
        sleep(2);
        continue;
      }
      say("stand-in headset: port %d open for the console run", STANDIN_PORT_PS4);
    } else if (!live && ls >= 0) {
      close(ls);
      ls = -1;
      say("stand-in headset: port %d closed", STANDIN_PORT_PS4);
    }
    if (ls < 0) {
      sleep(1);
      continue;
    }
    struct pollfd p = {ls, POLLIN, 0};
    if (poll(&p, 1, 1000) <= 0)
      continue;
    int c = accept(ls, NULL, NULL);
    if (c < 0)
      continue;
    int one = 1;
    setsockopt(c, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    sd_client(c);
    close(c);
  }
  return NULL;
}

static void standin_server_start(void) {
  pthread_t t;
  if (pthread_create(&t, NULL, standin_server, NULL) == 0)
    pthread_detach(t);
}
