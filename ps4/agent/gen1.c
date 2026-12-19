/* Running Hmd2's GPU work in a PS4-mode ("gen1") GPU context.
 *
 * The PS4 game's GPU context runs GCN code and GCN descriptors. Hmd2 builds an RDNA compute
 * buffer per headset refresh (Agc queue 0x28, submitted through AgcDriver's export F5ZTyyVUHTs)
 * and flips the headset from the GPU. Every buffer is rewritten just before it is submitted:
 *  - its profiler markers (SQ_THREAD_TRACE_USERDATA writes) are privileged in gen1 and become
 *    NOPs ("GPU Bad packet error: Privilege reg" otherwise);
 *  - RELEASE_MEM / ACQUIRE_MEM take their gfx7 compute forms (the RDNA ones never complete);
 *  - the shader becomes the GCN translation the payload built from this console's Hmd2
 *    (struct agent_gcn), with a gfx7 COMPUTE_PGM_RSRC1;
 *  - the RDNA texture descriptors in its constant data become GCN ones (the headset buffers are
 *    linear for this, see ps5compat.c); the game's own eye textures are GCN already and are put
 *    back where Hmd2 rewrote their size in RDNA layout.
 * Hmd2's flip on the GPU (sceAgcDriverSetFlip: an EOP flip the kernel performs on an interrupt
 * that a gen1 queue never raises) becomes a CPU flip once the frame's GPU work is done, and its
 * wait for that work polls the label instead of an event that never comes.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "vr2.h"

volatile u32 g_display_pitch = 4032;
static u32 *g_shader; /* the GCN code in GPU-visible memory */

int gen1_upload_shader(void) {
  if (g_shader)
    return 0;
  if (!g_gcn.dwords || g_gcn.dwords > GCN_MAX_DWORDS)
    return -1;
  u32 *m = vr2_dalloc(g_gcn.dwords * 4 + 0x100, 0x10000);
  if (!m)
    return -1;
  memcpy(m, g_gcn.code, g_gcn.dwords * 4);
  g_shader = m;
  return 0;
}

/* ---------------------------------------------------------------- descriptors */
/* gfx10 IMG FORMAT -> GCN data/number format, for the formats Hmd2 uses */
static int gfx10_fmt(u32 f, u32 *df, u32 *nf) {
  switch (f) {
  case 50: *df = 9, *nf = 0; return 1;   /* 2_10_10_10_UNORM: the headset */
  case 56: *df = 10, *nf = 0; return 1;  /* 8_8_8_8_UNORM */
  case 71: *df = 12, *nf = 7; return 1;  /* 16_16_16_16_FLOAT: Hmd2's 1D lookup table */
  case 22: *df = 4, *nf = 7; return 1;   /* 32_FLOAT: compose's warp tables (Fsr1dLut) */
  case 130: *df = 10, *nf = 9; return 1; /* 8_8_8_8_SRGB: 1x1 placeholders */
  }
  return 0;
}

static int is_gfx10_tsharp(const u32 *t) {
  u32 type = t[3] >> 28, df, nf;
  if (type < 8 || type > 13 || !gfx10_fmt((t[1] >> 20) & 0x1ff, &df, &nf))
    return 0;
  for (int k = 0; k < 4; k++) {
    u32 sel = (t[3] >> (3 * k)) & 7;
    if (sel == 2 || sel == 3)
      return 0;
  }
  u64 base = ((u64)(t[1] & 0xff) << 40) | ((u64)t[0] << 8);
  return base >= 0x100000000ull && base < 0x10000000000ull;
}

/* linear only: GCN tiling index 8 (Display_LinearAligned) */
static void tsharp_to_gcn(u32 *t) {
  u32 df = 0, nf = 0, type = t[3] >> 28;
  gfx10_fmt((t[1] >> 20) & 0x1ff, &df, &nf);
  u32 w = (((t[2] & 0x3fff) << 2) | (t[1] >> 30)) + 1, h = ((t[2] >> 14) & 0xffff) + 1;
  u32 pitch = w == 4000 ? g_display_pitch : (w + 63) & ~63u;
  u32 n[8] = {t[0],
              (t[1] & 0xff) | (df << 20) | (nf << 26),
              (w - 1) | ((h - 1) << 14) | (4u << 28),
              (t[3] & 0xfffff) | (8u << 20) | (type << 28),
              (pitch - 1) << 13,
              0, 0, 0};
  memcpy(t, n, 32);
}

#define MAX_GAME_TSHARPS 32
static u32 g_game_tsharp[MAX_GAME_TSHARPS][8];
static volatile u32 g_ngame_tsharp;

void gen1_note_game_tsharp(const u32 *t) {
  u32 n = g_ngame_tsharp;
  for (u32 i = 0; i < n; i++)
    if (g_game_tsharp[i][0] == t[0] && (g_game_tsharp[i][1] & 0xff) == (t[1] & 0xff))
      return;
  if (n < MAX_GAME_TSHARPS) {
    memcpy(g_game_tsharp[n], t, 32);
    __atomic_store_n(&g_ngame_tsharp, n + 1, __ATOMIC_RELEASE);
  }
}

static int restore_game_tsharp(u32 *t) {
  u32 n = g_ngame_tsharp;
  for (u32 i = 0; i < n; i++)
    if (g_game_tsharp[i][0] == t[0] && (g_game_tsharp[i][1] & 0xff) == (t[1] & 0xff) &&
        (t[3] >> 28) == (g_game_tsharp[i][3] >> 28)) {
      memcpy(t, g_game_tsharp[i], 32);
      /* The game's eye textures are sRGB-encoded, and Hmd2's reprojection writes what it samples
       * straight into the headset buffer: sampled as sRGB (decoded to linear) they come out far
       * too dark. Read the raw encoded values, as the TV mirror does (AstroBotVR2 0f4664c). */
      if (((t[1] >> 26) & 0xf) == 9) /* NUM_FORMAT SRGB -> UNORM */
        t[1] &= ~(0xfu << 26);
      return 1;
    }
  return 0;
}

/* Hmd2's constant data for one dispatch: A (0x100 bytes, shared) and B (0x478, per eye) */
static u32 g_last_a[0x100 / 4], g_last_b[0x478 / 4];
static u64 g_last_a_at, g_last_b_at;

static void convert_descriptors(u32 *a, u32 *b) {
  u32 *bufs[2] = {a, b}, sizes[2] = {0x100 / 4, 0x478 / 4};
  for (int k = 0; k < 2; k++) {
    if (!bufs[k])
      continue;
    for (u32 i = 0; i + 8 <= sizes[k]; i++)
      if (restore_game_tsharp(bufs[k] + i) || (is_gfx10_tsharp(bufs[k] + i) &&
                                               (tsharp_to_gcn(bufs[k] + i), 1)))
        i += 7;
  }
  /* as they went to the GPU, for gen1_log_last */
  if (a) {
    memcpy(g_last_a, a, sizeof g_last_a);
    g_last_a_at = (u64)a;
  }
  if (b) {
    memcpy(g_last_b, b, sizeof g_last_b);
    g_last_b_at = (u64)b;
  }
}

/* ---------------------------------------------------------------- the compute buffer */
static volatile u64 *volatile g_wait_label;
static volatile u64 g_wait_value;

/* What Hmd2's buffers hold, for the log: each packet type the first time it appears, and the last
 * buffer's packets, said when a pass of ours times out behind it. Blood & Truth (317, 342, 407) and PS VR
 * Worlds (169) died with GPU_FAULT_BAD_COMMAND_ASYNC on "HP3D(pipe1) Agc/Gnm Compositor", the pipe of Hmd2's
 * queue, and Ultrawings (397) with GPU_FAULT_PAGE_FAULT_ASYNC there: a packet the gen1 context refuses passes
 * through untouched when this rewrite doesn't know it, and nothing said which. */
static u8 g_op_seen[256];
static u8 g_last_ops[48];
static u32 g_last_nops, g_last_ndw;

/* The last buffer as it went to the GPU and its two constant buffers after conversion, said in full when a pass of ours
 * times out behind it: Blood & Truth 491 stopped on a buffer of the same 214 dwords and 29 packets as games that run
 * (Minecraft 469, Dreams 480, Deracine 486), so what was wrong is in the values, and only the opcodes were kept. */
static u32 g_last_dw[256];
static u64 g_last_at;

static void gen1_dump(const char *what, u64 at, const u32 *dw, u32 n) {
  LOG("gen1: %s at 0x%lx, %u dwords:", what, (unsigned long)at, n);
  for (u32 i = 0; i < n; i += 8) {
    char row[8 * 9 + 1];
    u32 k = 0;
    for (u32 j = i; j < n && j < i + 8; j++)
      k += (u32)agent_snprintf(row + k, sizeof row - k, "%08x ", dw[j]);
    row[k ? k - 1 : 0] = 0;
    LOG("gen1:   +%03x %s", i, row);
  }
}

/* Hmd2's queue: the label its last pass writes and the value waited for (vr2_say_where) */
void gen1_label(u64 *have, u64 *want) {
  volatile u64 *label = g_wait_label;
  *have = label ? *label : 0;
  *want = g_wait_value;
}

void gen1_log_last(const char *why) {
  char line[48 * 3 + 1];
  u32 n = 0;
  for (u32 k = 0; k < g_last_nops && k < sizeof g_last_ops; k++)
    n += (u32)agent_snprintf(line + n, sizeof line - n, "%02x ", g_last_ops[k]);
  line[n ? n - 1 : 0] = 0;
  LOG("gen1: %s: Hmd2's last buffer (%u dwords, %u packets): %s", why, g_last_ndw, g_last_nops, n ? line : "none");
  static u32 dumps;
  if (g_last_at && dumps++ < 2) {
    gen1_dump("Hmd2's last buffer", g_last_at, g_last_dw, g_last_ndw < 256 ? g_last_ndw : 256);
    if (g_last_a_at)
      gen1_dump("its constants A", g_last_a_at, g_last_a, 0x100 / 4);
    if (g_last_b_at)
      gen1_dump("its constants B", g_last_b_at, g_last_b, 0x478 / 4);
  }
}

/* 1 when every header in the buffer is a packet the rewrite can walk (type 2 fillers, type 3 packets that end
 * inside it); else 0 and *bad = the dword where it stops. Read only. */
static int buffer_valid(const u32 *cb, u32 ndw, u32 *bad) {
  u32 i = 0;
  while (i < ndw) {
    u32 h = cb[i], type = h >> 30;
    if (type == 2) {
      i++;
      continue;
    }
    u32 len = ((h >> 16) & 0x3fff) + 2;
    if (type != 3 || i + len > ndw) {
      *bad = i;
      return 0;
    }
    i += len;
  }
  return 1;
}

static void convert_walk(u32 *cb, u32 ndw);

static void convert_buffer(u32 *cb, u32 ndw) {
  convert_walk(cb, ndw);
  memcpy(g_last_dw, cb, (ndw < 256 ? ndw : 256) * sizeof(u32));
  g_last_at = (u64)cb;
}

static void convert_walk(u32 *cb, u32 ndw) {
  u32 i = 0;
  g_last_nops = 0, g_last_ndw = ndw;
  while (i < ndw) {
    u32 h = cb[i], type = h >> 30;
    if (type == 2) {
      i++;
      continue;
    }
    u32 len = ((h >> 16) & 0x3fff) + 2;
    if (type != 3 || i + len > ndw) {
      static u32 bad;
      LOG_FIRST(bad, 4, "gen1: Hmd2 buffer: a type %u header 0x%08x at dword %u of %u (left as it is)", type, h, i, ndw);
      return;
    }
    u32 op = (h >> 8) & 0xff, *d = cb + i + 1;
    if (g_last_nops < sizeof g_last_ops)
      g_last_ops[g_last_nops] = (u8)op;
    g_last_nops++;
    if (!g_op_seen[op]) {
      g_op_seen[op] = 1;
      LOG("gen1: Hmd2 packet 0x%02x first seen (%u dwords%s)", op, len,
          op == 0x76 ? ", register" : "");
    }
    if ((op == 0x79 && (d[0] & 0xffff) >= 0x340 && (d[0] & 0xffff) <= 0x347) ||
        (op == 0x37 && ((d[0] >> 8) & 0xf) == 0 && d[1] >= 0xc340 && d[1] <= 0xc347)) {
      cb[i] = 0xc0001000u | ((len - 2) << 16); /* profiler marker -> NOP */
    } else if (op == 0x76 && len >= 4 && d[0] == 0x20c && g_shader) {
      u64 pgm = (u64)g_shader; /* COMPUTE_PGM_LO/HI */
      d[1] = (u32)(pgm >> 8), d[2] = (u32)(pgm >> 40);
    } else if (op == 0x76 && len >= 4 && d[0] == 0x212 && g_shader) {
      /* COMPUTE_PGM_RSRC1, gfx7: register counts, float mode 0xc0, DX10 clamp */
      d[1] = g_gcn.rsrc1_vgprs | (g_gcn.rsrc1_sgprs << 6) | (0xc0u << 12) | (1u << 21);
    } else if (op == 0x76 && len >= 6 && d[0] == 0x240 && d[1]) {
      /* COMPUTE_USER_DATA_0..3: the two constant buffers */
      convert_descriptors((u32 *)(((u64)d[2] << 32) | d[1]), (u32 *)(((u64)d[4] << 32) | d[3]));
    } else if (op == 0x15 && len >= 5) {
      d[3] &= ~(1u << 13); /* DISPATCH_INITIATOR: no RDNA-only bits */
    } else if (op == 0x49 && len == 8) {
      /* RELEASE_MEM, gfx7 compute form (Linux gfx_v7): TCL1|TC|TC_WB, EOP flush, no interrupt */
      u32 data_sel = d[1] >> 29, lo = d[2], hi = d[3], v0 = d[4], v1 = d[5];
      cb[i] = 0xc0054900u;
      d[0] = (1u << 16) | (1u << 17) | (1u << 15) | (5u << 8) | 0x14;
      d[1] = data_sel << 29;
      d[2] = lo, d[3] = hi, d[4] = v0, d[5] = v1;
      d[6] = 0x80000000u;
      if (data_sel == 1 || data_sel == 2) {
        g_wait_label = (volatile u64 *)(((u64)hi << 32) | lo);
        g_wait_value = data_sel == 2 ? ((u64)v1 << 32 | v0) : v0;
      }
    } else if (op == 0x58 && len == 8) {
      /* ACQUIRE_MEM, gfx7 compute form: TCL1, TC, K$, I$ over everything */
      cb[i] = 0xc0055800u;
      d[0] = (1u << 22) | (1u << 23) | (1u << 27) | (1u << 29);
      d[1] = 0xffffffffu, d[2] = 0xff, d[3] = 0, d[4] = 0, d[5] = 0x0a;
      d[6] = 0x80000000u;
    }
    i += len;
  }
}

struct cb_desc {
  u64 addr;
  u32 dwords;
  u8 flags;
};

static void convert(const u64 *addrs, const u32 *dwords, u32 count) {
  for (u32 k = 0; k < count; k++)
    if (addrs[k] && dwords[k] && dwords[k] < 0x100000)
      convert_buffer((u32 *)addrs[k], dwords[k]);
}

/* Hmd2's queue, which the TV mirror (mirror.c) submits its own small dispatch on */
static volatile u32 g_q_ready, g_q, g_q_flags;
static volatile u64 g_q_arg;

/* Blood & Truth 479 died 11 s into VR with GPU_FAULT_BAD_COMMAND_ASYNC on Hmd2's pipe right after `gen1: Hmd2
 * buffer: a type 0 header 0x00000000 at dword 6 of 214 (left as it is)`: the rewrite stopped there and the
 * buffer went to the GPU with its other 208 dwords still in their PS5 form, which the gen1 context can't run
 * (PS VR Worlds 169 and Blood & Truth 317/407 ended the same way). A buffer the rewrite can't walk is looked at
 * once more after 0.5 ms (Hmd2 may still be writing it), and if it is still broken it isn't submitted: one
 * reprojection pass is lost, and Hmd2's wait for it ends through our timed wait (wait_equeue), where a bad
 * command takes the whole game down. Its address and the dwords around the break are logged. */
static int buffer_submittable(const struct cb_desc *c) {
  u32 bad = 0;
  if (!c->addr || !c->dwords || c->dwords >= 0x100000 || buffer_valid((const u32 *)c->addr, c->dwords, &bad))
    return 1;
  sceKernelUsleep(500);
  if (buffer_valid((const u32 *)c->addr, c->dwords, &bad))
    return 1;
  static u32 nlog;
  if (nlog < 4) {
    const u32 *cb = (const u32 *)c->addr;
    u32 from = bad > 4 ? bad - 4 : 0, to = bad + 8 < c->dwords ? bad + 8 : c->dwords;
    char line[16 * 9 + 1];
    u32 n = 0;
    for (u32 k = from; k < to; k++)
      n += (u32)agent_snprintf(line + n, sizeof line - n, "%08x ", cb[k]);
    line[n ? n - 1 : 0] = 0;
    LOG_FIRST(nlog, 4, "gen1: Hmd2 buffer at %p (%u dwords) breaks at dword %u: not submitted. dwords %u-%u: %s",
              (void *)c->addr, c->dwords, bad, from, to - 1, line);
  }
  return 0;
}

/* A skipped buffer never writes the label Hmd2 waits for, and after its 10 ms waits Hmd2 spins on it for good (530:
 * 0 refreshes, the frame queue full). The label is the same one every refresh, so it is written here as the GPU would
 * have: that refresh shows the picture before it, the next one builds a new buffer. */
static int skip_buffer(void) {
  volatile u64 *label = g_wait_label;
  if (label)
    *label = g_wait_value;
  return 0;
}

static int submit_f5(u32 q, const struct cb_desc *c, u64 arg) {
  if (!buffer_submittable(c))
    return skip_buffer();
  convert(&c->addr, &c->dwords, 1);
  if (!g_q_ready) {
    g_q = q, g_q_arg = arg, g_q_flags = c->flags;
    __atomic_store_n(&g_q_ready, 1, __ATOMIC_RELEASE);
    LOG("gen1: Hmd2 queue %u (arg 0x%lx, flags 0x%x)", q, arg, c->flags);
  }
  return sceAgcDriverSubmitAcbF5 ? sceAgcDriverSubmitAcbF5(q, c, arg) : -1;
}

int gen1_queue_ready(void) { return __atomic_load_n(&g_q_ready, __ATOMIC_ACQUIRE); }

/* A GCN compute buffer of our own, not rewritten (AgcDriver locks the queue per submit). */
int gen1_submit_acb(const u32 *cb, u32 ndw) {
  if (!gen1_queue_ready() || !sceAgcDriverSubmitAcbF5)
    return -1;
  struct cb_desc d = {(u64)cb, ndw, (u8)g_q_flags};
  return sceAgcDriverSubmitAcbF5(g_q, &d, g_q_arg);
}
static int submit_dcb(const struct cb_desc *c) {
  if (!buffer_submittable(c))
    return 0;
  convert(&c->addr, &c->dwords, 1);
  return sceAgcDriverSubmitDcb ? sceAgcDriverSubmitDcb(c) : -1;
}
static int submit_acb(u32 q, const struct cb_desc *c) {
  if (!buffer_submittable(c))
    return 0;
  convert(&c->addr, &c->dwords, 1);
  return sceAgcDriverSubmitAcb ? sceAgcDriverSubmitAcb(q, c) : -1;
}
static int submit_multi_dcbs(void *const *a, const u32 *n, u32 count) {
  convert((const u64 *)a, n, count);
  return sceAgcDriverSubmitMultiDcbs ? sceAgcDriverSubmitMultiDcbs(a, n, count) : -1;
}
static int submit_multi_acbs(u32 q, void *const *a, const u32 *n, u32 count) {
  convert((const u64 *)a, n, count);
  return sceAgcDriverSubmitMultiAcbs ? sceAgcDriverSubmitMultiAcbs(q, a, n, count) : -1;
}

/* ---------------------------------------------------------------- flips and waits */
static volatile int g_flip_pending;
static volatile int g_flip_handle, g_flip_index, g_flip_mode;
static volatile u64 g_flip_arg;

/* Hmd2 sets the flip as it puts a refresh's pass together, after the pass before is done: from then on it reads this
 * frame's pictures and no older one's. */
static struct gen1_take g_take;
static volatile u32 g_take_seq;
static void took(u64 frame) {
  __atomic_fetch_add(&g_take_seq, 1, __ATOMIC_ACQ_REL);
  g_take.count++;
  if (frame != g_take.frame)
    g_take.frame = frame, g_take.at = g_take.count;
  g_take.us = now_us();
  __atomic_fetch_add(&g_take_seq, 1, __ATOMIC_ACQ_REL);
}
struct gen1_take gen1_taken(void) {
  struct gen1_take t;
  u32 a;
  do {
    a = __atomic_load_n(&g_take_seq, __ATOMIC_ACQUIRE);
    t = *(volatile struct gen1_take *)&g_take;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
  } while ((a & 1) || a != __atomic_load_n(&g_take_seq, __ATOMIC_ACQUIRE));
  return t;
}

/* Agc's sceAgcAcbSetFlip -> AgcDriver's SetFlip: the packet space becomes one NOP, the flip is
 * kept for the CPU (cpu_flip) */
static int set_flip(u32 **cursor, u32 size_dw, u32 engine, int handle, int index, int mode,
                    u64 arg) {
  (void)engine;
  u32 *p = *cursor;
  if (size_dw >= 2) {
    p[0] = 0xc0001000u | ((size_dw - 2) << 16);
    memset(p + 1, 0, (size_dw - 1) * 4);
  }
  *cursor = p + size_dw;
  g_flip_handle = handle, g_flip_index = index, g_flip_mode = mode, g_flip_arg = arg;
  __atomic_store_n(&g_flip_pending, 1, __ATOMIC_RELEASE);
  took(arg);
  return 0;
}

/* headset refreshes Hmd2 has flipped: the game's 120 Hz events follow them (hooks.c) */
static volatile u32 g_refreshes;
static volatile u64 g_refresh_us;
u32 gen1_refreshes(void) { return __atomic_load_n(&g_refreshes, __ATOMIC_ACQUIRE); }
u64 gen1_refresh_us(void) { return __atomic_load_n(&g_refresh_us, __ATOMIC_ACQUIRE); } /* when the last one was */

/* Which of vr2.c's frames each refresh showed: Hmd2's flipArg is the frame number vr2.c gave it
 * (AstroBotVR2 92dcfef). A refresh with the same one as the refresh before showed it again. */
static volatile u32 g_shown, g_again;
static u64 g_shown_arg;
void gen1_flip_counts(u32 *refreshes, u32 *shown, u32 *again) {
  *refreshes = __atomic_load_n(&g_refreshes, __ATOMIC_ACQUIRE);
  *shown = g_shown, *again = g_again;
}

static void cpu_flip(void) {
  if (!__atomic_exchange_n(&g_flip_pending, 0, __ATOMIC_ACQ_REL))
    return;
  int rc = sceVideoOutSubmitFlip(g_flip_handle, g_flip_index, g_flip_mode, (s64)g_flip_arg);
  static u32 errors;
  if (rc && errors++ < 8)
    LOG("gen1: headset flip -> 0x%x", rc);
  if (!rc) {
    __atomic_store_n(&g_refresh_us, now_us(), __ATOMIC_RELEASE);
    __atomic_fetch_add(&g_refreshes, 1, __ATOMIC_RELEASE);
    if (g_flip_arg == g_shown_arg)
      g_again++;
    else
      g_shown++, g_shown_arg = g_flip_arg;
  }
}

/* Hmd2 waits up to 10 ms on its GPU queue's event after each submit (the waits at Hmd2 offsets
 * 0x400-0x1200), then spins on the label: here the label is polled, then the frame flipped. */
static u64 g_hmd2_base;

static int wait_equeue(void *eq, void *ev, int num, int *out, u32 *timo) {
  u64 ra = (u64)__builtin_return_address(0);
  if (g_hmd2_base && ra - g_hmd2_base >= 0x400 && ra - g_hmd2_base < 0x1200) {
    volatile u64 *label = g_wait_label;
    u64 want = g_wait_value;
    if (out)
      *out = 0;
    for (int k = 0; k < 400 && label; k++) {
      if (*label == want) {
        cpu_flip();
        return 0;
      }
      sceKernelUsleep(50);
    }
    static u32 timeouts;
    if (label && timeouts++ < 8)
      LOG("gen1: GPU wait timed out (label %lx, want %lx)", *label, want);
    return (int)0x8002003c;
  }
  return sceKernelWaitEqueue(eq, ev, num, out, timo);
}

void gen1_install(const int h[NLIBS]) {
  g_hmd2_base = vr2_module_base(h[LIB_HMD2]);
  for (int i = LIB_AGC; i <= LIB_HMD2; i++) {
    vr2_override(h[i], NID_sceAgcDriverSubmitAcbF5, (void *)submit_f5);
    vr2_override(h[i], NID_sceAgcDriverSubmitDcb, (void *)submit_dcb);
    vr2_override(h[i], NID_sceAgcDriverSubmitAcb, (void *)submit_acb);
    vr2_override(h[i], NID_sceAgcDriverSubmitMultiDcbs, (void *)submit_multi_dcbs);
    vr2_override(h[i], NID_sceAgcDriverSubmitMultiAcbs, (void *)submit_multi_acbs);
  }
  vr2_override(h[LIB_AGC], NID_sceAgcDriverSetFlip, (void *)set_flip);
  vr2_override(h[LIB_HMD2], NID_sceKernelWaitEqueue, (void *)wait_equeue);
}
