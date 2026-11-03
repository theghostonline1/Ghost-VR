/* Host check of ps4/payload/rdna2gcn.c on a real Hmd2 reprojection shader: translates the shader
 * in a decrypted libSceHmd2.sprx (GVR_HMD2_LIB; firmware never goes in this repo) and compares the
 * GCN code's hash with the one recorded for that firmware. Skipped without GVR_HMD2_LIB.
 *   cc -I ps4/payload tests/hmd2_shader.c ps4/payload/rdna2gcn.c && GVR_HMD2_LIB=... ./a.out */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "rdna2gcn.h"

#define HMD2_SHADER_VA 0x9cf00 /* 13.60 */
/* FNV-1a 64 of the 13.60 shader's GCN code, recorded 10-31 from the translator TGOVR shipped */
#define WANT_1360 "21eda771a3167186"

static long va_to_off(const unsigned char *elf, unsigned long va, unsigned long *avail) {
  unsigned long phoff = *(const unsigned long *)(elf + 0x20);
  unsigned short phnum = *(const unsigned short *)(elf + 0x38);
  for (unsigned i = 0; i < phnum; i++) {
    const unsigned char *ph = elf + phoff + i * 56;
    unsigned long off = *(const unsigned long *)(ph + 8), vaddr = *(const unsigned long *)(ph + 16),
                  fsz = *(const unsigned long *)(ph + 32);
    if (*(const unsigned *)ph == 1 && va >= vaddr && va < vaddr + fsz) {
      *avail = vaddr + fsz - va;
      return (long)(off + va - vaddr);
    }
  }
  return -1;
}

int main(void) {
  const char *path = getenv("GVR_HMD2_LIB");
  if (!path) {
    printf("skip: hmd2_shader (GVR_HMD2_LIB not set)\n");
    return 0;
  }
  FILE *f = fopen(path, "rb");
  if (!f)
    return printf("FAIL: can't open %s\n", path), 1;
  static unsigned char elf[4 << 20];
  size_t n = fread(elf, 1, sizeof elf, f);
  fclose(f);
  unsigned long avail = 0;
  long off = va_to_off(elf, HMD2_SHADER_VA, &avail);
  if (off < 0 || (size_t)off >= n)
    return printf("FAIL: shader not found\n"), 1;
  static unsigned code[1 << 16];
  struct rdna2gcn_info info;
  memset(&info, 0, sizeof info);
  if (rdna2gcn((const unsigned *)(elf + off), (unsigned)(avail / 4), code, sizeof code / 4, &info))
    return printf("FAIL: %s at dword %u\n", info.error, info.error_at), 1;
  unsigned long long h = 0xcbf29ce484222325ull;
  for (unsigned i = 0; i < info.out_dwords * 4; i++)
    h = (h ^ ((unsigned char *)code)[i]) * 0x100000001b3ull;
  char got[32];
  snprintf(got, sizeof got, "%016llx", h);
  printf("hmd2 shader: %u RDNA dwords -> %u GCN dwords, %u VGPRs %u SGPRs, fnv %s\n", info.src_dwords,
         info.out_dwords, info.vgprs, info.sgprs, got);
  if (strcmp(got, WANT_1360)) {
    printf("FAIL: hmd2_shader (want %s)\n", WANT_1360);
    return 1;
  }
  printf("ok: hmd2_shader\n");
  return 0;
}
