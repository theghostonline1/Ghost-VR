/* A crashed game's own memory, read while it is still there (crash_look.c).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stddef.h>
#include <stdint.h>

enum { CR_RAX, CR_RBX, CR_RCX, CR_RDX, CR_RSI, CR_RDI, CR_RBP, CR_RSP, CR_R8, CR_R9, CR_R10, CR_R11, CR_R12,
       CR_R13, CR_R14, CR_R15, CR_RIP, CR_REGS };

typedef struct {
  uint64_t reg[CR_REGS];
  uint32_t have; /* bit per register the block gave */
  int signal;
  char thread[40];
} CrashRegs;

typedef struct {
  uint64_t start, end;
  int exec;
} CrashMap;

typedef struct {
  int (*read)(void *ctx, uint64_t at, void *out, size_t n); /* 0 when all n bytes were read */
  void (*emit)(void *ctx, const char *line);
  int (*late)(void *ctx); /* 1 once the look has taken long enough */
  void *ctx;
  const CrashMap *maps;
  int nmaps;
} CrashSource;

/* The registers in the newest fatal-signal block about `pid` in the kernel log's text (left as it is).
 * 1 when the block is there with all of its registers, 0 when it isn't (yet). */
int crash_regs(const char *text, size_t size, long pid, CrashRegs *out);

/* What the crash was doing, line by line into emit: the code at rip, whether the game stopped itself there,
 * the texts its registers and stack point at, and the start of the objects in its registers. Returns the lines. */
int crash_look(const CrashRegs *r, const CrashSource *s);
