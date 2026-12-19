// SPDX-License-Identifier: GPL-3.0-or-later
// buttons.txt files as core/buttons.h reads them, a line each, for test_buttons.mjs: each button's target on the plain
// and on the second set, the switch, the D-pad, the buttons that stay on.
#include "buttons.h"
#include <stdio.h>
int main(int argc, char **argv)
{
    static char text[65536];
    for (int f = 1; f < argc; f++) {
        FILE *in = fopen(argv[f], "rb");
        const size_t n = in ? fread(text, 1, sizeof text, in) : 0;
        btn_map m;
        if (in)
            fclose(in);
        btn_parse(&m, text, n);
        for (int i = 0; i < 2 * BTN_N; i++)
            printf("%s ", m.to[i / BTN_N][i % BTN_N] == BTN_OFF ? "off" : btn_defs[m.to[i / BTN_N][i % BTN_N]].name);
        printf("%s %d %x %d\n", m.shift == BTN_OFF ? "off" : btn_defs[m.shift].name, m.dpad, m.stays, m.any);
    }
    return 0;
}
