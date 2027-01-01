/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * A fault the game's own handler catches (G-Rebels 712, 1.4.10): 75 s in, Unreal's crash context said
 * "EXCEPTION_ACCESS_VIOLATION reading address 0x000000100fc1d902" at G_Rebels-Win64-Shipping+0x13ba20b, bIsOOM 0, and
 * the log said nothing at all about the fault or that address. Here wineopenxr.c (built in, its Unix side a stand-in that
 * prints the log lines and answers for the console with core/dmem_holders.h over a stand-in mapping list) loads as the
 * game's runtime, and the game takes faults that its own handler (a vectored handler of the test's, called after
 * wineopenxr's) gets past: a read in reserved memory above a committed part, as 712's address could be; freed memory;
 * a page with no access; a write to a read-only page; running code in freed memory; a second thread's fault; faults near
 * address 0; the same fault again; more faults than the log takes. Each has to get its lines, the game's handler has to
 * see every fault, and the DLL going (FreeLibrary) has to take the handler with it.
 *
 *   built and run by test/run_fault.sh; WOX_SOURCE builds it over another wineopenxr.c (the one before, to see it fail)
 */
#define XR32_TEST
#ifndef WOX_SOURCE
#define WOX_SOURCE "../pe/wineopenxr.c"
#endif
#include WOX_SOURCE
#include "dmem_holders.h"

static char logged[32768];
static int failed, console_on = 1;
static volatile LONG recovered;

#define CHECK(cond, ...) do { if (cond) printf("PASS "); else { printf("FAIL "); failed++; } printf(__VA_ARGS__); printf("\n"); } while (0)

/* -- the console: a few mappings, as sceKernelVirtualQuery would list them ------------------------------------------- */
static dh_map maps[4];
static unsigned nmaps;
static int sim_next_map(void *ctx, uint64_t at, dh_map *out)
{
    unsigned i;
    (void)ctx;
    for (i = 0; i < nmaps; i++)
        if (maps[i].end > at) { *out = maps[i]; return 0; }
    return -1;
}
static void sim_map(uint64_t start, uint64_t end, int prot)
{
    dh_map *m = &maps[nmaps++];
    memset(m, 0, sizeof *m);
    m->start = start, m->end = end, m->prot = prot, m->type = 12, m->flags = 2 | 16;
    strcpy(m->name, "anon");
}
static uint64_t console_address(uint64_t addr, uint64_t kind, char *out, uint64_t cap)
{
    return dh_address_text(out, (size_t)cap, addr, (int)kind, sim_next_map, NULL);
}
/* the console's largest free direct memory block (xrMemoryLeftPS5XR) */
static volatile uint64_t console_left_bytes = ~0ull;
static uint64_t console_left(void)
{
    return console_left_bytes;
}
/* the largest side of a new texture (xrTextureLimitPS5XR): any */
static uint64_t console_texture_limit(void)
{
    return 0;
}

NTSTATUS WINAPI xr32_test_dispatcher(unixlib_handle_t lib, unsigned int code, void *params)
{
    (void)lib;
    if (code == WXR_LOG) {
        const struct wxr_log *p = params;
        printf("log: %s\n", p->text);
        if (strlen(logged) + strlen(p->text) + 2 < sizeof logged) { strcat(logged, p->text); strcat(logged, "\n"); }
    } else if (code == WXR_GET_PROC) {
        struct wxr_get_proc *p = params;
        p->fn = console_on && !strcmp(p->name, "xrAddressPS5XR") ? (UINT64)(ULONG_PTR)console_address :
                console_on && !strcmp(p->name, "xrMemoryLeftPS5XR") ? (UINT64)(ULONG_PTR)console_left :
                console_on && !strcmp(p->name, "xrTextureLimitPS5XR") ? (UINT64)(ULONG_PTR)console_texture_limit : 0;
    } else if (code == WXR_CALL) {
        struct wxr_call *p = params;
        UINT64 (*fn)(UINT64, UINT64, UINT64, UINT64, UINT64, UINT64, UINT64, UINT64) = (void *)(ULONG_PTR)p->fn;
        p->ret = fn(p->a[0], p->a[1], p->a[2], p->a[3], p->a[4], p->a[5], p->a[6], p->a[7]);
    }
    return 0;
}

/* -- the game's code that faults: one instruction each, so the game's handler knows where to go on ---------------- */
UCHAR fault_read(const void *p);
void fault_write(void *p);
__asm__(".text\n.globl fault_read\nfault_read:\n movzbl (%rcx), %eax\n ret\n"
        ".globl fault_write\nfault_write:\n movb $1, (%rcx)\n ret\n");

/* the game's own handler: past the faulting instruction (3 bytes each), or back from a call into memory with no code */
static LONG CALLBACK game_handler(EXCEPTION_POINTERS *ep)
{
    CONTEXT *c = ep->ContextRecord;
    if (ep->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION) return EXCEPTION_CONTINUE_SEARCH;
    InterlockedIncrement(&recovered);
    if (c->Rip == (DWORD64)(ULONG_PTR)fault_read || c->Rip == (DWORD64)(ULONG_PTR)fault_write) {
        c->Rip += 3;
        c->Rax = 0xee;
    } else {
        c->Rip = *(DWORD64 *)(ULONG_PTR)c->Rsp;
        c->Rsp += 8;
    }
    return EXCEPTION_CONTINUE_EXECUTION;
}

static const char *after(size_t from) { return logged + from; }
static size_t mark(void) { return strlen(logged); }
static int has(size_t from, const char *s) { return strstr(after(from), s) != NULL; }
static int lines_from(size_t from)
{
    int n = 0;
    const char *p;
    for (p = after(from); *p; p++) n += *p == '\n';
    return n;
}

static DWORD WINAPI other_thread(void *p)
{
    fault_read(p);
    return 0;
}

int main(void)
{
    char want[256];
    size_t at;
    UCHAR *region, *freed, *noaccess, *ro;
    DWORD old, tid;
    HANDLE t;
    int i, low;
    LONG before;
    void (*run)(void);

    setvbuf(stdout, NULL, _IONBF, 0);
    DllMain(GetModuleHandleW(NULL), DLL_PROCESS_ATTACH, NULL);
    AddVectoredExceptionHandler(0, game_handler);
    wlog("test: PS5XR up");

    /* 1: 712's shape: a read 14.3 KB above the committed part of a reserved allocation, under nothing of the console's */
    region = VirtualAlloc(NULL, 1 << 20, MEM_RESERVE, PAGE_READWRITE);
    VirtualAlloc(region, 0x1a000, MEM_COMMIT, PAGE_READWRITE);
    sim_map((ULONG_PTR)region, (ULONG_PTR)region + 0x1a000, 0x3);
    sim_map((ULONG_PTR)region + 0x20000, (ULONG_PTR)region + 0x30000, 0x33);
    at = mark();
    CHECK(fault_read(region + 0x1d902) == 0xee && recovered == 1, "712: the game's handler got the fault and went on");
    snprintf(want, sizeof want, "fault 1 (thread %04lx): read 0x%llx at fault_test.exe+0x", GetCurrentThreadId(),
             (unsigned long long)(ULONG_PTR)(region + 0x1d902));
    CHECK(has(at, want), "712: the line names the read, its address and the module: %s", want);
    CHECK(has(at, "before the game's handlers; Wine: reserved, not committed"), "712: Wine has it reserved, not committed");
    snprintf(want, sizeof want, "14.3 KB above the committed memory below it (0x%llx..0x%llx read/write, private)",
             (unsigned long long)(ULONG_PTR)region, (unsigned long long)(ULONG_PTR)(region + 0x1a000));
    CHECK(has(at, want), "712: how far above the committed part: %s", want);
    CHECK(has(at, "fault 1: the console maps nothing there (the next mapping, 'anon' prot 0x33 type 12, starts 9.7 KB above"),
          "712: the console's view");
    snprintf(want, sizeof want, "fault 1: code 0f b6 01 c3");
    CHECK(has(at, want), "712: the code at the fault");
    snprintf(want, sizeof want, "rcx=%llx ", (unsigned long long)(ULONG_PTR)(region + 0x1d902));
    CHECK(has(at, want), "712: the registers: %s", want);
    CHECK(lines_from(at) == 3, "712: three lines (%d)", lines_from(at));

    /* 2: the same fault again: counted, no new lines */
    at = mark();
    fault_read(region + 0x1d902);
    CHECK(lines_from(at) == 0, "again: no new lines (%d)", lines_from(at));

    /* 3: near address 0 (Mono's and .NET's null checks): two of four get lines, faults 3 to 6 */
    at = mark();
    for (i = 0; i < 4; i++) fault_read((void *)(ULONG_PTR)(0x10 + 0x1000 * i));
    low = 0;
    for (const char *p = after(at); (p = strstr(p, "): read 0x")); p++) low++;
    CHECK(low == 2 && has(at, "fault 3 (") && has(at, "fault 4 (") && !has(at, "fault 5 ("), "near 0: two of four get lines (%d)", low);

    /* 4: freed memory, fault 7 (the blocks of 5 and 6 first: Wine gives a freed block's place to the next) */
    noaccess = VirtualAlloc(NULL, 0x10000, MEM_COMMIT | MEM_RESERVE, PAGE_NOACCESS);
    ro = VirtualAlloc(NULL, 0x10000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    freed = VirtualAlloc(NULL, 0x10000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    VirtualFree(freed, 0, MEM_RELEASE);
    nmaps = 0;
    at = mark();
    fault_read(freed + 0x100);
    CHECK(has(at, "fault 7 (") && has(at, "Wine: free, nothing allocated there"), "freed: Wine has nothing there");
    CHECK(has(at, "fault 7: the console maps nothing there or above"), "freed: nor the console");

    /* 5: committed with no access */
    at = mark();
    fault_read(noaccess + 8);
    CHECK(has(at, "Wine: committed, no access, private") && !has(at, "Wine allows"), "no access: said, not allowed");

    /* 6: a write to a read-only page, which the console maps read-only too */
    VirtualProtect(ro, 0x10000, PAGE_READONLY, &old);
    sim_map((ULONG_PTR)ro, (ULONG_PTR)ro + 0x10000, 0x1);
    at = mark();
    fault_write(ro + 0x40);
    snprintf(want, sizeof want, "wrote 0x%llx at fault_test.exe+0x", (unsigned long long)(ULONG_PTR)(ro + 0x40));
    CHECK(has(at, want) && has(at, "Wine: committed, read-only, private"), "read-only: the write and Wine's view");
    snprintf(want, sizeof want, "the console maps it: 'anon' prot 0x1 type 12 (direct, committed) 0x%llx..0x%llx, the CPU may not write it",
             (unsigned long long)(ULONG_PTR)ro, (unsigned long long)(ULONG_PTR)(ro + 0x10000));
    CHECK(has(at, want), "read-only: the console's view: %s", want);

    /* 7: running code in freed memory: the code can't be read, and that doesn't fault again */
    run = (void (*)(void))(ULONG_PTR)(freed + 0x200);
    at = mark();
    before = recovered;
    run();
    snprintf(want, sizeof want, "ran code at 0x%llx at 0x%llx (in no module)", (unsigned long long)(ULONG_PTR)(freed + 0x200),
             (unsigned long long)(ULONG_PTR)(freed + 0x200));
    CHECK(has(at, want), "run: %s", want);
    CHECK(has(at, "code: can't be read") && recovered == before + 1, "run: no code read, one fault");

    /* 8: another thread's fault names that thread: fault 11, the run's 8th with lines */
    at = mark();
    t = CreateThread(NULL, 0, other_thread, region + 0x40000, 0, &tid);
    WaitForSingleObject(t, 5000);
    CloseHandle(t);
    snprintf(want, sizeof want, "fault 11 (thread %04lx): read", tid);
    CHECK(has(at, want), "thread: %s", want);

    /* 9: the DLL goes (FreeLibrary: reserved NULL): its handler goes with it */
    DllMain(GetModuleHandleW(NULL), DLL_PROCESS_DETACH, NULL);
    at = mark();
    before = recovered;
    fault_read(region + 0x50000);
    CHECK(lines_from(at) == 0 && recovered == before + 1, "unloaded: the game's handler only (%d lines)", lines_from(at));
    DllMain(GetModuleHandleW(NULL), DLL_PROCESS_ATTACH, NULL);

    /* 10: the cap: after 8 faults with lines, none more */
    at = mark();
    for (i = 0; i < 6; i++) fault_read(region + 0x60000 + 0x1000 * i);
    CHECK(lines_from(at) == 0, "the cap: six more faults, no lines (%d)", lines_from(at));
    CHECK(recovered == 18, "every fault reached the game's handler (%ld of 18)", recovered);

    /* 11: a fault where Wine allows the access: the console's mapping refused it (faultnote.h directly; no fault here) */
#ifdef FN_LINES
    {
        static char line[3][FN_CAP];
        static UCHAR readable[64];
        EXCEPTION_RECORD r;
        CONTEXT c;
        memset(&r, 0, sizeof r);
        memset(&c, 0, sizeof c);
        r.ExceptionCode = EXCEPTION_ACCESS_VIOLATION;
        r.ExceptionAddress = (void *)fault_read;
        r.NumberParameters = 2;
        r.ExceptionInformation[1] = (ULONG_PTR)readable;
        fn_text(line, 1, &r, &c, NULL);
        CHECK(strstr(line[0], "Wine allows the read, so the console's mapping refused it") != NULL, "allowed: %s", line[0]);
        CHECK(strstr(line[1], "the console's view: not known") != NULL, "no PS5XR: %s", line[1]);
    }
#else
    CHECK(0, "allowed: no faultnote.h in this wineopenxr.c");
#endif

    /* 12: HL:A 744 (Wine's 6.67 GB that PS5XR could only call 'anon'): as the console's memory runs low, the frame loop's
     * poll starts a census of the game's own memory, and its lines come through PS5XR's log */
#ifdef MEMNOTE_H
    memory_left_fn = native_proc("xrMemoryLeftPS5XR");
    CHECK(memory_left_fn != 0, "744: PS5XR's memory left, found by name");
    at = mark();
    console_left_bytes = 5000ull << 20;
    memory_left_poll();
    Sleep(300);
    CHECK(!has(at, "memory of the game's process"), "744: 5000 MB left: no census");
    console_left_bytes = 900ull << 20;
    memory_left_poll();
    for (i = 0; i < 100 && (memnote_busy || !has(at, "the largest private allocations")); i++) Sleep(50);
    CHECK(has(at, "memory of the game's process with 900 MB of the console's left: "), "744: 900 MB left: the census line");
    CHECK(has(at, "memory of the game's process, the largest private allocations: "), "744: and the largest private allocations");
    at = mark();
    memory_left_poll();
    Sleep(300);
    CHECK(!has(at, "memory of the game's process"), "744: the same step again: no second census");
    /* Medal of Honor: Above and Beyond 813: one frame ended, then the game loaded until the memory was gone. The textures
     * it makes ask too (texfit_limit, as its CreateTexture2D hook does) */
    texture_limit_fn = native_proc("xrTextureLimitPS5XR");
    at = mark();
    console_left_bytes = 200ull << 20;
    Sleep(60);
    texfit_limit();
    for (i = 0; i < 100 && (memnote_busy || !has(at, "the largest private allocations")); i++) Sleep(50);
    CHECK(has(at, "memory of the game's process with 200 MB of the console's left: "), "813: a texture made, no frame: the census line");
#else
    CHECK(0, "744: no memnote.h in this wineopenxr.c");
#endif
    printf("fault: %d failed\n", failed);
    return failed != 0;
}
