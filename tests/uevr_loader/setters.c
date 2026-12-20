// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
/* uevr_loader's guard for UEVR's console variable setters (State of Decay 2 645, 646). A page nobody may read stands in
 * for the PS5's modules: reading it is the end of the game there, so any fault on it counts as that. What Windows
 * would raise (RaiseException) reaches the game's catch-all instead. With a file and the two setters' addresses the
 * same is asked of UEVR's own code:  setters.exe [UEVRBackend.dll <int set rva> <float set rva>] */
#define DllMain loader_main
#include "../../pc/uevr_loader/uevr_loader.c"
#undef DllMain
#include <setjmp.h>

static BYTE *forbidden;
static jmp_buf back;
static int caught, ended;
static LONG CALLBACK handler(EXCEPTION_POINTERS *e)
{
    const EXCEPTION_RECORD *r = e->ExceptionRecord;
    if (r->ExceptionCode != EXCEPTION_ACCESS_VIOLATION || r->NumberParameters < 2)
        return EXCEPTION_CONTINUE_SEARCH;
    if (r->ExceptionInformation[1] - (ULONG_PTR)forbidden >= 0x1000)
        return EXCEPTION_CONTINUE_SEARCH;
    /* raised by name, or the processor's own? the first comes from inside RaiseException */
    HMODULE m = NULL;
    char name[MAX_PATH] = "";
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)r->ExceptionAddress, &m);
    GetModuleFileNameA(m, name, sizeof name);
    if (strstr(name, "kernelbase") && r->ExceptionAddress != (void *)0) {
        const BYTE *raise = (const BYTE *)GetProcAddress(GetModuleHandleA("kernelbase.dll"), "RaiseException");
        if ((const BYTE *)r->ExceptionAddress >= raise && (const BYTE *)r->ExceptionAddress < raise + 0x100) {
            caught++;
            longjmp(back, 1);
        }
    }
    ended++;
    longjmp(back, 1);
}

/* UEVR's bytes, as the setters hold them: rdi = the data, answers eax == 1 || both values <= 8 */
int like_set(const void *data);
__asm__(".text\n.globl like_set\nlike_set:\n\tpush %rdi\n\tsub $0x20,%rsp\n\tmov %rcx,%rdi\n"
        "\tmov $8,%edx\n\t.byte 0x48,0x8b,0x0f\n\tcall *bad_ptr(%rip)\n\t.byte 0x83,0xf8,0x01\n\tje 1f\n"
        "\tcmpl $8,(%rdi)\n\tja 2f\n\tcmpl $8,4(%rdi)\n\tjbe 1f\n2:\txor %eax,%eax\n\tjmp 3f\n1:\tmov $1,%eax\n"
        "3:\tadd $0x20,%rsp\n\tpop %rdi\n\tret\n\t.globl bad_ptr\n\t.data\nbad_ptr:\t.quad 0\n\t.text\n");
extern void *bad_ptr;

static int fails;
static void ok(int good, const char *what) { printf("%s   %s\n", good ? "ok" : "FAIL", what); if (!good) fails++; }
static int ask(const void *data) { caught = ended = 0; return setjmp(back) ? -1 : like_set(data); }

static int real(const char *path, const char *a, const char *b)
{
    wchar_t wide[MAX_PATH];
    MultiByteToWideChar(CP_ACP, 0, path, -1, wide, MAX_PATH);
    BYTE *h = (BYTE *)LoadLibraryW(wide);
    if (!h) { printf("FAIL %s: error %lu\n", path, GetLastError()); return 1; }
    char (*set_int)(const void *, int) = (void *)(h + strtoul(a, NULL, 16));
    char (*set_float)(const void *, float) = (void *)(h + strtoul(b, NULL, 16));
    struct { void *vtable; } object; void *table[8] = {table}; object.vtable = table;
    (void)object;
    caught = ended = 0; if (!setjmp(back)) set_float(forbidden + 0x25d, 500.0f);
    ok(ended == 1 && !caught, "UEVR as it is, float: reads the PS5's code, the game ends");
    caught = ended = 0; if (!setjmp(back)) set_int(forbidden + 0x300, 5);
    ok(ended == 1 && !caught, "UEVR as it is, int: the same");
    ok(guard_setters((HMODULE)h) == 2, "two setters guarded");
    caught = ended = 0; if (!setjmp(back)) set_float(forbidden + 0x25d, 500.0f);
    ok(!ended && caught == 1, "guarded, float: never read, the catch-all gets what Windows raises");
    caught = ended = 0; if (!setjmp(back)) set_int(forbidden + 0x300, 5);
    ok(!ended && caught == 1, "guarded, int: the same");
    float good[8] = {1, 2, 0, 0, 0, 0, 0, 0}; int whole[8] = {1, 2, 0, 0, 0, 0, 0, 0};
    caught = ended = 0; if (!setjmp(back)) set_float(good, 500.0f);
    ok(!ended && !caught && good[0] == 500.0f && good[1] == 500.0f, "guarded, float: real data is still set");
    caught = ended = 0; if (!setjmp(back)) set_int(whole, 5);
    ok(!ended && !caught && whole[0] == 5 && whole[1] == 5, "guarded, int: real data is still set");
    return fails;
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    forbidden = VirtualAlloc(NULL, 0x1000, MEM_RESERVE | MEM_COMMIT, PAGE_NOACCESS);
    bad_ptr = (void *)IsBadReadPtr;
    AddVectoredExceptionHandler(1, handler);
    if (argc > 3) { fails = real(argv[1], argv[2], argv[3]); printf("%d failed\n", fails); fflush(stdout); ExitProcess(fails); }
    DWORD old;
    void *table[2] = {0, 0}; const void *pointer = table; int values[2] = {3, 8}, large[2] = {0x7fff0001, 0x7fff};
    VirtualQuery(forbidden, &(MEMORY_BASIC_INFORMATION){0}, sizeof(MEMORY_BASIC_INFORMATION));
    ok(IsBadReadPtr(forbidden, 8) && !ended, "the PS5's IsBadReadPtr answers without reading");
    ok(ask(forbidden + 0x25d) == -1 && ended == 1, "as it is: the read ends the game");
    const int before[3] = {ask(&pointer), ask(values), ask(large)};
    VirtualProtect((void *)like_set, 64, PAGE_EXECUTE_READ, &old);
    ok(guard_setters(GetModuleHandleW(NULL)) == 1, "one place found in this program");
    ok(ask(forbidden + 0x25d) == -1 && !ended && caught == 1, "guarded: never read, and raised as Windows would");
    const int after[3] = {ask(&pointer), ask(values), ask(large)};
    ok(!memcmp(before, after, sizeof before) && !ended && !caught, "what can be read gets the same answers");
    ok(before[0] == 0 && before[1] == 1 && before[2] == 1, "which are a pointer: no, small values: yes, an unreadable address in it: yes");
    ok(guard_setters(GetModuleHandleW(NULL)) == 0, "a second time finds nothing left");
    printf("%d failed\n", fails);
    return fails;
}
