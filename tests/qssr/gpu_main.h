/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * gpu_main.h: the rest of the simulated GPU: its command processor and the program around it (gpu.py puts the shaders
 * before it). It checks what a real one would hang or fault on: a wait that never ends, memory that isn't there, a packet
 * it doesn't know. */
#include <dispatch/dispatch.h>
#include <fcntl.h>
#include <fenv.h>
#include <mach/mach_time.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

static uint32_t sh[0x400];
static uint32_t dispatches, waits, fills;

static void flush_small(void) /* the shaders ask for it: small numbers of 32 bits are 0, those of 16 are kept */
{
#ifdef __aarch64__
    uint64_t f;
    __asm__ volatile("mrs %0, fpcr" : "=r"(f));
    f |= 1u << 24;
    __asm__ volatile("msr fpcr, %0" : : "r"(f));
#endif
}
static void group(int (*run)(wave *, int), uint64_t code, uint32_t x, uint32_t y, uint32_t z, bool w32)
{
    const uint32_t nx = sh[0x207] & 0xFFFF, ny = sh[0x208] & 0xFFFF, nz = sh[0x209] & 0xFFFF, n = nx * ny * nz, lanes = w32 ? 32 : 64;
    const uint32_t r2 = sh[0x213], waves = (n + lanes - 1) / lanes, user = r2 >> 1 & 31;
    static _Thread_local wave *w;
    static _Thread_local uint32_t *lds;
    if (!w)
        w = aligned_alloc(256, 16 * sizeof *w), lds = malloc(1 << 16), flush_small();
    if (waves > 16)
        fail("a group of too many waves");
    const uint32_t lds_words = (r2 >> 15 & 511) * 128;
    memset(lds, 0, 4 * lds_words);
    int at[16];
    for (uint32_t k = 0; k < waves; k++) {
        wave *const q = &w[k];
        memset(q->s, 0, sizeof q->s), memset(q->v, 0, sizeof q->v);
        memcpy(q->s, &sh[0x240], 4 * (user < 16 ? user : 16));
        uint32_t i = user;
        if (r2 >> 7 & 1) q->s[i++] = x;
        if (r2 >> 8 & 1) q->s[i++] = y;
        if (r2 >> 9 & 1) q->s[i++] = z;
        if (r2 >> 10 & 1) q->s[i++] = waves | (k == 0 ? 1u << 31 : 0);
        const uint32_t here = n - k * lanes < lanes ? n - k * lanes : lanes;
        const uint64_t exec = here == 64 ? ~0ull : (1ull << here) - 1;
        q->s[126] = (uint32_t)exec, q->s[127] = (uint32_t)(exec >> 32);
        for (uint32_t l = 0; l < here; l++) {
            const uint32_t t = k * lanes + l;
            q->v[0][l] = t % nx, q->v[1][l] = t / nx % ny, q->v[2][l] = t / nx / ny;
        }
        q->code = code, q->scc = 0, q->lds = lds, q->lds_words = lds_words, at[k] = 0;
    }
    for (bool more = true; more;) { /* each runs up to its next barrier */
        more = false;
        for (uint32_t k = 0; k < waves; k++)
            if (at[k] >= 0) {
                at[k] = run(&w[k], at[k]);
                more |= at[k] >= 0;
            }
    }
}
static void start(uint32_t x, uint32_t y, uint32_t z, uint32_t how)
{
    const uint64_t code = (uint64_t)sh[0x20C] << 8 | (uint64_t)(sh[0x20D] & 0xFF) << 40;
    int (*run)(wave *, int) = NULL;
    for (size_t i = 0; i < sizeof k_shaders / sizeof *k_shaders; i++)
        if (k_shaders[i].code == code)
            run = k_shaders[i].run;
    if (!run || (sh[0x213] >> 11 & 3) > 2)
        fail("an unknown shader");
    if (!(how & 4) && (sh[0x204] | sh[0x205] | sh[0x206]))
        fail("a dispatch that starts where the driver's last one did");
    const size_t n = (size_t)x * y * z;
    dispatch_apply(n, DISPATCH_APPLY_AUTO, ^(size_t i) {
        group(run, code, (uint32_t)(i % x), (uint32_t)(i / x % y), (uint32_t)(i / x / y), how >> 15 & 1);
    });
    dispatches++;
}
static void commands(const uint32_t *w, uint32_t n)
{
    for (uint32_t i = 0; i < n;) {
        const uint32_t op = w[i] >> 8 & 0xFF, body = (w[i] >> 16 & 0x3FFF) + 1, *p = w + i + 1;
        if (w[i] >> 30 != 3)
            fail("not a packet");
        if (w[i] >> 16 == 0xFFFF) {
            i++;
            continue;
        }
        const uint64_t to = body > 3 ? p[2] | (uint64_t)p[3] << 32 : 0;
        switch (op) {
        case 0x10: case 0x46: case 0x58: break; /* NOP; EVENT_WRITE and ACQUIRE_MEM: everything is done and seen at once here */
        case 0x76: for (uint32_t k = 1; k < body; k++) sh[((p[0] & 0xFFFF) + k - 1) & 0x3FF] = p[k]; break;
        case 0x63: {
            const uint32_t *t = mem(p[0] | (uint64_t)p[1] << 32, 8 * p[3]);
            for (uint32_t k = 0; k < p[3]; k++)
                sh[t[2 * k] & 0x3FF] = t[2 * k + 1];
            break;
        }
        case 0x15: start(p[0], p[1], p[2], p[3]); break;
        case 0x49: /* RELEASE_MEM: a number once the work is done */
            if (p[1] >> 29 == 1) memcpy(mem(to, 4), &p[4], 4);
            else if (p[1] >> 29 == 2) memcpy(mem(to, 8), &p[4], 8);
            else if (p[1] >> 29) fail("RELEASE_MEM of another kind");
            break;
        case 0x93: case 0x3C: { /* WAIT_REG_MEM: a real GPU hangs where this fails */
            const uint64_t at = p[1] | (uint64_t)p[2] << 32;
            uint64_t have = 0, want = p[3], mask = op == 0x93 ? p[5] | (uint64_t)p[6] << 32 : p[4];
            memcpy(&have, mem(at, op == 0x93 ? 8 : 4), op == 0x93 ? 8 : 4);
            want |= op == 0x93 ? (uint64_t)p[4] << 32 : 0, have &= mask;
            const uint32_t f = p[0] & 7;
            if (!(f == 0 || (f == 1 && have < want) || (f == 2 && have <= want) || (f == 3 && have == want) || (f == 4 && have != want) ||
                  (f == 5 && have >= want) || (f == 6 && have > want)))
                fail("a wait that never ends");
            waits++;
            break;
        }
        case 0x50: { /* DMA_DATA: a word again and again, or a copy */
            const uint32_t from = p[0] >> 29 & 3, size = p[5] & 0x3FFFFFF;
            if ((p[0] >> 20 & 3) != 3 && (p[0] >> 20 & 3) != 0)
                fail("DMA_DATA to somewhere else");
            uint32_t *q = mem(p[3] | (uint64_t)p[4] << 32, size);
            if (from == 2)
                for (uint32_t k = 0; k < size / 4; k++)
                    q[k] = p[1];
            else if (from == 3 || from == 0)
                memmove(q, mem(p[1] | (uint64_t)p[2] << 32, size), size);
            else
                fail("DMA_DATA from somewhere else");
            fills++;
            break;
        }
        default: fprintf(stderr, "gpu: packet %02x\n", op), abort();
        }
        i += body + 1;
    }
}

int main(int c, char **v)
{
    char path[1200], line[600], name[200];
    if (c < 2)
        return 2;
    snprintf(path, sizeof path, "%s/memory.txt", v[1]);
    FILE *f = fopen(path, "r");
    if (!f)
        return perror(path), 2;
    while (fgets(line, sizeof line, f)) {
        unsigned long long at, size, off;
        if (sscanf(line, "%llx %llx %llx %199s", &at, &size, &off, name) != 4)
            return 2;
        snprintf(path, sizeof path, "%s/%s", v[1], name);
        const int fd = open(path, O_RDWR);
        const uint64_t room = (size + 0x3FFF) & ~0x3FFFull;
        struct stat st;
        if (fd < 0 || fstat(fd, &st))
            return perror(path), 2;
        if ((uint64_t)st.st_size < off + room)
            ftruncate(fd, (off_t)(off + room));
        if (mmap((void *)(uintptr_t)at, room, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, fd, (off_t)off) == MAP_FAILED)
            return perror("mmap"), 2;
        close(fd);
        parts[part_count++] = (part){at, size};
    }
    fclose(f);
    snprintf(path, sizeof path, "%s/frames.txt", v[1]);
    f = fopen(path, "r");
    const uint64_t t0 = mach_absolute_time();
    int frames = 0;
    while (f && fgets(line, sizeof line, f)) {
        unsigned long long at;
        unsigned used;
        unsigned lo = 0, hi = 0; /* the driver's scratch memory, when the commands are among its own */
        if (sscanf(line, "%llx %u %*llx %*llx %x %x", &at, &used, &lo, &hi) >= 2) {
            if (hi)
                sh[0x204] = 3, sh[0x205] = 5, sh[0x206] = 7, sh[0x240] = lo, sh[0x241] = hi;
            commands(mem(at, 4ull * used), used), frames++;
            if (hi && (sh[0x240] != lo || sh[0x241] != hi))
                fail("the driver's scratch memory is gone");
            memset(sh, 0, sizeof sh); /* a submission of its own starts from nothing */
        }
    }
    mach_timebase_info_data_t tb;
    mach_timebase_info(&tb);
    printf("gpu: %d pictures, %u dispatches, %u waits, %u fills, %.1f s\n", frames, dispatches, waits, fills,
           (double)(mach_absolute_time() - t0) * tb.numer / tb.denom / 1e9);
    return !frames;
}
