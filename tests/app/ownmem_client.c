// A program reading and writing its own memory the ways games do: through a handle opened on its own id, the module
// list, Toolhelp. The handle here lacks the right to read, which Wine's server refuses with the same "access denied"
// the PS5's refused ptrace gives. Writing: the Mac's server may do it, the PS5's may not, so this program's own copy of
// NtWriteVirtualMemory is made to answer as the PS5's server does before it writes to itself. Build: <mingw>-gcc ownmem_client.c -lpsapi
#include <windows.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <stdio.h>

static volatile int bad;
static void is(const char *what, int ok) { printf("%s %s\n", ok ? "ok  " : "FAIL", what); if (!ok) bad++; fflush(stdout); }

static int __attribute__((noinline, aligned(64), section(".text"))) answer(void) { return *(volatile int *)&bad >= 0 ? 41 : 0; }
static void server_writes_nothing(void) { /* mov $STATUS_ACCESS_DENIED,%eax; ret (stdcall, five arguments) */
    static const BYTE refuse[] = {0xb8, 0x22, 0, 0, 0xc0, sizeof(void *) == 8 ? 0xc3 : 0xc2, 20, 0};
    BYTE *f = (BYTE *)GetProcAddress(GetModuleHandleA("ntdll.dll"), "NtWriteVirtualMemory");
    DWORD old;
    VirtualProtect(f, sizeof refuse, PAGE_EXECUTE_READWRITE, &old);
    memcpy(f, refuse, sizeof refuse);
    VirtualProtect(f, sizeof refuse, old, &old);
    FlushInstructionCache(GetCurrentProcess(), f, sizeof refuse);
}

int main(int argc, char **argv) {
    char text[32] = "its own words", copy[32] = "";
    SIZE_T n = 0;
    HMODULE module = NULL;
    DWORD needed = 0;
    char name[MAX_PATH] = "";
    if (argc > 1) { Sleep(20000); return 0; }
    HANDLE self = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, GetCurrentProcessId());
    is("a handle on its own id", self != NULL);
    SetLastError(1234);
    is("reads its own memory", ReadProcessMemory(self, text, copy, sizeof text, &n) && n == sizeof text && !strcmp(copy, text));
    is("the last error stays", GetLastError() == 1234);
    // another program's memory is written by the server, from our buffer to its address, not the other way round
    {
        char command[MAX_PATH + 16], from[8] = "to it", back[8] = "";
        STARTUPINFOA start = {.cb = sizeof start};
        PROCESS_INFORMATION other = {0};
        snprintf(command, sizeof command, "\"%s\" wait", argv[0]);
        if (CreateProcessA(NULL, command, NULL, NULL, FALSE, CREATE_SUSPENDED, NULL, NULL, &start, &other)) {
            void *there = VirtualAllocEx(other.hProcess, NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
            const BOOL wrote = there && WriteProcessMemory(other.hProcess, there, from, 6, &n) && n == 6;
            is("writes another program's memory", wrote && !strcmp(from, "to it") &&
                   (!ReadProcessMemory(other.hProcess, there, back, 6, &n) || !strcmp(back, "to it")));
            TerminateProcess(other.hProcess, 0);
        } else is("a program to write to starts", 0);
    }
    server_writes_nothing();
    n = 77;
    is("writes its own memory", WriteProcessMemory(GetCurrentProcess(), text, "one", 4, &n) && n == 4 && !strcmp(text, "one"));
    is("writes it through its handle", WriteProcessMemory(self, text, "new", 4, &n) && n == 4 && !strcmp(text, "new"));
    {
        BYTE *code = (BYTE *)(ULONG_PTR)answer, is42[] = {0xb8, 42, 0, 0, 0, 0xc3};
        MEMORY_BASIC_INFORMATION before, after;
        VirtualQuery(code, &before, sizeof before);
        const int was = answer(), wrote = WriteProcessMemory(GetCurrentProcess(), code, is42, sizeof is42, &n);
        VirtualQuery(code, &after, sizeof after);
        is("changes its own code, as a hook does", was == 41 && wrote && n == sizeof is42 && ((int (*)(void))code)() == 42);
        is("and the page only runs again", before.Protect == PAGE_EXECUTE_READ && after.Protect == PAGE_EXECUTE_READ);
        char *fixed = VirtualAlloc(NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READONLY);
        is("a page that can't be written is still refused", !WriteProcessMemory(GetCurrentProcess(), fixed, "no", 3, &n) && !fixed[0]);
        is("a bad source too", !WriteProcessMemory(GetCurrentProcess(), text, (void *)16, 4, &n) && !strcmp(text, "new"));
    }
    is("lists its modules", EnumProcessModules(self, &module, sizeof module, &needed) && module == GetModuleHandleA(NULL));
    is("knows its own name", GetModuleBaseNameA(self, module, name, sizeof name) && strstr(name, "ownmem"));
    is("the pseudo handle still works", ReadProcessMemory(GetCurrentProcess(), text, copy, 4, &n) && n == 4 && !strcmp(copy, "new"));
    is("a bad address is still refused", !ReadProcessMemory(self, (void *)16, copy, 4, &n) && GetLastError());
    is("a bad handle is still refused", !ReadProcessMemory((HANDLE)0x7770, text, copy, 4, &n) && GetLastError() == ERROR_INVALID_HANDLE);
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
    MODULEENTRY32 entry = {.dwSize = sizeof entry};
    is("Toolhelp lists its modules", snap != INVALID_HANDLE_VALUE && Module32First(snap, &entry) && strstr(entry.szModule, "ownmem"));
    // another program's memory is still that program's: its id isn't ours, so the server answers as before
    char command[MAX_PATH + 16];
    STARTUPINFOA start = {.cb = sizeof start};
    PROCESS_INFORMATION other = {0};
    snprintf(command, sizeof command, "\"%s\" wait", argv[0]);
    if (CreateProcessA(NULL, command, NULL, NULL, FALSE, 0, NULL, NULL, &start, &other)) {
        HANDLE look = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, other.dwProcessId);
        memcpy(copy, "kept", 5);
        is("another program's memory is still refused", !ReadProcessMemory(look, text, copy, 4, &n) && GetLastError() == ERROR_ACCESS_DENIED);
        is("and ours isn't given instead", !strcmp(copy, "kept"));
        TerminateProcess(other.hProcess, 0);
    } else is("a second program starts", 0);
    printf("%d failed\n", bad);
    return bad != 0;
}
