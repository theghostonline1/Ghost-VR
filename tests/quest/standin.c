/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * A stand-in for venture-runtime.exe: it imports ghostvr_jitmap.dll (as venture_patch.py makes the real one do),
 * so the DLL patches this exe's imports, and writes its log the way Venture does (append: offset all ones) to the
 * file named by --log. Lines from 696's venture.log go in; tests/quest/run.sh reads what the DLL added after them.
 * Arguments: --game <install> --log <venture.log> --data <account data> */
#include <windows.h>
#include <psapi.h>
#include <stdio.h>
#include <string.h>

__declspec(dllimport) unsigned ghostvr_jitmap_sections(void);

static void put(HANDLE log, const char *text)
{
    OVERLAPPED end = { 0 };
    DWORD n;
    end.Offset = end.OffsetHigh = MAXDWORD;
    WriteFile(log, text, (DWORD)strlen(text), &n, &end);
}

static int arg(const WCHAR *name, WCHAR *out)
{
    const WCHAR *at = wcsstr(GetCommandLineW(), name);
    int n = 0;
    if (!at) return 0;
    for (at += lstrlenW(name); *at == L' '; at++) {}
    if (*at == L'"') for (at++; *at && *at != L'"' && n < 1023; at++) out[n++] = *at;
    else for (; *at && *at != L' ' && n < 1023; at++) out[n++] = *at;
    out[n] = 0;
    return n;
}

int main(void)
{
    WCHAR path[1024], data[1024];
    char utf[2048], line[4096];
    static ULONG_PTR ws[1 << 20];
    HANDLE log;

    if (!arg(L"--log", path) || !arg(L"--data", data)) return 2;
    log = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, CREATE_ALWAYS, 0, NULL);
    if (log == INVALID_HANDLE_VALUE) return 3;
    put(log, "       165.579    36 I [launch] Process started\n");
    WideCharToMultiByte(CP_UTF8, 0, data, -1, utf, sizeof(utf), NULL, NULL);
    snprintf(line, sizeof(line), "       165.625    36 I [obb] Could not link %s/external/Android/obb\\com.test.game to the "
             "expansion files beside the install: General failure.\n", utf);
    put(log, line);
    printf("working set through the exe's import: %s\n",
           K32QueryWorkingSet(GetCurrentProcess(), ws, sizeof(ws)) ? "answered" : "failed");
    put(log, "       216.101   204 W [startup-snapshot] No first frame; logging guest thread state\n");
    Sleep(1500);
    CloseHandle(log);
    printf("sections %u\n", ghostvr_jitmap_sections());
    return 0;
}
