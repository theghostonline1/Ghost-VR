/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * up_qssr.h: what QSSR's two Windows halves share, gvr_qssr.c for DirectX 12 and gvr_xess.c for DirectX 11: their line to the
 * console's side (qssr/qssr.c, through wineopenxr.dll's gvrQssr), the library's file, and how a picture fills QSSR's sizes. */
#ifndef UP_QSSR_H
#define UP_QSSR_H
#include "up_dx.h"
#include "qssr_ask.h"
#ifndef VULKAN_DLL
#define VULKAN_DLL L"vulkan-1.dll" /* the tests have their own */
#endif
static HMODULE g_self;

/* -- the console's side ---------------------------------------------------------------------------------------------------- */
static bool qssr(qssr_ask *a)
{
    static ask_fn fn;
    if (!fn) {
        HMODULE m = GetModuleHandleW(L"wineopenxr.dll");
        m = m ? m : LoadLibraryW(L"wineopenxr.dll"); /* a flat game has no use for it otherwise */
        fn = m ? (ask_fn)(void *)GetProcAddress(m, "gvrQssr") : NULL;
    }
    a->size = sizeof *a, a->result = QSSR_E_ASK, a->say[0] = 0; /* it stays that way when nobody answers */
    if (fn)
        fn(a);
    if (a->result && !a->say[0])
        snprintf(a->say, sizeof a->say, "no answer from this Ghost VR engine");
    return a->result == 0;
}
static bool library_open(void)
{
    static volatile LONG told;
    qssr_ask a = {.op = QSSR_OPEN};
    wchar_t path[MAX_PATH];
    const DWORD n = GetModuleFileNameW(g_self, path, MAX_PATH);
    wchar_t *slash = n && n < MAX_PATH ? wcsrchr(path, L'\\') : NULL;
    static const wchar_t file[] = L"libScePsmlMfsr2b.prx";
    if (!slash || (size_t)(slash + 1 - path) + sizeof file / 2 > MAX_PATH)
        return false;
    wcscpy(slash + 1, file);
    char *(CDECL *unix_name)(const wchar_t *) = (void *)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "wine_get_unix_file_name");
    char *name = unix_name ? unix_name(path) : NULL;
    snprintf(a.path, sizeof a.path, "%s", name ? name : "");
    if (name)
        HeapFree(GetProcessHeap(), 0, name);
    const bool ok = qssr(&a);
    if (!ok)
        say("QSSR: %s", a.say);
    else if (!InterlockedExchange(&told, 1))
        say("%s", a.say);
    return ok;
}

/* How many pixels of a side QSSR is given, for `in` of the game's that make `out` of the finished picture, of which QSSR
 * draws `drawn`. It stretches what it is given over all of its own size, which is a little more than the game's: so it is
 * given as much more, the picture's edge repeated. Whole pixels are not quite as much: the way back makes up for the rest
 * (stretch), and for all of it when the game's picture is bigger than QSSR draws. */
static uint32_t qssr_fill(uint32_t in, uint32_t out, uint32_t drawn, float *stretch)
{
    uint32_t f = drawn <= out ? in : (uint32_t)(((uint64_t)in * drawn + out / 2) / out);
    const uint32_t least = (drawn + QSSR_LEAST_SHARE - 1) / QSSR_LEAST_SHARE;
    f = f < least ? least : f > drawn ? drawn : f;
    *stretch = (float)((double)in * drawn / ((double)out * f));
    if (fabsf(*stretch - 1) * (float)out < 0.0625f)
        *stretch = 1;
    return f;
}

#endif
