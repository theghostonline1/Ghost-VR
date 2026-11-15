/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * gv-capture.elf: Ghost VR's capture helper, a payload. A streaming title
 * starts it through Payload Manager (installed in its local/gv-capture folder) when it streams (frame_encoder_helper.cpp);
 * it exits a minute after the last title left. Log: /data/ghostvr/remote/capture.log.
 */
#include "gv_capture_server.h"

#include <signal.h>

int main(void) {
  signal(SIGPIPE, SIG_IGN);
  gv_capture_opts o = {.port = 0, .idle_exit_s = 60, .log_path = "/data/ghostvr/remote/capture.log", .stop = 0};
  return gv_capture_serve(&o);
}
