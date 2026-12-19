/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * gv_capture_proto.h: the wire between a streaming Ghost VR title and the
 * capture helper (gv-capture.elf, a payload).
 *
 * A title can't use Avcap2 itself: it may not dlopen Sony's modules, and after
 * prospero-win's /data grant it can't load new ones (A9 console run, 11-13).
 * The helper runs as a payload, where Avcap2 works (Ghost Stream's engine runs
 * the same code), and hands the title what it captures over localhost TCP.
 *
 *   title  -> helper   gv_cap_hello once, then one-byte commands (GV_CAP_CMD_*)
 *   helper -> title    gv_cap_msg headers, each followed by `bytes` of payload
 *
 * Times are CLOCK_MONOTONIC nanoseconds of the helper. Every message carries
 * the helper's clock at send (sent_ns), so the title can check the two clocks
 * agree (they are the same kernel clock on the console) and correct if not.
 * Little-endian, packed by layout (all fields naturally aligned).
 */
#ifndef GV_CAPTURE_PROTO_H
#define GV_CAPTURE_PROTO_H

#include <stdint.h>

#define GV_CAP_PORT 9758                 /* 127.0.0.1 only */
#define GV_CAP_MAGIC 0x31435647u         /* "GVC1" */
#define GV_CAP_VERSION 1

typedef struct {
  uint32_t magic, version;
  int32_t res;          /* 3 720p, 4 1080p, 5 1440p, 6 2160p */
  int32_t fps;          /* 30 or 60 */
  int32_t hevc;
  uint32_t kbps;
  int32_t audio;        /* the system mix as float PCM, 48 kHz stereo */
  int32_t no_system_ui; /* leave notifications and the home menu out */
} gv_cap_hello;

enum {
  GV_CAP_READY = 1, /* capture open: payload = codec parameter sets (also sent in front of every key frame);
                       width/height = the capture's size (0.9.18: smaller than asked when the TV takes no more) */
  GV_CAP_ERROR = 2, /* capture didn't open: payload = text; the helper closes the connection */
  GV_CAP_VIDEO = 3, /* one access unit (Annex B); flags & GV_CAP_KEY: parameter sets in front */
  GV_CAP_PCM = 4,   /* interleaved float stereo, 48 kHz */
  GV_CAP_LOG = 5,   /* one line of the helper's log, for the title's log */
};
enum { GV_CAP_KEY = 1 };
/* At the end of GV_CAP_ERROR's text when something else on the console holds its recorder. */
#define GV_CAP_TAKEN ": the recorder is taken"

typedef struct {
  uint32_t magic;
  uint8_t type, flags;
  uint16_t width;       /* video: the capture's size */
  uint32_t bytes;       /* payload after this header */
  uint16_t height, _pad;
  uint64_t captured_ns; /* video: when the TV was captured; PCM: when the block was read */
  uint64_t sent_ns;     /* the helper's clock when this message went out */
  uint64_t truth;       /* Mac simulation only: the barcode read off the captured picture */
} gv_cap_msg;

enum {
  GV_CAP_CMD_KEY = 'K',  /* a key frame, please */
  GV_CAP_CMD_STOP = 'S', /* close the capture (closing the connection does the same) */
};

#endif
