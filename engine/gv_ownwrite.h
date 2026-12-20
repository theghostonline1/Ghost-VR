/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * Let a Windows program write its own memory with WriteProcessMemory.
 *
 * Wine's ntdll reads a program's own memory itself (NtReadVirtualMemory on GetCurrentProcess()), but asks the server for
 * every write, its own too. The server then uses ptrace, which a PS5 program may not use on itself (gv_ownmem.h), so every
 * WriteProcessMemory failed there. Hook libraries patch functions with it: mod loaders, injectors, VR mods. prospero-win's
 * kit 0.42 answers it in ntdll.prx (its patch 1049); this does the same in the kits we ship, in kernelbase.dll.
 *
 * A write to yourself is a read from yourself with both addresses swapped, and that one runs in the program: the two calls
 * of NtWriteVirtualMemory in WriteProcessMemory now go through a few bytes after the code, which turn a call for -1 into
 * NtReadVirtualMemory(-1, from, to). ntdll checks that `to` can be written, as before, and WriteProcessMemory has already
 * opened a page that only runs. Another process's memory goes to the server as ever. gv_ownmem.h turns a program's real
 * handle on itself into -1 first. Pure: an image in memory, no files.
 */
#ifndef GV_OWNWRITE_H
#define GV_OWNWRITE_H
#include "gv_ownmem.h"

enum { GV_OWNWRITE_REACH = 0x400 };   /* WriteProcessMemory's calls lie within 0x1c0 of its start in every kit */

/* The slot ntdll.dll's `name` is called through, as an RVA, or 0. */
static uint32_t gv_ow_slot(const gv_om_pe *pe, uint32_t dir, const char *name) {
    const size_t step = pe->x64 ? 8 : 4, length = strlen(name) + 1;
    for (uint32_t k = 0; dir && k < 256; k++) {
        const size_t e = gv_om_off(pe, dir + 20 * k, 20);
        if (!e || !gv_om32(pe->d + e + 12)) return 0;
        const size_t dll = gv_om_off(pe, gv_om32(pe->d + e + 12), 10);
        if (!dll || memcmp(pe->d + dll, "ntdll.dll", 10)) continue;
        const uint32_t names = gv_om32(pe->d + e) ? gv_om32(pe->d + e) : gv_om32(pe->d + e + 16);
        for (uint32_t i = 0; i < 4096; i++) {
            const size_t at = gv_om_off(pe, names + (uint32_t)(i * step), step);
            if (!at) return 0;
            const uint32_t low = gv_om32(pe->d + at), high = pe->x64 ? gv_om32(pe->d + at + 4) : low & 0x80000000u;
            if (!low && !high) break;
            const size_t text = high ? 0 : gv_om_off(pe, low + 2, length);
            if (text && !memcmp(pe->d + text, name, length)) return gv_om32(pe->d + e + 16) + (uint32_t)(i * step);
        }
    }
    return 0;
}

/* The relocation of the four bytes at `rva` goes (type 0 is skipped): what stood there was an address, now it's a distance. */
static int gv_ow_unrelocate(gv_om_pe *pe, uint32_t dir, uint32_t size, uint32_t rva) {
    for (uint32_t done = 0; done + 8 <= size;) {
        const size_t b = gv_om_off(pe, dir + done, 8);
        const uint32_t page = b ? gv_om32(pe->d + b) : 0, bytes = b ? gv_om32(pe->d + b + 4) : 0;
        if (bytes < 8 || !gv_om_off(pe, dir + done, bytes)) return 0;
        for (uint32_t i = 8; page == (rva & ~0xfffu) && i + 2 <= bytes; i += 2)
            if (gv_om16(pe->d + b + i) == (0x3000 | (rva & 0xfff))) {
                pe->d[b + i] = pe->d[b + i + 1] = 0;
                return 1;
            }
        done += bytes;
    }
    return 0;
}

static int gv_ownwrite(uint8_t *d, size_t n) {
    static const uint8_t code64[] = {
        0x48, 0x83, 0xf9, 0xff, 0x75, 0x09,               /* cmp $-1,%rcx; jne 1f */
        0x49, 0x87, 0xd0,                                 /* xchg %rdx,%r8 */
        0xff, 0x25, 0, 0, 0, 0,                           /* jmp *NtReadVirtualMemory */
        0xff, 0x25, 0, 0, 0, 0};                          /* 1: jmp *NtWriteVirtualMemory */
    static const uint8_t code32[] = {
        0x83, 0x7c, 0x24, 0x04, 0xff, 0x75, 0x18,         /* cmpl $-1,4(%esp); jne 1f */
        0x8b, 0x44, 0x24, 0x08, 0x87, 0x44, 0x24, 0x0c, 0x89, 0x44, 0x24, 0x08,   /* the two addresses change places */
        0xe8, 0, 0, 0, 0, 0x58, 0xff, 0xa0, 0, 0, 0, 0,   /* call .+5; pop %eax; jmp *NtReadVirtualMemory-.(%eax) */
        0xe8, 0, 0, 0, 0, 0x58, 0xff, 0xa0, 0, 0, 0, 0};  /* 1: the same for NtWriteVirtualMemory */

    if (n < 0x200 || d[0] != 'M' || d[1] != 'Z') return GV_OWNMEM_NOT_PE;
    const size_t pe_at = gv_om32(d + 0x3c);
    if (pe_at > n || n - pe_at < 0x120 || memcmp(d + pe_at, "PE\0\0", 4)) return GV_OWNMEM_NOT_PE;
    const unsigned magic = gv_om16(d + pe_at + 24);
    gv_om_pe pe = {.d = d, .n = n, .count = gv_om16(d + pe_at + 6), .x64 = magic == 0x20b};
    pe.sections = pe_at + 24 + gv_om16(d + pe_at + 20);
    if ((magic != 0x20b && magic != 0x10b) || !pe.count || pe.sections + pe.count * 40u > n) return GV_OWNMEM_NOT_PE;
    const uint8_t *dirs = d + pe_at + 24 + (pe.x64 ? 112 : 96), *code = pe.x64 ? code64 : code32;
    const size_t size = pe.x64 ? sizeof code64 : sizeof code32;
    const uint32_t base = gv_om32(d + pe_at + 24 + 28);   /* 32-bit only */
    const uint32_t func = gv_om_export(&pe, gv_om32(dirs), "WriteProcessMemory");
    const uint32_t slot[2] = {gv_ow_slot(&pe, gv_om32(dirs + 8), "NtReadVirtualMemory"), gv_ow_slot(&pe, gv_om32(dirs + 8), "NtWriteVirtualMemory")};
    const size_t body = func ? gv_om_off(&pe, func, GV_OWNWRITE_REACH) : 0;
    if (!body || !slot[0] || !slot[1]) return GV_OWNMEM_NO_EXPORT;
    uint8_t *text = NULL;
    for (unsigned i = 0; i < pe.count; i++) {
        uint8_t *s = d + pe.sections + i * 40;
        if (func >= gv_om32(s + 12) && func - gv_om32(s + 12) < gv_om32(s + 8)) text = s;
    }
    if (!text) return GV_OWNMEM_OTHER_CODE;

    uint32_t sites[8];
    unsigned found = 0;
    for (uint32_t i = 0; i + 6 <= GV_OWNWRITE_REACH; i++) {
        const uint8_t *p = d + body + i;
        if (p[0] == 0xe8 && p[5] == 0x90) {   /* ours already */
            const size_t to = gv_om_off(&pe, func + i + 5 + gv_om32(p + 1), size);
            if (to && !memcmp(d + to, code, pe.x64 ? 11 : 20)) return GV_OWNMEM_DONE;
        }
        if (p[0] != 0xff || p[1] != 0x15 || gv_om32(p + 2) != (pe.x64 ? slot[1] - (func + i + 6) : base + slot[1])) continue;
        if (found == 8) return GV_OWNMEM_OTHER_CODE;
        sites[found++] = func + i;
        i += 5;
    }
    if (!found) return GV_OWNMEM_OTHER_CODE;

    const uint32_t cave = gv_om32(text + 12) + gv_om32(text + 8);
    const size_t room = gv_om_off(&pe, cave, size);
    if (!room) return GV_OWNMEM_NO_ROOM;
    for (size_t i = 0; i < size; i++) if (d[room + i]) return GV_OWNMEM_NO_ROOM;
    memcpy(d + room, code, size);
    for (int i = 0; i < 2; i++) {
        if (pe.x64) gv_om_put32(d + room + 11 + 6 * i, slot[i] - (uint32_t)(cave + 15 + 6 * i));
        else gv_om_put32(d + room + 27 + 12 * i, slot[i] - (uint32_t)(cave + 24 + 12 * i));   /* eax: after the call */
    }
    for (unsigned k = 0; k < found; k++) {
        uint8_t *p = d + gv_om_off(&pe, sites[k], 6);
        if (!pe.x64 && !gv_ow_unrelocate(&pe, gv_om32(dirs + 40), gv_om32(dirs + 44), sites[k] + 2)) return GV_OWNMEM_OTHER_CODE;
        gv_om_branch(p, 0xe8, sites[k], cave);
        p[5] = 0x90;
    }
    gv_om_put32(text + 8, gv_om32(text + 8) + (uint32_t)size);
    return GV_OWNMEM_OK;
}

static const char *gv_ownwrite_why(int code) {
    switch (code) {
        case GV_OWNMEM_NO_EXPORT: return "no WriteProcessMemory or not the calls it needs";
        case GV_OWNMEM_OTHER_CODE: return "WriteProcessMemory is made another way";
        default: return gv_ownmem_why(code);
    }
}
#endif
