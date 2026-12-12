// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The tile shell's OpenXR step (pc/vrtitle/patches/0007, tile_openxr_steamvr), on a stand-in prefix holding the kit's
// own ActiveRuntime line: it then names SteamVR's steamxr_win64.json, as on a PC where SteamVR is the OpenXR runtime
// (VR Kanojo 539), that manifest's runtime is still wineopenxr.dll, the rest of system.reg is byte for byte the same,
// and a second start changes nothing.
#include <limits.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "openxr_steamvr.inc"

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

static int count(const char *text, const char *what)
{
    int n = 0;
    for (const char *p = text; (p = strstr(p, what)); p += strlen(what)) n++;
    return n;
}

int main(void)
{
    char prefix[] = "/tmp/gvr-openxr-XXXXXX", path[PATH_MAX];
    if (!mkdtemp(prefix)) return 1;
    snprintf(path, sizeof path, "%s/system.reg", prefix);
    FILE *f = fopen(path, "w");
    // the kit028 prefix's lines (pcvr/prefix/system.reg)
    fputs("WINE REGISTRY Version 2\n\n[Software\\\\Khronos\\\\OpenXR\\\\1] 1794915186\n#time=1dd768769e10500\n"
          "\"ActiveRuntime\"=\"C:\\\\windows\\\\system32\\\\wineopenxr64.json\"\n\n[Software\\\\Other] 1\n\"x\"=\"y\"\n", f);
    fclose(f);
    EXPECT("first start: changed", tile_openxr_steamvr(prefix) == 1);
    const char *reg = slurp(path);
    EXPECT("ActiveRuntime names SteamVR's manifest", reg && strstr(reg,
        "\"ActiveRuntime\"=\"C:\\\\Program Files (x86)\\\\Steam\\\\steamapps\\\\common\\\\SteamVR\\\\steamxr_win64.json\"\n"));
    EXPECT("the old line is gone, the rest kept", reg && !strstr(reg, "wineopenxr64.json") && strstr(reg, "[Software\\\\Other] 1\n\"x\"=\"y\"\n")
           && strstr(reg, "#time=1dd768769e10500\n"));
    snprintf(path, sizeof path, "%s/drive_c/Program Files (x86)/Steam/steamapps/common/SteamVR/steamxr_win64.json", prefix);
    const char *json = slurp(path);
    EXPECT("SteamVR's manifest: named SteamVR, runtime wineopenxr.dll", json && strstr(json, "\"name\": \"SteamVR\"") &&
           strstr(json, "\"library_path\": \"C:\\\\windows\\\\system32\\\\wineopenxr.dll\""));
    snprintf(path, sizeof path, "%s/system.reg", prefix);
    reg = slurp(path);
    EXPECT("32-bit games (515 394): Wow6432Node names steamxr_win32.json", reg && strstr(reg,
        "[Software\\\\Wow6432Node\\\\Khronos\\\\OpenXR\\\\1] ") && strstr(reg,
        "\"ActiveRuntime\"=\"C:\\\\Program Files (x86)\\\\Steam\\\\steamapps\\\\common\\\\SteamVR\\\\steamxr_win32.json\"\n"));
    snprintf(path, sizeof path, "%s/drive_c/Program Files (x86)/Steam/steamapps/common/SteamVR/steamxr_win32.json", prefix);
    json = slurp(path);
    EXPECT("the 32-bit manifest: SteamVR, runtime the 32-bit wineopenxr.dll", json && strstr(json, "\"name\": \"SteamVR\"") &&
           strstr(json, "\"library_path\": \"C:\\\\windows\\\\syswow64\\\\wineopenxr.dll\""));
    snprintf(path, sizeof path, "%s/system.reg", prefix);
    char before[1 << 16];
    snprintf(before, sizeof before, "%s", slurp(path));
    EXPECT("second start: nothing to change", tile_openxr_steamvr(prefix) == 0);
    EXPECT("second start: system.reg as it was, one 32-bit key", !strcmp(before, slurp(path)) && count(before, "Wow6432Node") == 1);
    // a prefix that already had the 64-bit change (1.0.21 before this): only the 32-bit key is added
    snprintf(path, sizeof path, "%s/system.reg", prefix);
    f = fopen(path, "w");
    fputs("WINE REGISTRY Version 2\n\n[Software\\\\Khronos\\\\OpenXR\\\\1] 1\n\"ActiveRuntime\"=\"C:\\\\Program Files (x86)"
          "\\\\Steam\\\\steamapps\\\\common\\\\SteamVR\\\\steamxr_win64.json\"\n", f);
    fclose(f);
    EXPECT("an already switched prefix gets the 32-bit key", tile_openxr_steamvr(prefix) == 1 && strstr(slurp(path), "Wow6432Node")
           && strstr(slurp(path), "steamxr_win64.json"));
    printf("%s: openxr steamvr %d failures\n", fails ? "FAIL" : "PASS", fails);
    return fails != 0;
}
