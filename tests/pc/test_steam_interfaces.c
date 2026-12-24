// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The tile shell's steam_interfaces.txt for gbe_fork (pc/vrtitle/patches/0008, tile_steam_interfaces): the interface
// versions come from the game's own DLL kept beside ours (Dreadhalls 549 keeps it as steam_api64.AG), one a line, each
// once; a DLL naming more than two SteamClient versions is an emulator and gives none; Valve's from Steamworks 1.46 on
// names SteamClient017 and its own, and gives SteamClient017 only, as gbe_fork's generate_interfaces does (RoboCop:
// Rogue City 727, Steamv153, was called an emulator); a file already there stays.
#include <dirent.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

static char tile_kit[PATH_MAX];
static int tile_write_text(const char *path, const char *text, int only_missing)
{
    FILE *f;
    if (only_missing && (f = fopen(path, "r"))) { fclose(f); return 0; }
    if (!(f = fopen(path, "w"))) return -1;
    fputs(text, f);
    fclose(f);
    return 1;
}
// the shell's last log line, to read what a start said
static char said[1024];
#define PS5LOG_LOG(...) (snprintf(said, sizeof said, __VA_ARGS__), printf("log  %s\n", said))
// A title's heap: about 8 MB, and it doesn't grow (prospero-win tests/test_native_contract.py). The scan took 64 MB for the
// whole DLL and found nothing on every console (567 568 600 603 626).
__attribute__((unused)) static void *title_malloc(size_t n) { return n > 4u << 20 ? NULL : malloc(n); }
#define malloc title_malloc
#include "steam_interfaces.inc"
#undef malloc

static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)

static void put(const char *path, const char *bytes, size_t n)
{
    FILE *f = fopen(path, "wb");
    fwrite(bytes, 1, n, f);
    fclose(f);
}

static char *slurp(const char *path)
{
    static char buf[8192];
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    return buf;
}

int main(void)
{
    char root[] = "/tmp/gv-steamitf.XXXXXX", path[PATH_MAX], api[PATH_MAX];
    if (!mkdtemp(root)) return 1;
    snprintf(tile_kit, sizeof tile_kit, "%s/kit", root);
    snprintf(path, sizeof path, "%s/kit/pcvr/steam", root);
    char cmd[PATH_MAX + 16];
    snprintf(cmd, sizeof cmd, "mkdir -p '%s'", path);
    if (system(cmd)) return 1;
    // ours: 40 bytes, every version (an emulator)
    static const char ours[] = "SteamClient017\0SteamClient020\0SteamUser019\0xxxxx";
    snprintf(path, sizeof path, "%s/kit/pcvr/steam/steam_api64.dll", root);
    put(path, ours, sizeof ours);
    snprintf(api, sizeof api, "%s/game", root);
    mkdir(api, 0777);
    snprintf(path, sizeof path, "%s/steam_settings", api);
    mkdir(path, 0777);
    snprintf(path, sizeof path, "%s/steam_api64.dll", api);
    put(path, ours, sizeof ours);
    // the game's own (Valve's, SDK 1.3x): versions among other text, one twice, a near miss and a longer word
    static const char valve[] = "\x01MZ..SteamClient017\0SteamUser019\0SteamFriends015\0STEAMUSERSTATS_INTERFACE_VERSION011\0"
        "SteamUtils007\0STEAMAPPS_INTERFACE_VERSION008\0SteamNetworking005\0STEAMREMOTESTORAGE_INTERFACE_VERSION012\0"
        "STEAMUNIFIEDMESSAGES_INTERFACE_VERSION001\0STEAMCONTROLLER_INTERFACE_VERSION\0STEAMUGC_INTERFACE_VERSION007\0"
        "STEAMINVENTORY_INTERFACE_V001\0SteamGameServer012\0SteamGameServerStats001\0SteamUser019\0SteamUser01\0"
        "SteamUser0190\0SteamUserStats\0xSteamApps008";
    snprintf(path, sizeof path, "%s/steam_api64.AG", api);
    put(path, valve, sizeof valve);
    const int r = tile_steam_interfaces(api);
    snprintf(path, sizeof path, "%s/steam_settings/steam_interfaces.txt", api);
    char *text = slurp(path);
    EXPECT("written from the kept DLL", r == 1 && text);
    EXPECT("its versions, a line each, each once",
           text && !strcmp(text, "SteamClient017\nSteamUser019\nSteamFriends015\nSTEAMUSERSTATS_INTERFACE_VERSION011\n"
                                 "SteamUtils007\nSTEAMAPPS_INTERFACE_VERSION008\nSteamNetworking005\n"
                                 "STEAMREMOTESTORAGE_INTERFACE_VERSION012\nSTEAMUNIFIEDMESSAGES_INTERFACE_VERSION001\n"
                                 "STEAMCONTROLLER_INTERFACE_VERSION\nSTEAMUGC_INTERFACE_VERSION007\n"
                                 "STEAMINVENTORY_INTERFACE_V001\nSteamGameServer012\nSteamGameServerStats001\n"));
    if (text) printf("%s", text);
    EXPECT("a second start leaves it", tile_steam_interfaces(api) == 0);
    // and says so (Borderlands 2 VR 690 699, with it, started): every start tells whether gbe_fork has the list
    EXPECT("a start with the list says how many it names", strstr(said, "gbe_fork's steam_interfaces.txt names 14 interface versions"));
    // an emulator kept as the original (a crack's gbe before ours): nothing written
    snprintf(api, sizeof api, "%s/emu", root);
    mkdir(api, 0777);
    snprintf(path, sizeof path, "%s/steam_settings", api);
    mkdir(path, 0777);
    static const char other[] = "SteamClient012\0SteamClient017\0SteamClient020\0SteamUser019\0another emulator build";
    snprintf(path, sizeof path, "%s/steam_api64.dll.orig", api);
    put(path, other, sizeof other);
    EXPECT("an emulator as the original gives none", tile_steam_interfaces(api) == 0);
    snprintf(path, sizeof path, "%s/steam_settings/steam_interfaces.txt", api);
    EXPECT("and no file", access(path, F_OK) != 0);
    EXPECT("and says gbe_fork has none, from an emulator",
           strstr(said, "gbe_fork has no steam_interfaces.txt: steam_api64.dll.orig (81 bytes) is an emulator; a game made for older"));
    // Valve's own from Steamworks 1.53 (RoboCop: Rogue City 727, Engine/.../Steamv153): SteamClient017 and SteamClient020
    // in this order, as in Steamworks.NET 20.1.0's steam_api64.dll (295336 bytes); 1.4.10 said "an emulator, -1
    // interface versions from steam_api64.dll.orig" and wrote none
    snprintf(api, sizeof api, "%s/sdk153", root);
    mkdir(api, 0777);
    snprintf(path, sizeof path, "%s/steam_settings", api);
    mkdir(path, 0777);
    static const char sdk153[] = "MZ..SteamUser021\0SteamFriends017\0SteamUtils010\0STEAMUGC_INTERFACE_VERSION016\0"
        "SteamGameServer014\0SteamGameServerStats001\0..SteamClient017\0....SteamClient020\0SteamAPI_Init";
    snprintf(path, sizeof path, "%s/steam_api64.dll.orig", api);
    put(path, sdk153, sizeof sdk153);
    const int v = tile_steam_interfaces(api);
    EXPECT("Valve's 1.53 isn't an emulator", v == 1 && strstr(said, "7 interface versions from steam_api64.dll.orig") &&
           !strstr(said, "emulator"));
    snprintf(path, sizeof path, "%s/steam_settings/steam_interfaces.txt", api);
    text = slurp(path);
    EXPECT("its list has SteamClient017, the one its SteamClient() returns, and not SteamClient020",
           text && !strcmp(text, "SteamUser021\nSteamFriends017\nSteamUtils010\nSTEAMUGC_INTERFACE_VERSION016\n"
                                 "SteamGameServer014\nSteamGameServerStats001\nSteamClient017\n"));
    if (text) printf("%s", text);
    // Borderlands 2 VR 722: the DLL kept as the original is 3.5 MB and names no version (packed), so no list, and the
    // game's own box a second in; 1.4.10 said only "0 interface versions from steam_api64.dll.orig"
    snprintf(api, sizeof api, "%s/packed", root);
    mkdir(api, 0777);
    snprintf(path, sizeof path, "%s/steam_settings", api);
    mkdir(path, 0777);
    {
        static char packed[3533312];
        for (size_t i = 0; i < sizeof packed; i++) packed[i] = (char)(0x80 | (i * 2654435761u >> 13));
        memcpy(packed, "MZ", 2);
        memcpy(packed + 1000, "steam_api64.dll\0SteamAPI_Init\0SteamAPI_RunCallbacks", 50);  /* exports, no version */
        snprintf(path, sizeof path, "%s/steam_api64.dll.orig", api);
        put(path, packed, sizeof packed);
    }
    EXPECT("a packed original gives none", tile_steam_interfaces(api) == 0);
    EXPECT("and says gbe_fork has none, and why",
           strstr(said, "gbe_fork has no steam_interfaces.txt: steam_api64.dll.orig (3533312 bytes) names none, and Steam's own always does"));
    snprintf(path, sizeof path, "%s/steam_api64.dll.orig", api);
    unlink(path);
    EXPECT("without the game's own DLL it says that", tile_steam_interfaces(api) == 0 &&
           strstr(said, "gbe_fork has no steam_interfaces.txt: no copy of the game's own steam_api64.dll is kept beside it"));
    // our own DLL under another name is never read
    snprintf(api, sizeof api, "%s/same", root);
    mkdir(api, 0777);
    snprintf(path, sizeof path, "%s/steam_settings", api);
    mkdir(path, 0777);
    snprintf(path, sizeof path, "%s/steam_api64.dll.orig", api);
    put(path, ours, sizeof ours);
    EXPECT("ours by size is skipped", tile_steam_interfaces(api) == 0);
    // the player's own file beside the DLL stays
    snprintf(api, sizeof api, "%s/own", root);
    mkdir(api, 0777);
    snprintf(path, sizeof path, "%s/steam_settings", api);
    mkdir(path, 0777);
    snprintf(path, sizeof path, "%s/steam_interfaces.txt", api);
    put(path, "SteamClient016\n", 15);
    snprintf(path, sizeof path, "%s/steam_api64.dll.orig", api);
    put(path, valve, sizeof valve);
    EXPECT("a steam_interfaces.txt beside the DLL stays the one", tile_steam_interfaces(api) == 0);
    // read in pieces of 64 KB: a version across two pieces, one that ends the file, and a word of 80 letters
    snprintf(api, sizeof api, "%s/large", root);
    mkdir(api, 0777);
    snprintf(path, sizeof path, "%s/steam_settings", api);
    mkdir(path, 0777);
    static char large[200000];
    memset(large, 0x90, sizeof large);
    memcpy(large + 65536 - 7, "SteamClient017", 14);
    memcpy(large + 131072 - 1, "SteamUser018", 12);
    memset(large + 140000, 'A', 80);
    memcpy(large + 150000, "STEAMHTMLSURFACE_INTERFACE_VERSION_003", 38);
    memcpy(large + sizeof large - 13, "SteamUtils007", 13);
    snprintf(path, sizeof path, "%s/steam_api64.dll.orig", api);
    put(path, large, sizeof large);
    const int l = tile_steam_interfaces(api);
    snprintf(path, sizeof path, "%s/steam_settings/steam_interfaces.txt", api);
    text = slurp(path);
    EXPECT("a large DLL, piece by piece",
           l == 1 && text && !strcmp(text, "SteamClient017\nSteamUser018\nSTEAMHTMLSURFACE_INTERFACE_VERSION_003\nSteamUtils007\n"));
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", root);
    if (system(cmd)) return 1;
    printf(fails ? "STEAM INTERFACES FAIL %d\n" : "STEAM INTERFACES PASS\n", fails);
    return fails != 0;
}
