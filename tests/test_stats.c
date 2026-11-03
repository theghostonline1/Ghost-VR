#include <stdio.h>
#include <string.h>
#include "gvr_stats.h"

static int fails;

static void expect(const char *got, const char *want)
{
    if (strcmp(got, want)) {
        printf("FAIL\n  got  %s\n  want %s\n", got, want);
        fails++;
    }
}

int main(void)
{
    char b[256];
    gvr_stats s;
    gvr_stats_init(&s);
    gvr_stats_format(b, sizeof b, &s);
    expect(b, "gvr: stats -s -Hz refreshes - handed - again - never - late - qfull - err - gpu -");

    s = (gvr_stats){10000, 120, 1200, 600, 0, 0, 3, 0, 0, 940};
    gvr_stats_format(b, sizeof b, &s);
    expect(b, "gvr: stats 10.0s 120Hz refreshes 1200 handed 600 again 0 never 0 late 3 qfull 0 err 0 gpu 0.9ms");

    s.never = GVR_UNKNOWN;
    s.gpu_us = 12960;
    s.window_ms = 9951;
    gvr_stats_format(b, sizeof b, &s);
    expect(b, "gvr: stats 10.0s 120Hz refreshes 1200 handed 600 again 0 never - late 3 qfull 0 err 0 gpu 13.0ms");

    /* cut to the buffer, always terminated */
    size_t n = gvr_stats_format(b, 12, &s);
    expect(b, "gvr: stats ");
    if (n != 11) {
        printf("FAIL cut length %zu\n", n);
        fails++;
    }
    printf("%s: test_stats\n", fails ? "FAIL" : "ok");
    return fails != 0;
}
