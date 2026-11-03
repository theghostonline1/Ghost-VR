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
 * The log is uevr_loader.log beside the exe.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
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

static void bind_system_dll(void)
{
    wchar_t path[MAX_PATH];
    UINT n = GetSystemDirectoryW(path, MAX_PATH);
    if (!n || n > MAX_PATH - 16)
        return;
    wcscat(path, L"\\version.dll");
    HMODULE real = LoadLibraryW(path);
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

/* ---- loading the backend ----------------------------------------------------- */
static DWORD WINAPI loader_thread(void *arg)
{
    (void)arg;
    wchar_t backend[MAX_PATH], path[MAX_PATH], runtime[MAX_PATH];
    setting(L"backend", L"uevr\\UEVRBackend.dll", backend, MAX_PATH);
    setting(L"runtime", L"openxr_loader.dll", runtime, MAX_PATH);
    const DWORD delay = setting_ms(L"delay_ms", 5000);
    const DWORD timeout = setting_ms(L"window_timeout_ms", 120000);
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
    HMODULE h = LoadLibraryW(path);
    log_line("LoadLibrary(%ls) -> %p (error %lu)", path, (void *)h, h ? 0ul : (unsigned long)GetLastError());
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, void *reserved)
{
    (void)reserved;
    if (reason != DLL_PROCESS_ATTACH)
        return TRUE;
    DisableThreadLibraryCalls(instance);
    bind_system_dll();
    find_exe();
    wchar_t log_path[MAX_PATH];
    swprintf(log_path, MAX_PATH, L"%ls\\uevr_loader.log", exe_dir);
    log_file = _wfopen(log_path, L"w");
    log_line("uevr_loader in %ls (%ls)", exe_dir, exe_stem);
    HANDLE t = CreateThread(NULL, 0, loader_thread, NULL, 0, NULL);
    if (t)
        CloseHandle(t);
    else
        log_line("CreateThread failed (%lu)", (unsigned long)GetLastError());
    return TRUE;
}
