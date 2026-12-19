/* The game's own VR settings (xr_set.h, core/vrset.h): /data/ghostvr/games/<TITLE>/vr.ini, written by the game's
 * page in Ghost VR. The title ID comes from the kernel, as the tile's shell asks for it (one shell serves every
 * tile). ps5xr.ini's or the environment's `vr_dir` names another folder (the Mac's tests); with neither, every
 * setting is at its default and nothing is read or written.
 *
 * The file is looked at once a second, so a change on the page or over FTP shows in the running game. Settings that
 * aren't the defaults are on trial until VRSET_PROVEN frames went to the headset with them (core/vrset_file.h).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "xr_set.h"

#include <string.h>

#include "xr_internal.h"

#define VRF_SAY(...) XRLOG(__VA_ARGS__)
#include "vrset_file.h"

#define SET_LOOK_US 1000000u

static struct {
    bool started;
    bool early;        /* opened, and on trial, before the output started (set_early) */
    vrset_file f;
    uint32_t frames;
    uint64_t looked_us;
    bool trying;       /* the menu in the headset is open with changes (set_try) */
    float tried[VRSET_N];
    vrf_btn btn;
    btn_map map[2];    /* the one in force and the one before, which a controller being read may still look at */
    int map_at;
} S;

static void look_buttons(void)
{
    if (!vrf_buttons(&S.f, &S.btn))
        return;
    S.map[S.map_at ^ 1] = S.btn.map;
    __atomic_store_n(&S.map_at, S.map_at ^ 1, __ATOMIC_RELEASE);
}

#if !defined(__APPLE__) && !defined(__linux__)
int sceKernelGetAppInfo(int pid, void *info);
#endif

/* "FAKE79001" or "PPSA12345" from the kernel's record of this process: the app's ID, 8 bytes, then the title ID */
static bool title_id(char out[16])
{
#if !defined(__APPLE__) && !defined(__linux__)
    uint8_t info[0x500]; /* the kernel writes less; prospero-win leaves it this much */
    memset(info, 0, sizeof info);
    if (sceKernelGetAppInfo(getpid(), info) != 0)
        return false;
    for (size_t at = 8; at <= 0x18; at++) { /* four letters and five digits, wherever the record keeps them */
        const char *t = (const char *)info + at;
        int n = 0;
        while (n < 9 && (n < 4 ? t[n] >= 'A' && t[n] <= 'Z' : t[n] >= '0' && t[n] <= '9'))
            n++;
        if (n == 9) {
            memcpy(out, t, 9);
            out[9] = 0;
            return true;
        }
    }
#else
    (void)out;
#endif
    return false;
}

static void set_open(void)
{
    char dir[64], id[16];
    const char *at = cfg_str("vr_dir", NULL);
    memset(&S, 0, sizeof S);
    if ((!at || !*at) && title_id(id)) {
        snprintf(dir, sizeof dir, "/data/ghostvr/games/%s", id);
        at = dir;
    }
    vrf_open(&S.f, at, VRSET_PC, NULL);
    /* the game's own engine has its Graphics settings from its start (the app writes them for UEVR and Unreal), so they
     * are on trial from here too */
    for (int i = 0; i < VRSET_N; i++)
        if (vrset_defs[i].page == VRP_GRAPHICS && S.f.v[i] != vrset_defs[i].def)
            vrf_on(&S.f);
}

/* What a game is offered when it makes its instance (quad views) is settled long before the output starts. A setting
 * used that early is on trial from then on, so a game it breaks at once is let off too. */
float set_early(int id)
{
    if (!S.started && !S.early) {
        set_open();
        S.early = true;
    }
    if (!S.started && S.f.v[id] != vrset_defs[id].def)
        vrf_on(&S.f);
    return S.f.v[id];
}

void set_start(void)
{
    if (!S.early)
        set_open();
    S.early = false;
    vrf_on(&S.f);
    look_buttons();
    S.started = true;
}

bool set_poll(uint64_t now_us)
{
    if (!S.started || now_us - S.looked_us < SET_LOOK_US)
        return false;
    S.looked_us = now_us;
    look_buttons();
    if (!vrf_poll(&S.f))
        return false;
    S.frames = 0;
    vrf_on(&S.f);
    return true;
}

void set_frame(void)
{
    if (S.f.trial && ++S.frames >= VRSET_PROVEN)
        vrf_proven(&S.f);
}

void set_stop(void)
{
    vrf_over(&S.f, 0);
    S.early = false; /* (an instance that ended without a session) */
}

const float *set_values(void)
{
    if (!S.started)
        vrset_defaults(S.f.v);
    return S.trying ? S.tried : S.f.v;
}

const btn_map *set_buttons(void)
{
    if (!S.started && !S.btn.read)
        btn_plain(&S.map[0]), btn_plain(&S.map[1]), S.btn.read = 1;
    return &S.map[__atomic_load_n(&S.map_at, __ATOMIC_ACQUIRE)];
}

float set_value(int id) { return S.started ? set_values()[id] : vrset_defs[id].def; }

void set_try(const float *v)
{
    S.trying = S.started && v;
    if (S.trying)
        memcpy(S.tried, v, sizeof S.tried);
}

int set_save(const float v[VRSET_N])
{
    set_try(NULL);
    if (!S.started)
        return -1;
    const int rc = vrf_save(&S.f, v);
    if (rc == 0 && vrf_poll(&S.f)) { /* read back as any change of the file, and on trial like one */
        S.frames = 0;
        vrf_on(&S.f);
    } else if (rc != 0) {
        memcpy(S.f.v, v, sizeof S.f.v);
    }
    return rc;
}
