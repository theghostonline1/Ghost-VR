// SPDX-License-Identifier: GPL-3.0-or-later
// Maps a decrypted PS4 eboot or PS5 library (files kept outside the repo) into an x86_64 test and replaces its import
// stubs, so the test runs the game's or Sony's own code against TGOVR's. No relocations: a caller sets the few
// pointers its functions read.
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

static uint8_t *eboot_map(const char *path) {
  int fd = path ? open(path, O_RDONLY) : -1;
  struct stat st;
  if (fd < 0 || fstat(fd, &st) != 0)
    return 0;
  uint8_t *f = mmap(0, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
  close(fd);
  if (f == MAP_FAILED || memcmp(f, "\x7f" "ELF", 4))
    return 0;
  uint64_t phoff = *(uint64_t *)(f + 0x20), top = 0;
  int n = *(uint16_t *)(f + 0x38);
  for (int pass = 0; pass < 2; pass++) {
    static uint8_t *base;
    if (pass) {
      base = mmap(0, top + 0x10000, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANON, -1, 0);
      if (base == MAP_FAILED)
        return 0;
    }
    for (int i = 0; i < n; i++) {
      uint8_t *p = f + phoff + 56 * i;
      uint32_t type = *(uint32_t *)p;
      uint64_t off = *(uint64_t *)(p + 8), va = *(uint64_t *)(p + 16), fsz = *(uint64_t *)(p + 32), msz = *(uint64_t *)(p + 40);
      if (type != 1 && type != 0x61000010) /* PT_LOAD, PT_SCE_RELRO */
        continue;
      if (pass && off + fsz <= (uint64_t)st.st_size)
        memcpy(base + va, f + off, fsz);
      else if (va + msz > top)
        top = va + msz;
    }
    if (pass)
      return base;
  }
  return 0;
}

/* an import stub (jmp [slot], 16 bytes apart) becomes a jump to fn */
static void eboot_stub(uint8_t *base, uint64_t at, const void *fn) {
  static const uint8_t jmp[6] = {0xff, 0x25, 0, 0, 0, 0};
  memcpy(base + at, jmp, 6);
  memcpy(base + at + 6, &fn, 8);
}

static void eboot_put(uint8_t *base, uint64_t at, uint64_t v, int bytes) { memcpy(base + at, &v, (size_t)bytes); }
static uint64_t eboot_get(uint8_t *base, uint64_t at, int bytes) {
  uint64_t v = 0;
  memcpy(&v, base + at, (size_t)bytes);
  return v;
}
