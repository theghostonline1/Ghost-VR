// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
/* Stand-in wineopenxr.dll for tests/uevr_loader: says whether the game has an OpenXR session (GVR_OWN_VR) */
#include <windows.h>

__declspec(dllexport) INT32 WINAPI gvrOwnVr(void)
{
    wchar_t v[4] = L"";
    GetEnvironmentVariableW(L"GVR_OWN_VR", v, 4);
    return v[0] == L'1';
}
