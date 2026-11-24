// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
/* Stand-in UEVRBackend.dll: hooks the game window's procedure as UEVR's WindowsMessageHook does and writes
 * its log.txt (%APPDATA%\UnrealVRMod\game\log.txt) for a second, then goes quiet. */
#include <windows.h>
#include <stdio.h>

static WNDPROC original;
static LRESULT CALLBACK hook_proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    return CallWindowProcW(original, w, m, wp, lp);
}

static BOOL CALLBACK first(HWND w, LPARAM out)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (pid == GetCurrentProcessId() && IsWindowVisible(w)) {
        *(HWND *)out = w;
        return FALSE;
    }
    return TRUE;
}

static DWORD WINAPI run(void *arg)
{
    (void)arg;
    HWND w = NULL;
    EnumWindows(first, (LPARAM)&w);
    if (w)
        original = (WNDPROC)SetWindowLongPtrW(w, GWLP_WNDPROC, (LONG_PTR)hook_proc);
    wchar_t appdata[MAX_PATH], path[MAX_PATH];
    GetEnvironmentVariableW(L"APPDATA", appdata, MAX_PATH);
    swprintf(path, MAX_PATH, L"%ls\\UnrealVRMod", appdata);
    CreateDirectoryW(path, NULL);
    swprintf(path, MAX_PATH, L"%ls\\UnrealVRMod\\game", appdata);
    CreateDirectoryW(path, NULL);
    swprintf(path, MAX_PATH, L"%ls\\UnrealVRMod\\game\\log.txt", appdata);
    for (int i = 0; i < 5; i++) {
        FILE *f = _wfopen(path, L"a");
        if (f) {
            fprintf(f, "[info] frame %d\n", i);
            fclose(f);
        }
        Sleep(200);
    }
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, void *reserved)
{
    (void)inst; (void)reserved;
    if (reason == DLL_PROCESS_ATTACH)
        CloseHandle(CreateThread(NULL, 0, run, NULL, 0, NULL));
    return TRUE;
}
