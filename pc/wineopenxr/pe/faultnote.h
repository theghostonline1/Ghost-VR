/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * faultnote.h: the first faults a game takes, in the log, before any handler of the game's sees them (wineopenxr.c puts
 * fn_handler first among the process's vectored handlers when the DLL loads, and takes it out when it goes).
 *
 * G-Rebels 712 (1.4.10, "music plays but pic looks weird and nothing happens"): 75 s in, Unreal's crash context says
 * "Unhandled Exception: EXCEPTION_ACCESS_VIOLATION reading address 0x000000100fc1d902" on its GameThread at
 * G_Rebels-Win64-Shipping+0x13ba20b, bIsOOM 0, and its crash dialog stayed up with the music playing. Unreal's own handler
 * had caught the fault, so Wine said nothing (no "Unhandled page fault", no trace:seh in the profile) and no line said what
 * that address was: never allocated, freed, reserved and never committed, a page with no access, or memory Wine had
 * readable that the console's mapping refused. Each of the first faults now gets three lines:
 *
 *   [wineopenxr] fault 1 (thread 0024): read 0x100fc1d902 at G_Rebels-Win64-Shipping.exe+0x13ba20b, before the game's
 *       handlers; Wine: reserved, not committed (0x100fc1a000..0x100fc30000, allocation 0x100fc00000 read/write),
 *       30.3 KB above the committed memory below it (0x100fc00000..0x100fc1a000 read/write, private)
 *   [wineopenxr] fault 1: the console maps nothing there (the next mapping, 'anon' prot 0x3 type 12, starts 9.7 KB
 *       above, at 0x100fc20000)
 *   [wineopenxr] fault 1: code 0f b6 44 08 02 ...; rax=... rbx=... (the registers at the fault)
 *
 * The console's part comes from PS5XR (xrAddressPS5XR, core/dmem_holders.h), once PS5XR is up. When Wine has the page
 * committed and allows the access, the line says so: then the console's mapping refused what Wine allows.
 *
 * Only access violations and in-page errors. At most FN_LINES faults a run get lines, one per (code, page), and faults
 * near address 0 only FN_LOW_LINES of them (Mono's and .NET's null checks are such faults, handled by their own
 * handlers); every fault is counted, the line's number is its place in the run. The handler never allocates, takes no
 * lock of the game's but the loader's (GetModuleHandleExW, as any handler that names a module) and reads memory only
 * through ReadProcessMemory, which can't fault: a game that handles its faults goes on as before. It always lets the
 * fault go on to the game's handlers. */
#ifndef WINEOPENXR_FAULTNOTE_H
#define WINEOPENXR_FAULTNOTE_H

#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define FN_LINES 8
#define FN_LOW_LINES 2
#define FN_LOW 0x10000u /* faults under 64 KB: a field of a null pointer */
#define FN_CAP 480     /* a line, under the bridge's 512 with its "[wineopenxr] " */

typedef struct {
    volatile LONG faults; /* every access violation in the run */
    volatile LONG busy;   /* one note at a time: a fault while one is written is only counted */
    LONG lines, low_lines;
    ULONG_PTR seen_pc[FN_LINES], seen_page[FN_LINES];
} fn_state;

/* 1 when this fault gets lines (and it is marked seen) */
static int fn_due(fn_state *s, ULONG_PTR pc, ULONG_PTR addr)
{
    const ULONG_PTR page = addr & ~(ULONG_PTR)0xfff;
    LONG i;
    if (s->lines >= FN_LINES)
        return 0;
    for (i = 0; i < s->lines; i++)
        if (s->seen_pc[i] == pc && s->seen_page[i] == page)
            return 0;
    if (addr < FN_LOW) {
        if (s->low_lines >= FN_LOW_LINES)
            return 0;
        s->low_lines++;
    }
    s->seen_pc[s->lines] = pc, s->seen_page[s->lines] = page;
    s->lines++;
    return 1;
}

static const char *fn_protect(DWORD p)
{
    switch (p & 0xff) {
    case PAGE_NOACCESS: return "no access";
    case PAGE_READONLY: return "read-only";
    case PAGE_READWRITE: return "read/write";
    case PAGE_WRITECOPY: return "copy on write";
    case PAGE_EXECUTE: return "execute only";
    case PAGE_EXECUTE_READ: return "execute/read";
    case PAGE_EXECUTE_READWRITE: return "execute/read/write";
    case PAGE_EXECUTE_WRITECOPY: return "execute/copy on write";
    default: return p ? "protection" : "none";
    }
}

/* Wine lets this access through a page with this protection */
static int fn_allows(DWORD p, int kind)
{
    if (p & (PAGE_GUARD | PAGE_NOACCESS))
        return 0;
    p &= 0xff;
    if (kind == 1)
        return p == PAGE_READWRITE || p == PAGE_WRITECOPY || p == PAGE_EXECUTE_READWRITE || p == PAGE_EXECUTE_WRITECOPY;
    if (kind == 8)
        return p == PAGE_EXECUTE || p == PAGE_EXECUTE_READ || p == PAGE_EXECUTE_READWRITE || p == PAGE_EXECUTE_WRITECOPY;
    return p != PAGE_EXECUTE;
}

static const char *fn_type(DWORD t)
{
    return t == MEM_IMAGE ? "a module's image" : t == MEM_MAPPED ? "a mapped view" : t == MEM_PRIVATE ? "private" : "?";
}

static size_t fn_put(char *out, size_t cap, size_t at, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
static size_t fn_put(char *out, size_t cap, size_t at, const char *fmt, ...)
{
    va_list args;
    int n;
    if (at + 1 >= cap)
        return at;
    va_start(args, fmt);
    n = vsnprintf(out + at, cap - at, fmt, args);
    va_end(args);
    if (n < 0)
        return at;
    return at + (size_t)n < cap ? at + (size_t)n : cap - 1;
}

/* "9.7 KB" / "2.0 MB" */
static size_t fn_size(char *out, size_t cap, size_t at, ULONG_PTR bytes)
{
    return bytes < (1u << 20) ? fn_put(out, cap, at, "%.1f KB", (double)bytes / 1024.0)
                              : fn_put(out, cap, at, "%.1f MB", (double)bytes / (1024.0 * 1024.0));
}

/* "G_Rebels-Win64-Shipping.exe+0x13ba20b", or no module (code made at run time, or a module's that is gone) */
static size_t fn_module(char *out, size_t cap, size_t at, ULONG_PTR where)
{
    HMODULE m = NULL;
    WCHAR path[MAX_PATH];
    char name[MAX_PATH];
    const WCHAR *base;
    DWORD n;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            (LPCWSTR)where, &m) || !m)
        return fn_put(out, cap, at, "0x%llx (in no module)", (unsigned long long)where);
    n = GetModuleFileNameW(m, path, MAX_PATH);
    if (!n || n >= MAX_PATH)
        return fn_put(out, cap, at, "0x%llx (in the module at 0x%llx)", (unsigned long long)where,
                      (unsigned long long)(ULONG_PTR)m);
    base = path + n;
    while (base > path && base[-1] != L'\\' && base[-1] != L'/')
        base--;
    if (!WideCharToMultiByte(CP_UTF8, 0, base, -1, name, sizeof name, NULL, NULL))
        strcpy(name, "?");
    return fn_put(out, cap, at, "%s+0x%llx", name, (unsigned long long)(where - (ULONG_PTR)m));
}

/* What Wine has at the address: free, reserved, or committed with its protection, and for memory reserved and not
 * committed how far above the committed memory below it the address is. VirtualQuery gives the region from the
 * address's own page up, so the region's start and the one below come from walking the allocation from its base. */
static size_t fn_wine(char *out, size_t cap, size_t at, ULONG_PTR addr, int kind)
{
    MEMORY_BASIC_INFORMATION m, q, below;
    ULONG_PTR start, p;
    int i, have_below = 0;
    if (VirtualQuery((LPCVOID)addr, &m, sizeof m) != sizeof m)
        return fn_put(out, cap, at, "Wine: no answer for the address");
    if (m.State == MEM_FREE)
        return fn_put(out, cap, at, "Wine: free, nothing allocated there (0x%llx..0x%llx)",
                      (unsigned long long)(ULONG_PTR)m.BaseAddress,
                      (unsigned long long)((ULONG_PTR)m.BaseAddress + m.RegionSize));
    if (m.State == MEM_COMMIT) {
        at = fn_put(out, cap, at, "Wine: committed, %s%s, %s (0x%llx..0x%llx, allocation 0x%llx)", fn_protect(m.Protect),
                    (m.Protect & PAGE_GUARD) ? " with a guard" : "", fn_type(m.Type),
                    (unsigned long long)(ULONG_PTR)m.BaseAddress,
                    (unsigned long long)((ULONG_PTR)m.BaseAddress + m.RegionSize),
                    (unsigned long long)(ULONG_PTR)m.AllocationBase);
        if (m.Type == MEM_IMAGE) {
            at = fn_put(out, cap, at, " in ");
            at = fn_module(out, cap, at, addr);
        }
        if (fn_allows(m.Protect, kind))
            at = fn_put(out, cap, at, ", Wine allows the %s, so the console's mapping refused it",
                        kind == 1 ? "write" : kind == 8 ? "run" : "read");
        return at;
    }
    start = (ULONG_PTR)m.BaseAddress;
    for (p = (ULONG_PTR)m.AllocationBase, i = 0; p && p <= addr && i < 64; i++) {
        if (VirtualQuery((LPCVOID)p, &q, sizeof q) != sizeof q || !q.RegionSize)
            break;
        if (p + q.RegionSize > addr) {
            start = p;
            break;
        }
        below = q, have_below = 1;
        p += q.RegionSize;
    }
    at = fn_put(out, cap, at, "Wine: reserved, not committed (0x%llx..0x%llx, allocation 0x%llx %s, %s)",
                (unsigned long long)start, (unsigned long long)((ULONG_PTR)m.BaseAddress + m.RegionSize),
                (unsigned long long)(ULONG_PTR)m.AllocationBase, fn_protect(m.AllocationProtect), fn_type(m.Type));
    if (have_below && below.State == MEM_COMMIT && (ULONG_PTR)below.BaseAddress + below.RegionSize == start) {
        at = fn_put(out, cap, at, ", ");
        at = fn_size(out, cap, at, addr - start);
        at = fn_put(out, cap, at, " above the committed memory below it (0x%llx..0x%llx %s, %s)",
                    (unsigned long long)(ULONG_PTR)below.BaseAddress, (unsigned long long)start,
                    fn_protect(below.Protect), fn_type(below.Type));
    }
    return at;
}

/* "0f b6 44 08 02 ..." at the fault's code, up to 16 bytes, those that can be read */
static size_t fn_code(char *out, size_t cap, size_t at, ULONG_PTR pc)
{
    unsigned char code[16];
    SIZE_T got = 0;
    SIZE_T want = sizeof code;
    const ULONG_PTR page_end = (pc | 0xfff) + 1;
    unsigned i;
    if (!ReadProcessMemory(GetCurrentProcess(), (LPCVOID)pc, code, want, &got) || !got) {
        got = 0;
        if (page_end - pc < want && ReadProcessMemory(GetCurrentProcess(), (LPCVOID)pc, code, page_end - pc, &got) == 0)
            got = 0;
    }
    if (!got)
        return fn_put(out, cap, at, "code: can't be read");
    at = fn_put(out, cap, at, "code");
    for (i = 0; i < got; i++)
        at = fn_put(out, cap, at, " %02x", code[i]);
    return at;
}

static size_t fn_registers(char *out, size_t cap, size_t at, const CONTEXT *c)
{
#ifdef _WIN64
    return fn_put(out, cap, at,
                  "; rax=%llx rbx=%llx rcx=%llx rdx=%llx rsi=%llx rdi=%llx rbp=%llx rsp=%llx r8=%llx r9=%llx r10=%llx "
                  "r11=%llx r12=%llx r13=%llx r14=%llx r15=%llx",
                  (unsigned long long)c->Rax, (unsigned long long)c->Rbx, (unsigned long long)c->Rcx,
                  (unsigned long long)c->Rdx, (unsigned long long)c->Rsi, (unsigned long long)c->Rdi,
                  (unsigned long long)c->Rbp, (unsigned long long)c->Rsp, (unsigned long long)c->R8,
                  (unsigned long long)c->R9, (unsigned long long)c->R10, (unsigned long long)c->R11,
                  (unsigned long long)c->R12, (unsigned long long)c->R13, (unsigned long long)c->R14,
                  (unsigned long long)c->R15);
#else
    return fn_put(out, cap, at, "; eax=%lx ebx=%lx ecx=%lx edx=%lx esi=%lx edi=%lx ebp=%lx esp=%lx",
                  (unsigned long)c->Eax, (unsigned long)c->Ebx, (unsigned long)c->Ecx, (unsigned long)c->Edx,
                  (unsigned long)c->Esi, (unsigned long)c->Edi, (unsigned long)c->Ebp, (unsigned long)c->Esp);
#endif
}

/* The console's view of the address, from PS5XR; 0 when there is none (PS5XR not up, an older PS5XR). */
typedef size_t (*fn_console_fn)(ULONG_PTR addr, int kind, char *out, size_t cap);

/* The three lines of one fault (each `cap` bytes; the log takes about 490 a line): what and where with Wine's view of
 * the address, the console's view of it, the code and the registers. */
static void fn_text(char line[3][FN_CAP], LONG number, const EXCEPTION_RECORD *r, const CONTEXT *c, fn_console_fn console)
{
    const ULONG_PTR pc = (ULONG_PTR)r->ExceptionAddress, addr = (ULONG_PTR)r->ExceptionInformation[1];
    const int kind = (int)r->ExceptionInformation[0];
    size_t at = fn_put(line[0], FN_CAP, 0, "fault %ld (thread %04lx): ", (long)number, (unsigned long)GetCurrentThreadId());
    if (r->ExceptionCode == EXCEPTION_IN_PAGE_ERROR)
        at = fn_put(line[0], FN_CAP, at, "couldn't page in 0x%llx (status 0x%lx) for a %s", (unsigned long long)addr,
                    r->NumberParameters > 2 ? (unsigned long)r->ExceptionInformation[2] : 0ul,
                    kind == 1 ? "write" : kind == 8 ? "run" : "read");
    else
        at = fn_put(line[0], FN_CAP, at, "%s 0x%llx", kind == 1 ? "wrote" : kind == 8 ? "ran code at" : "read",
                    (unsigned long long)addr);
    at = fn_put(line[0], FN_CAP, at, " at ");
    at = fn_module(line[0], FN_CAP, at, pc);
    at = fn_put(line[0], FN_CAP, at, ", before the game's handlers; ");
    fn_wine(line[0], FN_CAP, at, addr, kind);
    at = fn_put(line[1], FN_CAP, 0, "fault %ld: ", (long)number);
    if (!console || !console(addr, kind, line[1] + at, FN_CAP - at) || !line[1][at])
        fn_put(line[1], FN_CAP, at, "the console's view: not known (PS5XR isn't up, or is older)");
    at = fn_put(line[2], FN_CAP, 0, "fault %ld: ", (long)number);
    at = fn_code(line[2], FN_CAP, at, pc);
    fn_registers(line[2], FN_CAP, at, c);
}

#endif
