// SPDX-License-Identifier: GPL-3.0-or-later
// TGOVR's Astro Bot 1.00 title module (payload/astrobot.c, AstroBotVR2's changes) against the real game: a
// simulated process whose eboot holds Astro Bot 1.00's memory image (astrovr/research/game/eboot_mem_128m.bin,
// GVR_ASTRO_EBOOT), the real agent (ps4/agent/build/agent.elf) for its symbols. Every change has to find the
// stock build's bytes where AstroBotVR2 says they are, and every jump has to land on the agent's entry with its
// way back where the agent expects it. Then: a copy that isn't 1.00, and the extras off, get nothing.
#define _GNU_SOURCE
#include <errno.h>
#include <dirent.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

/* the ELF types astrobot.c and this file read (macOS has no elf.h) */
typedef struct { unsigned char e_ident[16]; uint16_t e_type, e_machine; uint32_t e_version; uint64_t e_entry, e_phoff,
  e_shoff; uint32_t e_flags; uint16_t e_ehsize, e_phentsize, e_phnum, e_shentsize, e_shnum, e_shstrndx; } Elf64_Ehdr;
typedef struct { uint32_t p_type, p_flags; uint64_t p_offset, p_vaddr, p_paddr, p_filesz, p_memsz, p_align; } Elf64_Phdr;
typedef struct { uint32_t sh_name, sh_type; uint64_t sh_flags, sh_addr, sh_offset, sh_size; uint32_t sh_link, sh_info;
  uint64_t sh_addralign, sh_entsize; } Elf64_Shdr;
typedef struct { uint32_t st_name; unsigned char st_info, st_other; uint16_t st_shndx; uint64_t st_value, st_size; } Elf64_Sym;
#define PT_LOAD 1
#define SHT_SYMTAB 2

static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)

static char g_log[1 << 16];
static size_t g_logn;
static void say(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  char line[512];
  vsnprintf(line, sizeof line, fmt, ap);
  va_end(ap);
  if (getenv("VERBOSE"))
    printf("  say: %s\n", line);
  g_logn += (size_t)snprintf(g_log + g_logn, sizeof g_log - g_logn, "%s\n", line);
}

/* the process: its eboot at BASE (Astro Bot's image), the agent at g_base (its mirror) */
#define BASE 0x400000ull
static uint8_t *g_game;
static size_t g_game_len;
static const uint8_t *agent_elf;
static uint64_t g_base = 0x900000000ull;
static uint8_t *g_mirror;
static size_t g_size;
static int kernel_copyout(uint64_t a, void *buf, size_t n) {
  /* astro_mapbase's walk: proc +0x3e8 -> the first object, whose +0x28 (handle) is 0, +0x30 its base */
  static uint64_t obj[8] = {0, 0, 0, 0, 0, 0, BASE, 0};
  if (a == 0x1000 + 0x3e8) { uint64_t o = (uint64_t)obj; memcpy(buf, &o, 8); return 0; }
  if (a == (uint64_t)obj) { memcpy(buf, obj, n); return 0; }
  return -1;
}
static intptr_t kernel_get_proc(pid_t pid) { (void)pid; return 0x1000; }
static uint8_t *at(uint64_t a, size_t n) {
  if (a >= BASE && a + n <= BASE + g_game_len) return g_game + (a - BASE);
  if (a >= g_base && a + n <= g_base + g_size) return g_mirror + (a - g_base);
  return NULL;
}
static int kernel_proc_copyout(pid_t pid, uint64_t a, void *buf, size_t n) {
  (void)pid; uint8_t *p = at(a, n); if (!p) return -1; memcpy(buf, p, n); return 0;
}
static int kernel_proc_copyin(pid_t pid, const void *buf, uint64_t a, size_t n) {
  (void)pid; uint8_t *p = at(a, n); if (!p) return -1; memcpy(p, buf, n); return 0;
}

/* main.c's, before it includes astrobot.c */
struct a_filter_cfg {
  float sharp, fxaa;
  uint32_t aniso, fxaa_q;
  uint64_t aniso_back;
};
#include "../../ps4/payload/astrobot.c"

static uint8_t *slurp(const char *path, size_t *len) {
  FILE *f = fopen(path, "rb");
  if (!f) return NULL;
  fseek(f, 0, SEEK_END); *len = (size_t)ftell(f); fseek(f, 0, SEEK_SET);
  uint8_t *d = malloc(*len);
  if (fread(d, 1, *len, f) != *len) { fclose(f); free(d); return NULL; }
  fclose(f);
  return d;
}
static void put(const char *name, const char *text) {
  char p[256];
  snprintf(p, sizeof p, ASTRO_DIR "/%s", name);
  FILE *f = fopen(p, "w");
  fputs(text, f);
  fclose(f);
}
static void clear_settings(void) {
  DIR *d = opendir(ASTRO_DIR);
  struct dirent *e;
  while (d && (e = readdir(d)))
    if (e->d_name[0] != '.') { char p[256]; snprintf(p, sizeof p, ASTRO_DIR "/%s", e->d_name); unlink(p); }
  if (d) closedir(d);
}
static uint8_t *g_stock;
static uint64_t g_lo;
static void fresh(void) {
  memcpy(g_game, g_stock, g_game_len);
  memset(g_mirror, 0, g_size);
  g_logn = 0, g_log[0] = 0;
}
static uint64_t sym(const char *n) { uint64_t v = agent_sym(n); return v ? g_base + v - g_lo : 0; }
/* the jump the module writes: ff 25 00000000 <address> */
static int jumps_to(uint64_t site, uint64_t to) {
  const uint8_t *p = g_game + (site - BASE);
  uint64_t a;
  memcpy(&a, p + 6, 8);
  return p[0] == 0xff && p[1] == 0x25 && !p[2] && !p[3] && !p[4] && !p[5] && a == to;
}
static uint64_t mirror_u64(uint64_t game_va) { uint64_t v; memcpy(&v, g_mirror + (game_va - g_base), 8); return v; }

int main(int argc, char **argv) {
  if (argc < 3) { printf("usage: test_astro_patch <eboot_mem_128m.bin> <agent.elf>\n"); return 2; }
  g_stock = slurp(argv[1], &g_game_len);
  size_t alen = 0;
  agent_elf = slurp(argv[2], &alen);
  if (!g_stock || !agent_elf) { printf("test_astro_patch: no eboot image or agent here: nothing checked\n"); return 0; }
  g_game = malloc(g_game_len);
  const Elf64_Ehdr *eh = (const Elf64_Ehdr *)agent_elf;
  const Elf64_Phdr *ph = (const Elf64_Phdr *)(agent_elf + eh->e_phoff);
  uint64_t lo = ~0ull, hi = 0;
  for (int i = 0; i < eh->e_phnum; i++)
    if (ph[i].p_type == PT_LOAD) {
      lo = ph[i].p_vaddr < lo ? ph[i].p_vaddr : lo;
      hi = ph[i].p_vaddr + ph[i].p_memsz > hi ? ph[i].p_vaddr + ph[i].p_memsz : hi;
    }
  g_lo = lo, g_size = (size_t)(hi - lo + 0x3fff) & ~(size_t)0x3fff;
  g_mirror = calloc(1, g_size);
  mkdir(OUT_DIR, 0777), mkdir(OUT_DIR "/titles", 0777), mkdir(ASTRO_DIR, 0777);

  /* 1. Astro Bot 1.00, extras on, everything else as AstroBotVR2's defaults */
  clear_settings();
  put("extras.txt", "on\n");
  fresh();
  astro_settings(1, ASTRO_TID, lo);
  EXPECT("1.00 recognised: the agent's g_astro on, its base the eboot's", g_astro_mirror && g_astro_mirror->on == 1 &&
         g_astro_mirror->game_base == BASE && g_astro_mirror->frame_pace == 2);
  EXPECT("default pads: triggers on the touchpad, adaptive triggers and the motor on",
         g_astro_mirror && (g_astro_mirror->pads & (PADS_TRIGGER_PAD | PADS_NO_TRIGGERS | PADS_NO_BUZZ)) == PADS_TRIGGER_PAD);
  astro_patch(1);
  if (getenv("VERBOSE") || strstr(g_log, "not the stock") || strstr(g_log, "no hook"))
    printf("%s", g_log);
  EXPECT("no place differs from the stock build", !strstr(g_log, "not the stock build"));
  EXPECT("every hook found its entry", !strstr(g_log, "no hook"));
  EXPECT("the gadget hook jumps to gadget_entry, its way back at 0x5a3770 + 16",
         jumps_to(BASE + 0x5a3770, sym("gadget_entry")) && mirror_u64(sym("g_gadget_back")) == BASE + 0x5a3770 + 16);
  int heads = 0, heads_ok = 0;
  for (int i = 0; i < HEAD_SITES; i++) {
    const struct head_site *h = &g_head_sites[i];
    if (!h->entry) continue;
    heads++;
    int ok = jumps_to(BASE + h->at, sym(h->entry_sym)) && mirror_u64(sym(h->back_sym)) == BASE + h->at + h->back_off;
    /* bytes past the 14-byte jump up to len: int3 (16) or left as they were */
    heads_ok += ok;
    if (!ok) printf("  site %s 0x%lx: not as expected\n", h->what, (unsigned long)h->at);
  }
  char line[160];
  snprintf(line, sizeof line, "all %d head and trigger sites jump to their entries, each with its way back", heads);
  EXPECT(line, heads >= 19 && heads_ok == heads);
  EXPECT("anisotropic filtering off without aniso.txt: setSamplers untouched",
         !memcmp(g_game + 0xef08c0, g_stock + 0xef08c0, 16));
  EXPECT("the water decals: both constant loads swapped",
         !memcmp(g_game + 0xf606ab, "\xc5\xf8\x10\x05\xdd\x1e\x34\x00", 8) && !memcmp(g_game + 0xf606ca, "\xc5\xf8\x10\x0d\xae\x1e\x34\x00", 8));
  EXPECT("the particles: the 50 bytes at 0xfbeb72 as AstroBotVR2 writes them",
         !memcmp(g_game + 0xfbeb72, &k_particle_changes[0].now, 8) && !memcmp(g_game + 0xfbeba2, &k_particle_changes[6].now, 8));
  uint32_t w6, h6, eyew;
  memcpy(&w6, g_game + RES_WIDTHS + 24, 4), memcpy(&h6, g_game + RES_HEIGHTS + 24, 4), memcpy(&eyew, g_game + 0xc3fad0, 4);
  printf("  eyes %ux%u, eye texture width %u\n", w6, h6, eyew);
  EXPECT("resolution: 2400 wide by default, the eye textures with it", w6 == 2400 && eyew == 2400 && h6 == 2560);
  EXPECT("frame rate: 60 with its budget (no 90/120 fps pacing in this agent)",
         strstr(g_log, "no 90/120 fps pacing") && !memcmp(g_game + 0xc2dea0, g_stock + 0xc2dea0, 32));

  /* 2. the player's choices: 2000 wide, 16x anisotropic, the triggers as they are, no motor */
  clear_settings();
  put("extras.txt", "on\n"), put("resolution.txt", "2000\n"), put("aniso.txt", "16\n");
  put("triggerpad.txt", "0\n"), put("headbuzz.txt", "off\n");
  fresh();
  astro_settings(1, ASTRO_TID, lo);
  astro_patch(1);
  memcpy(&w6, g_game + RES_WIDTHS + 24, 4);
  uint32_t ratio;
  memcpy(&ratio, g_mirror + (g_aniso_ratio_at - g_base), 4);
  EXPECT("resolution.txt 2000: eyes 2000 wide", w6 == 2000);
  EXPECT("aniso.txt 16: setSamplers jumps to aniso_entry, the ratio 4 (16x), the way back at +15",
         jumps_to(BASE + 0xef08c0, sym("aniso_entry")) && ratio == 4 && mirror_u64(sym("g_filter_cfg") + 16) == BASE + 0xef08c0 + 15);
  EXPECT("triggerpad.txt 0 and headbuzz.txt off: pads say so",
         (g_astro_mirror->pads & PADS_TRIGGER_PAD) == 0 && (g_astro_mirror->pads & PADS_NO_BUZZ));
  EXPECT("without the triggers on the touchpad, the gadgets' moments stay stock (the throwing star)",
         !memcmp(g_game + 0x5de248, g_stock + 0x5de248, 16));
  EXPECT("resolution.txt off-limits handled: nothing differs", !strstr(g_log, "not the stock build"));

  /* 3. another build (a byte of the build check changed): nothing at all */
  clear_settings();
  put("extras.txt", "on\n");
  fresh();
  g_game[0xc48320 + 3] ^= 0xff;
  astro_settings(1, ASTRO_TID, lo);
  astro_patch(1);
  g_game[0xc48320 + 3] ^= 0xff;
  EXPECT("not 1.00: no module, no byte of the game changed", !g_astro_mirror && !memcmp(g_game, g_stock, g_game_len));

  /* 4. extras off (no extras.txt), and another title: nothing */
  clear_settings();
  fresh();
  astro_settings(1, ASTRO_TID, lo);
  astro_patch(1);
  EXPECT("extras off: no module, no byte changed", !g_astro_mirror && !memcmp(g_game, g_stock, g_game_len));
  put("extras.txt", "on\n");
  fresh();
  astro_settings(1, "CUSA12431", lo);
  astro_patch(1);
  EXPECT("another title id: no module", !g_astro_mirror && !memcmp(g_game, g_stock, g_game_len));

  printf("%s: test_astro_patch\n", fails ? "FAIL" : "ok");
  return fails != 0;
}
