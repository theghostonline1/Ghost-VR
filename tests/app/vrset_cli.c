/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 * core/vrset.h's own reading of vr.ini files, for tests/app/test_vrset.mjs to hold the app's against:
 * vrset_cli <1 a PS4 game|2 a PC game> <file>...: each file's values on a line. */
#include <stdio.h>
#include <stdlib.h>
#include "vrset.h"

int main(int argc, char **argv)
{
    for (int i = 2; i < argc; i++) {
        static char text[1 << 16];
        FILE *f = fopen(argv[i], "rb");
        const size_t n = f ? fread(text, 1, sizeof text, f) : 0;
        if (f)
            fclose(f);
        float v[VRSET_N];
        for (int k = 0; k < VRSET_N; k++)
            v[k] = vrset_defs[k].def;
        vrset_parse(text, n, atoi(argv[1]), v);
        for (int k = 0; k < VRSET_N; k++)
            printf("%s%.5g", k ? " " : "", v[k]);
        printf("\n");
    }
    return 0;
}
