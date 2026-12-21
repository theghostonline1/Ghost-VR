// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Feeds a written profile to prospero-win's own parser: a profile it refuses never starts.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pw_game_profile.h"

int main(int argc, char **argv) {
  static char text[65536];
  FILE *f = argc > 1 ? fopen(argv[1], "r") : NULL;
  if (!f) return 2;
  size_t length = fread(text, 1, sizeof text, f);
  fclose(f);
  static PwGameProfile profile;
  const int status = pw_game_profile_parse(text, length, &profile);
  printf("parse %d env=%zu turns=%d\n", status, (size_t)profile.debug_env_count, profile.runtime.thread_scheduling);
  return status != 0;
}
