// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Steam's library list for games that find SteamVR through it (pc/vrtitle/patches/0022, tile_steam_libraries), on a
// stand-in prefix made by the tile shell's OpenXR step (0007). The game's own check is played here as VR Kanojo's does it
// (w24): SteamPath from the registry, <SteamPath>\steamapps\libraryfolders.vdf, then each library's
// steamapps\common\SteamVR\steamxr_win64.json, which has to be there and be the file ActiveRuntime names, letter for
// letter. Before 0022 the list is missing and the check fails, as the game's "OpenXR runtime must be set to SteamVR" box
// says; after it the check passes with Steam offline (SteamPath the prefix's Steam folder, report 636) and with Steam
// online (SteamPath the Steam host's folder, as engine/steam-host's WriteRegistry sets it).
#include <ctype.h>
#include <dirent.h>
#include <limits.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#define PW_GAME_HELPER_PATH_CAPACITY 260
static char z_root[PATH_MAX];
#define TILE_Z_ROOT z_root
#include "openxr_steamvr.inc"
#include "steam_libraries.inc"

static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)
static char *slurp(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    static char buf[1 << 16];
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    return buf;
}

// A registry value as Wine's .reg file holds it ("name"="value", backslashes doubled), unescaped.
static int reg_value(const char *file, const char *name, char *out, size_t size)
{
    char want[128];
    const char *text = slurp(file), *at;
    size_t n = 0;
    snprintf(want, sizeof want, "\"%s\"=\"", name);
    if (!text || !(at = strstr(text, want))) return 0;
    for (at += strlen(want); *at && *at != '"' && n + 1 < size; at++) {
        if (*at == '\\' && at[1]) at++;
        out[n++] = *at;
    }
    out[n] = 0;
    return 1;
}

// A Windows path to the file in the stand-in: C: is the prefix's drive_c, Z: the stand-in root; each part found without
// regard to case, as Wine does.
static int unix_path(const char *prefix, const char *win, char *out, size_t size)
{
    char rest[PATH_MAX], *part, *save;
    if (!isalpha((unsigned char)win[0]) || win[1] != ':') return 0;
    if (tolower((unsigned char)win[0]) == 'c') snprintf(out, size, "%s/drive_c", prefix);
    else if (tolower((unsigned char)win[0]) == 'z') snprintf(out, size, "%s", z_root);
    else return 0;
    snprintf(rest, sizeof rest, "%s", win + 2);
    for (char *c = rest; *c; c++) if (*c == '\\') *c = '/';
    for (part = strtok_r(rest, "/", &save); part; part = strtok_r(NULL, "/", &save)) {
        DIR *d = opendir(out);
        struct dirent *e;
        int found = 0;
        if (!d) return 0;
        while ((e = readdir(d)))
            if (!strcasecmp(e->d_name, part)) { found = 1; break; }
        if (found) snprintf(out + strlen(out), size - strlen(out), "/%s", e->d_name);
        closedir(d);
        if (!found) return 0;
    }
    return 1;
}

// The game's check. 1 when a library's SteamVR manifest is there and is ActiveRuntime's file; why says what failed.
static int game_finds_steamvr(const char *prefix, const char **why)
{
    char reg[PATH_MAX], steam_path[PATH_MAX], active[PATH_MAX], vdf_win[PATH_MAX], vdf[PATH_MAX], json[PATH_MAX], file[PATH_MAX];
    const char *text;
    snprintf(reg, sizeof reg, "%s/user.reg", prefix);
    if (!reg_value(reg, "SteamPath", steam_path, sizeof steam_path)) return *why = "no SteamPath", 0;
    snprintf(reg, sizeof reg, "%s/system.reg", prefix);
    if (!reg_value(reg, "ActiveRuntime", active, sizeof active)) return *why = "no ActiveRuntime", 0;
    snprintf(vdf_win, sizeof vdf_win, "%s\\steamapps\\libraryfolders.vdf", steam_path);
    if (!unix_path(prefix, vdf_win, vdf, sizeof vdf) || !(text = slurp(vdf))) return *why = "no libraryfolders.vdf", 0;
    static char copy[1 << 16];
    snprintf(copy, sizeof copy, "%s", text);
    for (const char *at = copy; (at = strstr(at, "\"path\"")); ) {
        char library[PATH_MAX];
        size_t n = 0;
        at += 6;
        while (*at == '\t' || *at == ' ') at++;
        if (*at++ != '"') continue;
        for (; *at && *at != '"' && n + 1 < sizeof library; at++) {
            if (*at == '\\' && at[1]) at++;
            library[n++] = *at;
        }
        library[n] = 0;
        snprintf(json, sizeof json, "%s\\steamapps\\common\\SteamVR\\steamxr_win64.json", library);
        if (unix_path(prefix, json, file, sizeof file) && !strcmp(json, active)) return *why = "", 1;
    }
    return *why = "no library holds ActiveRuntime's manifest", 0;
}

static void write_file(const char *path, const char *text)
{
    FILE *f = fopen(path, "w");
    fputs(text, f);
    fclose(f);
}

int main(void)
{
    char prefix[] = "/tmp/gvr-steamlib-XXXXXX", path[PATH_MAX], where[PATH_MAX], client[PATH_MAX];
    const char *why = "";
    if (!mkdtemp(prefix)) return 1;
    snprintf(z_root, sizeof z_root, "%s/z", prefix);
    mkdir(z_root, 0777);
    // the kit's prefix as the shell finds it (kit028 pcvr/prefix): its OpenXR key, Steam's keys from 0005
    snprintf(path, sizeof path, "%s/system.reg", prefix);
    write_file(path, "WINE REGISTRY Version 2\n\n[Software\\\\Khronos\\\\OpenXR\\\\1] 1794915186\n#time=1dd768769e10500\n"
                     "\"ActiveRuntime\"=\"C:\\\\windows\\\\system32\\\\wineopenxr64.json\"\n");
    snprintf(path, sizeof path, "%s/user.reg", prefix);
    write_file(path, "WINE REGISTRY Version 2\n\n[Software\\\\Valve\\\\Steam] 1\n\"Language\"=\"english\"\n"
                     "\"SteamExe\"=\"c:/program files (x86)/steam/steam.exe\"\n\"SteamPath\"=\"c:/program files (x86)/steam\"\n");
    EXPECT("0007 made SteamVR's manifest and ActiveRuntime", tile_openxr_steamvr(prefix) == 1);
    EXPECT("before 0022: the game's check fails (the box)", !game_finds_steamvr(prefix, &why) && !strcmp(why, "no libraryfolders.vdf"));
    printf("     (%s)\n", why);

    // Steam offline (636): SteamPath is the prefix's Steam folder
    char steam[PATH_MAX];
    snprintf(steam, sizeof steam, "%s/drive_c/Program Files (x86)/Steam", prefix);
    EXPECT("offline: the list written", tile_steam_libraries(steam, NULL) == 1);
    snprintf(path, sizeof path, "%s/steamapps/libraryfolders.vdf", steam);
    const char *vdf = slurp(path);
    EXPECT("offline: one library, Steam's folder, SteamVR (250820) in it", vdf && strstr(vdf,
        "\"libraryfolders\"\n{\n\t\"0\"\n\t{\n\t\t\"path\"\t\t\"C:\\\\Program Files (x86)\\\\Steam\"\n") &&
        strstr(vdf, "\t\t\t\"250820\"\t\t\"0\"\n") && !strstr(vdf, "\t\"1\"\n"));
    EXPECT("offline: the game's check passes", game_finds_steamvr(prefix, &why));
    printf("     (%s)\n", why);
    char before[1 << 16];
    snprintf(before, sizeof before, "%s", slurp(path));
    EXPECT("offline again: nothing to change", tile_steam_libraries(steam, NULL) == 0 && !strcmp(before, slurp(path)));

    // Steam online: the host's WriteRegistry sets SteamPath to its folder, Z:\data\ghostvr\steam-client\client
    snprintf(client, sizeof client, "%s/data/ghostvr/steam-client/client", z_root);
    for (char *c = client + strlen(z_root) + 1; (c = strchr(c, '/')); c++) { *c = 0; mkdir(client, 0777); *c = '/'; }
    mkdir(client, 0777);
    snprintf(path, sizeof path, "%s/user.reg", prefix);
    write_file(path, "WINE REGISTRY Version 2\n\n[Software\\\\Valve\\\\Steam] 1\n"
                     "\"SteamPath\"=\"Z:\\\\data\\\\ghostvr\\\\steam-client\\\\client\"\n");
    EXPECT("online, before 0022: the game's check fails", !game_finds_steamvr(prefix, &why));
    EXPECT("online: the list written in the host's folder",
           tile_steam_host_libraries("Z:\\data\\ghostvr\\steam-client\\client\\steam.exe", where, sizeof where) == 1 &&
           !strcmp(where, client));
    snprintf(path, sizeof path, "%s/steamapps/libraryfolders.vdf", client);
    vdf = slurp(path);
    EXPECT("online: library 0 the host's folder, 1 the prefix's Steam with SteamVR", vdf &&
        strstr(vdf, "\t\"0\"\n\t{\n\t\t\"path\"\t\t\"Z:\\\\data\\\\ghostvr\\\\steam-client\\\\client\"\n") &&
        strstr(vdf, "\t\"1\"\n\t{\n\t\t\"path\"\t\t\"C:\\\\Program Files (x86)\\\\Steam\"\n") &&
        strstr(vdf, "\t\t\t\"250820\"\t\t\"0\"\n"));
    EXPECT("online: the game's check passes", game_finds_steamvr(prefix, &why));
    printf("     (%s)\n", why);
    // a list there without SteamVR's library (Valve's client writing its own folder only): written over
    write_file(path, "\"libraryfolders\"\n{\n\t\"0\"\n\t{\n\t\t\"path\"\t\t\"Z:\\\\data\\\\ghostvr\\\\steam-client\\\\client\"\n"
                     "\t\t\"apps\"\n\t\t{\n\t\t}\n\t}\n}\n");
    EXPECT("online: a list without SteamVR's library is written over",
           tile_steam_host_libraries("Z:\\data\\ghostvr\\steam-client\\client\\steam.exe", where, sizeof where) == 2 &&
           game_finds_steamvr(prefix, &why));
    EXPECT("online again: nothing to change",
           tile_steam_host_libraries("Z:\\data\\ghostvr\\steam-client\\client\\steam.exe", where, sizeof where) == 0);
    EXPECT("a helper not on Z: is left alone", tile_steam_host_libraries("C:\\x\\steam.exe", where, sizeof where) == -3 &&
           tile_steam_host_libraries("steam.exe", where, sizeof where) == -3);
    snprintf(path, sizeof path, "%s/nowhere", prefix);
    EXPECT("a folder that can't be made: -1", tile_steam_libraries(path, NULL) == -1);
    printf("%s: steam libraries %d failures\n", fails ? "FAIL" : "PASS", fails);
    return fails != 0;
}
