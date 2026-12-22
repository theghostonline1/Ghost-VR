/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * ghostvr_jitmap.dll, part three: the working set Venture asks for.
 *
 * android.os.Debug.getMemoryInfo, ActivityManager.getProcessMemoryInfo and the memory lines of
 * /proc/self/status come from Venture's platform::process_memory (platform/win32/memory.cpp),
 * which counts the pages K32QueryWorkingSet lists. Wine has no MemoryWorkingSetInformation
 * (NtQueryVirtualMemory class 1, "Unknown information class"; upstream has only class 4), so the
 * query failed and Java got IllegalStateException "Process residency query failed": Robo Recall:
 * Unplugged's memory timer (Unreal's GameActivity$1 on Timer-0) died at its first tick (696).
 *
 * Here the list is made from VirtualQuery: every committed page that can be read. The console has
 * no swap and a title can't ask which pages are resident, so that is the closest answer; Venture's
 * own comment calls its figure an estimate too. The real call is tried once, so a Wine that knows
 * the class answers from then on. */
#include <windows.h>
#include <psapi.h>
#include <stddef.h>

void log_line(const char *text);

BOOL (WINAPI *real_K32QueryWorkingSet)(HANDLE, PVOID, DWORD);
static LONG real_answers = -1;   /* -1 not tried yet, 1 the real call answers, 0 it can't */

/* PSAPI_WORKING_SET_BLOCK.Protection: the memory manager's codes, not PAGE_* */
static ULONG_PTR block_protection(DWORD protect)
{
    switch (protect & 0xff) {
    case PAGE_READONLY: return 1;
    case PAGE_EXECUTE: return 2;
    case PAGE_EXECUTE_READ: return 3;
    case PAGE_READWRITE: return 4;
    case PAGE_WRITECOPY: return 5;
    case PAGE_EXECUTE_READWRITE: return 6;
    case PAGE_EXECUTE_WRITECOPY: return 7;
    default: return 0;
    }
}

/* QueryWorkingSet's answer for this process: TRUE with every entry, or FALSE with ERROR_BAD_LENGTH
 * and NumberOfEntries saying how many there are, as Windows does for a buffer too small. */
BOOL ghostvr_working_set(PVOID buffer, DWORD size)
{
    PSAPI_WORKING_SET_INFORMATION *ws = buffer;
    const SIZE_T head = offsetof(PSAPI_WORKING_SET_INFORMATION, WorkingSetInfo);
    MEMORY_BASIC_INFORMATION info;
    SYSTEM_INFO system;
    ULONG_PTR count = 0, room;
    BYTE *at, *end;

    if (!ws || size < head) {
        SetLastError(ERROR_BAD_LENGTH);
        return FALSE;
    }
    GetSystemInfo(&system);
    room = (size - head) / sizeof(PSAPI_WORKING_SET_BLOCK);
    at = system.lpMinimumApplicationAddress;
    end = system.lpMaximumApplicationAddress;
    while (at < end && VirtualQuery(at, &info, sizeof(info)) == sizeof(info)) {
        BYTE *next = (BYTE *)info.BaseAddress + info.RegionSize;

        if (info.State == MEM_COMMIT && block_protection(info.Protect) && !(info.Protect & PAGE_GUARD)) {
            ULONG_PTR pages = info.RegionSize / system.dwPageSize, i;
            ULONG_PTR flags = block_protection(info.Protect);

            /* images and mapped files are "shared" by this one process: Venture counts them as its own */
            if (info.Type != MEM_PRIVATE) flags |= (ULONG_PTR)1 << 8 | (ULONG_PTR)1 << 5;
            for (i = 0; i < pages && count + i < room; i++)
                ws->WorkingSetInfo[count + i].Flags = ((ULONG_PTR)info.BaseAddress + i * system.dwPageSize) | flags;
            count += pages;
        }
        if (next <= at) break;
        at = next;
    }
    ws->NumberOfEntries = count;
    if (count > room) {
        SetLastError(ERROR_BAD_LENGTH);
        return FALSE;
    }
    return TRUE;
}

BOOL WINAPI hook_K32QueryWorkingSet(HANDLE process, PVOID buffer, DWORD size)
{
    if (real_answers && real_K32QueryWorkingSet) {
        DWORD error;

        if (real_K32QueryWorkingSet(process, buffer, size)) {
            real_answers = 1;
            return TRUE;
        }
        error = GetLastError();
        if (error == ERROR_BAD_LENGTH || real_answers == 1 || GetProcessId(process) != GetCurrentProcessId()) {
            SetLastError(error);
            return FALSE;
        }
        if (InterlockedCompareExchange(&real_answers, 0, -1) == -1) {
            char text[160];
            wsprintfA(text, "jitmap: Wine has no working-set query (error %lu); the pages VirtualQuery finds committed answer it", error);
            log_line(text);
        }
    }
    if (GetProcessId(process) != GetCurrentProcessId()) {
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    return ghostvr_working_set(buffer, size);
}
