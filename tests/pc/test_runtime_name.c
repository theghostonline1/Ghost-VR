// SPDX-License-Identifier: GPL-3.0-or-later
// The OpenXR runtime's name a game reads (pc/ps5xr/runtime/src/xr_instance.c runtime_name_for, extracted by
// run.sh): VR Kanojo (389, 440) refuses anything but SteamVR's ("OpenXR runtime must be set to SteamVR");
// Ghost VR's own layers keep PS5XR's; ps5xr.ini runtime_name = ps5xr turns it back for everyone.
#include <stdio.h>
#include <string.h>
#define PS5XR_RUNTIME_NAME "PS5XR (PlayStation VR2)"
static const char *g_cfg = "steamvr";
static const char *cfg_str(const char *key, const char *def) { (void)key; return g_cfg ? g_cfg : def; }
#include "runtime_name_src.inc"
static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)
int main(void) {
    EXPECT("a Unity game (VR Kanojo's instance 'Unity Application') reads SteamVR's name",
           !strcmp(runtime_name_for("Unity Application"), "SteamVR/OpenXR"));
    EXPECT("a native Unreal game reads SteamVR's name", !strcmp(runtime_name_for("Moss: Book II1.0.3.96503"), "SteamVR/OpenXR"));
    EXPECT("OpenComposite keeps PS5XR's", !strcmp(runtime_name_for("OpenComposite_hlvr"), PS5XR_RUNTIME_NAME));
    EXPECT("UEVR keeps PS5XR's", !strcmp(runtime_name_for("UEVR_BloodstainedRotN-Win64-Shipping"), PS5XR_RUNTIME_NAME));
    g_cfg = "ps5xr";
    EXPECT("runtime_name = ps5xr: every app reads PS5XR's", !strcmp(runtime_name_for("Unity Application"), PS5XR_RUNTIME_NAME));
    g_cfg = NULL;
    EXPECT("no setting: SteamVR's", !strcmp(runtime_name_for("Unity Application"), "SteamVR/OpenXR"));
    printf("%s: test_runtime_name\n", fails ? "FAIL" : "ok");
    return fails != 0;
}
