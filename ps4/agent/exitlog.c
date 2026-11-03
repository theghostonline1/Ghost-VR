/* Why a game ends: its calls to abort and the exit family are logged with the callers (module and
 * offset, from the frame-pointer chain) and the last of what the game printed (its stdout/stderr,
 * which reach the kernel through libkernel's _write) before they go on, so a game that quits at
 * start (Farpoint) shows where and why. The first 32 KB it prints are logged as they come. The
 * pause lets the payload copy the log (it reads it every 20 ms) before the process is gone.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "vr2.h"
#include "hooks_decl.h"

#define TAIL 8192
static char g_tail[TAIL];
static volatile u64 g_tail_w, g_logged;

static void log_text(const char *tag, const char *p, u64 n) {
  char line[200];
  while (n) {
    u64 k = 0;
    while (k < n && k < sizeof line - 1 && p[k] != '\n')
      line[k] = p[k], k++;
    line[k] = 0;
    if (k)
      LOG("%s%s", tag, line);
    p += k, n -= k;
    if (n && *p == '\n')
      p++, n--;
  }
}

s64 h__write(s32 fd, const void *buf, u64 n) {
  if ((fd == 1 || fd == 2) && buf && n) {
    const char *c = buf;
    u64 w = __atomic_fetch_add(&g_tail_w, n, __ATOMIC_RELAXED);
    for (u64 i = 0; i < n; i++)
      g_tail[(w + i) % TAIL] = c[i];
    if (__atomic_fetch_add(&g_logged, n, __ATOMIC_RELAXED) < 32768)
      log_text("out: ", c, n);
  }
  return CALL_ORIG(s64(*)(s32, const void *, u64), _write, fd, buf, n);
}

static void last_words(const char *what, s64 code, u64 from) {
  const char *mod;
  u64 base = vr2_module_of(from, &mod);
  LOG("exit: %s(%ld) called from %s+0x%lx", what, (long)code, mod, (unsigned long)(from - base));
  /* the callers: each frame holds the caller's frame pointer, then the return address */
  u64 *fp = (u64 *)__builtin_frame_address(0), *top = fp; /* from here: the first two are the hook */
  for (int i = 0; i < 12 && fp && !((u64)fp & 7) && (u64)fp - (u64)top < 0x100000; i++) {
    u64 ret = fp[1];
    if (ret < 0x10000)
      break;
    base = vr2_module_of(ret, &mod);
    LOG("exit:   #%d %s+0x%lx", i, mod, (unsigned long)(ret - base));
    if ((u64 *)fp[0] <= fp)
      break;
    fp = (u64 *)fp[0];
  }
  /* what the game printed last */
  u64 w = g_tail_w, n = w < TAIL ? w : TAIL;
  static char tail[TAIL];
  for (u64 i = 0; i < n; i++)
    tail[i] = g_tail[(w - n + i) % TAIL];
  if (n)
    LOG("exit: the game's last %lu bytes of output:", (unsigned long)n);
  log_text("exit| ", tail, n);
  sceKernelUsleep(150000);
}

void h_abort(void) {
  u64 rax;
  __asm__ volatile("mov %%rax, %0" : "=r"(rax)); /* the result a failed check just tested */
  LOG("exit: abort with rax 0x%lx", rax);
  last_words("abort", 0, (u64)__builtin_return_address(0));
  CALL_ORIG(void (*)(void), abort);
}
void h_exit(s32 code) {
  last_words("exit", code, (u64)__builtin_return_address(0));
  CALL_ORIG(void (*)(s32), exit, code);
}
void h__Exit(s32 code) {
  last_words("_Exit", code, (u64)__builtin_return_address(0));
  CALL_ORIG(void (*)(s32), _Exit, code);
}
void h_quick_exit(s32 code) {
  last_words("quick_exit", code, (u64)__builtin_return_address(0));
  CALL_ORIG(void (*)(s32), quick_exit, code);
}
void h__exit(s32 code) {
  last_words("_exit", code, (u64)__builtin_return_address(0));
  CALL_ORIG(void (*)(s32), _exit, code);
}
