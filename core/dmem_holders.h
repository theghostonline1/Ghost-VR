/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * dmem_holders.h: what holds the process's direct memory, for the log when it runs low (PS5XR, xr_instance.c).
 *
 * G-Rebels 693 (1.4.6): the largest free block of direct memory went 2358 MB as the session started, 1526, 1399,
 * 718, 489, then 0 in 22 s while Unreal's movie player started three movies, with Wine's own direct memory steady at
 * 2.7 GB. DXVK's table when its allocation failed showed its own device holding 192 MB of heap 1 and the driver
 * 13.5 GB in use there. Nothing in the log said which allocations those were. So the log gets two lines (at the
 * session's start, then each time the largest free block falls another step, falls under 256 MB, or PS5XR finds the
 * game's graphics budget run out):
 *
 *   memory: the process's direct memory allocations (sceKernelDirectMemoryQuery), grouped by exact size and memory
 *           type, and what changed since the last line: "+58 x 11.9 MB (12451840, type 3)" says a 4K NV12 frame
 *           is being kept 58 times, "+3 x 256 MB" says a heap grew;
 *   memory holders: the mappings of it in this process (sceKernelVirtualQuery), by name, protection and type, and
 *           what changed. What is allocated and mapped nowhere here shows as "not mapped here".
 *
 * Pure: the walks take the next allocation / mapping from a callback (psvr2.c on the console, the tests' simulated
 * memory on the Mac). C and C++ (psvr2.h is read by the WiVRn backend too). */
#ifndef GV_DMEM_HOLDERS_H
#define GV_DMEM_HOLDERS_H

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define DH_SIZES 384  /* distinct (size, type) pairs a census tells apart; the rest add up as "other sizes" */
#define DH_HOLDERS 48 /* distinct (name, protection, type, pooled) of the mappings */
#define DH_LINES 24   /* census lines a session logs at most */
#define DH_TOP 6      /* changes a line names */
#define DH_LOW (256ull << 20)
#define DH_GB (1024ull << 20)

/* one allocation (sceKernelDirectMemoryQuery's answer) */
typedef struct { int64_t start, end; int type; } dh_block;
/* one mapping (sceKernelVirtualQuery's answer, the layout every PS4 and PS5 SDK documents) */
typedef struct {
    uint64_t start, end;
    int64_t offset;
    int32_t prot, type;
    uint8_t flags; /* bit 0 flexible, 1 direct, 2 stack, 3 pooled, 4 committed */
    char name[32];
} dh_map;
/* 0 = *out is the next allocation / mapping at or after `at` */
typedef int (*dh_next_block)(void *ctx, int64_t at, dh_block *out);
typedef int (*dh_next_map)(void *ctx, uint64_t at, dh_map *out);
/* the walks over this process: psvr2.c on the console, tests/pc/psvr2_null.c's simulated memory on the Mac */
int dh_ps5_next_block(void *ctx, int64_t at, dh_block *out);
int dh_ps5_next_map(void *ctx, uint64_t at, dh_map *out);

typedef struct { uint64_t size; uint32_t count; int32_t type; } dh_size;
typedef struct {
    uint64_t allocated, other_bytes;
    uint32_t blocks, other_blocks, n;
    dh_size s[DH_SIZES];
} dh_census;

typedef struct {
    char name[33];
    uint8_t pooled;
    int32_t prot, type;
    uint64_t bytes;
    uint32_t count;
} dh_holder;
typedef struct {
    uint64_t mapped, other_bytes;
    uint32_t n, other;
    dh_holder h[DH_HOLDERS];
} dh_holders;

/* a change between two censuses: `size` 0 = the other sizes */
typedef struct { uint64_t size; int32_t type; int64_t blocks, bytes; } dh_change;
typedef struct { const dh_holder *now; int64_t bytes, count; } dh_holder_change;

static inline void dh_census_add(dh_census *c, uint64_t size, int32_t type)
{
    c->allocated += size;
    c->blocks++;
    for (uint32_t i = 0; i < c->n; i++)
        if (c->s[i].size == size && c->s[i].type == type) {
            c->s[i].count++;
            return;
        }
    if (c->n < DH_SIZES) {
        c->s[c->n].size = size;
        c->s[c->n].count = 1;
        c->s[c->n].type = type;
        c->n++;
        return;
    }
    c->other_bytes += size;
    c->other_blocks++;
}

static inline void dh_census_walk(dh_census *c, uint64_t pool, dh_next_block next, void *ctx)
{
    memset(c, 0, sizeof *c);
    int64_t at = 0;
    dh_block b;
    for (int n = 0; n < 400000 && at < (int64_t)pool; n++) {
        memset(&b, 0, sizeof b);
        if (next(ctx, at, &b) != 0 || b.end <= at)
            break;
        dh_census_add(c, (uint64_t)(b.end - (b.start > at ? b.start : at)), b.type);
        at = b.end;
    }
}

static inline void dh_holders_add(dh_holders *hs, const char *name, int32_t prot, int32_t type, int pooled,
                                  uint64_t bytes)
{
    hs->mapped += bytes;
    for (uint32_t i = 0; i < hs->n; i++) {
        dh_holder *h = &hs->h[i];
        if (h->prot == prot && h->type == type && h->pooled == (uint8_t)!!pooled && !strcmp(h->name, name)) {
            h->bytes += bytes;
            h->count++;
            return;
        }
    }
    if (hs->n == DH_HOLDERS) {
        hs->other++;
        hs->other_bytes += bytes;
        return;
    }
    dh_holder *h = &hs->h[hs->n++];
    memset(h, 0, sizeof *h);
    snprintf(h->name, sizeof h->name, "%s", name);
    h->prot = prot;
    h->type = type;
    h->pooled = (uint8_t)!!pooled;
    h->bytes = bytes;
    h->count = 1;
}

/* the process's mappings of direct (and pooled) memory */
static inline void dh_holders_walk(dh_holders *hs, dh_next_map next, void *ctx)
{
    memset(hs, 0, sizeof *hs);
    uint64_t at = 0;
    dh_map m;
    for (int n = 0; n < 400000; n++) {
        memset(&m, 0, sizeof m);
        if (next(ctx, at, &m) != 0 || m.end <= at)
            break;
        at = m.end;
        if (!(m.flags & (2 | 8)))
            continue;
        m.name[sizeof m.name - 1] = 0;
        dh_holders_add(hs, m.name, m.prot, m.type, m.flags & 8, m.end - m.start);
    }
}

static inline int64_t dh_abs(int64_t v) { return v < 0 ? -v : v; }

/* keeps the `max` largest changes (by bytes either way) in `top`, largest first */
static inline void dh_top_insert(dh_change *top, unsigned *n, unsigned max, const dh_change *c)
{
    unsigned at = *n;
    while (at > 0 && dh_abs(top[at - 1].bytes) < dh_abs(c->bytes))
        at--;
    if (at >= max)
        return;
    const unsigned last = *n < max ? *n : max - 1;
    for (unsigned i = last; i > at; i--)
        top[i] = top[i - 1];
    top[at] = *c;
    if (*n < max)
        (*n)++;
}

static inline uint32_t dh_census_count(const dh_census *c, uint64_t size, int32_t type)
{
    for (uint32_t i = 0; i < c->n; i++)
        if (c->s[i].size == size && c->s[i].type == type)
            return c->s[i].count;
    return 0;
}

/* what changed from `before` to `now`: the `max` largest changes, largest first; `before` NULL = what `now` holds
 * (the session's first line) */
static inline unsigned dh_census_diff(const dh_census *before, const dh_census *now, dh_change *top, unsigned max)
{
    unsigned n = 0;
    dh_change c;
    for (uint32_t i = 0; i < now->n; i++) {
        const int64_t d = (int64_t)now->s[i].count - (before ? (int64_t)dh_census_count(before, now->s[i].size, now->s[i].type) : 0);
        if (!d)
            continue;
        c.size = now->s[i].size, c.type = now->s[i].type, c.blocks = d, c.bytes = d * (int64_t)now->s[i].size;
        dh_top_insert(top, &n, max, &c);
    }
    for (uint32_t i = 0; before && i < before->n; i++) {
        if (dh_census_count(now, before->s[i].size, before->s[i].type))
            continue;
        c.size = before->s[i].size, c.type = before->s[i].type, c.blocks = -(int64_t)before->s[i].count;
        c.bytes = c.blocks * (int64_t)before->s[i].size;
        dh_top_insert(top, &n, max, &c);
    }
    c.size = 0, c.type = -1;
    c.blocks = (int64_t)now->other_blocks - (before ? (int64_t)before->other_blocks : 0);
    c.bytes = (int64_t)now->other_bytes - (before ? (int64_t)before->other_bytes : 0);
    if (c.blocks || c.bytes)
        dh_top_insert(top, &n, max, &c);
    return n;
}

/* "11.9 MB" under 100 MB, "256 MB" above */
static inline int dh_mb(char *out, size_t cap, uint64_t bytes)
{
    const double mb = (double)bytes / (double)(1u << 20);
    return mb < 100.0 ? snprintf(out, cap, "%.1f MB", mb) : snprintf(out, cap, "%.0f MB", mb);
}

static inline size_t dh_put(char *out, size_t cap, size_t at, const char *fmt, const char *a, const char *b)
{
    if (at >= cap)
        return at;
    const int n = snprintf(out + at, cap - at, fmt, a, b);
    return n < 0 ? at : at + (size_t)n;
}

/* "+58 x 11.9 MB (12451840, type 3), -2 x 256 MB (268435456, type 3), other sizes +40 blocks +31.0 MB" */
static inline size_t dh_changes_text(char *out, size_t cap, const dh_change *top, unsigned n)
{
    size_t at = 0;
    if (cap)
        out[0] = 0;
    for (unsigned i = 0; i < n; i++) {
        char a[48], b[48];
        if (top[i].size) {
            dh_mb(b, sizeof b, top[i].size);
            snprintf(a, sizeof a, "%+lld x ", (long long)top[i].blocks);
            at = dh_put(out, cap, at, "%s%s", i ? ", " : "", a);
            at = dh_put(out, cap, at, "%s%s", b, "");
            snprintf(a, sizeof a, " (%llu, type %d)", (unsigned long long)top[i].size, (int)top[i].type);
            at = dh_put(out, cap, at, "%s%s", a, "");
        } else {
            dh_mb(b, sizeof b, (uint64_t)dh_abs(top[i].bytes));
            snprintf(a, sizeof a, "other sizes %+lld blocks %s", (long long)top[i].blocks, top[i].bytes < 0 ? "-" : "+");
            at = dh_put(out, cap, at, "%s%s", i ? ", " : "", a);
            at = dh_put(out, cap, at, "%s%s", b, "");
        }
    }
    return at < cap ? at : (cap ? cap - 1 : 0);
}

static inline const dh_holder *dh_holder_find(const dh_holders *hs, const dh_holder *like)
{
    for (uint32_t i = 0; hs && i < hs->n; i++) {
        const dh_holder *h = &hs->h[i];
        if (h->prot == like->prot && h->type == like->type && h->pooled == like->pooled && !strcmp(h->name, like->name))
            return h;
    }
    return NULL;
}

/* the holders now, largest first, each with its change since `before` (NULL: none to compare) */
static inline size_t dh_holders_text(char *out, size_t cap, const dh_holders *before, const dh_holders *now,
                                     unsigned max)
{
    size_t at = 0;
    if (cap)
        out[0] = 0;
    unsigned used[DH_TOP * 2];
    unsigned shown = 0;
    if (max > DH_TOP * 2)
        max = DH_TOP * 2;
    for (; shown < max; shown++) {
        int best = -1;
        for (uint32_t i = 0; i < now->n; i++) {
            int taken = 0;
            for (unsigned j = 0; j < shown; j++)
                taken |= used[j] == i;
            if (!taken && (best < 0 || now->h[i].bytes > now->h[best].bytes))
                best = (int)i;
        }
        if (best < 0)
            break;
        used[shown] = (unsigned)best;
        const dh_holder *h = &now->h[best];
        const dh_holder *was = dh_holder_find(before, h);
        char a[96], b[48];
        dh_mb(b, sizeof b, h->bytes);
        snprintf(a, sizeof a, "'%s' prot 0x%x type %d%s ", h->name[0] ? h->name : "-", (unsigned)h->prot, (int)h->type,
                 h->pooled ? " pooled" : "");
        at = dh_put(out, cap, at, "%s%s", shown ? ", " : "", a);
        snprintf(a, sizeof a, " in %u", h->count);
        at = dh_put(out, cap, at, "%s%s", b, a);
        if (before) {
            const int64_t d = (int64_t)h->bytes - (int64_t)(was ? was->bytes : 0);
            if (d) {
                dh_mb(b, sizeof b, (uint64_t)dh_abs(d));
                at = dh_put(out, cap, at, " (%s%s)", d < 0 ? "-" : "+", b);
            }
        }
    }
    /* holders that were there before and are gone now */
    for (uint32_t i = 0; before && i < before->n; i++) {
        if (dh_holder_find(now, &before->h[i]))
            continue;
        char a[96], b[48];
        dh_mb(b, sizeof b, before->h[i].bytes);
        snprintf(a, sizeof a, "'%s' prot 0x%x type %d gone (-", before->h[i].name[0] ? before->h[i].name : "-",
                 (unsigned)before->h[i].prot, (int)before->h[i].type);
        at = dh_put(out, cap, at, ", %s%s)", a, b);
    }
    return at < cap ? at : (cap ? cap - 1 : 0);
}

/* When a census line is due. */
enum { DH_NO = 0, DH_FIRST, DH_STEP_DOWN, DH_UNDER_LOW, DH_FORCED };
typedef struct {
    uint64_t free_at; /* the largest free block at the last line, or the most it has been since */
    uint32_t lines;
    uint8_t low;
} dh_trigger;

/* `largest`: the largest free block now (UINT64_MAX: unknown); `forced`: PS5XR found memory run out. Due at the
 * session's first call, when the block fell another 512 MB since the last line (256 MB once under 1 GB), the first
 * time it is under 256 MB, and when forced. A block that grows again moves the mark up with it (a level that
 * frees its memory, then fills it again, is seen again). */
static inline int dh_due(dh_trigger *t, uint64_t largest, int forced)
{
    if (t->lines >= DH_LINES)
        return DH_NO;
    int why = DH_NO;
    if (!t->lines)
        why = DH_FIRST;
    else if (forced)
        why = DH_FORCED;
    else if (largest == UINT64_MAX)
        return DH_NO;
    else if (t->free_at == UINT64_MAX || largest > t->free_at) {
        t->free_at = largest;
        return DH_NO;
    } else if (largest < DH_LOW && !t->low)
        why = DH_UNDER_LOW;
    else if (largest + (t->free_at > DH_GB ? 512ull << 20 : 256ull << 20) <= t->free_at)
        why = DH_STEP_DOWN;
    if (why == DH_NO)
        return DH_NO;
    if (largest < DH_LOW)
        t->low = 1;
    t->free_at = largest;
    t->lines++;
    return why;
}

static inline const char *dh_why(int why)
{
    return why == DH_FIRST ? "the session started" : why == DH_STEP_DOWN ? "the largest free block fell another step"
           : why == DH_UNDER_LOW ? "the largest free block is under 256 MB"
           : why == DH_FORCED    ? "PS5XR found memory run out"
                                 : "";
}

/* "9.7 KB" under 1 MB, then dh_mb */
static inline int dh_size_text(char *out, size_t cap, uint64_t bytes)
{
    return bytes < (1u << 20) ? snprintf(out, cap, "%.1f KB", (double)bytes / 1024.0) : dh_mb(out, cap, bytes);
}

/* What the console maps at one address, for the fault line wineopenxr writes (xrAddressPS5XR, pc/wineopenxr/pe/faultnote.h).
 * G-Rebels 712 (1.4.10) read 0x100fc1d902 75 s in and Unreal's own handler caught it; nothing said whether the console
 * had memory there. `kind` is the access as Windows gives it (0 read, 1 write, 8 running code there):
 *
 *   "the console maps it: 'anon' prot 0x3 type 12 (direct, committed) 0x100fc00000..0x100fc1a000, the CPU may read it"
 *   "the console maps nothing there (the next mapping, 'anon' prot 0x33 type 12, starts 9.7 KB above, at 0x100fc20000)"
 *
 * The console's protection bits: 0x1 CPU read, 0x2 CPU write, 0x4 CPU execute (0x10 0x20 the GPU's). */
static inline size_t dh_address_text(char *out, size_t cap, uint64_t addr, int kind, dh_next_map next, void *ctx)
{
    if (!cap)
        return 0;
    dh_map m;
    memset(&m, 0, sizeof m);
    int n;
    if (next(ctx, addr, &m) != 0)
        n = snprintf(out, cap, "the console maps nothing there or above");
    else {
        char name[33], size[32];
        memcpy(name, m.name, 32);
        name[32] = 0;
        if (m.start <= addr && addr < m.end) {
            const int need = kind == 1 ? 0x2 : kind == 8 ? 0x4 : 0x1;
            const char *what = (m.flags & 2) ? "direct" : (m.flags & 1) ? "flexible" : "other";
            n = snprintf(out, cap, "the console maps it: '%s' prot 0x%x type %d (%s%s%s%s) 0x%llx..0x%llx, the CPU may %s%s it",
                         name[0] ? name : "-", (unsigned)m.prot, (int)m.type, what, (m.flags & 16) ? ", committed" : "",
                         (m.flags & 8) ? ", pooled" : "", (m.flags & 4) ? ", a stack" : "", (unsigned long long)m.start,
                         (unsigned long long)m.end, (m.prot & need) ? "" : "not ",
                         kind == 1 ? "write" : kind == 8 ? "run" : "read");
        } else {
            dh_size_text(size, sizeof size, m.start - addr);
            n = snprintf(out, cap, "the console maps nothing there (the next mapping, '%s' prot 0x%x type %d, starts %s above, at 0x%llx)",
                         name[0] ? name : "-", (unsigned)m.prot, (int)m.type, size, (unsigned long long)m.start);
        }
    }
    if (n < 0) {
        out[0] = 0;
        return 0;
    }
    return (size_t)n < cap ? (size_t)n : cap - 1;
}

#endif
