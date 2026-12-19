// SPDX-License-Identifier: GPL-3.0-or-later
// core/engine_rate.h over dumped PS4 PS VR games (decrypted ELFs kept outside git: skipped without them), and those
// games' own code run with what it found:
//  - Unreal 4: the frame sequence's place in its PS VR plugin, patched as the payload does it, sets the plugin's field
//    whether the game's ini has the setting or not; the console variables' manager and slots, read by hand before
//  - Unity: PlayStationVR.ChangeOutputModeHMD and GetTargetFrameRate by name, called as the agent calls them
//  - nothing in the games with engines of their own
// A folder of dumps as the argument: <folder>/<TITLEID>/eboot.bin.
#include "engine_rate.h"
#define EBOOT_TEXT
#include "eboot_map.h"

static int fails, seen;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL "); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

/* from `at` with the plugin in every register a compiler keeps it in, and GetString's answer in al; `after` returns */
static void run_from(void *at, void *plugin, int answer) {
  long al = answer;
  __asm__ volatile("push %%rbx; push %%r12; push %%r13; push %%r14; push %%r15; push %%rbp; mov %1, %%rbx; mov %1, %%r12; "
                   "mov %1, %%r13; mov %1, %%r14; mov %1, %%r15; call *%0; pop %%rbp; pop %%r15; pop %%r14; pop %%r13; "
                   "pop %%r12; pop %%rbx"
                   : "+S"(at), "+D"(plugin), "+a"(al) : : "rcx", "rdx", "r8", "r9", "r10", "r11", "memory", "cc");
}

static uint64_t g_options, g_mode, g_modes;
static void fake_options(uint64_t *o, int size) { (void)o, g_options += size == 16; }
static int fake_configure(int handle, int zero, const uint64_t *mode, const void *options, int msize, int osize) {
  (void)options;
  g_modes += handle == 7 && zero == 0 && msize == 0x20 && osize == 0x10;
  g_mode = mode[1];
  return 0;
}

int main(int argc, char **argv) {
  static const struct {
    const char *id, *what;
    uint64_t seq;
    uint32_t field, as_eax;
    struct er_console con;
    uint64_t change, rate;
  } k[] = {
      {"CUSA04179", "Farpoint (Unreal 4.14)", 0x3449ffa, 0x4e8, 0, {0x4770558, 0x88, 0x38, 0x40, 0x60}},
      {"CUSA05340", "Batman Arkham VR (Unreal 4, before the sequence)", 0, 0, 0, {0x412db98, 0x80, 0x38, 0x40, 0x60}},
      {"CUSA09760", "Moss (Unreal 4.17)", 0x355ccc9, 0x350, 0, {0x4ec5180, 0x90, 0x40, 0x48, 0x68}},
      {"CUSA13643", "Tetris Effect (Unreal 4.20)", 0x148fa9, 0x360, 1, {0x5309680, 0x90, 0x40, 0x48, 0x68}},
      {"CUSA12878", "Beat Saber (Unity)", 0, 0, 0, {0}, 0xd75750, 0xd75b80},
      {"CUSA12392", "Astro Bot (its own engine)"},
      {"CUSA15089", "Squadrons (Frostbite)"},
      {"CUSA02350", "its own engine"},
  };
  for (unsigned t = 0; t < sizeof k / sizeof k[0]; t++) {
    char path[512];
    snprintf(path, sizeof path, "%s/%s/eboot.bin", argc > 1 ? argv[1] : "dumps/games", k[t].id);
    uint8_t *base = eboot_map(path);
    if (!base)
      continue;
    seen++;
    struct es_mem m = text_of(path, base);
    struct er_sequence s = {0}, s90 = {0};
    struct er_console c = {0};
    const int seq = er_ue4_sequence(&m, ER_SEQ_120, &s), con = er_ue4_console(&m, &c);
    const uint64_t change = er_unity_call(&m, "UnityEngine.PS4.VR.PlayStationVR::ChangeOutputModeHMD"),
                   rate = er_unity_call(&m, "UnityEngine.PS4.VR.PlayStationVR::GetTargetFrameRate");
    printf("%-50s sequence %#llx, console %#llx (%u uses), Unity's mode %#llx\n", k[t].what, seq ? (unsigned long long)s.at : 0ull,
           con ? (unsigned long long)c.manager : 0ull, con ? c.seen : 0, (unsigned long long)change);
    CHECK(seq == (k[t].seq != 0) && (!seq || (s.at == k[t].seq && s.field == k[t].field)), "%s: the frame sequence", k[t].id);
    CHECK(con == (k[t].con.manager != 0), "%s: the console variables", k[t].id);
    if (con)
      CHECK(c.manager == k[t].con.manager && c.find == k[t].con.find && c.as_int == k[t].con.as_int &&
                c.as_float == k[t].con.as_float && c.set == k[t].con.set, "%s: the console's slots", k[t].id);
    CHECK(change == k[t].change && rate == k[t].rate, "%s: Unity's functions", k[t].id);
    if (seq) {
      static uint8_t plugin[0x4000];
      const int32_t skip = es_i32(m.b + (s.at - m.base) + 4);
      uint8_t *at = base + s.at, *after = at + 8 + skip;
      uint32_t *field = (uint32_t *)(plugin + s.field);
      CHECK(!memcmp(at, s.was, s.len) && s.at + s.len <= s.at + 8 + (uint64_t)skip, "%s: what it replaces", k[t].id);
      er_ue4_sequence(&m, ER_SEQ_90, &s90);
      const uint8_t there = *after;
      *after = 0xc3; /* stop there */
      *field = 1, run_from(at, plugin, 0);
      CHECK(*field == 1, "%s: as it is, without the setting: the constructor's", k[t].id);
      for (int set = 0; set < 2; set++) {
        memcpy(at, s.now, s.len), *field = 1, run_from(at, plugin, set);
        CHECK(*field == ER_SEQ_120, "%s: patched for 120, %s the setting: %u", k[t].id, set ? "with" : "without", *field);
        memcpy(at, s90.now, s90.len), *field = 1, run_from(at, plugin, set);
        CHECK(*field == ER_SEQ_90, "%s: patched for 90, %s the setting: %u", k[t].id, set ? "with" : "without", *field);
      }
      memcpy(at, s.was, s.len), *after = there;
    }
    if (change) {
      static uint64_t guard = 0x1234, manager[0x400 / 8];
      uint8_t *mgr = (uint8_t *)manager;
      eboot_put(base, 0x14d84e8, (uint64_t)&guard, 8), eboot_put(base, 0x15657e0, (uint64_t)mgr, 8);
      eboot_stub(base, 0x1246970, (void *)fake_options), eboot_stub(base, 0x12474b0, (void *)fake_configure);
      memset(manager, 0, sizeof manager);
      *(uint64_t *)(mgr + 0x1f8) = 0x0d, *(uint32_t *)(mgr + 0x210) = 7, *(uint32_t *)(mgr + 0x23c) = 60;
      void (*to)(int) = (void (*)(int))(base + change);
      int (*is)(void) = (int (*)(void))(base + rate);
      CHECK(is() == 60, "Unity: 60 as it ships, not %d", is());
      to(120);
      CHECK(is() == 120 && g_modes == 0, "Unity: 120 is the headset's mode already: no new one (%d, %d)", is(), (int)g_modes);
      CHECK(eboot_get(base, 0x1579998, 4) == 1 && eboot_get(base, 0x157999c, 4) == 8333, "Unity: a vblank a frame, 8333 us");
      to(90);
      CHECK(is() == 90 && g_modes == 1 && g_mode == 0x23 && g_options == 1, "Unity: 90 asks for the headset's 90 Hz mode");
      CHECK(eboot_get(base, 0x1579998, 4) == 1 && eboot_get(base, 0x157999c, 4) == 11111, "Unity: a vblank a frame, 11111 us");
      to(60);
      CHECK(is() == 60 && g_mode == 0x0d && eboot_get(base, 0x1579998, 4) == 2, "Unity: back to 60: two vblanks a frame");
      to(100);
      CHECK(is() == 60, "Unity: anything else is refused by the game itself");
    }
  }
  if (!seen)
    printf("skip: test_engine_rate (no dumped games)\n");
  else
    printf("%s: test_engine_rate (%d games)\n", fails ? "FAIL" : "ok", seen);
  return fails != 0;
}
