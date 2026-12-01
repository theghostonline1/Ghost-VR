/* The tile shell's registry step (pc/vrtitle/patches/0005-prefix-registry.patch, tile_reg_ensure, extracted into
 * reg_ensure.inc by tests/run.sh): a key a prefix lacks is appended in Wine's own file format, a key it has is
 * left alone, a key whose name only starts the same doesn't count, and a missing file is an error.
 *   test_reg_ensure                 the checks
 *   test_reg_ensure media <prefix>  writes the media key into <prefix>/user.reg (tests/winedmo/run.sh: Wine itself
 *                                   reads it there, with its server stopped, as the shell writes before Wine starts)
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "reg_ensure.inc"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static char *slurp(const char *path)
{
    static char text[65536];
    FILE *f = fopen(path, "r");
    size_t n = f ? fread(text, 1, sizeof(text) - 1, f) : 0;
    if (f) fclose(f);
    text[n] = 0;
    return text;
}

int main(int argc, char **argv)
{
    if (argc == 3 && !strcmp(argv[1], "media"))
        return tile_reg_ensure(argv[2], "user.reg", "Software\\\\Wine\\\\MediaFoundation",
                               "\"DisableGstByteStreamHandler\"=dword:00000001") < 0;
    char dir[] = "/tmp/test_reg_ensure_XXXXXX", path[PATH_MAX];
    CHECK(mkdtemp(dir) != NULL);
    CHECK(tile_reg_ensure(dir, "user.reg", "Software\\\\Wine", "\"a\"=dword:1") == -1);
    snprintf(path, sizeof(path), "%s/user.reg", dir);
    FILE *f = fopen(path, "w");
    fputs("WINE REGISTRY Version 2\n;; All keys relative to \\\\User\\\\S-1-5-21-0-0-0-1000\n\n"
          "[Software\\\\Wine\\\\MediaFoundationX] 1700000000\n#time=1da0000000000000\n\"x\"=dword:00000001\n", f);
    fclose(f);
    CHECK(tile_reg_ensure(dir, "user.reg", "Software\\\\Wine\\\\MediaFoundation",
                          "\"DisableGstByteStreamHandler\"=dword:00000001") == 1);
    const char *text = slurp(path);
    CHECK(strstr(text, "\n[Software\\\\Wine\\\\MediaFoundation] ") != NULL);
    CHECK(strstr(text, "\n#time=") != NULL && strstr(text, "\"DisableGstByteStreamHandler\"=dword:00000001\n") != NULL);
    CHECK(strstr(text, "[Software\\\\Wine\\\\MediaFoundationX] 1700000000") != NULL);
    CHECK(tile_reg_ensure(dir, "user.reg", "Software\\\\Wine\\\\MediaFoundation", "\"other\"=dword:2") == 0);
    CHECK(strstr(slurp(path), "\"other\"") == NULL);
    unlink(path);
    rmdir(dir);
    printf("test_reg_ensure: %s\n", failures ? "FAILED" : "all passed");
    return failures != 0;
}
