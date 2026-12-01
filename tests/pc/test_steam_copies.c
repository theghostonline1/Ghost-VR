/* The tile shell's swap of every steam_api64.dll in a game's folder (pc/vrtitle/patches/0006, tile_steam_api_copies,
 * extracted by tests/run.sh): RoboCop: Rogue City (483) loaded Valve's Engine/Binaries/ThirdParty/Steamworks/
 * Steamv153/Win64/steam_api64.dll by path beside our emulator in its Binaries/Win64, and stopped on a dialog. Every
 * other copy is kept as .orig and replaced, the one already swapped and copies that are ours are left alone.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <dirent.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

static int settings_written;
static int tile_copy_file(const char *src, const char *dst, int only_missing)
{
    (void)only_missing;
    FILE *in = fopen(src, "rb"), *out = fopen(dst, "wb");
    char buf[4096];
    size_t n;
    if (!in || !out) return -1;
    while ((n = fread(buf, 1, sizeof buf, in)) > 0) fwrite(buf, 1, n, out);
    fclose(in);
    fclose(out);
    return 0;
}
static int tile_steam_settings(const char *dir, const char *api, unsigned *dlc)
{
    (void)dir; (void)api; (void)dlc;
    settings_written++;
    return 0;
}
#include "steam_copies.inc"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static void put(const char *path, size_t size)
{
    char dir[PATH_MAX], cmd[PATH_MAX + 16];
    snprintf(dir, sizeof dir, "%s", path);
    *strrchr(dir, '/') = 0;
    snprintf(cmd, sizeof cmd, "mkdir -p '%s'", dir);
    if (system(cmd) != 0) exit(2);
    FILE *f = fopen(path, "wb");
    for (size_t i = 0; i < size; i++) fputc('v', f);
    fclose(f);
}
static long size_of(const char *path) { struct stat st; return stat(path, &st) == 0 ? (long)st.st_size : -1; }

int main(void)
{
    char root[] = "/tmp/test_steam_copies_XXXXXX", p[PATH_MAX], q[PATH_MAX], ours[PATH_MAX];
    CHECK(mkdtemp(root) != NULL);
    snprintf(ours, sizeof ours, "%s/kit_steam_api64.dll", root);
    put(ours, 3000);                                    /* the emulator */
    snprintf(p, sizeof p, "%s/game/RoboCop/Binaries/Win64/steam_api64.dll", root);
    put(p, 3000);                                       /* already swapped by tile_steam_api */
    snprintf(p, sizeof p, "%s/game/Engine/Binaries/ThirdParty/Steamworks/Steamv153/Win64/steam_api64.dll", root);
    put(p, 400);                                        /* Valve's, loaded by Unreal by path */
    snprintf(p, sizeof p, "%s/game/Engine/Binaries/ThirdParty/Steamworks/Steamv153/Win64/Steam_Api64.DLL.bak", root);
    put(p, 10);                                         /* not a Steam API */
    char game[PATH_MAX], skip[PATH_MAX];
    snprintf(game, sizeof game, "%s/game", root);
    snprintf(skip, sizeof skip, "%s/game/RoboCop/Binaries/Win64", root);
    unsigned swapped = 0;
    CHECK(tile_steam_api_copies(game, skip, ours, 3000, 0, &swapped) == 0);
    snprintf(p, sizeof p, "%s/game/Engine/Binaries/ThirdParty/Steamworks/Steamv153/Win64/steam_api64.dll", root);
    snprintf(q, sizeof q, "%s.orig", p);
    CHECK(swapped == 1 && size_of(p) == 3000 && size_of(q) == 400 && settings_written == 1);
    snprintf(p, sizeof p, "%s/game/RoboCop/Binaries/Win64/steam_api64.dll.orig", root);
    CHECK(size_of(p) == -1);                            /* the one already ours: left alone */
    swapped = 0;
    CHECK(tile_steam_api_copies(game, skip, ours, 3000, 0, &swapped) == 0 && swapped == 0); /* again: nothing */
    snprintf(q, sizeof q, "rm -rf '%s'", root);
    if (system(q) != 0) fails++;
    printf("test_steam_copies: %s\n", fails ? "FAILED" : "all passed");
    return fails != 0;
}
