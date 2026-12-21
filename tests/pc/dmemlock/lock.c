/* SPDX-License-Identifier: GPL-3.0-or-later
 * The lock of Wine's direct memory, in a kit's own ntdll.prx (pc/vrtitle/patch_ntdll_dmemlock.py), on a console's
 * scheduler: a thread keeps its core until it blocks. The module's code runs here as it is, its kernel calls are ours:
 * each gives the core up for a moment, as a call that has to wait does. As shipped, the threads that wait for the lock
 * take every core and the one that holds it never comes back; patched, they sleep and everybody gets through.
 *   lock <ntdll elf> <table of imports: "name slot" lines> <add_region> <replace> <protect> <backed>      (offsets, hex) */
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "wine/ps5/pw_wine_dmem.h"

#define CORES 4
#define THREADS 14
#define ROUNDS 150
#define PAGE 0x4000ull
#define BASE 0x1000000000ull
#define SHARE (64 * PAGE)

static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static struct { pthread_cond_t go; int on; } line[THREADS + 1];
static int queue[THREADS + 1], waiting, free_cores = CORES;
static __thread int me;
static _Atomic long done, sleeps, wrong;

/* the cores: the first to ask is the first to get one, and nobody is ever sent away from theirs */
static void take_core(void) {
    pthread_mutex_lock(&mutex);
    if (free_cores) free_cores--;
    else {
        line[me].on = 0, queue[waiting++] = me;
        while (!line[me].on) pthread_cond_wait(&line[me].go, &mutex);
    }
    pthread_mutex_unlock(&mutex);
}
static void give_core(void) {
    pthread_mutex_lock(&mutex);
    if (waiting) {
        const int next = queue[0];
        memmove(queue, queue + 1, (size_t)--waiting * sizeof(*queue));
        line[next].on = 1, pthread_cond_signal(&line[next].go);
    } else free_cores++;
    pthread_mutex_unlock(&mutex);
}
static void blocked(long us) {
    give_core();
    nanosleep(&(struct timespec){0, us * 1000}, NULL);
    take_core();
}
static int sim_usleep(unsigned us) {
    /* what the module had in its registers is lost here, as in a real call */
    __asm__ volatile("vpcmpeqb %%ymm0,%%ymm0,%%ymm0; vmovaps %%ymm0,%%ymm1; vmovaps %%ymm0,%%ymm8; vmovaps %%ymm0,%%ymm15"
                     ::: "xmm0", "xmm1", "xmm8", "xmm15");
    if (((uintptr_t)__builtin_frame_address(0) & 15) != 0 || us != 20) wrong++;
    sleeps++;
    blocked(us);
    __asm__ volatile("mov $-1,%%rcx; mov %%rcx,%%rdx; mov %%rcx,%%rsi; mov %%rcx,%%r8; mov %%rcx,%%r9; mov %%rcx,%%r10; mov %%rcx,%%r11"
                     ::: "rcx", "rdx", "rsi", "r8", "r9", "r10", "r11");
    return 0;
}

static int mine(uintptr_t at, size_t n) { if (at < BASE || at + n > BASE + THREADS * SHARE || at % PAGE || n % PAGE) { wrong++; return 0; } return 1; }
static int64_t next_offset;
static int k_reserve(void *c, uintptr_t at, size_t n) { (void)c; if (me) mine(at, n), blocked(5); return 0; }
static int k_allocate(void *c, size_t n, int64_t *offset) { (void)c; blocked(5); *offset = __atomic_fetch_add(&next_offset, (int64_t)(n + PAGE), __ATOMIC_RELAXED); return 0; }
static int k_map(void *c, uintptr_t at, size_t n, int64_t o) { (void)c, (void)o; mine(at, n); blocked(20); return 0; }
static int k_protect(void *c, uintptr_t at, size_t n, unsigned p) { (void)c, (void)p; mine(at, n); blocked(5); return 0; }
static int k_unmap(void *c, uintptr_t at, size_t n) { (void)c; mine(at, n); blocked(20); return 0; }
static int k_release(void *c, int64_t o, size_t n) { (void)c, (void)o, (void)n; blocked(5); return 0; }

static int (*add_region)(PwWineDmem *, uintptr_t, size_t, int);
static int (*replace)(PwWineDmem *, uintptr_t, size_t, unsigned);
static int (*protect)(PwWineDmem *, uintptr_t, size_t, unsigned);
static size_t (*backed)(PwWineDmem *, uintptr_t, size_t);
static PwWineDmem dmem;
static PwWineDmemRun runs[4096];

static void *game_thread(void *arg) {
    me = (int)(intptr_t)arg;
    const uintptr_t at = BASE + (uintptr_t)(me - 1) * SHARE;
    take_core();
    for (int i = 0; i < ROUNDS; i++) {
        if (replace(&dmem, at, 8 * PAGE, 3) || protect(&dmem, at + 2 * PAGE, PAGE, 1)) wrong++;
        if (backed(&dmem, at, SHARE) != 8 * PAGE) wrong++;
        if (replace(&dmem, at, 8 * PAGE, i == ROUNDS - 1 ? 3 : 0)) wrong++;
        done++;
    }
    give_core();
    return NULL;
}
static void unknown_import(void) { fprintf(stderr, "the module called an import this test doesn't have\n"); _exit(3); }

int main(int argc, char **argv) {
    if (argc != 7) return 2;
    const int fd = open(argv[1], O_RDONLY);
    struct stat st;
    if (fd < 0 || fstat(fd, &st)) return 2;
    uint8_t *file = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    uint64_t high = 0, table = *(uint64_t *)(file + 32), text = 0;
    const int phs = *(uint16_t *)(file + 0x38);
    #define PH(i, o) (*(uint64_t *)(file + table + (uint64_t)(i) * 0x38 + (o)))
    #define LOAD(i) (*(uint32_t *)(file + table + (uint64_t)(i) * 0x38) == 1)
    for (int i = 0; i < phs; i++) if (LOAD(i) && PH(i, 0x10) + PH(i, 0x28) > high) high = PH(i, 0x10) + PH(i, 0x28);
    uint8_t *image = mmap(NULL, (high + 0xffff) & ~0xffffull, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    for (int i = 0; i < phs; i++) if (LOAD(i)) {
        memcpy(image + PH(i, 0x10), file + PH(i, 8), PH(i, 0x20));
        if (!PH(i, 0x10)) text = PH(i, 0x20);
    }
    FILE *imports = fopen(argv[2], "r");
    char name[256]; unsigned long long slot;
    while (imports && fscanf(imports, "%255s %llx", name, &slot) == 2)
        *(void **)(image + slot) = !strcmp(name, "usleep") ? (void *)sim_usleep : !strcmp(name, "memmove") ? (void *)memmove
            : !strcmp(name, "memset") ? (void *)memset : !strcmp(name, "memcpy") ? (void *)memcpy : (void *)unknown_import;
    if (mprotect(image, (text + 0x3fff) & ~0x3fffull, PROT_READ | PROT_EXEC)) { perror("mprotect"); return 2; }
    add_region = (void *)(image + strtoull(argv[3], NULL, 16)), replace = (void *)(image + strtoull(argv[4], NULL, 16));
    protect = (void *)(image + strtoull(argv[5], NULL, 16)), backed = (void *)(image + strtoull(argv[6], NULL, 16));
    dmem.ops = (PwWineDmemOps){NULL, PAGE, k_reserve, k_allocate, k_map, k_protect, k_unmap, k_release};
    dmem.runs = runs, dmem.run_capacity = 4096;
    if (add_region(&dmem, BASE, THREADS * SHARE, 1)) { printf("lock: no region\n"); return 1; }
    pthread_t threads[THREADS];
    for (int i = 0; i <= THREADS; i++) pthread_cond_init(&line[i].go, NULL);
    for (int i = 0; i < THREADS; i++) pthread_create(&threads[i], NULL, game_thread, (void *)(intptr_t)(i + 1));
    long before = -1;
    for (int still = 0; done < THREADS * ROUNDS;) {
        usleep(100000);
        still = done == before ? still + 1 : 0, before = done;
        if (still == 15) { printf("HANG after %ld of %d, every core waits for the lock\n", (long)done, THREADS * ROUNDS); fflush(stdout); _exit(0); }
    }
    for (int i = 0; i < THREADS; i++) pthread_join(threads[i], NULL);
    if (dmem.stats.backed_bytes != THREADS * 8 * PAGE || dmem.run_count < THREADS || dmem.lock) wrong++;
    printf("%s: %ld of %d, waited %ld times, wrong %ld\n", wrong ? "WRONG" : "all through", (long)done, THREADS * ROUNDS, (long)sleeps, (long)wrong);
    return wrong != 0;
}
