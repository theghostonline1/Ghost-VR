/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * mock_runtime.c: a wineopenxr.dll that is only gvrUpscale(): it answers from the test and writes down what is said. */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "upscale.h"
__declspec(dllexport) gvr_upscale mock_answer, mock_seen;
__declspec(dllexport) char mock_said[1 << 16];
__declspec(dllexport) INT32 WINAPI gvrUpscale(void *p)
{
    gvr_upscale *a = p;
    if (a->size != sizeof *a)
        return -1;
    if (a->say[0]) {
        const size_t n = strlen(mock_said);
        snprintf(mock_said + n, sizeof mock_said - n, "%s\n", a->say);
        return 0;
    }
    mock_seen = *a;
    a->running = mock_answer.running, a->backend = mock_answer.backend, a->where = mock_answer.where, a->part = mock_answer.part;
    memcpy(a->at, mock_answer.at, sizeof a->at);
    a->aspect = mock_answer.aspect;
    return 0;
}
