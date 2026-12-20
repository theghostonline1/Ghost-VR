// A program reading and writing its own memory the ways games do: through a handle opened on its own id, the module
// list, Toolhelp. The handle here lacks the right to read, which Wine's server refuses with the same "access denied"
// the PS5's refused ptrace gives. Build: <mingw>-gcc ownmem_client.c -lpsapi
#include <windows.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <stdio.h>

static volatile int bad;
static void is(const char *what, int ok) { printf("%s %s\n", ok ? "ok  " : "FAIL", what); if (!ok) bad++; fflush(stdout); }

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
    is("writes its own memory", WriteProcessMemory(self, text, "new", 4, &n) && n == 4 && !strcmp(text, "new"));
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
