/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * A stand-in for the Java runtime's java.dll (and nio.dll, the same file under that name): it reaches files through
 * the four KERNEL32 imports ghostvr_jitmap.dll's obbview.c patches, as java.io.File.exists/length/list and streams do
 * (WinNTFileSystem_md.c, io_util_md.c). */
#include <windows.h>

__declspec(dllexport) int java_exists(const WCHAR *path)
{
    WIN32_FILE_ATTRIBUTE_DATA data;
    return GetFileAttributesExW(path, GetFileExInfoStandard, &data) != 0;
}

__declspec(dllexport) int java_is_folder(const WCHAR *path)
{
    DWORD attributes = GetFileAttributesW(path);
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY);
}

__declspec(dllexport) LONGLONG java_length(const WCHAR *path)
{
    WIN32_FILE_ATTRIBUTE_DATA data;
    if (!GetFileAttributesExW(path, GetFileExInfoStandard, &data)) return -1;
    return ((LONGLONG)data.nFileSizeHigh << 32) | data.nFileSizeLow;
}

/* the first bytes of a file opened for reading (FileInputStream) */
__declspec(dllexport) int java_read(const WCHAR *path, char *out, DWORD n)
{
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    DWORD got = 0;
    if (file == INVALID_HANDLE_VALUE) return -1;
    ReadFile(file, out, n, &got, NULL);
    CloseHandle(file);
    return (int)got;
}

/* File.list(): is name in the folder? */
__declspec(dllexport) int java_lists(const WCHAR *folder, const WCHAR *name)
{
    WCHAR pattern[2048];
    WIN32_FIND_DATAW found;
    HANDLE search;
    int seen = 0;
    wsprintfW(pattern, L"%s\\*", folder);
    if ((search = FindFirstFileW(pattern, &found)) == INVALID_HANDLE_VALUE) return 0;
    do seen |= !lstrcmpiW(found.cFileName, name); while (FindNextFileW(search, &found));
    FindClose(search);
    return seen;
}
