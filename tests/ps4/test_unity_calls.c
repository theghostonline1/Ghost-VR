/* SPDX-License-Identifier: GPL-3.0-or-later
 * core/unity_calls.h over a made-up Unity eboot and script module: the functions found by name, and those the scripts
 * have used told once each. With UNITY_EBOOT (a real one's plain ELF, not in this repo): what is found there. */
#include "unity_calls.h"

#include <stdio.h>
#include <stdlib.h>

static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { fails++; printf("FAIL %s\n", what); } else printf("ok   %s\n", what); } while (0)

static uint8_t code[0x4000];
#define BASE 0x400000ull
static void put32(uint8_t *p, int64_t v) { int32_t x = (int32_t)v; memcpy(p, &x, 4); }
/* Unity's registration at `at`: lea rdi, name; lea rsi, function; call [rip + x] */
static void reg(int at, int name, int fn) {
  uint8_t *p = code + at;
  memcpy(p, "\x48\x8d\x3d", 3), put32(p + 3, name - (at + 7));
  memcpy(p + 7, "\x48\x8d\x35", 3), put32(p + 10, fn - (at + 14));
  memcpy(p + 14, "\xff\x15\0\0\0\0", 6);
}
static const struct uc_call *named(const struct uc_call *c, int n, const char *s) {
  for (int i = 0; i < n; i++)
    if (!strcmp(c[i].name, s)) return &c[i];
  return 0;
}

int main(void) {
  static const char *const names[] = {"UnityEngine.XR.XRDevice::get_isPresent", "UnityEngine.XR.XRSettings::LoadDeviceByName",
    "UnityEngine.PS4.VR.HmdSetupDialog::OpenNative", "UnityEngine.PS4.PS4Input::MoveIsConnected",
    "UnityEngine.PS4.Networking::GetNetCtlInfo", "UnityEngine.VR.VRDevice::get_isPresent", "UnityEngine.Camera::get_depth"};
  for (int i = 0, o = 0x2000; i < 7; i++) {
    strcpy((char *)code + o, names[i]);
    reg(0x100 + i * 0x20, o, 0x1900 - i * 0x100); /* functions in the other order than the names */
    o += (int)strlen(names[i]) + 1;
  }
  reg(0x400, 0x2000, 0x1900);  /* the same one again (Unity's loop before it) */
  reg(0x420, 0x7fffff, 0x100); /* a name outside the program */
  const struct es_mem m = {code, BASE, sizeof code};
  static struct uc_call c[UC_MAX];
  const int n = uc_find(&m, c, UC_MAX);
  EXPECT("the headset, controller and console functions, once each", n == 5);
  EXPECT("no other class, and no name outside the program", !named(c, n, "Camera.get_depth") && !named(c, n, "Networking.GetNetCtlInfo"));
  EXPECT("their addresses", named(c, n, "XRDevice.get_isPresent") && named(c, n, "XRDevice.get_isPresent")->fn == BASE + 0x1900 &&
    named(c, n, "HmdSetupDialog.OpenNative") && named(c, n, "HmdSetupDialog.OpenNative")->fn == BASE + 0x1700);
  EXPECT("older Unity's names", named(c, n, "VRDevice.get_isPresent") != 0);

  uint64_t data[64] = {0, 1, BASE + 0x1901, BASE + 0x1500 /* Networking's: not on the list */, ~0ull};
  char line[400];
  EXPECT("nothing used yet", uc_scan(c, n, data, 64) == 0 && uc_say(c, n, line, sizeof line) == 0);
  data[40] = BASE + 0x1900, data[63] = BASE + 0x1600;
  EXPECT("two used", uc_scan(c, n, data, 64) == 2);
  EXPECT("said", uc_say(c, n, line, sizeof line) > 0 && !strcmp(line, "PS4Input.MoveIsConnected, XRDevice.get_isPresent"));
  data[5] = BASE + 0x1800;
  EXPECT("only a new one later", uc_scan(c, n, data, 64) == 1 && uc_say(c, n, line, sizeof line) && !strcmp(line, "XRSettings.LoadDeviceByName") &&
    !uc_say(c, n, line, sizeof line));
  for (int i = 0; i < n; i++) c[i].used = 1, c[i].told = 0;
  char tiny[40];
  int lines = 0, all = 0;
  while (uc_say(c, n, tiny, sizeof tiny)) lines++, all += (int)strlen(tiny);
  EXPECT("a short line holds what fits, the rest follows", lines > 1 && lines <= n && all > 0);
  EXPECT("no functions, nothing read", uc_scan(c, 0, data, 64) == 0);

  const char *real = getenv("UNITY_EBOOT");
  FILE *f = real ? fopen(real, "rb") : 0;
  if (f) {
    fseek(f, 0, SEEK_END);
    const long size = ftell(f);
    rewind(f);
    uint8_t *b = malloc((size_t)size);
    if (fread(b, 1, (size_t)size, f) == (size_t)size) {
      const struct es_mem r = {b + 0x4000, BASE, (uint64_t)size - 0x4000};
      const int k = uc_find(&r, c, UC_MAX);
      const struct uc_call *p = named(c, k, "XRDevice.get_isPresent");
      printf("real eboot: %d functions, XRDevice.get_isPresent at 0x%llx\n", k, p ? (unsigned long long)p->fn : 0);
      EXPECT("a real eboot's are found, with room left", k > 60 && k < UC_MAX && p);
    }
    free(b);
    fclose(f);
  }
  printf(fails ? "%d FAILED\n" : "unity calls: all passed\n", fails);
  return fails != 0;
}
