/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * Which of Unity's VR, controller and system functions a game's own scripts have used, read from outside the game.
 *
 * A PS4 Unity game that stops at a message of its own ("No VR headset connected", DickWilde 2: reports 153 194 224 288
 * 490) leaves nothing in the log: the check is in its scripts (Il2CppUserAssemblies.prx), which ask Unity, and Unity
 * answers from what it already knows without calling a PS4 library TGOVR would see. But Unity's engine registers each
 * of its functions for the scripts by name, and the code il2cpp makes of a script keeps the address of every one it has
 * called in a variable of its own:
 *     static get_isPresent_ftn f; if (!f) f = il2cpp_codegen_resolve_icall("UnityEngine.XR.XRDevice::get_isPresent()");
 * So the names and addresses come from the eboot (lea rdi, name; lea rsi, function; call [il2cpp_add_internal_call]), and
 * an address found in the script module's data is a function its scripts have used. Nothing in the game is changed.
 * Not read: a Unity that keeps some of them in two tables in its data instead (Beat Saber's XRDevice, XRSettings). */
#pragma once
#include <stdint.h>
#include <string.h>
#include "engine_scan.h"

#define UC_MAX 320
#define UC_NAME 56
struct uc_call {
  uint64_t fn;
  char name[UC_NAME]; /* "XRDevice.get_isPresent" */
  uint8_t used, told;
};

/* the classes that can stop a VR game: the headset, how its VR was started, the controllers, the console's state */
static inline const char *uc_class(const char *s) {
  static const char *const k[] = {"UnityEngine.XR.XRDevice::",       "UnityEngine.XR.XRSettings::",
                                  "UnityEngine.XR.InputTracking::",  "UnityEngine.VR.VRDevice::",
                                  "UnityEngine.VR.VRSettings::",     "UnityEngine.VR.InputTracking::",
                                  "UnityEngine.PS4.VR.",             "UnityEngine.PS4.PS4Input::",
                                  "UnityEngine.PS4.Utility::"};
  for (unsigned i = 0; i < sizeof k / sizeof *k; i++)
    if (!strncmp(s, k[i], strlen(k[i])))
      return s + (strrchr(k[i], '.') - k[i]) + 1; /* from the class name on */
  return 0;
}

/* Every such function the eboot registers, by address. Returns how many. */
static inline int uc_find(const struct es_mem *m, struct uc_call *c, int max) {
  int n = 0;
  for (uint64_t i = 0; i + 16 < m->size && n < max; i++) {
    const uint8_t *p = m->b + i;
    if (p[0] != 0x48 || p[1] != 0x8d || p[2] != 0x3d || p[7] != 0x48 || p[8] != 0x8d || p[9] != 0x35 || p[14] != 0xff ||
        p[15] != 0x15)
      continue;
    const uint64_t name = i + 7 + (uint64_t)(int64_t)es_i32(p + 3), fn = i + 14 + (uint64_t)(int64_t)es_i32(p + 10);
    if (name >= m->size || m->size - name < 160 || fn >= m->size || !memchr(m->b + name, 0, 160))
      continue;
    const char *s = uc_class((const char *)m->b + name);
    if (!s)
      continue;
    int known = 0;
    for (int k = 0; k < n && !known; k++)
      known = c[k].fn == m->base + fn; /* one body for two names: the first is said */
    if (known)
      continue;
    struct uc_call *e = &c[n++];
    memset(e, 0, sizeof *e);
    e->fn = m->base + fn;
    int o = 0;
    for (; *s && o < UC_NAME - 1; s++)
      if (*s != ':')
        e->name[o++] = *s;
      else if (s[1] == ':')
        e->name[o++] = '.', s++;
  }
  for (int i = 1; i < n; i++) { /* by address, for uc_scan */
    const struct uc_call e = c[i];
    int k = i;
    for (; k > 0 && c[k - 1].fn > e.fn; k--)
      c[k] = c[k - 1];
    c[k] = e;
  }
  return n;
}

/* Marks the functions whose address is in these words of the script module's data; returns how many are new. */
static inline int uc_scan(struct uc_call *c, int n, const uint64_t *w, uint64_t words) {
  int fresh = 0;
  if (!n)
    return 0;
  const uint64_t lo = c[0].fn, hi = c[n - 1].fn;
  for (uint64_t i = 0; i < words; i++) {
    if (w[i] < lo || w[i] > hi)
      continue;
    int a = 0, b = n - 1;
    while (a < b) {
      const int mid = (a + b) / 2;
      if (c[mid].fn < w[i])
        a = mid + 1;
      else
        b = mid;
    }
    if (c[a].fn == w[i] && !c[a].used)
      c[a].used = 1, fresh++;
  }
  return fresh;
}

/* The next line of used functions not said yet, or 0 when there is none. */
static inline int uc_say(struct uc_call *c, int n, char *out, int size) {
  int o = 0;
  out[0] = 0;
  for (int i = 0; i < n; i++) {
    const int len = (int)strlen(c[i].name);
    if (!c[i].used || c[i].told)
      continue;
    if (o + len + 3 > size)
      break;
    if (o)
      out[o++] = ',', out[o++] = ' ';
    memcpy(out + o, c[i].name, (unsigned)len + 1);
    o += len;
    c[i].told = 1;
  }
  return o;
}
