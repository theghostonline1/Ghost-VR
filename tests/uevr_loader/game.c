// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
/* Stand-in Unreal game for tests/uevr_loader: imports version.dll (the loader), shows a window, and
 * loads late.dll after the loader has put the backend in, as a slow copy loads its modules after UEVR. */
#include <windows.h>

static LRESULT CALLBACK game_proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    return DefWindowProcW(w, m, wp, lp);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, LPWSTR cmd, int show)
{
    (void)prev; (void)show;
    LoadLibraryW(L"wineopenxr.dll"); /* only there in the run of a game with VR of its own */
    GetFileVersionInfoSizeW(L"kernel32.dll", NULL); /* keeps the version.dll import */
    WNDCLASSW c = {0};
    c.lpfnWndProc = game_proc;
    c.hInstance = inst;
    c.lpszClassName = L"UnrealWindow";
    RegisterClassW(&c);
    HWND w = CreateWindowW(L"UnrealWindow", L"game", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 640, 360, NULL, NULL, inst, NULL);
    const DWORD late_ms = cmd && cmd[0] ? (DWORD)_wtoi(cmd) : 2500, run_ms = 14000, start = GetTickCount();
    int late = 0;
    while (GetTickCount() - start < run_ms) {
        MSG m;
        while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        if (!late && late_ms && GetTickCount() - start >= late_ms) {
            LoadLibraryW(L"late.dll");
            late = 1;
        }
        Sleep(20);
    }
    DestroyWindow(w);
    return 0;
}
