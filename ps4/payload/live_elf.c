/* The AV control service's file can't always be decrypted: the pager's mlock of its segment failed with ENOMEM on
 * 6.50 (nas7536) and on 8.40 (Vorenu5), and without it a firmware's AV sites can't be found. The service itself
 * runs all the time at its fixed address, and TGOVR already reads and patches it there: the file is put together
 * from that copy instead. Writable data holds its current values, which a profile doesn't use.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "live_elf.h"

#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

#define PAGE 0x1000u
#define MAX_SIZE (64u << 20)

struct ehdr {
  uint8_t ident[16];
  uint16_t type, machine;
  uint32_t version;
  uint64_t entry, phoff, shoff;
  uint32_t flags;
  uint16_t ehsize, phentsize, phnum, shentsize, shnum, shstrndx;
};
struct phdr {
  uint32_t type, flags;
  uint64_t offset, vaddr, paddr, filesz, memsz, align;
};

int live_elf(int fd, live_read read_mem, void *ctx, char **out, uint64_t *size, struct live_pages *pages) {
  uint8_t self[0x20];
  struct ehdr eh;
  struct phdr ph[32];
  *out = NULL, *size = 0;
  memset(pages, 0, sizeof *pages);
  if (pread(fd, self, sizeof self, 0) != (ssize_t)sizeof self)
    return -1;
  uint32_t magic;
  uint16_t segments;
  memcpy(&magic, self, 4), memcpy(&segments, self + 0x18, 2);
  if (magic != 0x1D3D154F && magic != 0xEEF51454)
    return -1;
  off_t at = 0x20 + 0x20 * (off_t)segments;
  if (pread(fd, &eh, sizeof eh, at) != (ssize_t)sizeof eh || memcmp(eh.ident, "\177ELF", 4) != 0 ||
      eh.type != 2 /* ET_EXEC: loaded at the addresses its headers give */ || !eh.phnum || eh.phnum > 32)
    return -1;
  size_t n = eh.phnum * sizeof ph[0];
  if (pread(fd, ph, n, at + (off_t)sizeof eh) != (ssize_t)n)
    return -1;
  uint64_t end = sizeof eh + n;
  for (int i = 0; i < eh.phnum; i++) {
    if (ph[i].offset > MAX_SIZE || ph[i].filesz > MAX_SIZE)
      return -1;
    if (ph[i].offset + ph[i].filesz > end)
      end = ph[i].offset + ph[i].filesz;
  }
  if (end > MAX_SIZE)
    return -1;
  uint8_t *elf = calloc(1, end);
  if (!elf)
    return -1;
  for (int i = 0; i < eh.phnum; i++) {
    if (ph[i].type != 1) /* the other segments lie inside the loaded ones */
      continue;
    for (uint64_t o = 0; o < ph[i].filesz; o += PAGE) {
      size_t len = ph[i].filesz - o < PAGE ? (size_t)(ph[i].filesz - o) : PAGE;
      pages->total++;
      if (read_mem(ctx, ph[i].vaddr + o, elf + ph[i].offset + o, len) != 0) {
        memset(elf + ph[i].offset + o, 0, len);
        pages->missing++;
        pages->text_missing += ph[i].flags & 1;
      }
    }
  }
  memcpy(elf, &eh, sizeof eh);
  memcpy(elf + sizeof eh, ph, n);
  *out = (char *)elf, *size = end;
  return 0;
}
