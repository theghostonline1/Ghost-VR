/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline */
#ifndef GV_CAPTURE_SERVER_H
#define GV_CAPTURE_SERVER_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
  int port;               /* 0: GV_CAP_PORT */
  int idle_exit_s;        /* exit after this long without a title; 0 = never */
  const char *log_path;   /* NULL: stderr */
  volatile int *stop;     /* the Mac simulation's thread: set to end */
} gv_capture_opts;

/* Serves titles until idle or *stop; 1 if another helper holds the port. */
int gv_capture_serve(const gv_capture_opts *o);

#ifdef __cplusplus
}
#endif
#endif
