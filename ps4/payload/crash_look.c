/* What a game was doing when it crashed, from its own memory, for agent.log.
 *
 * The kernel's block says where a game died, not on what. DRIVECLUB VR 691 (12-21) died with SIGBUS in a loader
 * thread, "reason: general protection fault", rax 0xee00000000000000, and read like a stray pointer. Its code
 * says otherwise: `movabs rax, 0xee00000000000000; mov dword [rax], 0` after an allocator returned nothing, so the
 * game stopped itself, and rdx pointed at the full heap's name (VRAM_GUI_DYNAMIC). Its own message for that is
 * compiled out, and which image it was loading was only on its stack.
 *
 * A crashed game keeps its memory for a while: the kernel writes its block first, and the process goes once the
 * system is done with it (the last frame's line to "game gone": 2.4 s in 691, 2.3 s in 228 and 381). TGOVR reads
 * the block as the game falls silent and looks then ("look: ..." lines). Nothing is put into the game for it.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "crash_look.h"

#include <stdio.h>
#include <string.h>

#define STACK_LOOK 0x2000 /* bytes of stack read, from rsp up */
#define TEXT_MAX 120
#define OBJECT_LOOK 0x80
#define LINES_MAX 90
#define SEEN_MAX 256

static const char *const REG[CR_REGS] = {"rax", "rbx", "rcx", "rdx", "rsi", "rdi", "rbp", "rsp", "r8", "r9",
                                         "r10", "r11", "r12", "r13", "r14", "r15", "rip"};

static const char *find(const char *p, const char *end, const char *key) {
  const size_t k = strlen(key);
  for (; p + k <= end; p++)
    if (*p == key[0] && !memcmp(p, key, k))
      return p;
  return NULL;
}

static long number(const char *p, const char *end) {
  long v = 0;
  for (; p < end && *p >= '0' && *p <= '9' && v < 100000000; p++)
    v = v * 10 + (*p - '0');
  return v;
}

/* "rax: ee00..." or "r8 : 0000..." anywhere in the block; only what is followed by its 16 digits counts */
static int reg_in(const char *p, const char *end, const char *name, uint64_t *out) {
  char key[8];
  snprintf(key, sizeof key, "%-3s: ", name);
  while ((p = find(p, end, key))) {
    p += strlen(key);
    uint64_t v = 0;
    int n = 0;
    for (; n < 16 && p + n < end; n++) {
      const char c = p[n];
      const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
      if (d < 0)
        break;
      v = v << 4 | (uint64_t)d;
    }
    if (n == 16) {
      *out = v;
      return 1;
    }
  }
  return 0;
}

int crash_regs(const char *text, size_t size, long pid, CrashRegs *out) {
  static const char HEAD[] = "# A user thread receives a fatal signal";
  const char *end = text + size, *block = NULL, *stop = end;
  for (const char *p = text; (p = find(p, end, HEAD)); p += sizeof HEAD - 1) {
    const char *next = find(p + sizeof HEAD - 1, end, HEAD);
    const char *id = find(p, next ? next : end, "# proc ID: ");
    if (id && number(id + 11, end) == pid)
      block = p, stop = next ? next : end;
  }
  memset(out, 0, sizeof *out);
  if (!block)
    return 0;
  const char *bt = find(block, stop, "# backtrace:"); /* after the registers: they're all out */
  if (!bt)
    return 0;
  const char *at = find(block, bt, "# signal: ");
  out->signal = at ? (int)number(at + 10, bt) : 0;
  if ((at = find(block, bt, "# thread name: "))) {
    size_t n = 0;
    for (at += 15; at + n < bt && at[n] != '\n' && at[n] != '\r' && n < sizeof out->thread - 1; n++)
      out->thread[n] = at[n];
  }
  if (!(at = find(block, bt, "# registers:")))
    return 0;
  for (int i = 0; i < CR_REGS; i++)
    if (reg_in(at, bt, REG[i], &out->reg[i]))
      out->have |= 1u << i;
  return (out->have >> CR_RIP & 1) && (out->have >> CR_RSP & 1);
}

/* ---- the look ---- */

typedef struct {
  const CrashSource *s;
  int lines;
  uint64_t seen[SEEN_MAX];
  int nseen;
} Look;

static void out(Look *k, const char *line) {
  if (k->lines < LINES_MAX) {
    k->s->emit(k->s->ctx, line);
    k->lines++;
  }
}

static int over(Look *k) { return k->lines >= LINES_MAX || k->s->late(k->s->ctx); }

static const CrashMap *map_of(const CrashSource *s, uint64_t at) {
  for (int i = 0; i < s->nmaps; i++)
    if (at >= s->maps[i].start && at < s->maps[i].end)
      return &s->maps[i];
  return NULL;
}

/* up to n bytes at `at`, no further than its mapping; how many came */
static size_t take(Look *k, uint64_t at, void *to, size_t n) {
  const CrashMap *m = map_of(k->s, at);
  if (!m)
    return 0;
  if (n > m->end - at)
    n = (size_t)(m->end - at);
  return k->s->read(k->s->ctx, at, to, n) == 0 ? n : 0;
}

/* The length of the text at p when at least `min` printable characters end in a 0 within n bytes, else 0. A long
 * one that is cut by TEXT_MAX counts too. */
static size_t text_at(const uint8_t *p, size_t n, size_t min) {
  size_t i = 0;
  while (i < n && p[i] >= 0x20 && p[i] < 0x7f)
    i++;
  return i >= min && ((i < n && !p[i]) || i >= TEXT_MAX) ? i : 0;
}

/* The text `at` points at, into b. In a mapping that holds code, only one that starts after a 0, as a constant does:
 * a return address's bytes can look like letters. */
static size_t text_behind(Look *k, uint64_t at, char *b, size_t min) {
  uint8_t raw[TEXT_MAX + 1];
  const CrashMap *m = map_of(k->s, at);
  if (!m)
    return 0;
  if (m->exec) {
    if (at == m->start || take(k, at - 1, raw, 1) != 1 || raw[0])
      return 0;
    if (min < 6)
      min = 6;
  }
  const size_t got = take(k, at, raw, TEXT_MAX), n = text_at(raw, got, min);
  memcpy(b, raw, n);
  b[n] = 0;
  return n;
}

static int seen(Look *k, uint64_t at) {
  for (int i = 0; i < k->nseen; i++)
    if (k->seen[i] == at)
      return 1;
  if (k->nseen < SEEN_MAX)
    k->seen[k->nseen++] = at;
  return 0;
}

static uint64_t word(const uint8_t *p) {
  uint64_t v;
  memcpy(&v, p, 8);
  return v;
}

/* The texts an object holds: inside it (a short std::string) or one pointer away. */
static void object_texts(Look *k, const char *from, uint64_t at) {
  uint8_t o[OBJECT_LOOK];
  char b[TEXT_MAX + 1], line[320];
  const size_t got = take(k, at, o, sizeof o);
  for (size_t i = 0; i + 8 <= got && !over(k); i += 8) {
    const size_t n = text_at(o + i, got - i, 6);
    if (n) {
      snprintf(b, sizeof b, "%.*s", (int)(n < TEXT_MAX ? n : TEXT_MAX), (const char *)o + i);
      snprintf(line, sizeof line, "look: %s 0x%llx +0x%zx \"%s\"", from, (unsigned long long)at, i, b);
      out(k, line);
      i = (i + n) & ~(size_t)7;
      continue;
    }
    const uint64_t to = word(o + i);
    if (map_of(k->s, to) && !seen(k, to) && text_behind(k, to, b, 6)) {
      snprintf(line, sizeof line, "look: %s 0x%llx +0x%zx -> 0x%llx \"%s\"", from, (unsigned long long)at, i,
               (unsigned long long)to, b);
      out(k, line);
    }
  }
}

static size_t hex(char *b, const uint8_t *p, size_t n) {
  size_t w = 0;
  for (size_t i = 0; i < n; i++)
    b[w++] = "0123456789abcdef"[p[i] >> 4], b[w++] = "0123456789abcdef"[p[i] & 15];
  b[w] = 0;
  return w;
}

/* What the objects in the registers hold pointers to, 0x60 bytes of each: 691's allocator (r15) had its heap, and so
 * how full it was, behind a pointer. An object's first word is its class's table and says nothing. */
static void registers_objects(Look *k, const CrashRegs *r, const CrashMap *stack) {
  char line[480], h[200];
  uint64_t told[32];
  int ntold = 0;
  for (int i = 0; i < CR_REGS && !over(k); i++) {
    const CrashMap *m = map_of(k->s, r->reg[i]);
    uint8_t o[0x60], in[0x60];
    if (i == CR_RIP || i == CR_RSP || i == CR_RBP || !(r->have >> i & 1) || !m || m->exec || m == stack)
      continue;
    const size_t got = take(k, r->reg[i], o, sizeof o);
    for (size_t at = 8; at + 8 <= got && ntold < 32 && !over(k); at += 8) {
      const uint64_t to = word(o + at);
      const CrashMap *t = map_of(k->s, to);
      int again = !t || t->exec || t == stack || (to & 7) || to == r->reg[i];
      for (int j = 0; j < ntold && !again; j++)
        again = told[j] == to;
      const size_t n = again ? 0 : take(k, to, in, sizeof in);
      if (!n || text_at(in, n, 6)) /* a text was said already */
        continue;
      told[ntold++] = to;
      hex(h, in, n);
      snprintf(line, sizeof line, "look: %s +0x%zx -> 0x%llx: %s", REG[i], at, (unsigned long long)to, h);
      out(k, line);
    }
  }
}

/* How a game's own check ends it, from the code at rip and before it; NULL when it isn't one. */
static const char *own_stop(int signal, const uint8_t *before, size_t nb, const uint8_t *at, size_t n) {
  if (n >= 2 && at[0] == 0x0f && at[1] == 0x0b)
    return "ud2";
  /* rip is after an int3; only for SIGTRAP, as int3 also fills the room between functions */
  if (signal == 5 && ((n >= 1 && at[0] == 0xcc) || (nb >= 1 && before[nb - 1] == 0xcc)))
    return "int3";
  if (n >= 2 && at[0] == 0xcd)
    return "an int instruction";
  /* a store to a fixed address: movabs/mov imm32/xor of a register just before `mov [that register], ...` */
  if (n >= 2 && (at[0] == 0xc7 || at[0] == 0xc6 || at[0] == 0x89 || at[0] == 0x88) && (at[1] & 0xc0) == 0 &&
      (at[1] & 7) != 4 && (at[1] & 7) != 5) {
    const int r = at[1] & 7;
    if (nb >= 10 && before[nb - 10] == 0x48 && before[nb - 9] == 0xb8 + r)
      return "a store to a fixed address";
    if (nb >= 5 && before[nb - 5] == 0xb8 + r)
      return "a store to a fixed address";
    if (nb >= 2 && (before[nb - 2] == 0x31 || before[nb - 2] == 0x33) && before[nb - 1] == (0xc0 | r << 3 | r))
      return "a store to address 0 it had just made";
  }
  if (n >= 4 && (at[0] == 0xc7 || at[0] == 0xc6) && at[1] == 0x04 && at[2] == 0x25)
    return "a store to a fixed address";
  return NULL;
}

int crash_look(const CrashRegs *r, const CrashSource *s) {
  Look k = {.s = s};
  char line[480], b[TEXT_MAX + 1], h[200];
  const uint64_t rip = r->reg[CR_RIP], rsp = r->reg[CR_RSP];

  uint8_t code[48];
  const size_t was = rip >= 16 ? take(&k, rip - 16, code, 16) : 0, now = take(&k, rip, code + 16, 32);
  const CrashMap *m = map_of(s, rip);
  if (now) {
    size_t w = 0;
    if (was == 16)
      w = hex(h, code, 16);
    h[w++] = '|';
    hex(h + w, code + 16, now);
    snprintf(line, sizeof line, "look: code at rip 0x%llx (0x%llx-0x%llx): %s", (unsigned long long)rip,
             (unsigned long long)m->start, (unsigned long long)m->end, h);
    out(&k, line);
    const char *how = own_stop(r->signal, code, was, code + 16, now);
    if (how) {
      snprintf(line, sizeof line, "look: the game stopped itself here (%s): a check of its own failed", how);
      out(&k, line);
    }
  } else {
    snprintf(line, sizeof line, "look: rip 0x%llx %s", (unsigned long long)rip,
             m ? "is mapped, but its code can't be read" : "is not mapped: a call or a jump to nowhere");
    out(&k, line);
  }

  /* what the registers point at */
  for (int i = 0; i < CR_REGS && !over(&k); i++) {
    const uint64_t v = r->reg[i];
    if (i == CR_RIP || i == CR_RSP || i == CR_RBP || !(r->have >> i & 1) || !(m = map_of(s, v)))
      continue;
    if (text_behind(&k, v, b, 4)) {
      snprintf(line, sizeof line, "look: %s 0x%llx \"%s\"", REG[i], (unsigned long long)v, b);
      out(&k, line);
      seen(&k, v);
      continue;
    }
    if (m->exec || (rsp >= m->start && rsp < m->end) || seen(&k, v))
      continue;
    uint8_t o[0x60];
    const size_t got = take(&k, v, o, sizeof o);
    if (!got)
      continue;
    hex(h, o, got);
    snprintf(line, sizeof line, "look: %s 0x%llx: %s", REG[i], (unsigned long long)v, h);
    out(&k, line);
    object_texts(&k, REG[i], v);
  }

  /* the stack: texts on it, texts it points at, and the texts of the objects it points at */
  static uint8_t stack[STACK_LOOK];
  const CrashMap *sm = map_of(s, rsp);
  const size_t have = take(&k, rsp & ~7ull, stack, sizeof stack);
  if (!have) {
    snprintf(line, sizeof line, "look: the stack at rsp 0x%llx %s", (unsigned long long)rsp,
             sm ? "can't be read" : "is not mapped");
    out(&k, line);
    registers_objects(&k, r, sm);
    return k.lines;
  }
  snprintf(line, sizeof line, "look: stack at 0x%llx, 0x%llx bytes to the end of its mapping (0x%zx read)",
           (unsigned long long)rsp, (unsigned long long)(sm->end - rsp), have);
  out(&k, line);
  for (size_t i = 0; i + 8 <= have && !over(&k); i += 8) {
    char from[32];
    const size_t n = text_at(stack + i, have - i, 6);
    if (n) {
      snprintf(b, sizeof b, "%.*s", (int)(n < TEXT_MAX ? n : TEXT_MAX), (const char *)stack + i);
      snprintf(line, sizeof line, "look: stack+0x%zx \"%s\"", i, b);
      out(&k, line);
      i = (i + n) & ~(size_t)7;
      continue;
    }
    const uint64_t to = word(stack + i);
    const CrashMap *t = map_of(s, to);
    if (!t || t == sm || seen(&k, to))
      continue;
    snprintf(from, sizeof from, "stack+0x%zx ->", i);
    if (text_behind(&k, to, b, 6)) {
      snprintf(line, sizeof line, "look: %s 0x%llx \"%s\"", from, (unsigned long long)to, b);
      out(&k, line);
    } else if (!t->exec)
      object_texts(&k, from, to);
  }
  registers_objects(&k, r, sm);
  return k.lines;
}
