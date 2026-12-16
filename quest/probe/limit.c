/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * For tests only: the address space a console tile has, on a PC. Nothing above 1 TiB can be reserved there, the
 * shared Wine's DLLs sit at 0x8FFE730000, and what is left for large reservations is one gap of 511.95 GiB (measured
 * on the console 11-08, venture_patch.py). In a test copy of the package this stands in for ghostvr_jitmap.dll (run.sh
 * LIMIT=1): the program's large reservations only get that gap, then it loads the real shim, whose calls go through it
 * too. Each one is written to limit.log. */
#include <windows.h>
#include <stdio.h>
#define LO 0x1001210000ULL
#define HI 0x8FFE730000ULL
#define LARGE (1ULL << 30)

static LPVOID (WINAPI *real_alloc)(LPVOID, SIZE_T, DWORD, DWORD);
__declspec(dllexport) unsigned ghostvr_jitmap_sections(void) { return 0; }

static LPVOID WINAPI limited(LPVOID at, SIZE_T size, DWORD type, DWORD protect)
{
    ULONGLONG want = (ULONGLONG)at, best = 0, p;
    MEMORY_BASIC_INFORMATION m;
    LPVOID got = NULL;
    FILE *log;

    if (!(type & MEM_RESERVE) || size < LARGE) return real_alloc(at, size, type, protect);
    if (want) {
        if (want >= LO && want + size <= HI) got = real_alloc(at, size, type, protect);
        else SetLastError(ERROR_INVALID_ADDRESS);
    } else {
        for (p = LO; p < HI && VirtualQuery((void *)p, &m, sizeof m); p = (ULONGLONG)m.BaseAddress + m.RegionSize) {
            ULONGLONG from = (p + 0xffff) & ~0xffffULL, to = (ULONGLONG)m.BaseAddress + m.RegionSize;
            if (to > HI) to = HI;
            if (m.State != MEM_FREE || to < from || to - from < size) continue;
            best = type & MEM_TOP_DOWN ? (to - size) & ~0xffffULL : from;
            if (!(type & MEM_TOP_DOWN)) break;
        }
        if (best) got = real_alloc((void *)best, size, type, protect);
        else SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    }
    log = fopen("limit.log", "a");
    if (log) { fprintf(log, "%llu MiB at %p -> %p\n", (ULONGLONG)size >> 20, at, got); fclose(log); }
    return got;
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved)
{
    BYTE *exe = (BYTE *)GetModuleHandleW(NULL);
    IMAGE_NT_HEADERS64 *nt = (IMAGE_NT_HEADERS64 *)(exe + ((IMAGE_DOS_HEADER *)exe)->e_lfanew);
    IMAGE_IMPORT_DESCRIPTOR *d = (IMAGE_IMPORT_DESCRIPTOR *)(exe + nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress);
    if (reason != DLL_PROCESS_ATTACH) return TRUE;
    for (; d->Name; d++) {
        IMAGE_THUNK_DATA64 *n = (IMAGE_THUNK_DATA64 *)(exe + (d->OriginalFirstThunk ? d->OriginalFirstThunk : d->FirstThunk)), *f = (IMAGE_THUNK_DATA64 *)(exe + d->FirstThunk);
        for (; n->u1.AddressOfData; n++, f++) {
            DWORD old;
            if (IMAGE_SNAP_BY_ORDINAL64(n->u1.Ordinal) || lstrcmpA((const char *)((IMAGE_IMPORT_BY_NAME *)(exe + n->u1.AddressOfData))->Name, "VirtualAlloc")) continue;
            real_alloc = (void *)f->u1.Function;
            VirtualProtect(&f->u1.Function, 8, PAGE_READWRITE, &old);
            f->u1.Function = (ULONGLONG)limited;
            VirtualProtect(&f->u1.Function, 8, old, &old);
        }
    }
    return real_alloc && LoadLibraryA("ghostvr_jitmap_real.dll") != NULL;
}
