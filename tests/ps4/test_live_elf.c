/* The AV control service's ELF from its running process (ps4/payload/live_elf.c). A SELF header is put in front of
 * an ELF's headers (all the payload can read of the file when it can't be decrypted) and the "process" holds the
 * ELF's segments at their addresses: the result must be that ELF. Runs on a made-up ELF, and on every decrypted
 * SceSysAvControl.elf given as an argument (GVR_FW_DUMPS, never in the repo).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "live_elf.h"

static int failures;
#define CHECK(c)                                                                                   \
  do {                                                                                             \
    if (!(c)) {                                                                                    \
      printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c);                                           \
      failures++;                                                                                  \
    }                                                                                              \
  } while (0)

struct proc {
  const uint8_t *elf;
  uint64_t bad; /* the page at this address can't be read (0: all can) */
};

static int rd(void *ctx, uint64_t va, void *buf, size_t n) {
  struct proc *p = ctx;
  uint64_t phoff;
  uint16_t phnum;
  memcpy(&phoff, p->elf + 0x20, 8), memcpy(&phnum, p->elf + 0x38, 2);
  if (p->bad && va == p->bad) {
    memset(buf, 0xaa, n);
    return -1;
  }
  for (int i = 0; i < phnum; i++) {
    const uint8_t *ph = p->elf + phoff + i * 56;
    uint32_t type;
    uint64_t off, v, fsz;
    memcpy(&type, ph, 4), memcpy(&off, ph + 8, 8), memcpy(&v, ph + 16, 8), memcpy(&fsz, ph + 32, 8);
    if (type == 1 && va >= v && va + n <= v + fsz) {
      memcpy(buf, p->elf + off + (va - v), n);
      return 0;
    }
  }
  return -1;
}

/* only what is readable of an encrypted SELF: its header, its segment table and the ELF's headers */
static int self_file(const uint8_t *elf, uint32_t magic, uint16_t segments) {
  char path[] = "/tmp/live_elf.XXXXXX";
  int fd = mkstemp(path);
  unlink(path);
  uint8_t h[0x20] = {0}, seg[0x20] = {0};
  uint16_t phnum;
  memcpy(&phnum, elf + 0x38, 2);
  memcpy(h, &magic, 4), memcpy(h + 0x18, &segments, 2);
  CHECK(write(fd, h, sizeof h) == (ssize_t)sizeof h);
  for (int i = 0; i < segments; i++)
    CHECK(write(fd, seg, sizeof seg) == (ssize_t)sizeof seg);
  CHECK(write(fd, elf, 0x40 + phnum * 56) == 0x40 + phnum * 56);
  return fd;
}

static void one(const uint8_t *elf, uint64_t size, uint32_t magic, uint16_t segments, const char *name) {
  struct proc p = {elf, 0};
  struct live_pages pg;
  char *out;
  uint64_t n;
  int fd = self_file(elf, magic, segments), before = failures;
  CHECK(live_elf(fd, rd, &p, &out, &n, &pg) == 0);
  CHECK(n == size && out);
  CHECK(!pg.missing && pg.total);
  uint64_t phoff;
  uint16_t phnum;
  memcpy(&phoff, elf + 0x20, 8), memcpy(&phnum, elf + 0x38, 2);
  CHECK(!memcmp(out, elf, 0x40 + phnum * 56));
  for (int i = 0; i < phnum; i++) {
    uint32_t type;
    uint64_t off, fsz;
    memcpy(&type, elf + phoff + i * 56, 4), memcpy(&off, elf + phoff + i * 56 + 8, 8);
    memcpy(&fsz, elf + phoff + i * 56 + 32, 8);
    if (type == 1)
      CHECK(!memcmp(out + off, elf + off, fsz));
  }
  free(out);
  /* a page of code that isn't there: zeroes in the file, and counted */
  p.bad = 0x402000;
  CHECK(live_elf(fd, rd, &p, &out, &n, &pg) == 0 && pg.missing == 1 && pg.text_missing == 1);
  if (out) {
    uint64_t off;
    memcpy(&off, elf + phoff + 8, 8);
    int left = 0;
    for (int i = 0; i < 0x1000; i++)
      left += out[off + 0x2000 + i] != 0;
    CHECK(!left);
  }
  free(out);
  close(fd);
  if (failures == before)
    printf("  ok   %s (%llu bytes, %u pages)\n", name, (unsigned long long)size, pg.total);
}

static void ph(uint8_t *elf, int i, uint32_t type, uint32_t flags, uint64_t off, uint64_t va, uint64_t fsz) {
  uint8_t *p = elf + 0x40 + i * 56;
  memcpy(p, &type, 4), memcpy(p + 4, &flags, 4), memcpy(p + 8, &off, 8), memcpy(p + 16, &va, 8);
  memcpy(p + 32, &fsz, 8), memcpy(p + 40, &fsz, 8);
}

int main(int argc, char **argv) {
  static uint8_t elf[0x10000 + 0x123];
  for (size_t i = 0; i < sizeof elf; i++)
    elf[i] = (uint8_t)(i * 31 + (i >> 8) + 1);
  memset(elf, 0, 0x40);
  memcpy(elf, "\177ELF", 4);
  uint16_t type = 2, phnum = 4;
  uint64_t phoff = 0x40;
  memcpy(elf + 16, &type, 2), memcpy(elf + 0x20, &phoff, 8), memcpy(elf + 0x38, &phnum, 2);
  ph(elf, 0, 1, 1, 0x4000, 0x400000, 0x5800);
  ph(elf, 1, 1, 4, 0xc000, 0x40c000, 0x1234);
  ph(elf, 2, 0x6474e550, 4, 0xc000, 0x40c000, 0x100);
  ph(elf, 3, 1, 6, 0x10000, 0x410000, 0x123);
  one(elf, sizeof elf, 0x1D3D154F, 6, "a made-up program");
  one(elf, sizeof elf, 0xEEF51454, 10, "the same with the PS5's own SELF magic");

  struct proc p = {elf, 0};
  struct live_pages pg;
  char *out;
  uint64_t n;
  int fd = self_file(elf, 0x12345678, 6); /* not a SELF */
  CHECK(live_elf(fd, rd, &p, &out, &n, &pg) == -1 && !out);
  close(fd);
  type = 0xfe18, memcpy(elf + 16, &type, 2); /* a library: loaded anywhere, its addresses aren't these */
  fd = self_file(elf, 0x1D3D154F, 6);
  CHECK(live_elf(fd, rd, &p, &out, &n, &pg) == -1 && !out);
  close(fd);

  for (int i = 1; i < argc; i++) {
    FILE *f = fopen(argv[i], "rb");
    if (!f)
      continue;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    rewind(f);
    uint8_t *d = malloc((size_t)len);
    if (fread(d, 1, (size_t)len, f) == (size_t)len && len > 0x1000 && !memcmp(d, "\177ELF", 4))
      one(d, (uint64_t)len, 0x1D3D154F, 8, argv[i]);
    free(d);
    fclose(f);
  }
  printf(failures ? "test_live_elf: %d FAILED\n" : "test_live_elf: ok\n", failures);
  return failures != 0;
}
