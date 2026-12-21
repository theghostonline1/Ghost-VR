// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
/*
 * uevr_loader: loads UEVR's backend into an Unreal game without UEVRInjector.
 *
 * prospero-win runs one Windows process per title and cannot start another
 * (Wine patch 0550), so UEVR's .NET injector has nothing to inject from. This
 * DLL sits in the game's folder as version.dll, which Unreal executables
 * import, forwards every export to the system's version.dll, and from a thread
 * of its own:
 *   1. waits until the game shows a window, then a further delay, so the
 *      engine and its D3D device exist when UEVR starts looking for them;
 *   2. sets Frontend_RequestedRuntime=openxr_loader.dll in UEVR's config.txt
 *      (%APPDATA%\UnrealVRMod\<exe name>\), the choice the injector makes;
 *   3. loads UEVRBackend.dll from the backend folder, which must also hold
 *      openxr_loader.dll and must NOT hold openvr_api.dll (UEVR tries OpenVR
 *      first and falls back to OpenXR when it cannot load it).
 *
 * uevr_loader.ini beside the game's exe (all keys optional):
 *   backend=uevr\UEVRBackend.dll   relative to the exe's folder, or absolute
 *   delay_ms=5000                  after the first visible window
 *   window_timeout_ms=120000       load anyway after this long
 *   runtime=openxr_loader.dll      written to config.txt; empty = leave it
 *   watch_s=300                    how long the watch below runs; 0 = off
 * The log is uevr_loader.log beside the exe.
 *
 * The app also puts a copy in the tile prefix's system32 (Ghostrunner 687). A game that only delay-loads version.dll
 * (Ghostrunner) asks for it after its intro movie has started, and Media Foundation's audio device (mmdevapi, loaded
 * by COM from system32, so its imports come from there) had already loaded Wine's own: the game was handed that one,
 * and UEVR never started. With the copy, whichever path asks first gets this loader. The copy in system32 forwards to
 * kernelbase, where Wine's version.dll sends these calls too; it stays out unless the game's folder has our loader,
 * and of the two only the first to load starts UEVR.
 *
 * After loading UEVR the thread watches for what its log can't say: which
 * module owns the game window's procedure when it changes (UEVR hooks it, and
 * a module that subclasses the window later makes UEVR's hook check call that
 * module's procedure with UEVR's present lock held: Returnal 374 stopped there
 * after UEVR went in while the game still had 115 modules to load), how many
 * modules the game loads after UEVR, and when UEVR's log.txt stops growing.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <psapi.h>
#include <stdarg.h>
#include <stdio.h>
#include <wchar.h>

/* ---- forwarding to the system version.dll ------------------------------- */
#define VERSION_EXPORTS(X)                                                      \
    X(GetFileVersionInfoA) X(GetFileVersionInfoByHandle) X(GetFileVersionInfoExA) \
    X(GetFileVersionInfoExW) X(GetFileVersionInfoSizeA) X(GetFileVersionInfoSizeExA) \
    X(GetFileVersionInfoSizeExW) X(GetFileVersionInfoSizeW) X(GetFileVersionInfoW) \
    X(VerFindFileA) X(VerFindFileW) X(VerInstallFileA) X(VerInstallFileW)       \
    X(VerLanguageNameA) X(VerLanguageNameW) X(VerQueryValueA) X(VerQueryValueW)

/* An export the system DLL lacks fails the call instead of jumping to 0. */
static UINT_PTR missing_export(void)
{
    SetLastError(ERROR_PROC_NOT_FOUND);
    return 0;
}

#define DECLARE_REAL(name) void *real_##name = (void *)missing_export;
VERSION_EXPORTS(DECLARE_REAL)

/* Each proxy jumps to the real function with the caller's registers and stack
 * untouched; the .def file exports proxy_X as X. */
#define DEFINE_PROXY(name)                                                     \
    __attribute__((naked)) void proxy_##name(void)                             \
    {                                                                          \
        __asm__ volatile("jmp *%0" : : "m"(real_##name));                     \
    }
VERSION_EXPORTS(DEFINE_PROXY)

/* This copy is the one in system32: its own path's folder is the system folder. */
static BOOL in_system_dir(HINSTANCE self)
{
    wchar_t own[MAX_PATH], sys[MAX_PATH];
    DWORD n = GetModuleFileNameW(self, own, MAX_PATH);
    UINT s = GetSystemDirectoryW(sys, MAX_PATH);
    if (!n || n >= MAX_PATH || !s || s >= MAX_PATH)
        return FALSE;
    wchar_t *slash = wcsrchr(own, L'\\');
    if (!slash)
        return FALSE;
    *slash = 0;
    return !_wcsicmp(own, sys);
}

static void bind_system_dll(BOOL system_copy)
{
    wchar_t path[MAX_PATH];
    HMODULE real;
    if (system_copy) {
        /* the system's version.dll is this file: Wine's sends these to kernelbase, and so does this one
         * (VerFindFile, VerInstallFile and GetFileVersionInfoByHandle aren't there: they fail) */
        real = LoadLibraryW(L"kernelbase.dll");
    } else {
        UINT n = GetSystemDirectoryW(path, MAX_PATH);
        if (!n || n > MAX_PATH - 16)
            return;
        wcscat(path, L"\\version.dll");
        real = LoadLibraryW(path);
    }
    if (!real)
        return;
#define BIND(name)                                                             \
    {                                                                          \
        FARPROC p = GetProcAddress(real, #name);                               \
        if (p)                                                                 \
            real_##name = (void *)p;                                           \
    }
    VERSION_EXPORTS(BIND)
}

/* ---- settings and log ---------------------------------------------------- */
static wchar_t exe_dir[MAX_PATH], exe_stem[MAX_PATH], ini_path[MAX_PATH];
static FILE *log_file;

static void log_line(const char *fmt, ...)
{
    if (!log_file)
        return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    fprintf(log_file, "%02u:%02u:%02u.%03u ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(log_file, fmt, ap);
    va_end(ap);
    fputc('\n', log_file);
    fflush(log_file);
}

static void find_exe(void)
{
    wchar_t path[MAX_PATH];
    DWORD n = GetModuleFileNameW(NULL, path, MAX_PATH);
    if (!n || n >= MAX_PATH)
        return;
    wchar_t *slash = wcsrchr(path, L'\\');
    wchar_t *name = slash ? slash + 1 : path;
    wcsncpy(exe_stem, name, MAX_PATH - 1);
    wchar_t *dot = wcsrchr(exe_stem, L'.');
    if (dot)
        *dot = 0;
    if (slash) {
        *slash = 0;
        wcsncpy(exe_dir, path, MAX_PATH - 1);
    }
    swprintf(ini_path, MAX_PATH, L"%ls\\uevr_loader.ini", exe_dir);
}

static void setting(const wchar_t *key, const wchar_t *def, wchar_t *out, DWORD n)
{
    GetPrivateProfileStringW(L"uevr_loader", key, def, out, n, ini_path);
}

static DWORD setting_ms(const wchar_t *key, DWORD def)
{
    return GetPrivateProfileIntW(L"uevr_loader", key, (INT)def, ini_path);
}

/* ---- waiting for the game ------------------------------------------------ */
static BOOL CALLBACK has_window(HWND w, LPARAM found)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (pid == GetCurrentProcessId() && IsWindowVisible(w)) {
        *(BOOL *)found = TRUE;
        return FALSE;
    }
    return TRUE;
}

static BOOL wait_for_window(DWORD timeout_ms)
{
    for (DWORD waited = 0; waited < timeout_ms; waited += 250) {
        BOOL found = FALSE;
        EnumWindows(has_window, (LPARAM)&found);
        if (found)
            return TRUE;
        Sleep(250);
    }
    return FALSE;
}

/* ---- UEVR's config.txt ----------------------------------------------------- */
/* UEVR stores "key=value" lines; replace the runtime line or add it. */
static void set_runtime(const wchar_t *runtime)
{
    wchar_t appdata[MAX_PATH], dir[MAX_PATH], file[MAX_PATH];
    if (!runtime[0])
        return;
    if (!GetEnvironmentVariableW(L"APPDATA", appdata, MAX_PATH)) {
        log_line("APPDATA is not set; config.txt left alone");
        return;
    }
    swprintf(dir, MAX_PATH, L"%ls\\UnrealVRMod", appdata);
    CreateDirectoryW(dir, NULL);
    swprintf(dir, MAX_PATH, L"%ls\\UnrealVRMod\\%ls", appdata, exe_stem);
    CreateDirectoryW(dir, NULL);
    swprintf(file, MAX_PATH, L"%ls\\config.txt", dir);

    static char text[256 * 1024], out[256 * 1024 + 512];
    size_t len = 0, used = 0;
    FILE *f = _wfopen(file, L"rb");
    if (f) {
        len = fread(text, 1, sizeof text - 1, f);
        fclose(f);
    }
    text[len] = 0;
    char value[MAX_PATH];
    WideCharToMultiByte(CP_UTF8, 0, runtime, -1, value, sizeof value, NULL, NULL);
    const char *key = "Frontend_RequestedRuntime=";
    int written = 0;
    for (char *line = text; *line;) {
        char *end = strchr(line, '\n');
        size_t n = end ? (size_t)(end - line + 1) : strlen(line);
        if (!strncmp(line, key, strlen(key))) {
            used += (size_t)snprintf(out + used, sizeof out - used, "%s%s\n", key, value);
            written = 1;
        } else {
            memcpy(out + used, line, n);
            used += n;
        }
        line += n;
    }
    if (!written)
        used += (size_t)snprintf(out + used, sizeof out - used, "%s%s%s\n",
                                 used && out[used - 1] != '\n' ? "\n" : "", key, value);
    f = _wfopen(file, L"wb");
    if (!f) {
        log_line("cannot write %ls", file);
        return;
    }
    fwrite(out, 1, used, f);
    fclose(f);
    log_line("%ls: %s%s", file, key, value);
}

/* ---- watching after UEVR is in ------------------------------------------------ */
#define MAX_MODULES 4096
static HMODULE seen_modules[MAX_MODULES];
static DWORD seen_count;

static DWORD list_modules(HMODULE *out, DWORD max)
{
    DWORD bytes = 0;
    if (!K32EnumProcessModules(GetCurrentProcess(), out, max * sizeof *out, &bytes))
        return 0;
    DWORD n = bytes / sizeof *out;
    return n < max ? n : max;
}

/* "name+0xoff" for an address in a loaded module, "?" outside any. */
static void owner_of(const void *addr, char *out, size_t n)
{
    HMODULE m = NULL;
    wchar_t path[MAX_PATH];
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            (LPCWSTR)addr, &m) || !GetModuleFileNameW(m, path, MAX_PATH)) {
        snprintf(out, n, "?");
        return;
    }
    const wchar_t *base = wcsrchr(path, L'\\');
    snprintf(out, n, "%.200ls+0x%llx", base ? base + 1 : path,
             (unsigned long long)((const char *)addr - (const char *)m));
}

/* The game's largest visible top-level window: the one UEVR's swapchain draws to. */
struct biggest { HWND wnd; LONG area; };
static BOOL CALLBACK biggest_window(HWND w, LPARAM arg)
{
    struct biggest *b = (struct biggest *)arg;
    DWORD pid = 0;
    RECT r;
    GetWindowThreadProcessId(w, &pid);
    if (pid != GetCurrentProcessId() || !IsWindowVisible(w) || !GetClientRect(w, &r))
        return TRUE;
    LONG area = (r.right - r.left) * (r.bottom - r.top);
    if (!b->wnd || area > b->area) {
        b->wnd = w;
        b->area = area;
    }
    return TRUE;
}

static LONGLONG file_size(const wchar_t *path)
{
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExW(path, GetFileExInfoStandard, &a))
        return -1;
    return ((LONGLONG)a.nFileSizeHigh << 32) | a.nFileSizeLow;
}

static void watch(DWORD seconds)
{
    static HMODULE now[MAX_MODULES];
    wchar_t appdata[MAX_PATH], uevr_log[MAX_PATH] = L"";
    if (GetEnvironmentVariableW(L"APPDATA", appdata, MAX_PATH))
        swprintf(uevr_log, MAX_PATH, L"%ls\\UnrealVRMod\\%ls\\log.txt", appdata, exe_stem);
    HWND last_wnd = NULL;
    LONG_PTR last_proc = 0;
    DWORD loaded_after = 0, last_report = 0, quiet_since = 0;
    LONGLONG log_size = -1;
    int stalled = 0;
    const DWORD start = GetTickCount();
    for (DWORD t = 0; t < seconds * 1000; t = GetTickCount() - start) {
        struct biggest b = {0};
        EnumWindows(biggest_window, (LPARAM)&b);
        if (b.wnd) {
            LONG_PTR proc = GetWindowLongPtrW(b.wnd, GWLP_WNDPROC);
            if (b.wnd != last_wnd || proc != last_proc) {
                char owner[MAX_PATH + 32];
                owner_of((const void *)proc, owner, sizeof owner);
                log_line("watch %lu ms: window %p (%ld px) procedure %p in %s", (unsigned long)t, (void *)b.wnd,
                         (long)b.area, (void *)proc, owner);
                last_wnd = b.wnd;
                last_proc = proc;
            }
        }
        DWORD n = list_modules(now, MAX_MODULES);
        if (n && t - last_report >= 5000) {
            char names[512] = "";
            size_t used = 0;
            DWORD added = 0;
            for (DWORD i = 0; i < n; i++) {
                DWORD j = 0;
                while (j < seen_count && seen_modules[j] != now[i])
                    j++;
                if (j < seen_count)
                    continue;
                if (++added <= 3) {
                    wchar_t path[MAX_PATH];
                    if (GetModuleFileNameW(now[i], path, MAX_PATH)) {
                        const wchar_t *base = wcsrchr(path, L'\\');
                        used += (size_t)snprintf(names + used, sizeof names - used, "%s%ls", used ? ", " : "",
                                                 base ? base + 1 : path);
                    }
                }
            }
            if (added) {
                loaded_after += added;
                log_line("watch %lu ms: %lu modules loaded since the last line (%lu since UEVR): %s%s",
                         (unsigned long)t, (unsigned long)added, (unsigned long)loaded_after, names,
                         added > 3 ? ", ..." : "");
            }
            memcpy(seen_modules, now, n * sizeof *now);
            seen_count = n;
            last_report = t;
        }
        if (uevr_log[0]) {
            LONGLONG size = file_size(uevr_log);
            if (size != log_size) {
                if (stalled)
                    log_line("watch %lu ms: UEVR's log grows again", (unsigned long)t);
                log_size = size;
                quiet_since = t;
                stalled = 0;
            } else if (!stalled && size > 0 && t - quiet_since >= 10000) {
                log_line("watch %lu ms: UEVR's log has not grown for 10 s (%lld bytes)", (unsigned long)t, size);
                stalled = 1;
            }
        }
        Sleep(250);
    }
    log_line("watch ends after %lu s", (unsigned long)seconds);
}

/* ---- a guard for UEVR's setting of console variables ------------------------------ */
/* UEVR's TConsoleVariableData<T>::set reads what the variable's data starts with, with nothing but a catch-all around
 * it. Where UEVR took another field for that data, the "address" is some number: on Windows the read faults, the
 * catch-all takes it and the setting is skipped. Here Wine's own modules sit from 0x80000000 up, and their code can be
 * run but not read; the PS5 ends the game for trying (State of Decay 2 645 and 646: t.MaxFPS "at" 0x8000025d). So the
 * address is asked about first, and one that can't be read raises what Windows would have. The bytes are the same in
 * the int and the float setter:
 *   mov $8,%edx; mov (%rdi),%rcx; call *IsBadReadPtr(%rip); cmp $1,%eax */
static const BYTE setter[] = {0xba, 8, 0, 0, 0, 0x48, 0x8b, 0x0f, 0xff, 0x15, 0, 0, 0, 0, 0x83, 0xf8, 0x01};
enum { SETTER_PATCHED = 14 };   /* up to the cmp */

static BOOL __attribute__((used)) WINAPI data_is_bad(const void *const *data)
{
    if (IsBadReadPtr(data, sizeof *data)) {
        const ULONG_PTR what[2] = {0, (ULONG_PTR)data};   /* a read, of this address */
        RaiseException(EXCEPTION_ACCESS_VIOLATION, 0, 2, what);
    }
    return IsBadReadPtr(*data, sizeof *data);
}

/* Called in place of those bytes: the data's address is in rdi, which the setter keeps. */
static void __attribute__((naked)) ask_first(void)
{
    __asm__ volatile("movq %rdi, %rcx\n\tjmp data_is_bad");
}

int guard_setters(HMODULE backend)
{
    const BYTE *base = (const BYTE *)backend;
    const IMAGE_NT_HEADERS *nt = (const IMAGE_NT_HEADERS *)(base + ((const IMAGE_DOS_HEADER *)base)->e_lfanew);
    const IMAGE_SECTION_HEADER *s = IMAGE_FIRST_SECTION(nt);
    int done = 0;
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; i++, s++) {
        if (!(s->Characteristics & IMAGE_SCN_MEM_EXECUTE) || s->Misc.VirtualSize < sizeof setter)
            continue;
        BYTE *code = (BYTE *)base + s->VirtualAddress, *last = code + s->Misc.VirtualSize - sizeof setter;
        for (BYTE *p = code; p <= last; p++) {
            if (p[0] != setter[0] || memcmp(p, setter, 10) || memcmp(p + SETTER_PATCHED, setter + SETTER_PATCHED, 3))
                continue;
            BYTE call[SETTER_PATCHED] = {0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xd0, 0x66, 0x90};   /* mov $,%rax; call *%rax */
            void (*const to)(void) = ask_first;
            DWORD old;
            memcpy(call + 2, &to, sizeof to);
            if (!VirtualProtect(p, sizeof call, PAGE_EXECUTE_READWRITE, &old))
                continue;
            memcpy(p, call, sizeof call);
            VirtualProtect(p, sizeof call, old, &old);
            FlushInstructionCache(GetCurrentProcess(), p, sizeof call);
            done++;
        }
    }
    return done;
}

/* ---- loading the backend ----------------------------------------------------- */
/* A game added for UEVR can have VR of its own (EXD 579, 607, 660: an OpenXR session at 60 fps with its own hand controls
 * until UEVR went in; then both stood still). Our OpenXR DLL (pc/wineopenxr) says whether a session is there. */
static BOOL game_has_vr(void)
{
    HMODULE xr = GetModuleHandleW(L"wineopenxr.dll");
    INT32(WINAPI *own)(void) = xr ? (INT32(WINAPI *)(void))(void *)GetProcAddress(xr, "gvrOwnVr") : NULL;
    return own && own() > 0;
}

static DWORD WINAPI loader_thread(void *arg)
{
    (void)arg;
    wchar_t backend[MAX_PATH], path[MAX_PATH], runtime[MAX_PATH];
    setting(L"backend", L"uevr\\UEVRBackend.dll", backend, MAX_PATH);
    setting(L"runtime", L"openxr_loader.dll", runtime, MAX_PATH);
    const DWORD delay = setting_ms(L"delay_ms", 5000);
    const DWORD timeout = setting_ms(L"window_timeout_ms", 120000);
    const DWORD watch_s = setting_ms(L"watch_s", 300);
    if (backend[0] && backend[1] == L':')
        wcsncpy(path, backend, MAX_PATH - 1);
    else
        swprintf(path, MAX_PATH, L"%ls\\%ls", exe_dir, backend);

    log_line("waiting for a window (timeout %lu ms), then %lu ms", (unsigned long)timeout, (unsigned long)delay);
    const BOOL shown = wait_for_window(timeout);
    log_line(shown ? "window shown" : "no window yet, loading anyway");
    Sleep(delay);
    set_runtime(runtime);

    /* openxr_loader.dll and UEVR's own DLLs are found beside the backend. */
    wchar_t dir[MAX_PATH];
    wcsncpy(dir, path, MAX_PATH - 1);
    wchar_t *slash = wcsrchr(dir, L'\\');
    if (slash) {
        *slash = 0;
        SetDllDirectoryW(dir);
    }
    seen_count = list_modules(seen_modules, MAX_MODULES);
    log_line("%lu modules loaded before UEVR", (unsigned long)seen_count);
    if (game_has_vr()) {
        log_line("the game already draws VR of its own: UEVR stays out");
        return 0;
    }
    HMODULE h = LoadLibraryW(path);
    log_line("LoadLibrary(%ls) -> %p (error %lu)", path, (void *)h, h ? 0ul : (unsigned long)GetLastError());
    if (h)
        log_line("%d places where UEVR sets a console variable ask before they read", guard_setters(h));
    if (h && watch_s)
        watch(watch_s);
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, void *reserved)
{
    (void)reserved;
    if (reason != DLL_PROCESS_ATTACH)
        return TRUE;
    DisableThreadLibraryCalls(instance);
    const BOOL system_copy = in_system_dir(instance);
    bind_system_dll(system_copy);
    find_exe();
    if (system_copy) {
        /* only for a game whose folder has our loader (a UEVR install): anything else just gets version.dll */
        wchar_t beside[MAX_PATH];
        swprintf(beside, MAX_PATH, L"%ls\\version.dll", exe_dir);
        if (!exe_dir[0] || GetFileAttributesW(beside) == INVALID_FILE_ATTRIBUTES)
            return TRUE;
    }
    /* one start a process: the copy beside the game loads the one in system32 to forward to, or the other way round */
    wchar_t once[64];
    swprintf(once, 64, L"Local\\gvr-uevr-loader-%lu", (unsigned long)GetCurrentProcessId());
    HANDLE mutex = CreateMutexW(NULL, FALSE, once);
    if (!mutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        if (mutex)
            CloseHandle(mutex);
        return TRUE;
    }
    /* the mutex is kept for the process's life */
    wchar_t log_path[MAX_PATH];
    swprintf(log_path, MAX_PATH, L"%ls\\uevr_loader.log", exe_dir);
    log_file = _wfopen(log_path, L"w");
    log_line("uevr_loader in %ls (%ls)%s", exe_dir, exe_stem, system_copy ? ", the copy in system32" : "");
    HANDLE t = CreateThread(NULL, 0, loader_thread, NULL, 0, NULL);
    if (t)
        CloseHandle(t);
    else
        log_line("CreateThread failed (%lu)", (unsigned long)GetLastError());
    return TRUE;
}
