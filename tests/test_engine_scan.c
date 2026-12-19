/* core/engine_scan.h over the dumped PS4 PS VR games (dumps/games/<TITLEID>/eboot.bin, decrypted
 * ELFs kept outside git; skipped without them): the UE4 variable's static and Unity's
 * SetRenderScale with its calls must be found where research/06 5b read them by hand, and a
 * padding stub that reaches. SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "engine_scan.h"

/* the eboot's first loadable executable segment */
static int load(const char *path, struct es_mem *m, uint8_t **buf) {
  FILE *f = fopen(path, "rb");
  if (!f)
    return -1;
  fseek(f, 0, SEEK_END);
  long n = ftell(f);
  fseek(f, 0, SEEK_SET);
  uint8_t *b = malloc((size_t)n);
  if (!b || fread(b, 1, (size_t)n, f) != (size_t)n) {
    fclose(f);
    free(b);
    return -1;
  }
  fclose(f);
  uint64_t phoff;
  uint16_t phnum;
  memcpy(&phoff, b + 0x20, 8);
  memcpy(&phnum, b + 0x38, 2);
  for (int i = 0; i < phnum; i++) {
    const uint8_t *ph = b + phoff + 56 * (uint64_t)i;
    uint32_t type, flags;
    uint64_t off, va, fsz;
    memcpy(&type, ph, 4), memcpy(&flags, ph + 4, 4), memcpy(&off, ph + 8, 8), memcpy(&va, ph + 16, 8);
    memcpy(&fsz, ph + 32, 8);
    if (type == 1 && (flags & 1)) {
      m->b = b + off, m->base = va, m->size = fsz;
      *buf = b;
      return 0;
    }
  }
  free(b);
  return -1;
}

static int fails, seen;
#define CHECK(c, ...)                                                                              \
  do {                                                                                             \
    if (!(c)) {                                                                                    \
      printf("FAIL: " __VA_ARGS__);                                                                \
      printf("\n");                                                                                \
      fails++;                                                                                     \
    }                                                                                              \
  } while (0)

int main(void) {
  static const struct {
    const char *id, *what;
    uint64_t ue4; /* the static, 0 = none expected */
    uint64_t unity_fn;
    int unity_calls;
  } k[] = {
      {"CUSA04179", "Farpoint (UE4)", 0x4b7e0e8, 0, 0},
      {"CUSA05340", "Batman Arkham VR (UE4)", 0x4493c28, 0, 0},
      {"CUSA09760", "Moss (UE4)", 0x52f47e8, 0, 0},
      {"CUSA13643", "Tetris Effect (UE4, vr.PixelDensity: not covered)", 0, 0, 0},
      {"CUSA12878", "Beat Saber (Unity: 2 calls, 3 tail jumps)", 0, 0x9cf800, 5},
      {"CUSA15936", "Shadow Legend VR 1.02 (Unity, own scale 1.8)", 0, 0xbc9fa0, 5},
      {"CUSA12392", "Astro Bot (own engine)", 0, 0, 0},
      {"CUSA15089", "Squadrons (Frostbite)", 0, 0, 0},
  };
  for (unsigned t = 0; t < sizeof k / sizeof k[0]; t++) {
    char path[128];
    snprintf(path, sizeof path, "dumps/games/%s/eboot.bin", k[t].id);
    struct es_mem m;
    uint8_t *buf;
    if (load(path, &m, &buf) != 0)
      continue;
    seen++;
    uint64_t statics[8], fn, calls[8];
    int ns = es_ue4_cvar_values(&m, "r.ScreenPercentage", statics, 8), has = 0;
    for (int q = 0; q < ns; q++)
      has |= statics[q] == k[t].ue4;
    uint64_t ue4 = ns ? statics[0] : 0;
    int nc = es_unity_set_render_scale(&m, &fn, calls, 8);
    uint64_t caves[3] = {0}, factor = nc ? es_find_float(&m, 1.5f) : 0;
    int ncave = nc ? es_caves(&m, 13, fn, caves, 3) : 0;
    printf("%-50s UE4 value statics %d (first %#llx), Unity SetRenderScale %#llx (%d calls), stub at %#llx/%#llx/%#llx, "
           "1.5f at %#llx\n", k[t].what, ns, (unsigned long long)ue4, (unsigned long long)fn, nc,
           (unsigned long long)caves[0], (unsigned long long)caves[1], (unsigned long long)caves[2],
           (unsigned long long)factor);
    CHECK(k[t].ue4 ? has : ns == 0, "%s: UE4 statics %d, want %#llx among them", k[t].id, ns,
          (unsigned long long)k[t].ue4);
    CHECK(fn == k[t].unity_fn && nc == k[t].unity_calls, "%s: Unity %#llx/%d", k[t].id, (unsigned long long)fn, nc);
    if (nc) {
      CHECK(ncave == 3 && factor != 0, "%s: %d of 3 padding slots for the stub, 1.5f at %#llx", k[t].id, ncave,
            (unsigned long long)factor);
      CHECK(caves[0] != caves[1] && caves[1] != caves[2] && caves[0] != caves[2], "%s: three distinct slots", k[t].id);
      uint8_t stub[3][13];
      es_unity_stub_capped(stub, caves, fn, factor, 2.1f, 0);
      int32_t ja, jb, jc, d, dc;
      memcpy(&d, stub[0] + 4, 4), memcpy(&ja, stub[0] + 9, 4), memcpy(&dc, stub[1] + 4, 4), memcpy(&jb, stub[1] + 9, 4);
      memcpy(&jc, stub[2] + 5, 4);
      float fv, cap;
      memcpy(&fv, m.b + (factor - m.base), 4), memcpy(&cap, stub[2] + 9, 4);
      CHECK(caves[0] + 8 + (int64_t)d == factor && fv == 1.5f && caves[0] + 13 + (int64_t)ja == caves[1] &&
                caves[1] + 8 + (int64_t)dc == caves[2] + 9 && caves[1] + 13 + (int64_t)jb == caves[2] &&
                caves[2] + 9 + (int64_t)jc == fn && cap == 2.1f,
            "%s: stub arithmetic", k[t].id);
      for (int q = 0; q < 3; q++)
        for (int i = 0; i < 13; i++) /* the stub goes over padding only */
          CHECK(m.b[caves[q] - m.base + i] == 0xcc || m.b[caves[q] - m.base + i] == 0x90, "%s: stub over code", k[t].id);
      for (int c = 0; c < nc; c++) {
        int64_t rel = (int64_t)caves[0] - (int64_t)(calls[c] + 5);
        CHECK(rel > -0x7fffffffll && rel < 0x7fffffffll && (m.b[calls[c] - m.base] == 0xe8 || m.b[calls[c] - m.base] == 0xe9),
              "%s: call %d", k[t].id, c);
      }
    }
    free(buf);
  }
  if (!seen)
    printf("skip: test_engine_scan (no dumps/games)\n");
  else
    printf("%s: test_engine_scan (%d games)\n", fails ? "FAIL" : "ok", seen);
  return fails != 0;
}
