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

/* The relocations of a mapped eboot, for a test that runs more of the game than one function: its own pointers (every
 * object's table of functions among them) point into the mapping, each import is what `import(nid)` gives back (the
 * eleven letters Sony names a function by), each imported variable too. 0 = the file has none to apply. */
static int eboot_relocate(uint8_t *base, const char *path, void *(*import)(const char *nid)) {
  FILE *in = fopen(path, "rb");
  uint8_t eh[64], ph[56 * 32], *dyn = 0, *lib = 0;
  uint64_t dyn_n = 0, lib_n = 0, at[8] = {0}; /* rela, its size, jmprel, its size, symbols, their size, strings */
  if (!in)
    return 0;
  int ok = fread(eh, 1, 64, in) == 64 && fseek(in, (long)*(uint64_t *)(eh + 0x20), SEEK_SET) == 0;
  const int n = ok ? *(uint16_t *)(eh + 0x38) : 0;
  ok = ok && n <= 32 && fread(ph, 56, (size_t)n, in) == (size_t)n;
  for (int i = 0; ok && i < n; i++) {
    const uint32_t type = *(uint32_t *)(ph + 56 * i);
    const uint64_t off = *(uint64_t *)(ph + 56 * i + 8), size = *(uint64_t *)(ph + 56 * i + 32);
    if (type != 2 && type != 0x61000000)
      continue;
    uint8_t *b = malloc(size + 1);
    ok = b && fseek(in, (long)off, SEEK_SET) == 0 && fread(b, 1, size, in) == size;
    if (type == 2)
      dyn = b, dyn_n = size;
    else
      lib = b, lib_n = size;
  }
  fclose(in);
  static const uint32_t tag[7] = {0x6100002f, 0x61000031, 0x61000029, 0x6100002d, 0x61000039, 0x6100003f, 0x61000035};
  for (uint64_t i = 0; ok && i + 16 <= dyn_n; i += 16)
    for (int k = 0; k < 7; k++)
      if (*(uint64_t *)(dyn + i) == tag[k])
        at[k] = *(uint64_t *)(dyn + i + 8);
  ok = ok && lib && at[0] + at[1] <= lib_n && at[2] + at[3] <= lib_n && at[4] + at[5] <= lib_n && at[6] < lib_n;
  for (int pass = 0; ok && pass < 2; pass++)
    for (uint64_t i = at[pass * 2]; i < at[pass * 2] + at[pass * 2 + 1]; i += 24) {
      const uint64_t off = *(uint64_t *)(lib + i), info = *(uint64_t *)(lib + i + 8), add = *(uint64_t *)(lib + i + 16);
      uint64_t v = 0;
      if ((uint32_t)info == 8) {
        v = (uint64_t)base + add;
      } else if ((uint32_t)info == 1 || (uint32_t)info == 6 || (uint32_t)info == 7) {
        const uint8_t *sym = lib + at[4] + 24 * (info >> 32);
        const uint64_t value = *(uint64_t *)(sym + 8);
        v = value ? (uint64_t)base + value + add : (uint64_t)import((const char *)lib + at[6] + *(uint32_t *)sym) + ((uint32_t)info == 1 ? add : 0);
      } else {
        continue;
      }
      memcpy(base + off, &v, 8);
    }
  free(dyn), free(lib);
  return ok;
}

#ifdef EBOOT_TEXT /* with core/engine_scan.h included before */
/* the eboot's executable segment, as the payload's copy of it */
static struct es_mem text_of(const char *path, uint8_t *base) {
  struct es_mem m = {0};
  uint8_t eh[64], ph[56 * 32];
  FILE *f = fopen(path, "rb");
  if (f && fread(eh, 1, 64, f) == 64 && fseek(f, (long)*(uint64_t *)(eh + 0x20), SEEK_SET) == 0) {
    const size_t n = fread(ph, 56, 32, f);
    for (size_t i = 0; i < n && i < *(uint16_t *)(eh + 0x38); i++)
      if (*(uint32_t *)(ph + 56 * i) == 1 && (*(uint32_t *)(ph + 56 * i + 4) & 1)) {
        const uint64_t va = *(uint64_t *)(ph + 56 * i + 16);
        m = (struct es_mem){base + va, va, *(uint64_t *)(ph + 56 * i + 32)};
        break;
      }
  }
  if (f)
    fclose(f);
  return m;
}
#endif
