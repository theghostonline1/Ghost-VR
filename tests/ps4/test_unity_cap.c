/* The capped Unity render-scale stub (core/engine_scan.h es_unity_stub_capped) run for real: its three slots and a
 * stand-in SetRenderScale go into an executable page and the game's scales are passed through it (x86_64 build: on
 * the Mac under Rosetta, which runs the stub's AVX). Shadow Legend VR (401) and Racket Fury (145) asked for 1.8:
 * the old stub made 2.7 and both died in Unity's graphics memory; capped it is 2.1, Beat Saber's proven 1.4 x 1.5.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>

#include "engine_scan.h"

static int fails;
#define CHECK(c, ...)                                                                              \
  do {                                                                                             \
    if (!(c)) {                                                                                    \
      printf("FAIL: " __VA_ARGS__);                                                                \
      printf("\n");                                                                                \
      fails++;                                                                                     \
    }                                                                                              \
  } while (0)

int main(void) {
  uint8_t *page = mmap(NULL, 0x1000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
  if (page == MAP_FAILED)
    return printf("FAIL: test_unity_cap: no page\n"), 1;
  memset(page, 0xcc, 0x1000);
  uint64_t base = (uint64_t)(uintptr_t)page;
  /* SetRenderScale's stand-ins: returns the scale it got; returns its second float (xmm1 untouched) */
  static const uint8_t ret_scale[] = {0xc3}, ret_second[] = {0xc5, 0xf8, 0x28, 0xc1, 0xc3}; /* vmovaps xmm0, xmm1 */
  memcpy(page + 0x000, ret_scale, sizeof ret_scale);
  memcpy(page + 0x010, ret_second, sizeof ret_second);
  float factor = 1.5f, less = 0.7f;
  memcpy(page + 0x800, &factor, 4), memcpy(page + 0x811, &less, 4); /* (in a padding slot: at any address) */
  uint64_t at[3] = {base + 0x100, base + 0x240, base + 0x3b0}, at2[3] = {base + 0x500, base + 0x600, base + 0x700},
           at3[3] = {base + 0x901, base + 0xa02, base + 0xb03};
  uint8_t stub[3][13], stub2[3][13], stub3[3][13];
  es_unity_stub_capped(stub, at, base, base + 0x800, 2.1f, 0);
  es_unity_stub_capped(stub2, at2, base + 0x10, base + 0x800, 2.1f, 0);
  es_unity_stub_capped(stub3, at3, base, base + 0x811, 2.1f, 1); /* the player asked for smaller pictures */
  for (int k = 0; k < 3; k++)
    memcpy(page + (at[k] - base), stub[k], 13), memcpy(page + (at2[k] - base), stub2[k], 13), memcpy(page + (at3[k] - base), stub3[k], 13);
  if (mprotect(page, 0x1000, PROT_READ | PROT_EXEC) != 0)
    return printf("FAIL: test_unity_cap: no exec page\n"), 1;
  float (*set)(float) = (float (*)(float))(uintptr_t)at[0];
  float (*set2)(float, float) = (float (*)(float, float))(uintptr_t)at2[0];

  static const struct {
    float in, want;
    const char *why;
  } k[] = {
      {1.0f, 1.5f, "scale 1 (Rush VR, Ultrawings): raised as before"},
      {1.4f, 2.1f, "Beat Saber's 1.4: 2.1 as before"},
      {1.8f, 2.1f, "Shadow Legend / Racket Fury's 1.8: 2.1, not 2.7"},
      {2.5f, 2.5f, "a game's own scale above the cap: kept, never lowered"},
      {0.5f, 0.75f, "a small scale: raised"},
  };
  for (unsigned i = 0; i < sizeof k / sizeof k[0]; i++) {
    float got = set(k[i].in);
    CHECK(fabsf(got - k[i].want) < 1e-6f, "%s: %.4f -> %.4f, want %.4f", k[i].why, k[i].in, got, k[i].want);
  }
  float (*set3)(float) = (float (*)(float))(uintptr_t)at3[0];
  CHECK(fabsf(set3(1.4f) - 0.98f) < 1e-6f && fabsf(set3(1.0f) - 0.7f) < 1e-6f && isnan(set3(NAN)),
        "70%% asked for: 1.4 -> %.3f, 1 -> %.3f", set3(1.4f), set3(1.0f));
  CHECK(isnan(set(NAN)), "a NaN stays the game's (Unity refuses it)");
  CHECK(set2(1.8f, 7.25f) == 7.25f, "the second float argument (xmm1) reaches the function untouched");
  munmap(page, 0x1000);
  printf("%s: test_unity_cap\n", fails ? "FAIL" : "ok");
  return fails != 0;
}
