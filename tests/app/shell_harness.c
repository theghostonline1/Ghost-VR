// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Runs the shell title's real start-up code on the Mac: tile_block.inc is the PW_VR_SHELL block cut
// out of the patched wine64_main.c (test_shell_entry.sh does that). The console's calls are stubs.
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include "pw_game_profile.h"

#define PS5LOG_LOG(...) do { printf(__VA_ARGS__); printf("\n"); } while (0)
static void ps5log_close(const char *why) { printf("close %s\n", why); }

static char title_id[16];
static char sandbox_app0[256];
static char tile_runtime_root[4096]; /* the runtime's own Wine root (wine64_main.c, outside the cut block) */
#include "tile_block.inc"

int sceKernelSendNotificationRequest(int a, notify_request_t *request, size_t size, int d) {
  (void)a; (void)size; (void)d;
  printf("notify: %s\n", request->message);
  return 0;
}
int sceSystemServiceParamGetInt(int id, int *value) { (void)id; *value = 1; return 0; }

int main(int argc, char **argv) {
  setvbuf(stdout, NULL, _IONBF, 0);   // the code under test leaves with _exit
  if (argc < 3) return 2;
  snprintf(title_id, sizeof title_id, "%s", argv[1]);
  snprintf(sandbox_app0, sizeof sandbox_app0, "%s", argv[2]);
  tile_setup();
  printf("setup done\n");
  return 0;
}
