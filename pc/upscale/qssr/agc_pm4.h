/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * agc_pm4.h: the calls QSSR's library makes into the console's graphics library, as functions of ours. All they do is
 * write AMD's documented GPU packets (Mesa's sid.h has them) into a command buffer the caller owns, so QSSR needs nothing
 * of the graphics library and works the same on every system software. tests/qssr holds the words they write to those of
 * the console's own library. */
#ifndef AGC_PM4_H
#define AGC_PM4_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifdef __x86_64__
#define PS_CALL __attribute__((sysv_abi))
#else
#define PS_CALL
#endif

typedef struct pm4_buffer {
    uint32_t *bottom, *top;  /* the memory */
    uint32_t *at, *end;      /* the next word, and the first one that is taken */
    bool (PS_CALL *more)(struct pm4_buffer *, uint32_t words, void *);
    void *user;
    uint32_t reserved;       /* words before `end` that stay free */
} pm4_buffer;
_Static_assert(offsetof(pm4_buffer, at) == 0x10 && offsetof(pm4_buffer, reserved) == 0x30, "the library's own layout");

static inline uint32_t *pm4_take(pm4_buffer *b, uint32_t words)
{
    for (int again = 0; again < 2; again++) {
        if (b->end >= b->at && (size_t)(b->end - b->at) >= (size_t)words + b->reserved) {
            uint32_t *const p = b->at;
            b->at += words;
            return p;
        }
        if (again || !b->more || !b->more(b, words + b->reserved, b->user))
            break;
    }
    return NULL;
}
static inline uint32_t pm4_head(uint32_t op, uint32_t body) { return 0xC0000000u | (body - 1) << 16 | op << 8; }

static PS_CALL int agc_start(void *state, uint32_t version) { (void)state, (void)version; return 0; }

static PS_CALL uint32_t *agc_nop(pm4_buffer *b, uint32_t words)
{
    uint32_t *const p = words ? pm4_take(b, words) : NULL;
    if (p)
        p[0] = words == 1 ? 0xFFFF1000u : pm4_head(0x10, words - 1);
    return p;
}
/* where a packet's own data lies, and how much it is */
static PS_CALL int agc_payload(uint64_t out[2], const uint32_t *p, uint32_t kind)
{
    const uint32_t count = p[0] >> 16 & 0x3FFF;
    if (kind)
        out[0] = (uint64_t)(uintptr_t)(p + 2), out[1] = count * 4u;
    else if (count == 0x3FFF)
        out[0] = out[1] = 0;
    else
        out[0] = (uint64_t)(uintptr_t)(p + 1), out[1] = count * 4u + 4;
    return 0;
}
static PS_CALL int agc_payload_at(uint64_t *out, const uint32_t *p, uint32_t kind)
{
    *out = kind ? (uint64_t)(uintptr_t)(p + 2) : (p[0] >> 16 & 0x3FFF) == 0x3FFF ? 0 : (uint64_t)(uintptr_t)(p + 1);
    return 0;
}
static PS_CALL uint32_t *agc_marker(pm4_buffer *b) { return b->at; } /* names for a capture tool: none here */

static PS_CALL uint32_t *agc_set_sh(pm4_buffer *b, uint32_t reg, const uint32_t *v, uint32_t n)
{
    uint32_t *const p = pm4_take(b, n + 2);
    if (p) {
        p[0] = pm4_head(0x76, n + 1), p[1] = reg & 0xFFFF;
        if (v)
            memcpy(p + 2, v, n * 4u);
    }
    return p;
}
/* registers from a table in memory: pairs of number and value */
static PS_CALL uint32_t *agc_load_sh(pm4_buffer *b, uint64_t table, uint32_t n)
{
    uint32_t *const p = pm4_take(b, 5);
    if (p)
        p[0] = pm4_head(0x63, 4), p[1] = (uint32_t)table & ~3u, p[2] = (uint32_t)(table >> 32), p[3] = 0x80000000u, p[4] = n & 0x3FFF;
    return p;
}
static PS_CALL uint32_t *agc_dispatch(pm4_buffer *b, uint32_t x, uint32_t y, uint32_t z, uint32_t how)
{
    uint32_t *const p = pm4_take(b, 5);
    if (p)
        p[0] = pm4_head(0x15, 4), p[1] = x, p[2] = y, p[3] = z, p[4] = (how & 0xA038) | 0x41;
    return p;
}
static PS_CALL uint32_t *agc_event(pm4_buffer *b, uint32_t type, uint64_t address)
{
    const bool with = (type & 0xFE) == 0x38;
    uint32_t *const p = pm4_take(b, with ? 4 : 2);
    if (!p)
        return NULL;
    p[0] = pm4_head(0x46, with ? 3 : 1);
    if (with)
        p[1] = (type & 0xFF) | 0x100, p[2] = (uint32_t)address & ~7u, p[3] = (uint32_t)(address >> 32);
    else /* a shader stage's "wait until it's done" has a kind of its own */
        p[1] = type == 7 || type == 15 || type == 16 ? type | 0x400 : type & 0x3F;
    return p;
}
static PS_CALL uint32_t *agc_acquire(pm4_buffer *b, uint8_t engine, uint32_t caches, uint32_t gcr, uint64_t base, uint64_t size, uint32_t poll)
{
    if ((gcr & 0xC000) == 0x4000)
        gcr |= 0x8000;
    const uint64_t most = UINT64_C(0xFFFFFFFFFF00) - base;
    uint64_t n = (((base & 0xFF) + size) & UINT64_C(0xFFFFFFFFFFFF)) + 0xFF;
    n = n < most ? n : most;
    uint32_t *const p = pm4_take(b, 8);
    if (!p)
        return NULL;
    p[0] = pm4_head(0x58, 7);
    p[1] = (uint32_t)engine << 31 | (caches & 0x6007FC0);
    p[2] = (uint32_t)(n >> 8), p[3] = (uint32_t)(n >> 40) & 0xFF;
    p[4] = (uint32_t)(base >> 8), p[5] = (uint32_t)(base >> 40);
    p[6] = poll >> 4 < 0xFFFF ? poll >> 4 : 0xFFFF, p[7] = gcr & 0x7FFFF;
    return p;
}
static PS_CALL uint32_t *agc_release(pm4_buffer *b, uint8_t event, uint16_t gcr, uint8_t dst, uint8_t cache, uint64_t address,
                                     uint8_t what, uint64_t value, uint16_t gds, uint16_t gds_size, uint8_t interrupt, uint32_t id)
{
    if ((gcr & 0x300) == 0x100)
        gcr |= 0x200;
    if (interrupt == 4)
        address = 0, value = 0;
    else if (what == 5)
        value = (uint32_t)gds_size << 16 | gds;
    uint32_t *const p = pm4_take(b, 8);
    if (!p)
        return NULL;
    p[0] = pm4_head(0x49, 7);
    p[1] = (event & 0x3Fu) | (event >= 0x2F ? 0x600u : 0x500u) | (gcr & 0xFFFu) << 12 | (cache & 3u) << 25;
    p[2] = (dst & 3u) << 16 | (interrupt & 7u) << 24 | (uint32_t)what << 29;
    p[3] = (uint32_t)address & ~3u, p[4] = (uint32_t)(address >> 32);
    p[5] = (uint32_t)value, p[6] = (uint32_t)(value >> 32), p[7] = id & 0x7FFFFFF;
    return p;
}
static PS_CALL uint32_t *agc_wait(pm4_buffer *b, uint8_t wide, uint8_t compare, uint8_t how, uint8_t cache, uint64_t address,
                                  uint64_t value, uint64_t mask, uint32_t poll)
{
    uint32_t *const p = wide > 1 ? NULL : pm4_take(b, wide ? 9 : 7);
    if (!p)
        return NULL;
    poll = poll >> 4 < 0xFFFF ? poll >> 4 : 0xFFFF;
    p[0] = pm4_head(wide ? 0x93 : 0x3C, wide ? 8 : 6);
    p[1] = (compare & 7u) | 0x10 | (cache & 3u) << 25 | (wide ? (how & 1u) << 8 | (how & 6u) << 5 : (how & 3u) << 8 | (how & 0xCu) << 4);
    p[2] = (uint32_t)address & (wide ? ~7u : ~3u), p[3] = (uint32_t)(address >> 32) & 0x3FFFF;
    if (wide)
        p[4] = (uint32_t)value, p[5] = (uint32_t)(value >> 32), p[6] = (uint32_t)mask, p[7] = (uint32_t)(mask >> 32), p[8] = poll;
    else
        p[4] = (uint32_t)value, p[5] = (uint32_t)mask, p[6] = poll;
    return p;
}
/* the command processor copies or fills memory; the kinds that mean registers aren't here */
static PS_CALL uint32_t *agc_dma(pm4_buffer *b, uint8_t engine, uint32_t to_kind, uint32_t to_cache, uint64_t to, uint32_t from_kind,
                                 uint8_t from_cache, uint64_t from, uint32_t size, uint8_t raw, uint8_t unconfirmed, uint8_t wait)
{
    uint32_t *const p = from_kind > 15 || to_kind > 15 ? NULL : pm4_take(b, 7);
    if (!p)
        return NULL;
    p[0] = pm4_head(0x50, 6);
    p[1] = (engine & 1u) | (from_cache & 3u) << 13 | (to_kind & 3) << 20 | (to_cache & 3) << 25 | (from_kind & 3) << 29 | (uint32_t)wait << 31;
    p[2] = (uint32_t)from, p[3] = (uint32_t)(from >> 32), p[4] = (uint32_t)to, p[5] = (uint32_t)(to >> 32);
    p[6] = (size & 0x3FFFFFF) | (to_kind & 4) << 25 | (to_kind & 8) << 26 | (from_kind & 4) << 24 | (from_kind & 8) << 25 | (raw & 1u) << 30 | (uint32_t)unconfirmed << 31;
    return p;
}
/* Fills memory with a 16 byte pattern. The console's library runs a shader of its own for it; the command processor does it
 * here, before anything that follows. */
static PS_CALL uint32_t *agc_fill(pm4_buffer *b, uint64_t to, const uint32_t pattern[4], uint64_t size)
{
    const bool same = pattern[0] == pattern[1] && pattern[0] == pattern[2] && pattern[0] == pattern[3];
    if (!same || size > 0x1FFFFE0 || (size | to) & 3)
        return NULL;
    uint32_t *const p = pm4_take(b, 7);
    if (p) { /* DMA_DATA: the word itself as the source, through the L2 cache, and wait for it */
        p[0] = pm4_head(0x50, 6), p[1] = 1u << 31 | 2u << 29 | 3u << 20;
        p[2] = pattern[0], p[3] = 0, p[4] = (uint32_t)to, p[5] = (uint32_t)(to >> 32), p[6] = (uint32_t)size;
    }
    return p;
}

/* A compiled shader's header comes with offsets from its own fields; they become addresses, and its table of registers
 * gets the place of its code. */
static inline void agc_offset(uint8_t *field)
{
    uint64_t v;
    memcpy(&v, field, 8);
    if (v)
        v += (uint64_t)(uintptr_t)field, memcpy(field, &v, 8);
}
static PS_CALL int agc_shader(uint64_t *out, uint8_t *head, uint64_t code)
{
    uint32_t w[2];
    uint64_t had, v;
    memcpy(w, head, 8), memcpy(&had, head + 0x10, 8);
    if (w[0] != 0x34333231u || w[1] != 0x18 || code & 0xFF)
        return (int)0x8A6C0003;
    if (!had) {
        static const uint8_t own[] = {0x08, 0x28, 0x18, 0x20, 0x30, 0x38};
        for (size_t i = 0; i < sizeof own; i++)
            agc_offset(head + own[i]);
        memcpy(&v, head + 8, 8); /* what the shader's inputs are, a table of its own */
        if (v)
            for (int i = 0; i < 5; i++)
                agc_offset((uint8_t *)(uintptr_t)v + 8 * i);
        memcpy(head + 0x10, &code, 8);
        uint8_t *table;
        memcpy(&table, head + 0x20, 8);
        int i = 0;
        for (; i < head[0x5C]; i++, table += 8) {
            memcpy(w, table, 8);
            if (w[0] == 0x20C) { /* COMPUTE_PGM_LO, and _HI after it */
                const uint64_t at = ((uint64_t)w[1] << 8) + code;
                w[1] = (uint32_t)(at >> 8), memcpy(table + 4, &w[1], 4);
                table[12] = (uint8_t)(table[12] + (at >> 40));
                break;
            }
        }
        if (i == head[0x5C])
            return (int)0x8A6C0005;
    }
    v = (uint64_t)(uintptr_t)head, memcpy(out, &v, 8);
    return 0;
}

#endif
