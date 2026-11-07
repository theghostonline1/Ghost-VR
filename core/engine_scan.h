/* Where a PS4 PS VR game's engine keeps its eye render size (research/06 5b), found in its code:
 * shared by TGOVR's payload (Unity, patched while the game is held at its first stop), its agent
 * (UE4, a value kept at run time) and the host test over dumped games (tests/test_engine_scan.c).
 * Plain loops over a copy of the game's code segment (strings live in it too); no libc.
 *
 * UE4 (the PS VR plugin, "Morpheus"): the eye size is the viewport times r.ScreenPercentage / 100
 * (clamped to 30..300). The plugin looks the variable up once and keeps a pointer to its value
 * (TConsoleVariableData<float>: the game thread's float, then the render thread's) in a static:
 *   lea rsi, [rip + L"r.ScreenPercentage"]; call [rax + n]   (FindConsoleVariable)
 *   ... call [rcx + m]                                         (AsVariableFloat)
 *   ... mov [rip + X], rcx                                     (the static)
 * Farpoint, Moss and Batman Arkham VR have it; Tetris Effect's newer plugin uses vr.PixelDensity
 * and keeps the variable object, not its value (not covered).
 *
 * Unity (VRDeviceMorpheus): SetRenderScale(device, float) checks the eye pictures for that scale fit
 * in memory, then keeps it (or logs "The Requested Render Scale: %f, is too large ... reverted").
 * Every call to it, and every tail jump (the script setters XRSettings.eyeTextureResolutionScale and
 * VRSettings.renderScale are "device ? jmp SetRenderScale : ret"; Beat Saber's 1.4 comes that way),
 * goes through a few bytes of padding that multiply the requested scale first.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stddef.h>
#include <stdint.h>

struct es_mem {
  const uint8_t *b; /* a copy of the code segment */
  uint64_t base;    /* its address in the game */
  uint64_t size;
};

static inline int es_eq(const uint8_t *a, const uint8_t *b, size_t n) {
  for (size_t i = 0; i < n; i++)
    if (a[i] != b[i])
      return 0;
  return 1;
}

static inline int32_t es_i32(const uint8_t *p) {
  return (int32_t)((uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24);
}

/* the first copy of n bytes at or after `from` (an address), 0 if none */
static inline uint64_t es_find(const struct es_mem *m, const uint8_t *s, size_t n, uint64_t from) {
  uint64_t i = from > m->base ? from - m->base : 0;
  for (; i + n <= m->size; i++)
    if (m->b[i] == s[0] && es_eq(m->b + i, s, n))
      return m->base + i;
  return 0;
}

/* a string that starts there (a NUL before it), at or after `from`: an ASCII one, or wide (UTF-16) */
static inline uint64_t es_find_string_from(const struct es_mem *m, const char *s, int wide, uint64_t from) {
  uint8_t w[160];
  size_t len = 0;
  for (size_t n = 0; s[n] && n < 70; n++) {
    w[len++] = (uint8_t)s[n];
    if (wide)
      w[len++] = 0;
  }
  w[len++] = 0; /* the terminating NUL (two bytes wide) */
  if (wide)
    w[len++] = 0;
  for (uint64_t at = from; (at = es_find(m, w, len, at)) != 0; at++)
    if (at - m->base >= (uint64_t)(wide ? 2 : 1) && m->b[at - m->base - 1] == 0 &&
        (!wide || m->b[at - m->base - 2] == 0))
      return at;
  return 0;
}

static inline uint64_t es_find_string(const struct es_mem *m, const char *s, int wide) {
  return es_find_string_from(m, s, wide, m->base);
}

/* an ASCII string that starts with s (a NUL before it) */
static inline uint64_t es_find_prefix(const struct es_mem *m, const char *s) {
  size_t n = 0;
  while (s[n])
    n++;
  for (uint64_t at = m->base; (at = es_find(m, (const uint8_t *)s, n, at)) != 0; at++)
    if (at > m->base && m->b[at - m->base - 1] == 0)
      return at;
  return 0;
}

/* lea r64, [rip + d] that point at target: up to max of them */
static inline int es_lea_xrefs(const struct es_mem *m, uint64_t target, uint64_t *out, int max) {
  int k = 0;
  for (uint64_t i = 0; i + 7 <= m->size && k < max; i++) {
    const uint8_t *p = m->b + i;
    if ((p[0] == 0x48 || p[0] == 0x4c) && p[1] == 0x8d && (p[2] & 0xc7) == 0x05 &&
        m->base + i + 7 + (int64_t)es_i32(p + 3) == target)
      out[k++] = m->base + i;
  }
  return k;
}

/* UE4: the statics that keep a pointer to the named float variable's value (every copy of the name
 * in the code, every lea of it followed by AsVariableFloat and a store of its result): up to max.
 * They all point at the same variable once the game has filled them. */
static inline int es_ue4_cvar_values(const struct es_mem *m, const char *name, uint64_t *out, int max) {
  int k = 0;
  for (uint64_t s = es_find_string(m, name, 1); s && k < max; s = es_find_string_from(m, name, 1, s + 2)) {
    uint64_t refs[16];
    int n = es_lea_xrefs(m, s, refs, 16);
    for (int r = 0; r < n && k < max; r++) {
      uint64_t i = refs[r] - m->base;
      int as_float = 0;
      for (uint64_t j = i + 7; j + 7 <= m->size && j < i + 0x50; j++) {
        const uint8_t *p = m->b + j;
        if (p[0] == 0xff && p[1] == 0x51) /* call [rcx + imm8]: AsVariableFloat */
          as_float = 1;
        if (as_float && p[0] == 0x48 && p[1] == 0x89 && p[2] == 0x0d) { /* mov [rip + d], rcx */
          uint64_t x = m->base + j + 7 + (int64_t)es_i32(p + 3);
          int dup = 0;
          for (int q = 0; q < k; q++)
            dup |= out[q] == x;
          if (!dup)
            out[k++] = x;
          break;
        }
      }
    }
  }
  return k;
}

/* the start of the function holding addr: the nearest push rbp; mov rbp, rsp before it that
 * follows padding or a return */
static inline uint64_t es_func_start(const struct es_mem *m, uint64_t addr) {
  uint64_t i = addr - m->base;
  for (uint64_t k = 0; k < 0x4000 && i >= 4 + k; k++) {
    const uint8_t *p = m->b + i - k;
    if (p[0] == 0x55 && p[1] == 0x48 && p[2] == 0x89 && p[3] == 0xe5 &&
        (p[-1] == 0x90 || p[-1] == 0xcc || p[-1] == 0xc3 || ((m->base + i - k) & 0xf) == 0))
      return m->base + i - k;
  }
  return 0;
}

/* call rel32 and jmp rel32 (tail calls) to target: up to max of them */
static inline int es_calls(const struct es_mem *m, uint64_t target, uint64_t *out, int max) {
  int k = 0;
  for (uint64_t i = 0; i + 5 <= m->size && k < max; i++)
    if ((m->b[i] == 0xe8 || m->b[i] == 0xe9) && m->base + i + 5 + (int64_t)es_i32(m->b + i + 1) == target)
      out[k++] = m->base + i;
  return k;
}

/* Unity: SetRenderScale's address and the calls to it (0 calls: not found) */
static inline int es_unity_set_render_scale(const struct es_mem *m, uint64_t *fn, uint64_t *calls, int max) {
  *fn = 0;
  uint64_t s = es_find_prefix(m, "The Requested Render Scale: %f, is too large"), ref;
  if (!s || es_lea_xrefs(m, s, &ref, 1) != 1 || !(*fn = es_func_start(m, ref)))
    return 0;
  return es_calls(m, *fn, calls, max);
}

/* n bytes inside the padding (int3 or nop) right after a function's final ret, the nearest to `near`
 * (rel32 reach); 0 if none. Functions are 16-aligned, so such a run is at most 15 bytes. */
static inline uint64_t es_cave(const struct es_mem *m, size_t n, uint64_t near) {
  uint64_t best = 0, bestd = ~0ull;
  for (uint64_t i = 0; i + 2 < m->size; i++) {
    if (m->b[i] != 0xc3 || (m->b[i + 1] != 0xcc && m->b[i + 1] != 0x90))
      continue;
    uint64_t s = i + 1, e = s;
    while (e < m->size && m->b[e] == m->b[s] && e - s < 64)
      e++;
    if (e - s >= n) {
      uint64_t at = m->base + s, d = at > near ? at - near : near - at;
      if (d < bestd && d < 0x70000000)
        best = at, bestd = d;
    }
    i = e - 1;
  }
  return best;
}

/* a 4-aligned float of this exact value in the read-only part of the segment (past the code's
 * last function is not known: any copy is constant, being in the game's read-only segment) */
static inline uint64_t es_find_float(const struct es_mem *m, float f) {
  union {
    float f;
    uint8_t b[4];
  } v = {f};
  for (uint64_t at = m->base; (at = es_find(m, v.b, 4, at)) != 0; at++)
    if ((at & 3) == 0)
      return at;
  return 0;
}

/* Unity's padding stub (13 bytes): vmulss xmm0, xmm0, [factor]; jmp fn */
static inline void es_unity_stub(uint8_t out[13], uint64_t at, uint64_t fn, uint64_t factor) {
  const uint8_t head[4] = {0xc5, 0xfa, 0x59, 0x05};
  for (int i = 0; i < 4; i++)
    out[i] = head[i];
  int32_t d = (int32_t)(int64_t)(factor - (at + 8));
  for (int i = 0; i < 4; i++)
    out[4 + i] = (uint8_t)((uint32_t)d >> (8 * i));
  out[8] = 0xe9;
  int32_t j = (int32_t)(int64_t)(fn - (at + 13));
  for (int i = 0; i < 4; i++)
    out[9 + i] = (uint8_t)((uint32_t)j >> (8 * i));
}
