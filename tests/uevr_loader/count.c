/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 theghostonline */
/* A stand-in UEVR backend that counts its loads in the process (movie.c prints the count). */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
BOOL WINAPI DllMain(HINSTANCE h, DWORD r, void *p)
{
    (void)h, (void)p;
    if (r == DLL_PROCESS_ATTACH) {
        char b[16] = "0";
        GetEnvironmentVariableA("GVR_BACKEND_STARTS", b, sizeof b);
        snprintf(b, sizeof b, "%d", atoi(b) + 1);
        SetEnvironmentVariableA("GVR_BACKEND_STARTS", b);
    }
    return TRUE;
}
