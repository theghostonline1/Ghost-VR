/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 theghostonline */
#include <windows.h>
#include <stdio.h>
/* A stand-in for Ghostrunner 687: with "movie" first the audio device through COM (mmdevapi from system32, as Unreal's
 * movie player), then the game's delay-load of version.dll; then it waits for the UEVR loader and says what came in. */
static const CLSID CLSID_MMDeviceEnumerator = {0xbcde0395, 0xe52f, 0x467c, {0x8e, 0x3d, 0xc4, 0x57, 0x92, 0x91, 0x69, 0x2e}};
static const IID IID_IMMDeviceEnumerator = {0xa95664d2, 0x9614, 0x4f35, {0xa7, 0x46, 0xde, 0x8d, 0xb6, 0x36, 0x17, 0xe6}};
int main(int argc, char **argv)
{
    GetSystemMetrics(0);
    if (argc > 1 && !strcmp(argv[1], "movie")) {
        CoInitializeEx(NULL, COINIT_MULTITHREADED);
        void *e = NULL;
        CoCreateInstance(&CLSID_MMDeviceEnumerator, NULL, CLSCTX_ALL, &IID_IMMDeviceEnumerator, &e);
    }
    HMODULE v = LoadLibraryW(L"version.dll");
    DWORD (WINAPI *size)(const wchar_t *, DWORD *) = (void *)GetProcAddress(v, "GetFileVersionInfoSizeW");
    DWORD h = 0, n = size ? size(L"C:\\windows\\system32\\kernel32.dll", &h) : 0;
    Sleep(2500);
    char starts[16] = "0";
    GetEnvironmentVariableA("GVR_BACKEND_STARTS", starts, sizeof starts);
    printf("RESULT backend starts %s, version info of kernel32 %lu bytes\n", starts, (unsigned long)n);
    return 0;
}
