// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
/*
 * What holds the game process's own memory, in the log, for every game whatever it draws with (HL:A 744).
 *
 * On the console Wine keeps a game's memory in direct memory, which PS5XR's census can only name 'anon' (744: 'anon' prot
 * 0x3 5410 MB in 95025 mappings, Wine's dmem peak 6.67 GB beside 5.3 GB of graphics memory), and the texture tally
 * (texfit.h) sees Direct3D 11's textures alone. Wine knows what each piece is: the game's private allocations, files
 * mapped into memory, modules. When the console's largest free block first falls under 3 GB, 1 GB and 256 MB (PS5XR's
 * xrMemoryLeftPS5XR; asked as frames end and as a Direct3D 11 game makes textures), one walk of the address space
 * (VirtualQuery) writes three lines:
 *   memory of the game's process with 980 MB of the console's left: 6013 MB committed: private 5402 MB in 3120
 *     allocations (12 MB of it executable), files mapped 488 MB in 31 views, modules 123 MB in 84; reserved, not
 *     committed 9216 MB (12210 regions walked in 40 ms)
 *   memory of the game's process, the largest private allocations: 1762 MB at 0x2fc000000 read/write; ...
 *   memory of the game's process, the largest files mapped: pak01_dir.vpk 400 MB read-only; ...
 * An allocation is what one VirtualAlloc or MapViewOfFile made (one AllocationBase), its committed part counted. The walk
 * runs on a thread of its own, at most 1.5 s (~5 us a region under the Mac's Wine), and holds the DLL until it ends.
 * The includer gives: void memnote_log(const char *format, ...).
 */
#ifndef MEMNOTE_H
#define MEMNOTE_H
#include <windows.h>
#include <stdio.h>
#include <string.h>

#ifndef memnote_log
static void memnote_log(const char *format, ...);
#endif

#define MEMNOTE_TOP 6
struct memnote_alloc { ULONG_PTR base; UINT64 bytes; DWORD prot; };
struct memnote_sum
{
    UINT64 priv, mapped, image, reserved, exec;
    UINT npriv, nmapped, nimage, regions;
    struct memnote_alloc top_priv[MEMNOTE_TOP], top_map[MEMNOTE_TOP];
    BOOL stopped;
    DWORD ms;
};

static const char *memnote_prot(DWORD p)
{
    return p & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY) ? "executable" :
           p & (PAGE_READWRITE | PAGE_WRITECOPY) ? "read/write" : p & PAGE_READONLY ? "read-only" : "no access";
}

/* the largest first; a smaller one than all MEMNOTE_TOP isn't kept */
static void memnote_keep(struct memnote_alloc *top, const struct memnote_alloc *a)
{
    int i = MEMNOTE_TOP - 1;
    if (a->bytes <= top[i].bytes) return;
    for (; i > 0 && top[i - 1].bytes < a->bytes; i--) top[i] = top[i - 1];
    top[i] = *a;
}

static void memnote_end(struct memnote_sum *s, const struct memnote_alloc *a, DWORD type)
{
    if (!a->bytes) return;
    if (type == MEM_PRIVATE) s->priv += a->bytes, s->npriv++, memnote_keep(s->top_priv, a);
    else if (type == MEM_MAPPED) s->mapped += a->bytes, s->nmapped++, memnote_keep(s->top_map, a);
    else if (type == MEM_IMAGE) s->image += a->bytes, s->nimage++;
}

/* One pass over the address space, at most cap_ms */
static void memnote_walk(struct memnote_sum *s, DWORD cap_ms)
{
    SYSTEM_INFO si;
    ULONG_PTR p, end;
    struct memnote_alloc cur = {0, 0, 0};
    DWORD type = 0;
    const ULONGLONG t0 = GetTickCount64();
    memset(s, 0, sizeof *s);
    GetSystemInfo(&si);
    p = (ULONG_PTR)si.lpMinimumApplicationAddress, end = (ULONG_PTR)si.lpMaximumApplicationAddress;
    while (p < end)
    {
        MEMORY_BASIC_INFORMATION m;
        if (VirtualQuery((LPCVOID)p, &m, sizeof m) != sizeof m || !m.RegionSize) break;
        s->regions++;
        if (m.State != MEM_FREE)
        {
            if ((ULONG_PTR)m.AllocationBase != cur.base || m.Type != type)
            {
                memnote_end(s, &cur, type);
                cur.base = (ULONG_PTR)m.AllocationBase, cur.bytes = 0, cur.prot = 0, type = m.Type;
            }
            if (m.State == MEM_COMMIT)
            {
                cur.bytes += m.RegionSize, cur.prot |= m.Protect;
                if (m.Type == MEM_PRIVATE && !strcmp(memnote_prot(m.Protect), "executable")) s->exec += m.RegionSize;
            }
            else s->reserved += m.RegionSize;
        }
        if ((ULONG_PTR)m.BaseAddress + m.RegionSize <= p) break;
        p = (ULONG_PTR)m.BaseAddress + m.RegionSize;
        if (!(s->regions & 1023) && GetTickCount64() - t0 > cap_ms) { s->stopped = TRUE; break; }
    }
    memnote_end(s, &cur, type);
    s->ms = (DWORD)(GetTickCount64() - t0);
}

/* a mapped view's file, its last part, in UTF-8 */
static void memnote_file(ULONG_PTR base, char *out, size_t cap)
{
    typedef DWORD (WINAPI *PFN_GetMappedFileNameW)(HANDLE, LPVOID, LPWSTR, DWORD);
    static PFN_GetMappedFileNameW name_of;
    WCHAR path[MAX_PATH];
    const WCHAR *last;
    DWORD n;
    if (!name_of) name_of = (PFN_GetMappedFileNameW)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "K32GetMappedFileNameW");
    out[0] = 0;
    if (!name_of || !(n = name_of(GetCurrentProcess(), (LPVOID)base, path, MAX_PATH)) || n >= MAX_PATH)
    {
        snprintf(out, cap, "shared memory, no file");
        return;
    }
    path[n] = 0;
    last = wcsrchr(path, L'\\');
    if (!WideCharToMultiByte(CP_UTF8, 0, last ? last + 1 : path, -1, out, (int)cap, NULL, NULL)) snprintf(out, cap, "shared memory, no file");
    out[cap - 1] = 0;
}

static void memnote_tally(const char *why)
{
    struct memnote_sum s;
    char line[480], name[48];
    size_t at;
    int i;
    memnote_walk(&s, 1500);
    memnote_log("memory of the game's process %s: %llu MB committed: private %llu MB in %u allocations (%llu MB of it "
                "executable), files mapped %llu MB in %u views, modules %llu MB in %u; reserved, not committed %llu MB "
                "(%u regions walked in %lu ms%s)", why, (unsigned long long)((s.priv + s.mapped + s.image) >> 20),
                (unsigned long long)(s.priv >> 20), s.npriv, (unsigned long long)(s.exec >> 20),
                (unsigned long long)(s.mapped >> 20), s.nmapped, (unsigned long long)(s.image >> 20), s.nimage,
                (unsigned long long)(s.reserved >> 20), s.regions, (unsigned long)s.ms, s.stopped ? ", stopped there" : "");
    for (i = 0, at = 0, line[0] = 0; i < MEMNOTE_TOP && s.top_priv[i].bytes; i++)
    {
        int k = snprintf(line + at, sizeof line - at, "%s%.1f MB at %p %s", at ? "; " : "", s.top_priv[i].bytes / 1048576.0,
                         (void *)s.top_priv[i].base, memnote_prot(s.top_priv[i].prot));
        if (k < 0 || (size_t)k >= sizeof line - at) { line[at] = 0; break; }
        at += (size_t)k;
    }
    if (at) memnote_log("memory of the game's process, the largest private allocations: %s", line);
    for (i = 0, at = 0, line[0] = 0; i < MEMNOTE_TOP && s.top_map[i].bytes; i++)
    {
        int k;
        memnote_file(s.top_map[i].base, name, sizeof name);
        k = snprintf(line + at, sizeof line - at, "%s%s %.1f MB %s", at ? "; " : "", name, s.top_map[i].bytes / 1048576.0,
                     memnote_prot(s.top_map[i].prot));
        if (k < 0 || (size_t)k >= sizeof line - at) { line[at] = 0; break; }
        at += (size_t)k;
    }
    if (at) memnote_log("memory of the game's process, the largest files mapped: %s", line);
}

/* -- when: the console's largest free block first under 3 GB, 1 GB, 256 MB --------------------------------------- */
static const UINT64 memnote_steps[] = {3072ull << 20, 1024ull << 20, 256ull << 20};
static volatile LONG memnote_step;  /* steps passed: 0..3 */
static volatile LONG memnote_busy;
static UINT64 memnote_left;

/* the steps `left` bytes free is past; UINT64 max (not known) or 0 (no answer) is none */
static LONG memnote_step_at(UINT64 left)
{
    LONG n = 0;
    if (!left || left == ~0ull) return 0;
    while (n < 3 && left < memnote_steps[n]) n++;
    return n;
}

static DWORD WINAPI memnote_thread(void *self)
{
    char why[80];
    snprintf(why, sizeof why, "with %llu MB of the console's left", (unsigned long long)(memnote_left >> 20));
    memnote_tally(why);
    InterlockedExchange(&memnote_busy, 0);
    FreeLibraryAndExitThread((HMODULE)self, 0);
    return 0;
}

/* From the frame loop, every so often: a census on a thread of its own when `left` passes the next step. Returns TRUE
 * when one started. */
static BOOL memnote_poll(UINT64 left)
{
    const LONG step = memnote_step_at(left), was = memnote_step;
    HMODULE self;
    HANDLE t;
    if (step <= was || InterlockedCompareExchange(&memnote_busy, 1, 0)) return FALSE;
    if (InterlockedCompareExchange(&memnote_step, step, was) != was ||
        !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (LPCWSTR)(void *)memnote_poll, &self))
    {
        InterlockedExchange(&memnote_busy, 0);
        return FALSE;
    }
    memnote_left = left;
    if (!(t = CreateThread(NULL, 0, memnote_thread, self, 0, NULL)))
    {
        FreeLibrary(self);
        InterlockedExchange(&memnote_busy, 0);
        return FALSE;
    }
    CloseHandle(t);
    return TRUE;
}
#endif
