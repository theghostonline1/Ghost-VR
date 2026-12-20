/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * Keep code scanners out of the PS5's own modules.
 *
 * Wine's ntdll.dll enters its Unix half with `call *__wine_unix_call_dispatcher(%rip)`. UEVR and REFramework (both on
 * kananlib, exhaustive_decode) read a game's code and follow every call in it, also through such a pointer, after a
 * guarded read of where it leads. On Windows there is nothing past ntdll.dll. Here it leads into ntdll.prx, whose code
 * the PS5 maps for running only, and reading that isn't a fault a guard can catch: the kernel ends the game
 * (SYSTEM_XO_VIOLATION; RESIDENT EVIL 7 533, dinput8.dll reading ntdll.prx+0x2e528, the dispatcher's first byte, with
 * ntdll.dll+0x49cae, such a call, in hand).
 *
 * Every one of those calls now goes to a stub of ours that loads the pointer and jumps through a register, which no
 * scanner follows. r11 is free there: a call may lose it, and the dispatcher doesn't read it. 64-bit only, as those two
 * are. Works on any build like gv_ownmem.h. Pure: an image in memory, no files.
 */
#ifndef GV_UNIXCALL_H
#define GV_UNIXCALL_H
#include "gv_ownmem.h"

enum { GV_UNIXCALL_STUB = 10, GV_UNIXCALL_MAX = 256 };

static int gv_unixcall(uint8_t *d, size_t n) {
    if (n < 0x200 || d[0] != 'M' || d[1] != 'Z') return GV_OWNMEM_NOT_PE;
    const size_t pe_at = gv_om32(d + 0x3c);
    if (pe_at > n || n - pe_at < 0x120 || memcmp(d + pe_at, "PE\0\0", 4) || gv_om16(d + pe_at + 24) != 0x20b) return GV_OWNMEM_NOT_PE;
    gv_om_pe pe = {.d = d, .n = n, .count = gv_om16(d + pe_at + 6), .x64 = 1};
    pe.sections = pe_at + 24 + gv_om16(d + pe_at + 20);
    if (!pe.count || pe.sections + pe.count * 40u > n) return GV_OWNMEM_NOT_PE;
    const uint32_t pointer = gv_om_export(&pe, gv_om32(d + pe_at + 24 + 112), "__wine_unix_call_dispatcher");
    uint8_t *text = NULL;
    for (unsigned i = 0; i < pe.count && !text; i++) {
        uint8_t *s = d + pe.sections + i * 40;
        if (gv_om32(s + 36) & 0x20000000) text = s;   /* the first section that runs: .text */
    }
    if (!pointer || !text) return GV_OWNMEM_NO_EXPORT;
    const uint32_t va = gv_om32(text + 12), used = gv_om32(text + 8);
    const size_t code = gv_om_off(&pe, va, used);
    if (!code) return GV_OWNMEM_NOT_PE;

    /* call and jmp through the pointer: ff 15 / ff 25 and its distance from the next instruction. The four bytes of the
     * distance have to fit exactly, so other code isn't taken for one. */
    uint32_t sites[GV_UNIXCALL_MAX];
    unsigned found = 0;
    for (uint32_t i = 0; i + 6 <= used; i++) {
        const uint8_t *p = d + code + i;
        if (p[0] != 0xff || (p[1] != 0x15 && p[1] != 0x25) || va + i + 6 + gv_om32(p + 2) != pointer) continue;
        if (found == GV_UNIXCALL_MAX) return GV_OWNMEM_OTHER_CODE;
        sites[found++] = i;
        i += 5;
    }
    static const uint8_t jump[] = {0x41, 0xff, 0xe3};   /* jmp *%r11 */
    if (!found) {   /* ours ends the code: mov pointer(%rip),%r11; jmp *%r11 */
        const uint8_t *s = used >= GV_UNIXCALL_STUB ? d + code + used - GV_UNIXCALL_STUB : NULL;
        for (uint32_t back = 0; s && back < 256 && used >= GV_UNIXCALL_STUB + back; back++, s--)
            if (s[0] == 0x4c && s[1] == 0x8b && s[2] == 0x1d && !memcmp(s + 7, jump, 3)) return GV_OWNMEM_DONE;
        return GV_OWNMEM_OTHER_CODE;
    }

    const uint32_t cave = va + used;
    const size_t room = gv_om_off(&pe, cave, GV_UNIXCALL_STUB);
    if (!room) return GV_OWNMEM_NO_ROOM;
    for (size_t i = 0; i < GV_UNIXCALL_STUB; i++) if (d[room + i]) return GV_OWNMEM_NO_ROOM;
    d[room] = 0x4c; d[room + 1] = 0x8b; d[room + 2] = 0x1d;   /* mov pointer(%rip),%r11 */
    gv_om_put32(d + room + 3, pointer - (cave + 7));
    memcpy(d + room + 7, jump, 3);
    for (unsigned k = 0; k < found; k++) {
        uint8_t *p = d + code + sites[k];
        const uint8_t op = p[1] == 0x15 ? 0xe8 : 0xe9;
        gv_om_branch(p, op, va + sites[k], cave);
        p[5] = 0x90;   /* the sixth byte: a nop after the call */
    }
    gv_om_put32(text + 8, used + GV_UNIXCALL_STUB);
    return GV_OWNMEM_OK;
}

static const char *gv_unixcall_why(int code) {
    switch (code) {
        case GV_OWNMEM_NO_EXPORT: return "no __wine_unix_call_dispatcher in it";
        case GV_OWNMEM_OTHER_CODE: return "its calls are made another way";
        default: return gv_ownmem_why(code);
    }
}
#endif
