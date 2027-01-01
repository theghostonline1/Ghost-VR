/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * psmod.h: puts a decrypted PS5 module (.prx) into memory and links it to functions of ours. For QSSR's library, which the
 * system's own loader refuses: it is built for a newer system software than most consoles have, and a dump of it isn't
 * signed. Nothing of the module is changed on disk. Takes a plain ELF and a fake-signed SELF (its segments are plain);
 * refuses one that is still encrypted. The caller gives the memory and its protections, so the same code runs on the
 * console and, under Rosetta, in the Mac's tests. */
#ifndef PSMOD_H
#define PSMOD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

enum { PSMOD_SEGMENTS = 12, PSMOD_NID = 11 };
typedef struct {
    const uint8_t *file;
    size_t size;
    const char *why; /* what is wrong with it */
    /* its parts, from psmod_open */
    struct { uint64_t va, at, in_file, in_memory; uint32_t flags; } seg[PSMOD_SEGMENTS];
    int segments;
    uint64_t span, dynamic, dynamic_size;
    /* where it is, from psmod_place */
    uint8_t *base;
    const char *strings;
    const uint8_t *symbols;
    uint32_t symbol_count;
    uint64_t rela, rela_size, jmprel, jmprel_size, strings_size, start;
} psmod;

/* an import's address by its 11 letter hash; 0 leaves the module without it */
typedef uint64_t (*psmod_find)(void *context, const char nid[PSMOD_NID]);

static inline uint16_t psmod_u16(const uint8_t *p) { uint16_t v; memcpy(&v, p, 2); return v; }
static inline uint32_t psmod_u32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static inline uint64_t psmod_u64(const uint8_t *p) { uint64_t v; memcpy(&v, p, 8); return v; }
static inline bool psmod_bad(psmod *m, const char *why) { m->why = why; return false; }

/* Reads the headers. `file` must stay until psmod_place. */
static inline bool psmod_open(psmod *m, const uint8_t *file, size_t size)
{
    memset(m, 0, sizeof *m);
    m->file = file, m->size = size;
    if (size < 0x200)
        return psmod_bad(m, "too short");
    size_t elf = 0;
    int entries = 0;
    const uint32_t magic = psmod_u32(file);
    if (magic == 0x1D3D154Fu || magic == 0xEEF51454u) { /* SELF: 32 bytes, its entries (32 bytes each), then the ELF's headers */
        entries = psmod_u16(file + 0x18);
        elf = 0x20 + (size_t)entries * 0x20;
        if (elf + 0x40 > size)
            return psmod_bad(m, "cut off");
    }
    const uint8_t *e = file + elf;
    if (psmod_u32(e) != 0x464C457Fu)
        return psmod_bad(m, "not a PS5 module");
    if (e[4] != 2 || psmod_u16(e + 18) != 62)
        return psmod_bad(m, "not a 64-bit x86 module");
    const uint64_t ph = psmod_u64(e + 32);
    const int n = psmod_u16(e + 56);
    if (psmod_u16(e + 54) != 56 || ph > size || elf + ph + (uint64_t)n * 56 > size)
        return psmod_bad(m, "cut off");
    for (int i = 0; i < n; i++) {
        const uint8_t *p = e + ph + 56 * (size_t)i;
        const uint32_t type = psmod_u32(p);
        const uint64_t va = psmod_u64(p + 16), in_file = psmod_u64(p + 32), in_memory = psmod_u64(p + 40);
        if (type == 2)
            m->dynamic = va, m->dynamic_size = in_file;
        if (type != 1)
            continue;
        uint64_t at = psmod_u64(p + 8);
        if (entries) { /* the entry with the segment's bytes: "blocked", with the segment's number */
            int k = 0;
            for (; k < entries; k++) {
                const uint64_t props = psmod_u64(file + 0x20 + 0x20 * (size_t)k);
                if (!(props & 0x800) || (int)(props >> 20 & 0xFFF) != i)
                    continue;
                if (props & 0xA)
                    return psmod_bad(m, props & 2 ? "still encrypted: it has to come from a decrypted dump" : "compressed");
                at = psmod_u64(file + 0x20 + 0x20 * (size_t)k + 8);
                break;
            }
            if (k == entries && in_file)
                return psmod_bad(m, "a part of it is missing");
        }
        if (m->segments == PSMOD_SEGMENTS)
            return psmod_bad(m, "too many parts");
        if (at > size || in_file > size - at || in_memory < in_file || va > (64u << 20) || in_memory > (64u << 20))
            return psmod_bad(m, "cut off");
        m->seg[m->segments].va = va, m->seg[m->segments].at = at, m->seg[m->segments].in_file = in_file;
        m->seg[m->segments].in_memory = in_memory, m->seg[m->segments++].flags = psmod_u32(p + 4);
        if (va + in_memory > m->span)
            m->span = va + in_memory;
    }
    if (!m->segments || !m->dynamic || !m->dynamic_size)
        return psmod_bad(m, "not a module");
    m->span = (m->span + 0xFFFF) & ~UINT64_C(0xFFFF);
    return true;
}

static inline bool psmod_in(const psmod *m, uint64_t at, uint64_t size) { return at <= m->span && size <= m->span - at; }

/* Copies it to `base` (m->span bytes, writable, zeroes) and finds its tables. */
static inline bool psmod_place(psmod *m, uint8_t *base)
{
    m->base = base;
    for (int i = 0; i < m->segments; i++)
        memcpy(base + m->seg[i].va, m->file + m->seg[i].at, m->seg[i].in_file);
    uint64_t hash = 0, strings = 0, symbols = 0;
    if (!psmod_in(m, m->dynamic, m->dynamic_size))
        return psmod_bad(m, "no tables");
    for (uint64_t at = 0; at + 16 <= m->dynamic_size; at += 16) {
        const uint64_t tag = psmod_u64(base + m->dynamic + at), v = psmod_u64(base + m->dynamic + at + 8);
        if (!tag)
            break;
        switch (tag) {
        case 2: m->jmprel_size = v; break;
        case 4: hash = v; break;
        case 5: strings = v; break;
        case 6: symbols = v; break;
        case 7: m->rela = v; break;
        case 8: m->rela_size = v; break;
        case 10: m->strings_size = v; break;
        case 12: m->start = v; break;
        case 23: m->jmprel = v; break;
        }
    }
    if (!hash || !strings || !symbols || !psmod_in(m, hash, 8) || !psmod_in(m, strings, m->strings_size))
        return psmod_bad(m, "no tables");
    m->symbol_count = psmod_u32(base + hash + 4);
    if (!psmod_in(m, symbols, (uint64_t)m->symbol_count * 24) || !psmod_in(m, m->rela, m->rela_size) ||
        !psmod_in(m, m->jmprel, m->jmprel_size))
        return psmod_bad(m, "no tables");
    m->strings = (const char *)base + strings, m->symbols = base + symbols;
    return true;
}

static inline const char *psmod_name(const psmod *m, const uint8_t *symbol)
{
    const uint32_t at = psmod_u32(symbol);
    return at + (uint64_t)PSMOD_NID < m->strings_size ? m->strings + at : "";
}

/* One of its own functions, by hash */
static inline void *psmod_export(const psmod *m, const char *nid)
{
    for (uint32_t i = 1; i < m->symbol_count; i++) {
        const uint8_t *s = m->symbols + 24 * (size_t)i;
        if (psmod_u16(s + 6) && !strncmp(psmod_name(m, s), nid, PSMOD_NID))
            return m->base + psmod_u64(s + 8);
    }
    return NULL;
}

/* Its relocations: to itself, and to what `find` has for its imports */
static inline bool psmod_link(psmod *m, psmod_find find, void *context)
{
    for (int k = 0; k < 2; k++) {
        const uint64_t at = k ? m->jmprel : m->rela, size = k ? m->jmprel_size : m->rela_size;
        for (uint64_t i = 0; i + 24 <= size; i += 24) {
            const uint8_t *r = m->base + at + i;
            const uint64_t to = psmod_u64(r), info = psmod_u64(r + 8), add = psmod_u64(r + 16);
            const uint32_t type = (uint32_t)info, symbol = (uint32_t)(info >> 32);
            if (!psmod_in(m, to, 8) || symbol >= m->symbol_count)
                return psmod_bad(m, "bad relocations");
            uint64_t v = 0;
            switch (type) {
            case 0: continue;
            case 8: v = (uint64_t)(uintptr_t)m->base + add; break;
            case 1: case 6: case 7: {
                const uint8_t *s = m->symbols + 24 * (size_t)symbol;
                v = psmod_u16(s + 6) ? (uint64_t)(uintptr_t)m->base + psmod_u64(s + 8) : find(context, psmod_name(m, s));
                v += type == 1 ? add : 0;
                break;
            }
            case 16: v = 1; break; /* its thread-local block's number: it has none */
            default: return psmod_bad(m, "relocations of an unknown kind");
            }
            memcpy(m->base + to, &v, 8);
        }
    }
    return true;
}

#endif
