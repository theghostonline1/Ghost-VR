/* A running system process's ELF, put together from its own file's headers and its memory (live_elf.c).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stddef.h>
#include <stdint.h>

/* Reads n bytes of the process at va into buf; 0 = read. */
typedef int (*live_read)(void *ctx, uint64_t va, void *buf, size_t n);

struct live_pages {
  unsigned total, missing, text_missing; /* 4 KB pages of the file's segments; unread ones are left zero */
};

/* fd is the process's SELF on disk: its ELF and program headers are plain there. *out (malloc) has the layout
 * the decrypted file would have. 0 = put together (see pages for what couldn't be read), -1 = not a fixed-address
 * program, or a header that doesn't hold up. */
int live_elf(int fd, live_read read_mem, void *ctx, char **out, uint64_t *size, struct live_pages *pages);
