// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
/* Stand-in for a game module loaded after UEVR that subclasses the game window (Returnal 374). */
#include <windows.h>

static WNDPROC previous;
static LRESULT CALLBACK late_proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    return CallWindowProcW(previous, w, m, wp, lp);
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

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, void *reserved)
{
    (void)inst; (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        HWND w = NULL;
        EnumWindows(first, (LPARAM)&w);
        if (w)
            previous = (WNDPROC)SetWindowLongPtrW(w, GWLP_WNDPROC, (LONG_PTR)late_proc);
    }
    return TRUE;
}
