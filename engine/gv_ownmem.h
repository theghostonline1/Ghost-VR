/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * Let a Windows program read and write its own memory through a handle it opened on itself.
 *
 * Wine's ntdll copies the bytes itself for GetCurrentProcess() (-1) and asks the server for every other handle. The
 * server then uses ptrace, which a PS5 program may not use on itself (prospero-win's pw_compat_no_ptrace: EPERM), so
 * ReadProcessMemory on OpenProcess(own id) always failed. EnumProcessModules, GetModuleBaseName, Toolhelp's module
 * list and dbghelp all go through it, and so does .NET's and Mono's Process.ProcessName: GizmoVR (report 537) asks for
 * its own name as it starts, got "Process has exited or is inaccessible", and stayed black after its logo.
 *
 * ReadProcessMemory and WriteProcessMemory in kernelbase.dll now turn a handle whose process is the caller's own into
 * -1 first. Works on any build (found through the export table, checked byte for byte, placed in the zeroes after the
 * code), so it needs no kernelbase.dll of ours per kit. Pure: an image in memory, no files.
 */
#ifndef GV_OWNMEM_H
#define GV_OWNMEM_H
#include <stdint.h>
#include <string.h>

enum { GV_OWNMEM_OK = 0, GV_OWNMEM_DONE, GV_OWNMEM_NOT_PE, GV_OWNMEM_NO_EXPORT, GV_OWNMEM_OTHER_CODE, GV_OWNMEM_NO_ROOM };

typedef struct {
    uint8_t *d;
    size_t n, sections;
    unsigned count;
    int x64;
} gv_om_pe;

static uint16_t gv_om16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t gv_om32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static void gv_om_put32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }

/* File offset of `rva` with `need` bytes behind it in the file, or 0. */
static size_t gv_om_off(const gv_om_pe *pe, uint32_t rva, size_t need) {
    for (unsigned i = 0; i < pe->count; i++) {
        const uint8_t *s = pe->d + pe->sections + i * 40;
        const uint32_t va = gv_om32(s + 12), raw_size = gv_om32(s + 16), raw = gv_om32(s + 20);
        if (rva < va || rva - va >= raw_size) continue;
        const size_t at = (size_t)raw + (rva - va);
        return need <= raw_size - (rva - va) && at + need <= pe->n ? at : 0;
    }
    return 0;
}

static uint32_t gv_om_export(const gv_om_pe *pe, uint32_t dir, const char *name) {
    const size_t e = gv_om_off(pe, dir, 40), length = strlen(name) + 1;
    if (!e) return 0;
    const uint32_t funcs = gv_om32(pe->d + e + 20), names = gv_om32(pe->d + e + 24);
    for (uint32_t i = 0; i < names && i < 65536; i++) {
        const size_t slot = gv_om_off(pe, gv_om32(pe->d + e + 32) + 4 * i, 4);
        const size_t text = slot ? gv_om_off(pe, gv_om32(pe->d + slot), length) : 0;
        if (!text || memcmp(pe->d + text, name, length)) continue;
        const size_t ord = gv_om_off(pe, gv_om32(pe->d + e + 36) + 2 * i, 2);
        const uint32_t index = ord ? gv_om16(pe->d + ord) : funcs;
        const size_t func = index < funcs ? gv_om_off(pe, gv_om32(pe->d + e + 28) + 4 * index, 4) : 0;
        return func ? gv_om32(pe->d + func) : 0;
    }
    return 0;
}

/* One call or jump from `at` (an RVA) to `to`, five bytes. */
static size_t gv_om_branch(uint8_t *out, uint8_t op, uint32_t at, uint32_t to) {
    out[0] = op;
    gv_om_put32(out + 1, to - (at + 5));
    return 5;
}

static int gv_ownmem(uint8_t *d, size_t n) {
    static const uint8_t entry64[] = {0x48, 0x8d, 0xa4, 0x24, 0, 0, 0, 0};   /* lea 0(%rsp),%rsp: Wine's hot patch place */
    static const uint8_t entry32[] = {0x8b, 0xff, 0x55, 0x8b, 0xec};         /* mov %edi,%edi; push %ebp; mov %esp,%ebp */
    static const uint8_t own64[] = {
        0x48, 0x83, 0xf9, 0xff, 0x74, 0x27,               /* cmp $-1,%rcx; je ret */
        0x41, 0x51, 0x41, 0x50, 0x52, 0x51,               /* push %r9, %r8, %rdx, %rcx */
        0x48, 0x83, 0xec, 0x20, 0xe8, 0, 0, 0, 0,         /* sub $32,%rsp; call GetProcessId */
        0x48, 0x83, 0xc4, 0x20, 0x59, 0x5a, 0x41, 0x58, 0x41, 0x59,
        0x65, 0x3b, 0x04, 0x25, 0x40, 0, 0, 0,            /* cmp %gs:0x40,%eax: the TEB's own process id */
        0x75, 0x04, 0x48, 0x83, 0xc9, 0xff, 0xc3};        /* jne ret; or $-1,%rcx; ret */
    static const uint8_t own32[] = {
        0x83, 0x7c, 0x24, 0x08, 0xff, 0x74, 0x17,         /* cmpl $-1,8(%esp); je ret */
        0xff, 0x74, 0x24, 0x08, 0xe8, 0, 0, 0, 0,         /* pushl 8(%esp); call GetProcessId (stdcall) */
        0x64, 0x3b, 0x05, 0x20, 0, 0, 0,                  /* cmp %fs:0x20,%eax */
        0x75, 0x05, 0x83, 0x4c, 0x24, 0x08, 0xff, 0xc3};  /* jne ret; orl $-1,8(%esp); ret */
    static const char *const names[] = {"ReadProcessMemory", "WriteProcessMemory"};

    if (n < 0x200 || d[0] != 'M' || d[1] != 'Z') return GV_OWNMEM_NOT_PE;
    const size_t pe_at = gv_om32(d + 0x3c);
    if (pe_at > n || n - pe_at < 0x120 || memcmp(d + pe_at, "PE\0\0", 4)) return GV_OWNMEM_NOT_PE;
    const unsigned magic = gv_om16(d + pe_at + 24);
    gv_om_pe pe = {.d = d, .n = n, .count = gv_om16(d + pe_at + 6), .x64 = magic == 0x20b};
    pe.sections = pe_at + 24 + gv_om16(d + pe_at + 20);
    if ((magic != 0x20b && magic != 0x10b) || !pe.count || pe.sections + pe.count * 40u > n) return GV_OWNMEM_NOT_PE;
    const uint32_t dir = gv_om32(d + pe_at + 24 + (pe.x64 ? 112 : 96));
    const uint8_t *entry = pe.x64 ? entry64 : entry32, *own = pe.x64 ? own64 : own32;
    const size_t entry_size = pe.x64 ? sizeof entry64 : sizeof entry32, own_size = pe.x64 ? sizeof own64 : sizeof own32;
    const size_t call_at = pe.x64 ? 16 : 11, tail = pe.x64 ? 0 : 3;   /* 32-bit: the push and mov we stood on */

    const uint32_t id = gv_om_export(&pe, dir, "GetProcessId");
    uint32_t func[2];
    size_t at[2];
    int done = 0;
    for (int i = 0; i < 2; i++) {
        func[i] = gv_om_export(&pe, dir, names[i]);
        at[i] = func[i] ? gv_om_off(&pe, func[i], entry_size) : 0;
        if (!id || !at[i]) return GV_OWNMEM_NO_EXPORT;
        if (!memcmp(d + at[i], entry, entry_size)) continue;
        /* ours: a jump to a call of the check above */
        const uint32_t stub = func[i] + 5 + gv_om32(d + at[i] + 1);
        const size_t s = d[at[i]] == 0xe9 ? gv_om_off(&pe, stub, 5) : 0;
        const size_t o = s && d[s] == 0xe8 ? gv_om_off(&pe, stub + 5 + gv_om32(d + s + 1), own_size) : 0;
        if (!o || memcmp(d + o, own, call_at + 1)) return GV_OWNMEM_OTHER_CODE;
        done++;
    }
    if (done == 2) return GV_OWNMEM_DONE;
    if (done) return GV_OWNMEM_OTHER_CODE;

    uint8_t *text = NULL;
    for (unsigned i = 0; i < pe.count; i++) {
        uint8_t *s = d + pe.sections + i * 40;
        if (func[0] >= gv_om32(s + 12) && func[0] - gv_om32(s + 12) < gv_om32(s + 8)) text = s;
    }
    if (!text) return GV_OWNMEM_OTHER_CODE;
    const uint32_t cave = gv_om32(text + 12) + gv_om32(text + 8);
    const size_t stub_size = 10 + tail, size = own_size + 2 * stub_size, room = gv_om_off(&pe, cave, size);
    if (!room) return GV_OWNMEM_NO_ROOM;
    for (size_t i = 0; i < size; i++) if (d[room + i]) return GV_OWNMEM_NO_ROOM;

    memcpy(d + room, own, own_size);
    gv_om_branch(d + room + call_at, 0xe8, (uint32_t)(cave + call_at), id);
    for (int i = 0; i < 2; i++) {
        const uint32_t stub = (uint32_t)(cave + own_size + i * stub_size);
        uint8_t *out = d + room + own_size + i * stub_size;
        size_t used = gv_om_branch(out, 0xe8, stub, cave);
        memcpy(out + used, entry32 + 2, tail);
        used += tail;
        gv_om_branch(out + used, 0xe9, (uint32_t)(stub + used), (uint32_t)(func[i] + entry_size));
        gv_om_branch(d + at[i], 0xe9, func[i], stub);
        memset(d + at[i] + 5, 0x90, entry_size - 5);
    }
    gv_om_put32(text + 8, gv_om32(text + 8) + (uint32_t)size);
    return GV_OWNMEM_OK;
}

static const char *gv_ownmem_why(int code) {
    switch (code) {
        case GV_OWNMEM_OK: return "patched";
        case GV_OWNMEM_DONE: return "already patched";
        case GV_OWNMEM_NOT_PE: return "not a Windows DLL";
        case GV_OWNMEM_NO_EXPORT: return "no ReadProcessMemory, WriteProcessMemory or GetProcessId in it";
        case GV_OWNMEM_OTHER_CODE: return "its functions start another way";
        case GV_OWNMEM_NO_ROOM: return "no room after its code";
    }
    return "unknown";
}
#endif
