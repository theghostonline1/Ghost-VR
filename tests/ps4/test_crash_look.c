/* TGOVR's look at a crashed game's memory (ps4/payload/crash_look.c), in a made-up game whose loader thread stops
 * itself as DRIVECLUB VR 691 did: a 0xee... store after an allocation failed, the heap's name in rdx and the
 * picture it was loading only on the stack. Also a call to nowhere, a block that is still being printed, another
 * process's block, a wrecked stack, memory that goes away halfway, and random memory (nothing read out of bounds).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "crash_look.h"

static int failures;
#define CHECK(c)                                                                                   \
  do {                                                                                             \
    if (!(c)) {                                                                                    \
      printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c);                                           \
      failures++;                                                                                  \
    }                                                                                              \
  } while (0)

/* the game: code and constants, data, a thread's stack */
#define CODE 0x400000ull
#define DATA 0x2000000ull
#define STACK 0x7eede0000ull
static uint8_t code[0x4000], data[0x4000], stack[0x4000];
static const CrashMap MAPS[] = {{CODE, CODE + sizeof code, 1}, {DATA, DATA + sizeof data, 0},
                                {STACK, STACK + sizeof stack, 0}};
static int reads, reads_left, out_of_bounds;

static int game_read(void *ctx, uint64_t at, void *to, size_t n) {
  (void)ctx;
  reads++;
  if (reads_left >= 0 && reads_left-- == 0)
    return -1;
  uint8_t *const from[3] = {code, data, stack};
  for (int i = 0; i < 3; i++)
    if (at >= MAPS[i].start && at < MAPS[i].end) {
      if (n > MAPS[i].end - at) {
        out_of_bounds++;
        return -1;
      }
      memcpy(to, from[i] + (at - MAPS[i].start), n);
      return 0;
    }
  out_of_bounds++;
  return -1;
}

static char got[256][512];
static int ngot;
static void collect(void *ctx, const char *line) {
  (void)ctx;
  if (ngot < 256)
    snprintf(got[ngot++], sizeof got[0], "%s", line);
}
static int late_after;
static int late(void *ctx) {
  (void)ctx;
  return late_after >= 0 && ngot >= late_after;
}
static const char *has(const char *part) {
  for (int i = 0; i < ngot; i++)
    if (strstr(got[i], part))
      return got[i];
  return NULL;
}
static int look(const CrashRegs *r) {
  const CrashSource s = {game_read, collect, late, NULL, MAPS, 3};
  ngot = reads = 0;
  const int n = crash_look(r, &s);
  CHECK(n == ngot);
  return n;
}

static void put(uint8_t *at, uint64_t v) { memcpy(at, &v, 8); }

static const char BLOCK[] =
    "# A user thread receives a fatal signal\n#\n# signal: 11 (SIGSEGV)\n# thread ID: 100001\n# thread name: other\n"
    "# proc ID: 77\n# proc name: SceOther\n# registers:\n# rax: 1111111111111111  rbx: 1111111111111111\n"
    "# rbp: 1111111111111111  rsp: 1111111111111111\n# rip: 1111111111111111  eflags: 00000246\n# backtrace:\n"
    "<118>something else\n"
    "# A user thread receives a fatal signal\n#\n# signal: 10 (SIGBUS)\n# thread ID: 100002\n# thread name: loader_1\n"
    "# proc ID: 412\n# proc name: eboot.bin\n# reason: general protection faultcopyin: loader_1 has nonsleeping lock\n"
    "#\n# registers:\n# rax: ee00000000000000  rbx: 0000000000000000\n# rcx: 0000000000401101  rdx: 0000000000401101\n"
    "copyin:  has nonsleeping lock\n"
    "# rsi: 0000000000156400  rdi: 0000000000401120\n# rbp: 00000007eede1040  rsp: 00000007eede1020\n"
    "# r8 : 0000000000156400  r9 : 00000000000000ff\n# r10: 0000000000000100  r11: 0000000000000000\n"
    "# r12: 0000000000156400  r13: 0000010000156400\n# r14: 0000000000156400  r15: 0000000002000100\n"
    "# rip: 000000000040020a  eflags: 00010246\n# lbf: 0000000800003748  lbt: 0000000800000380\n"
    "# backtrace:\n# 0000000000400300\n# dynamic libraries:\n";

int main(void) {
  CrashRegs r;

  /* the block: the newest one about this pid, only once its registers are all out */
  CHECK(crash_regs(BLOCK, sizeof BLOCK - 1, 412, &r) == 1);
  CHECK(r.signal == 10 && !strcmp(r.thread, "loader_1"));
  CHECK(r.reg[CR_RAX] == 0xee00000000000000ull && r.reg[CR_RIP] == 0x40020a && r.reg[CR_RSP] == 0x7eede1020ull);
  CHECK(r.reg[CR_R8] == 0x156400 && r.reg[CR_R9] == 0xff && r.reg[CR_R13] == 0x10000156400ull);
  CHECK(r.reg[CR_R15] == 0x2000100 && r.reg[CR_RDX] == 0x401101 && r.have == (1u << CR_REGS) - 1);
  CHECK(crash_regs(BLOCK, sizeof BLOCK - 1, 77, &r) == 1 && r.reg[CR_RIP] == 0x1111111111111111ull && r.signal == 11);
  CHECK(crash_regs(BLOCK, sizeof BLOCK - 1, 41, &r) == 0);
  CHECK(crash_regs(BLOCK, sizeof BLOCK - 1, 4120, &r) == 0);
  const size_t printed = (size_t)(strstr(BLOCK, "# rip: 000000000040020a") - BLOCK);
  CHECK(crash_regs(BLOCK, printed, 412, &r) == 0); /* still being printed */
  CHECK(crash_regs("", 0, 412, &r) == 0);
  for (size_t n = 0; n < sizeof BLOCK; n++) { /* cut anywhere: no more than what's there is read */
    char *cut = malloc(n ? n : 1);
    memcpy(cut, BLOCK, n);
    crash_regs(cut, n, 412, &r);
    free(cut);
  }
  CHECK(crash_regs(BLOCK, sizeof BLOCK - 1, 412, &r) == 1);

  /* the game */
  static const uint8_t STOP[] = {0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0xee, 0xc7, 0x00, 0, 0, 0, 0, 0x48, 0x89, 0xd8};
  memcpy(code + 0x200, STOP, sizeof STOP);
  strcpy((char *)code + 0x1101, "HEAP_PICTURES");
  strcpy((char *)code + 0x1120, "Out of memory: %u bytes in %s");
  memcpy(code + 0x301, "ATAUAVAWSUH", 12); /* a return address whose bytes look like letters */
  code[0x300] = 0x55;
  put(data + 0x100, DATA + 0x200); /* r15: the allocator, its name one pointer away */
  put(data + 0x108, 0x6800000);
  strcpy((char *)data + 0x200, "pictures allocator");
  put(data + 0x150, DATA + 0x600); /* and its heap: 104 MB, 77 blocks */
  put(data + 0x600, DATA + 0x700);
  put(data + 0x608, 0x6800000);
  put(data + 0x610, 77);
  put(data + 0x400, CODE + 0x100); /* the resource being loaded: a long name behind a pointer, a short one inside */
  put(data + 0x410, DATA + 0x500);
  strcpy((char *)data + 0x428, "results.dds");
  strcpy((char *)data + 0x500, "gui/results/medal_gold_large.dds");
  put(stack + 0x1040, STACK + 0x1080);
  put(stack + 0x1048, CODE + 0x301);
  put(stack + 0x1050, DATA + 0x400);
  put(stack + 0x1058, DATA + 0x400); /* twice: said once */
  strcpy((char *)stack + 0x1060, "loading screen");
  put(stack + 0x1070, CODE + 0x1101);

  late_after = -1, reads_left = -1;
  look(&r);
  CHECK(strstr(got[0], "look: code at rip 0x40020a (0x400000-0x404000): ") &&
        strstr(got[0], "48b800000000000000ee|c700000000004889d8"));
  CHECK(has("the game stopped itself here (a store to a fixed address)"));
  CHECK(has("look: rdx 0x401101 \"HEAP_PICTURES\""));
  CHECK(has("look: rdi 0x401120 \"Out of memory: %u bytes in %s\""));
  CHECK(has("look: r15 0x2000100: 0002000200000000000080060"));
  CHECK(has("look: r15 0x2000100 +0x0 -> 0x2000200 \"pictures allocator\""));
  CHECK(has("look: r15 +0x50 -> 0x2000600: 000700020000000000008006000000004d00000000000000"));
  CHECK(strstr(got[ngot - 1], "look: r15 +0x50 -> ") && !has("r15 +0x0 -> 0x2000200: ")); /* last; no table, no text twice */
  CHECK(has("look: stack at 0x7eede1020, 0x2fe0 bytes to the end of its mapping"));
  CHECK(has("look: stack+0x30 -> 0x2000400 +0x10 -> 0x2000500 \"gui/results/medal_gold_large.dds\""));
  CHECK(has("look: stack+0x30 -> 0x2000400 +0x28 \"results.dds\""));
  CHECK(has("look: stack+0x40 \"loading screen\""));
  CHECK(has("look: stack+0x50 -> 0x401101 \"HEAP_PICTURES\"") == NULL); /* rdx said it */
  CHECK(!has("stack+0x38") && !has("ATAUAVAW") && !has("crash"));
  CHECK(!out_of_bounds && reads < 200);

  /* a stray pointer isn't the game stopping itself, and int3 between functions isn't either */
  uint8_t keep[32];
  memcpy(keep, code + 0x1fa, 32);
  static const uint8_t STRAY[] = {0x48, 0x8b, 0x07, 0x48, 0x85, 0xc0, 0x74, 0x05, 0x90, 0x90, 0x48, 0x8b, 0x00, 0xc3};
  memcpy(code + 0x200, STRAY, sizeof STRAY);
  look(&r);
  CHECK(has("look: code at rip") && !has("stopped itself"));
  memset(code + 0x1fa, 0xcc, 16);
  look(&r);
  CHECK(!has("stopped itself"));
  CrashRegs trap = r;
  trap.signal = 5;
  look(&trap);
  CHECK(has("the game stopped itself here (int3)"));
  static const struct { uint8_t was[4], now[8]; const char *how; } STOPS[] = {
      {{0x90, 0x90, 0x90, 0x90}, {0x0f, 0x0b}, "ud2"},
      {{0x90, 0x90, 0x90, 0x90}, {0xcd, 0x41}, "an int instruction"},
      {{0x90, 0x90, 0x31, 0xc0}, {0xc7, 0x00, 1, 0, 0, 0}, "a store to address 0 it had just made"},
      {{0x90, 0x90, 0x31, 0xc9}, {0xc6, 0x01, 0}, "a store to address 0 it had just made"},
      {{0x90, 0x90, 0x90, 0x90}, {0xc7, 0x04, 0x25, 0, 0, 0, 0, 0}, "a store to a fixed address"},
  };
  for (size_t i = 0; i < sizeof STOPS / sizeof *STOPS; i++) {
    memset(code + 0x1fa, 0x90, 16);
    memcpy(code + 0x206, STOPS[i].was, 4);
    memcpy(code + 0x20a, STOPS[i].now, 8);
    look(&r);
    CHECK(has("stopped itself here") && strstr(has("stopped itself here"), STOPS[i].how));
  }
  memcpy(code + 0x1fa, keep, 32);

  /* a call to nowhere, and a stack pointer that isn't in memory */
  CrashRegs far = r;
  far.reg[CR_RIP] = 0;
  look(&far);
  CHECK(has("look: rip 0x0 is not mapped: a call or a jump to nowhere") && has("medal_gold_large"));
  far.reg[CR_RSP] = 0x10;
  look(&far);
  CHECK(has("look: the stack at rsp 0x10 is not mapped") && has("HEAP_PICTURES"));

  /* registers and stack at the very ends of their mappings */
  CrashRegs edge = r;
  edge.reg[CR_RIP] = CODE, edge.reg[CR_RSP] = STACK + sizeof stack - 4, edge.reg[CR_RDX] = DATA + sizeof data - 1;
  edge.reg[CR_RAX] = CODE + sizeof code - 1, edge.reg[CR_RBX] = CODE;
  look(&edge);
  CHECK(!out_of_bounds);

  /* the memory goes away halfway, at every read there is; the time runs out after every line */
  look(&r);
  const int all = reads, lines = ngot;
  for (int i = 0; i < all; i++) {
    reads_left = i;
    look(&r);
  }
  reads_left = -1;
  for (int i = 0; i < lines; i++) {
    late_after = i;
    CHECK(look(&r) <= lines);
  }
  late_after = -1;

  /* random memory full of pointers and letters: in bounds, and no more lines than the cap */
  srand(691);
  for (int round = 0; round < 300; round++) {
    uint8_t *const mem[3] = {code, data, stack};
    for (int m = 0; m < 3; m++)
      for (size_t i = 0; i < sizeof code; i += 8) {
        const int kind = rand() % 4;
        const CrashMap *to = &MAPS[rand() % 3];
        uint64_t v = ((uint64_t)(unsigned)rand() << 32) ^ (unsigned)rand();
        if (kind < 2)
          v = to->start + (unsigned)rand() % (to->end - to->start);
        else if (kind == 2)
          v = (v & 0x1f1f1f1f1f1f1f1full) | 0x4040404040404040ull;
        put(mem[m] + i, v);
      }
    CrashRegs any = r;
    for (int i = 0; i < CR_REGS; i++) {
      const CrashMap *to = &MAPS[rand() % 3];
      any.reg[i] = to->start + (unsigned)rand() % (to->end - to->start);
    }
    any.reg[CR_RSP] = STACK + (unsigned)rand() % sizeof stack;
    look(&any);
    CHECK(ngot <= 90 && !out_of_bounds);
  }

  printf("%s crash_look\n", failures ? "FAILED" : "ok");
  return failures != 0;
}
