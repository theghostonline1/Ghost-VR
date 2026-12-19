/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * avcap_open_test.c: the console's Avcap2 open path (ps5/gv_avcap.h, the code gv-capture.elf runs)
 * on the Mac with Sony's calls faked, as Ghost Stream's harness/avcap_vr_test.c does. The fake
 * service refuses a capture bigger than its TV with 0x81950008 at OpenVideo, as adam's console did
 * (11-14: out mode 0x10, res 6 refused every time). Checks the size that opens, the resource grant
 * each size gets, the bitrate, and how many grant cycles (each one a "recording paused/resumed"
 * notice on the TV) it takes.
 *
 *   cc -Wall -I remote/ps5 -o build/avcap_open_test remote/tests/avcap_open_test.c && ./build/avcap_open_test
 *   (remote/tests/run_avcap_open_test.sh)
 */
#define GV_AVCAP_KERNEL_FW 1 /* as gv-capture.elf builds it; kernel_fw = 0 stands for a title's build */
#include "gv_avcap.h"

#include <stdarg.h>
#include <stdlib.h>

/* ---- the fake console ------------------------------------------------------------ */

static int tv_res = 6;     /* the largest capture the fake service opens */
static int tv_mode = 0x13c;
static int opens, open_refused, ra_running[2], last_res, last_ra, last_kbps, last_source, last_size;
static int dummy_handle;
static void (*ra_cb)(int, int, void *);
/* The console's firmware: what the kernel says (0 = a title's build, no kernel read), what the
 * system reports (spoofed on many consoles), the record layout its service takes, and the error a
 * record of another layout gets (0x81950008 on 10.01 and 8.40, 0x81950001 on 9.60, 0x80c70010 on 13.40). */
static uint32_t kernel_fw = 0x13600000u, system_fw = 0x13600000u;
static int layout = 8, layout_err = (int)0x80c70010;

uint32_t kernel_get_fw_version(void) { return kernel_fw; }
int sceKernelGetSystemSwVersion(void *info) {
  avc_put32(info, 0x24, system_fw);
  return 0;
}
static void console(uint32_t kernel, uint32_t sys, int shift, int err) {
  kernel_fw = kernel; system_fw = sys; layout = shift; layout_err = err;
  avc_shift_found = 1000;
}

static int f_ok(void) { return 0; }
static int f_ok1(void *p) { (void)p; return 0; }
static int f_mode(int *m) { *m = tv_mode; return 0; }
static int f_open(void **h, const void *rec, int flags) {
  (void)flags;
  opens++;
  last_res = (int)avc_get32(rec, 0x18);
  last_ra = (int)avc_get32(rec, 0x28);
  last_size = (int)avc_get64(rec, 0);
  /* the service's validator: the record and its encoder block are this firmware's sizes; the short
   * record (below 11.00) has no sub-block headers inside the encoder block and no rate fields */
  const int b8 = (int)avc_get64(rec, 0xb8);
  const int inner = avc_get64(rec, 0xc0) != 0 || avc_get64(rec, 0xe0) != 0;
  if (last_size != 0x2e0 + layout || b8 != 0xe0 + layout || inner != (layout >= 0)) { open_refused++; return layout_err; }
  last_kbps = (int)(avc_get32(rec, 0xc8) / 1000);
  if (layout < 0 && last_kbps) { open_refused++; return layout_err; }
  last_source = (int)avc_get32(rec, 0x2a4 + layout);
  if (last_res > tv_res) { open_refused++; return AVC_ERR_RESOURCE; }
  *h = &dummy_handle;
  return 0;
}
static int f_params(void *v, void *nal) {
  (void)v;
  static const uint8_t sps[4] = {0x67, 0x64, 0x00, 0x33};
  avc_put64(nal, 0x10, sizeof sps);
  memcpy((uint8_t *)nal + 0x18, sps, sizeof sps);
  return 0;
}
static int f_reserve(const void *a, void *b, void *c) { (void)a; (void)b; (void)c; return 0; }
static int f_free(void *a, void *b) { (void)a; (void)b; return 0; }
static int f_ra_cb(int res, void (*cb)(int, int, void *), void *ud) { (void)res; (void)ud; ra_cb = cb; return 0; }
/* the recorder something else on the console holds: 1 = 4K's, 2 = both (reports 594/595, 13.60) */
static int ra_busy;
static int f_ra_exec(int res, const char *st) {
  (void)st;
  return ra_busy >= 2 || (ra_busy == 1 && res == AVC_RA_LARGE) ? 0 : 1;
}
static int f_ra_state(int res, const char *st, void *p, int pid) {
  (void)p; (void)pid;
  if (!strcmp(st, "RUNNING")) ra_running[res == AVC_RA_LARGE]++;
  uint8_t info[0x18 + 0x20] = {1};
  avc_put32(info, 4, 1);
  strncpy((char *)info + 0x18, st, 0x20);
  ra_cb(res, 1, info);
  return 0;
}
static void quiet(const char *fmt, ...) { (void)fmt; }
static void loud(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  printf("    ");
  vprintf(fmt, ap);
  va_end(ap);
  printf("\n");
}

static void setup(int tv, int mode) {
  tv_res = tv; tv_mode = mode;
  opens = open_refused = last_res = last_ra = last_kbps = last_source = last_size = 0;
  ra_running[0] = ra_running[1] = 0;
  memset(&g_avc, 0, sizeof g_avc);
  g_avc.loaded = 1;
  g_avc.Initialize = f_ok; g_avc.Terminate = f_ok;
  g_avc.OpenVideo = f_open; g_avc.Start = f_ok1; g_avc.Stop = f_ok1; g_avc.Close = f_ok1;
  g_avc.GetVideoOutMode = f_mode; g_avc.GetParams = f_params;
  g_avc.ReserveMemory = f_reserve; g_avc.FreeMemory = f_free;
  g_avc.RaSetCallback = f_ra_cb; g_avc.RaIsExecutable = f_ra_exec; g_avc.RaChangeState = f_ra_state;
  g_avc.log = getenv("AVC_VERBOSE") ? loud : quiet;
}

static int fails;
#define CHECK(cond, ...) do { if (!(cond)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* Asks for `res` on a console whose TV takes up to `tv`; wants `want_res` open (0: none) with
 * `want_ra` as the last grant and at most `max_cycles` grant cycles. */
static void open_case(const char *name, int tv, int mode, int hevc, int res, unsigned kbps, int want_res, int want_ra,
                      unsigned want_kbps, int max_cycles) {
  avc_t a;
  avc_cfg_t cfg = {.res = res, .fps = 60, .hevc = hevc, .kbps = kbps, .audio = 0};
  setup(tv, mode);
  int rc = avc_open(&a, &cfg);
  const int cycles = ra_running[0] + ra_running[1];
  if (want_res) {
    uint32_t w, h;
    gv_avcap_res_size(want_res, &w, &h);
    CHECK(rc == 0, "%s: open rc=%#x at %s", name, (unsigned)rc, a.failed_step ? a.failed_step : "?");
    CHECK(a.cfg.res == want_res, "%s: opened res %d, want %d", name, a.cfg.res, want_res);
    CHECK(a.width == (int)w && a.height == (int)h, "%s: size %dx%d, want %ux%u", name, a.width, a.height, w, h);
    CHECK(a.asked_res == res, "%s: asked_res %d, want %d", name, a.asked_res, res);
    CHECK(last_ra == want_ra, "%s: the open that worked had grant %#x, want %#x", name, last_ra, want_ra);
    CHECK((unsigned)last_kbps == (layout < 0 ? 0 : want_kbps), "%s: %d kbps, want %u", name, last_kbps,
          layout < 0 ? 0 : want_kbps);
    CHECK(a.shift == layout, "%s: opened with the %#x-byte record, the console takes %#x", name, 0x2e0 + a.shift,
          0x2e0 + layout);
    CHECK(g_avc.ra_owned == want_ra, "%s: holds grant %#x, want %#x", name, g_avc.ra_owned, want_ra);
  } else {
    CHECK(rc == AVC_ERR_RESOURCE || rc == layout_err, "%s: rc=%#x, want a refusal", name, (unsigned)rc);
    CHECK(g_avc.ra_owned == 0, "%s: still holds grant %#x after failing", name, g_avc.ra_owned);
  }
  CHECK(cycles <= max_cycles, "%s: %d grant cycles, want at most %d", name, cycles, max_cycles);
  printf("%-46s -> %s res %d %dx%d, grant %#x, %d kbps, record %#x source %d; %d opens (%d refused), %d grant cycles\n",
         name, rc ? "FAILED" : "open", rc ? 0 : a.cfg.res, rc ? 0 : a.width, rc ? 0 : a.height, last_ra, last_kbps,
         rc ? 0 : 0x2e0 + a.shift, rc ? 0 : last_source, opens, open_refused, cycles);
  if (!rc) avc_close(&a);
  CHECK(g_avc.ra_owned == 0, "%s: grant %#x kept after close", name, g_avc.ra_owned);
}

int main(void) {
  /* our console: 4K TV (0x13c), the title asks 4K at 100 Mbps; nothing changes */
  open_case("4K TV, 4K asked", 6, 0x13c, 0, 6, 100000, 6, AVC_RA_LARGE, 100000, 1);
  open_case("4K TV, 1080p asked", 6, 0x13c, 0, 4, 50000, 4, AVC_RA_SMALL, 50000, 1);
  /* adam's console: the 4K capture refused; 1440p refused too on a 1080p TV, 1080p opens */
  open_case("1080p TV (0x10), 4K asked", 4, 0x10, 0, 6, 100000, 4, AVC_RA_SMALL, 50000, 3);
  open_case("1440p TV, 4K asked", 5, 0x10, 0, 6, 100000, 5, AVC_RA_LARGE, 70000, 2);
  open_case("720p TV, 4K asked", 3, 0x10, 0, 6, 100000, 3, AVC_RA_SMALL, 50000, 4);
  open_case("1080p TV, 4K HEVC asked", 4, 0x10, 1, 6, 80000, 4, AVC_RA_SMALL, 50000, 3);
  open_case("1080p TV, headset asked 30 Mbps", 4, 0x10, 0, 6, 30000, 4, AVC_RA_SMALL, 30000, 3);
  /* the TV takes nothing: an error, every grant given back */
  open_case("no size opens", 2, 0x10, 0, 6, 100000, 0, 0, 0, 4);

  /* the console test switch (capture-test.ini) behaves as a smaller TV on a 4K one */
  avc_test_refuse_above = 4;
  open_case("4K TV, test switch refuse_above=4", 6, 0x13c, 0, 6, 100000, 4, AVC_RA_SMALL, 50000, 3);
  avc_test_refuse_above = 0;

  /* Reports 425/426 (Quest 3 on 10.01, which says 12.09): 13.00's record refused at every size from
   * 4K to 720p with 0x81950008. The helper reads the kernel's 10.01: the short record opens at once. */
  avc_no_ui = 1;
  console(0x10010000u, 0x12090001u, -0x18, AVC_ERR_RESOURCE);
  open_case("10.01 (says 12.09), 4K TV 0x138, 4K asked", 6, 0x138, 0, 6, 100000, 6, AVC_RA_LARGE, 100000, 1);
  CHECK(last_source == 2, "10.01: source %d, want 2 (the short record's known picture, with the system UI)", last_source);
  console(0x10010000u, 0x12090001u, -0x18, AVC_ERR_RESOURCE);
  open_case("10.01, 1080p TV, 4K asked", 4, 0x10, 0, 6, 100000, 4, AVC_RA_SMALL, 50000, 3);
  console(0x10010000u, 0x12090001u, -0x18, AVC_ERR_RESOURCE);
  open_case("10.01, 4K HEVC asked (0x24 only, no memory)", 6, 0x138, 1, 6, 80000, 6, AVC_RA_LARGE, 80000, 1);
  /* 9.00 says 11.59: 9.60's record */
  console(0x09000000u, 0x11590001u, -0x20, AVC_ERR_INVALID);
  open_case("9.00 (says 11.59), 4K asked", 6, 0x34, 0, 6, 100000, 6, AVC_RA_LARGE, 100000, 1);
  /* 13.60 says 13.59 and 12.40 says 13.09: unchanged */
  console(0x13600000u, 0x13590001u, 8, (int)0x80c70010);
  open_case("13.60 (says 13.59), 1080p TV", 4, 0x10, 0, 6, 100000, 4, AVC_RA_SMALL, 50000, 3);
  CHECK(last_source == 1, "13.60: source %d, want 1 (no system UI)", last_source);
  console(0x12400000u, 0x13090001u, 0, AVC_ERR_RESOURCE);
  open_case("12.40 (says 13.09), 4K asked", 6, 0x13c, 0, 6, 100000, 6, AVC_RA_LARGE, 100000, 1);
  /* A build without the kernel's version (a title): 10.01's spoofed 12.09 picks 13.00's record, every size is
   * refused, then the probe finds the short one at 1080p and opens the asked 4K with it */
  console(0, 0x12090001u, -0x18, AVC_ERR_RESOURCE);
  open_case("title build on 10.01 (says 12.09): probe", 6, 0x138, 0, 6, 100000, 6, AVC_RA_LARGE, 100000, 8);
  CHECK(avc_shift_found == -0x18, "probe kept %d, want -0x18", avc_shift_found);
  open_case("  ...the next open uses the kept record", 6, 0x138, 0, 6, 100000, 6, AVC_RA_LARGE, 100000, 1);
  /* unmeasured 13.20 that turns out to take 13.40's record */
  console(0x13200000u, 0x13590001u, 8, (int)0x80c70010);
  avc_shift_found = 1000;
  kernel_fw = 0x13200000u;
  open_case("13.20 taking 13.40's record: probe", 6, 0x13c, 0, 4, 50000, 4, AVC_RA_SMALL, 50000, 2);
  /* a TV that takes nothing still fails, every grant given back */
  console(0x10010000u, 0x12090001u, -0x18, AVC_ERR_RESOURCE);
  open_case("10.01, no size opens", 2, 0x10, 0, 6, 100000, 0, 0, 0, 8);
  avc_no_ui = 0;

  /* Reports 594/595 (13.60 says 13.59, 4K TV): the console never gives out the 4K recorder. 1080p has its own. */
  console(0x13600000u, 0x13590001u, 8, (int)0x80c70010);
  ra_busy = 1;
  open_case("13.60, 4K recorder taken, 4K asked", 6, 0x13c, 0, 6, 100000, 4, AVC_RA_SMALL, 50000, 1);
  open_case("  ...4K HEVC asked", 6, 0x13c, 1, 6, 80000, 4, AVC_RA_SMALL, 50000, 1);
  open_case("  ...on a 720p TV", 3, 0x10, 0, 6, 100000, 3, AVC_RA_SMALL, 50000, 2);
  ra_busy = 2;
  open_case("13.60, both recorders taken", 6, 0x13c, 0, 6, 100000, 0, 0, 0, 0);
  ra_busy = 0;
  open_case("13.60, recorders free again", 6, 0x13c, 0, 6, 100000, 6, AVC_RA_LARGE, 100000, 1);

  printf(fails ? "\n%d FAILED\n" : "\nall passed\n", fails);
  return fails != 0;
}
