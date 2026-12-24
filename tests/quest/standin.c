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
    HANDLE log, text = INVALID_HANDLE_VALUE;
    static char bytes_read[1000];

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
    /* 718: the game's own text file open, read in part, then read on after the stall line (its pointer moves) */
    {
        static const WCHAR *const dirs[] = {L"\\external", L"\\external\\Android", L"\\external\\Android\\data",
            L"\\external\\Android\\data\\com.test.game", L"\\external\\Android\\data\\com.test.game\\files",
            L"\\external\\Android\\data\\com.test.game\\files\\gamedata",
            L"\\external\\Android\\data\\com.test.game\\files\\gamedata\\TEXT"};
        static char bytes[5000];
        WCHAR gxt[1024];
        DWORD n;
        for (unsigned i = 0; i < sizeof(dirs) / sizeof(dirs[0]); i++) {
            wsprintfW(gxt, L"%s%s", data, dirs[i]);
            CreateDirectoryW(gxt, NULL);
        }
        lstrcatW(gxt, L"\\american.gxt");
        text = CreateFileW(gxt, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
        WriteFile(text, bytes, sizeof(bytes), &n, NULL);
        CloseHandle(text);
        text = CreateFileW(gxt, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        ReadFile(text, bytes, 1000, &n, NULL);
    }
    put(log, "       216.101   204 W [startup-snapshot] No first frame; logging guest thread state\n");
    Sleep(3000);
    {
        DWORD n;
        ReadFile(text, bytes_read, 1000, &n, NULL);
    }
    Sleep(9500);
    CloseHandle(text);
    CloseHandle(log);
    printf("sections %u\n", ghostvr_jitmap_sections());
    return 0;
}
