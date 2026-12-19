/* Where a PS4 PS VR game's engine keeps its frame rate and its settings, found in its code by shape (no fixed
 * address): the payload patches or passes on what it finds while the game is held at its first stop, the agent uses
 * it while the game runs. Checked over dumped games by tests/test_engine_rate.c.
 *
 * Unreal 4 (the PS VR plugin, "Morpheus"): the plugin reads PSVRFrameSequence from its ini section and keeps a frame
 * sequence: 1, 60 fps reprojected to 120 Hz, two vblank events a frame (what games ship with); 2, native 90 Hz;
 * 3, native 120 Hz, one vblank event a frame. From it come the output mode it asks for, the vblanks it waits for and
 * how far ahead it predicts the head. What it does with the setting,
 *     call GetString; test al, al; je after; ... mov [plugin + field], 1 or 2 or 3; after:
 * becomes "mov [plugin + field], the sequence; jmp after", so the setting's value no longer matters.
 * The method and the meaning of the values: SummerLessonVR2 by mtp (GPL-3.0), measured there on Unreal 4.12.
 *
 * Unreal's console variables (r.ShadowQuality, t.MaxFPS ...): IConsoleManager's static, and the slots of its
 * FindConsoleVariable and of a variable's AsVariableInt, AsVariableFloat and Set, which move from version to version:
 * hundreds of places in a game do `lea rsi, L"r.Name"; call [rax + find]; ... call [rcx + as int or as float]`, and
 * the one most of them use is the slot.
 *
 * Unity (2017 and later): its own script functions, by the names it registers them under:
 *     lea rdi, "UnityEngine.Class::Function"; lea rsi, function; call mono_add_internal_call
 * PlayStationVR.ChangeOutputModeHMD(60, 90 or 120) is Unity's switch for the same three modes, QualitySettings' get_ and
 * set_ functions are the Graphics settings' (engine_gfx.h).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "engine_gfx.h"
#include "engine_in.h"
#include "engine_scan.h"

/* ---------------------------------------------------------------- Unreal 4: the frame sequence */
struct er_sequence {
  uint64_t at;      /* the test of GetString's answer; `len` bytes go from `was` to `now` */
  uint32_t field;   /* where the plugin keeps the sequence */
  uint32_t len;
  uint8_t was[16], now[16];
};

enum { ER_SEQ_60 = 1, ER_SEQ_90 = 2, ER_SEQ_120 = 3 };

/* 1 found. `seq`: ER_SEQ_* to write. */
static inline int er_ue4_sequence(const struct es_mem *m, uint32_t seq, struct er_sequence *o) {
  for (uint64_t s = es_find_string(m, "PSVRFrameSequence", 1); s; s = es_find_string_from(m, "PSVRFrameSequence", 1, s + 2)) {
    uint64_t refs[8];
    const int n = es_lea_xrefs(m, s, refs, 8);
    for (int r = 0; r < n; r++) {
      const uint64_t i = refs[r] - m->base;
      /* the call, then test al, al; je rel32 */
      uint64_t t = 0;
      for (uint64_t j = i + 7; j < i + 0x20 && j + 13 < m->size; j++)
        if (m->b[j] == 0xe8 && m->b[j + 5] == 0x84 && m->b[j + 6] == 0xc0 && m->b[j + 7] == 0x0f && m->b[j + 8] == 0x84) {
          t = j + 5;
          break;
        }
      if (!t)
        continue;
      const int32_t far = es_i32(m->b + t + 4);
      const uint64_t after = t + 8 + (uint64_t)(int64_t)far;
      if (far < 16 || far > 0x400 || after >= m->size)
        continue;
      /* every store of the sequence before `after` is to one field of one register */
      uint32_t field = 0, stores = 0;
      uint8_t rex = 0, reg = 0;
      int same = 1;
      for (uint64_t j = t + 8; j + 6 <= after; j++) {
        const uint8_t *p = m->b + j;
        uint8_t b = 0;
        const uint8_t *q = p;
        if (*q == 0x41) /* r8..r15 */
          b = *q++;
        const int imm = q[0] == 0xc7 && (q[1] & 0xf8) == 0x80;  /* mov dword [reg + d32], imm32 */
        const int eax = q[0] == 0x89 && (q[1] & 0xf8) == 0x80;  /* mov [reg + d32], eax */
        if (!imm && !eax)
          continue;
        if ((q[1] & 7) == 4) /* a SIB byte: not this shape */
          continue;
        const uint64_t end = (uint64_t)(q - m->b) + (imm ? 10 : 6);
        if (end > after || (imm && (uint32_t)es_i32(q + 6) - 1u > 2u))
          continue;
        if (eax && end != after)
          continue;
        const uint32_t f = (uint32_t)es_i32(q + 2);
        if (!f || f > 0x4000 || (f & 3))
          continue;
        if (!stores)
          field = f, rex = b, reg = q[1] & 7;
        same &= field == f && rex == b && reg == (q[1] & 7);
        stores++;
        j = end - 1;
      }
      if (!stores || !same)
        continue;
      uint32_t k = 0;
      if (rex)
        o->now[k++] = rex;
      o->now[k++] = 0xc7, o->now[k++] = (uint8_t)(0x80 | reg);
      es_put32(o->now + k, (int32_t)field), k += 4;
      es_put32(o->now + k, (int32_t)seq), k += 4;
      o->now[k++] = 0xe9;
      es_put32(o->now + k, (int64_t)after - (int64_t)(t + k + 4)), k += 4;
      if (t + k > after)
        continue;
      for (uint32_t c = 0; c < k; c++)
        o->was[c] = m->b[t + c];
      o->at = m->base + t, o->field = field, o->len = k;
      return 1;
    }
  }
  return 0;
}

/* ---------------------------------------------------------------- Unreal 4: the console variables */
/* the slots and statics seen, most used first */
struct er_count {
  uint64_t v[24];
  uint32_t n[24];
};
static inline void er_count_add(struct er_count *c, uint64_t v) {
  for (int i = 0; i < 24; i++) {
    if (!c->n[i])
      c->v[i] = v;
    if (c->v[i] == v) {
      c->n[i]++;
      return;
    }
  }
}
static inline int er_count_top(const struct er_count *c) {
  int t = 0;
  for (int i = 1; i < 24; i++)
    if (c->n[i] > c->n[t])
      t = i;
  return t;
}

/* a variable's name there: wide, after a NUL, "r.Xyz" and its kind */
static inline int er_cvar_name(const struct es_mem *m, uint64_t at) {
  const uint64_t i = at - m->base;
  if (at < m->base + 2 || i + 12 > m->size || m->b[i - 1] || m->b[i - 2])
    return 0;
  uint32_t dot = 0, n = 0;
  for (; n < 70 && i + 2 * n + 2 <= m->size; n++) {
    const uint8_t c = m->b[i + 2 * n];
    if (m->b[i + 2 * n + 1])
      return 0;
    if (!c)
      break;
    if (c == '.') {
      if (!n)
        return 0;
      dot += !dot ? n : 0;
    } else if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) {
      return 0;
    }
  }
  return dot && n >= 5 && n < 70;
}

static inline int er_ue4_console(const struct es_mem *m, struct er_console *o) {
  struct er_count find = {{0}, {0}}, as = {{0}, {0}}, mgr = {{0}, {0}};
  uint64_t sp = 0; /* AsVariableFloat's slot, from a variable known to be a float */
  uint8_t spname[34];
  const char *spn = "r.ScreenPercentage";
  for (int i = 0; i < 17; i++)
    spname[2 * i] = (uint8_t)spn[i], spname[2 * i + 1] = 0;
  for (uint64_t i = 0x60; i + 0x40 < m->size; i++) {
    const uint8_t *p = m->b + i;
    if (p[0] != 0x48 || p[1] != 0x8d || p[2] != 0x35 || p[7] != 0xff || (p[8] != 0x90 && p[8] != 0x50))
      continue; /* lea rsi, [rip + d]; call [rax + slot] */
    const uint64_t name = m->base + i + 7 + (uint64_t)(int64_t)es_i32(p + 3);
    if (name < m->base || name - m->base >= m->size || !er_cvar_name(m, name))
      continue;
    const uint32_t slot = p[8] == 0x90 ? (uint32_t)es_i32(p + 9) : p[9];
    if (slot > 0x400 || (slot & 7))
      continue;
    er_count_add(&find, slot);
    /* the manager: mov rdi, [rip + d], or lea reg, [rip + d]; mov rdi, [reg] */
    for (uint64_t j = i - 3; j > i - 0x60; j--) {
      const uint8_t *q = m->b + j;
      if (q[0] == 0x48 && q[1] == 0x8b && q[2] == 0x3d && j + 7 <= i) {
        er_count_add(&mgr, m->base + j + 7 + (uint64_t)(int64_t)es_i32(q + 3));
        break;
      }
      if ((q[0] == 0x48 || q[0] == 0x4c) && q[1] == 0x8d && (q[2] & 0xc7) == 0x05 && j + 10 <= i &&
          (q[7] == 0x48 || q[7] == 0x49) && q[8] == 0x8b && (q[9] & 0x38) == 0x38) {
        er_count_add(&mgr, m->base + j + 7 + (uint64_t)(int64_t)es_i32(q + 3));
        break;
      }
    }
    const uint8_t *q = p + (p[8] == 0x90 ? 13 : 10);
    for (int j = 0; j < 0x28; j++)
      if (q[j] == 0xff && q[j + 1] == 0x51 && !(q[j + 2] & 7)) { /* call [rcx + slot] */
        er_count_add(&as, q[j + 2]);
        if (!sp && es_eq(m->b + (name - m->base), spname, 34))
          sp = q[j + 2];
        break;
      }
  }
  const int f = er_count_top(&find), a = er_count_top(&as), g = er_count_top(&mgr);
  if (find.n[f] < 20 || !as.n[a] || !mgr.n[g])
    return 0;
  o->find = (uint32_t)find.v[f], o->seen = find.n[f];
  o->manager = mgr.v[g];
  o->as_int = (uint32_t)as.v[a], o->as_float = o->as_int + 8;
  /* r.ScreenPercentage is a float: what it goes through says which of the two slots the common one is */
  if (sp && sp != o->as_float)
    return 0;
  o->set = o->as_int + 0x28, o->get_int = o->set + 8, o->get_float = o->set + 16;
  /* the console's own command line sets variables: mov edx, 0x09000000 ... call [rax + set] */
  for (uint64_t i = 0; i + 0x20 < m->size; i++) {
    const uint8_t *p = m->b + i;
    if (p[0] != 0xba || p[1] || p[2] || p[3] || p[4] != 0x09)
      continue;
    for (int j = 5; j < 0x1d; j++)
      if (p[j] == 0xff && p[j + 1] == 0x50)
        return p[j + 2] == o->set ? 1 : 0;
  }
  return 0;
}

/* ---------------------------------------------------------------- Unity: its script functions */
/* the function registered under the name at s, looked for in `code`; *lea = where */
static inline uint64_t er_unity_at(const struct es_mem *m, const struct es_mem *code, uint64_t s, uint64_t *lea) {
  uint64_t refs[4];
  const int n = es_lea_xrefs(code, s, refs, 4);
  for (int r = 0; r < n; r++) {
    const uint64_t i = refs[r] - m->base;
    const uint8_t *p = m->b + i;
    if (i + 20 > m->size || p[0] != 0x48 || p[2] != 0x3d) /* lea rdi */
      continue;
    if (p[7] == 0x48 && p[8] == 0x8d && p[9] == 0x35 && p[14] == 0xff && p[15] == 0x15) {
      const uint64_t fn = m->base + i + 14 + (uint64_t)(int64_t)es_i32(p + 10);
      if (fn >= m->base && fn - m->base < m->size)
        return *lea = refs[r], fn;
    }
  }
  return 0;
}
/* by its name, 0 if it isn't there */
static inline uint64_t er_unity_call(const struct es_mem *m, const char *name) {
  const uint64_t s = es_find_string(m, name, 0);
  uint64_t lea;
  return s ? er_unity_at(m, m, s, &lea) : 0;
}

/* a part of m: `around` bytes to both sides of an address */
static inline struct es_mem er_near(const struct es_mem *m, uint64_t at, uint64_t around) {
  const uint64_t i = at - m->base, from = i > around ? i - around : 0, to = i + around < m->size ? i + around : m->size;
  return (struct es_mem){m->b + from, m->base + from, to - from};
}

/* Every function the Graphics settings use in Unity (engine_gfx.h): how many settings have theirs, both get and set. The
 * names lie together and are registered one after the other, so after the first only the code around it is looked through. */
static inline int er_unity_graphics(const struct es_mem *m, struct engine_in *in) {
  const uint64_t first = es_find_prefix(m, GXU_CLASS);
  uint64_t lea = 0;
  int got = 0;
  if (!first)
    return 0;
  const struct es_mem names = er_near(m, first, 0x40000);
  for (int i = 0; i < GX_UNITY_N; i++) {
    const gx_unity_row *r = &gx_unity_rows[i];
    uint64_t fn[2] = {0, 0};
    for (int k = 0; k < 2; k++) {
      char name[80];
      uint32_t n = 0;
      for (const char *c = GXU_CLASS; *c; c++)
        name[n++] = *c;
      name[n++] = k ? 's' : 'g', name[n++] = 'e', name[n++] = 't', name[n++] = '_';
      for (const char *c = r->name; *c; c++)
        name[n++] = *c;
      name[n] = 0;
      uint64_t s = es_find_string(&names, name, 0);
      if (!s)
        s = es_find_string(m, name, 0);
      if (!s)
        continue;
      if (lea) {
        const struct es_mem code = er_near(m, lea, 0x10000);
        fn[k] = er_unity_at(m, &code, s, &lea);
      }
      if (!fn[k])
        fn[k] = er_unity_at(m, m, s, &lea);
    }
    if (fn[0] && fn[1])
      in->unity_gfx[r->fn].get = fn[0], in->unity_gfx[r->fn].set = fn[1], got++;
  }
  in->unity_limits = got ? er_unity_call(m, GXU_LIMITS_NAME) : 0;
  return got;
}
