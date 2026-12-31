/* The tile shell's [registry] lines (pc/vrtitle/patches/0027-registry-values.patch, tile_reg_set, extracted into
 * reg_set.inc by tests/run.sh): a value added to a key that is there, replaced, left alone when it is so, a key made
 * new, a path with a backslash at its end and letters outside ASCII, and a line that isn't one refused.
 *   test_reg_set                  the checks
 *   test_reg_set <prefix> <line>  sets one line in a prefix (to look at it with Wine's reg query)
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "reg_set.inc"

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

static void put(const char *path, const char *text)
{
    FILE *f = fopen(path, "w");
    fputs(text, f);
    fclose(f);
}

int main(int argc, char **argv)
{
    if (argc == 3) return tile_reg_set(argv[1], argv[2]) < 0;
    char dir[] = "/tmp/test_reg_set_XXXXXX", user[PATH_MAX], machine[PATH_MAX];
    CHECK(mkdtemp(dir) != NULL);
    snprintf(user, sizeof(user), "%s/user.reg", dir);
    snprintf(machine, sizeof(machine), "%s/system.reg", dir);
    CHECK(tile_reg_set(dir, "HKCU\\Environment\\TF2VR_OPENXR = 1") == -1);   /* no prefix yet */
    static const char before[] = "WINE REGISTRY Version 2\n;; All keys relative to \\\\User\\\\S-1-5-21-0-0-0-1000\n\n"
        "[Control Panel\\\\Desktop] 1700000000\n#time=1da0000000000000\n\"UserPreferencesMask\"=hex:90,12,\\\n  07,80\n\"Z\"=\"1\"\n\n"
        "[Environment] 1700000000\n#time=1da0000000000000\n\"TEMP\"=str(2):\"%USERPROFILE%\\\\AppData\"\n\n"
        "[EnvironmentX] 1700000000\n#time=1da0000000000000\n\"TF2VR_OPENXR\"=\"0\"\n";
    put(user, before);
    CHECK(tile_reg_set(dir, "HKCU\\Environment\\TF2VR_OPENXR = 1") == 1);
    CHECK(strstr(slurp(user), "[Environment] 1700000000\n#time=1da0000000000000\n\"TF2VR_OPENXR\"=\"1\"\n\"TEMP\"=str(2)"));
    CHECK(strstr(slurp(user), "[EnvironmentX] 1700000000\n#time=1da0000000000000\n\"TF2VR_OPENXR\"=\"0\"\n"));
    CHECK(strlen(slurp(user)) == strlen(before) + strlen("\"TF2VR_OPENXR\"=\"1\"\n"));
    CHECK(tile_reg_set(dir, "HKCU\\Environment\\TF2VR_OPENXR = 1") == 0);
    CHECK(tile_reg_set(dir, "HKCU\\environment\\tf2vr_openxr = 2") == 1);     /* Windows' names have no case */
    CHECK(strstr(slurp(user), "\"tf2vr_openxr\"=\"2\"\n\"TEMP\"") && !strstr(slurp(user), "\"TF2VR_OPENXR\"=\"1\""));
    CHECK(tile_reg_set(dir, "HKCU\\Control Panel\\Desktop\\UserPreferencesMask = x") == 1);   /* over two lines */
    CHECK(strstr(slurp(user), "\n\"UserPreferencesMask\"=\"x\"\n\"Z\"=\"1\"\n"));
    put(machine, "WINE REGISTRY Version 2\n\n[Software\\\\Respawn] 1700000000\n");
    CHECK(tile_reg_set(dir, "HKLM\\Software\\Respawn\\Titanfall2\\Install Dir = Z:\\data\\playden-games\\ea-1039093\\") == 1);
    CHECK(tile_reg_set(dir, "HKLM\\Software\\Respawn\\Titanfall2\\Locale = fr_FR") == 1);
    CHECK(strstr(slurp(machine), "\n[Software\\\\Respawn\\\\Titanfall2] "));
    CHECK(strstr(slurp(machine), "\n\"Install Dir\"=\"Z:\\\\data\\\\playden-games\\\\ea-1039093\\\\\"\n"));
    CHECK(strstr(slurp(machine), "\n\"Locale\"=\"fr_FR\"\n"));
    CHECK(tile_reg_set(dir, "HKLM\\Software\\Respawn\\Titanfall2\\Install Dir = Z:\\data\\playden-games\\ea-1039093\\") == 0);
    CHECK(tile_reg_set(dir, "HKLM\\Software\\Respawn\\Name = J\xc3\xa9 \"x\"") == 1);
    CHECK(strstr(slurp(machine), "[Software\\\\Respawn] 1700000000\n\"Name\"=\"J\\x00e9 \\\"x\\\"\"\n"));
    CHECK(tile_reg_set(dir, "HKCR\\x\\y = 1") == -1 && tile_reg_set(dir, "HKCU\\Environment = 1") == -1);
    CHECK(tile_reg_set(dir, "HKCU\\Environment\\A=1") == -1 && tile_reg_set(dir, "HKCU\\Environment\\ = 1") == -1);
    CHECK(tile_reg_set(dir, "HKLM\\Software\\Respawn\\Name = \xff") == -1);
    unlink(user);
    unlink(machine);
    rmdir(dir);
    printf("test_reg_set: %s\n", failures ? "FAILED" : "all passed");
    return failures != 0;
}
