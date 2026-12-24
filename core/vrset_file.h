/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * vrset_file.h: a game's vr.ini and its bad-launch guard (vrset.h) as files, for the two programs that read them:
 * PS5XR inside a PC, flat or Quest game (pc/ps5xr/runtime/src/xr_set.c), TGOVR's payload beside a PS4 game
 * (ps4/payload/main.c). Include it in one C file; needs a libc. Define VRF_SAY(...) (printf's arguments, no newline)
 * before it to hear what it did.
 *
 *   vrf_open(f, dir, side, old)  the settings at the game's start; old = values to use while there is no vr.ini
 *   vrf_poll(f)                  1 when vr.ini changed the settings in force (look once a second or so)
 *   vrf_on(f)                    the settings reach the picture from now: on trial unless they ran before
 *   vrf_proven(f)                they ran long enough: never in question again
 *   vrf_over(f, crashed)         the game ended. Crashed on trial = left off at the next start
 *   vrf_save(f, v)               v written as the game's vr.ini
 *   vrf_buttons(f, b)            1 when the player's button map beside it (buttons.txt, buttons.h) is another than at the
 *                                last look: b->map is what it says now. Not on trial: no map can stop a game.
 * A game that takes the caller down with it never gets to vrf_over: its `t` in the file says so next time. */
#ifndef GV_VRSET_FILE_H
#define GV_VRSET_FILE_H

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "buttons.h"
#include "vrset.h"

#ifndef VRF_SAY
#define VRF_SAY(...) ((void)0)
#endif

typedef struct {
    char dir[240];     /* "" = no settings for this game, nothing read or written */
    int side;          /* VRSET_PS4 or VRSET_PC */
    float v[VRSET_N];  /* in force */
    float old[VRSET_N];
    uint32_t hash;     /* of what the file asks for, in force or not */
    int left_off;      /* the guard keeps them off */
    int trial;         /* 1 = to be tried (vrf_on), 2 = on trial */
    int64_t mtime_ns, size, ino;
} vrset_file;

static size_t vrf_read(const vrset_file *f, const char *name, char *buf, size_t cap)
{
    char path[280];
    snprintf(path, sizeof path, "%s/%s", f->dir, name);
    FILE *in = fopen(path, "rb");
    size_t n = 0;
    if (in) {
        n = fread(buf, 1, cap - 1, in);
        fclose(in);
    }
    buf[n] = 0;
    return n;
}

static int vrf_write(const vrset_file *f, const char *name, const char *text, size_t n)
{
    char path[280], part[288];
    snprintf(path, sizeof path, "%s/%s", f->dir, name);
    snprintf(part, sizeof part, "%s.new", path);
    FILE *out = fopen(part, "wb");
    if (!out)
        return -1;
    const int ok = fwrite(text, 1, n, out) == n && fflush(out) == 0 && fsync(fileno(out)) == 0;
    if (fclose(out) != 0 || !ok || rename(part, path) != 0) {
        remove(part);
        return -1;
    }
    return 0;
}

static void vrf_unmark(const vrset_file *f)
{
    char path[280];
    snprintf(path, sizeof path, "%s/vr-trial.txt", f->dir);
    remove(path);
}
static void vrf_mark(const vrset_file *f, char state)
{
    char text[16];
    const size_t n = vrset_trial_text(text, f->hash, state);
    if (vrf_write(f, "vr-trial.txt", text, n) != 0)
        VRF_SAY("settings: can't write %s/vr-trial.txt", f->dir);
}

/* Whether a file in the game's folder is another one than was read last (or came or went). */
static int vrf_other(const vrset_file *f, const char *name, int64_t *mtime_ns, int64_t *size, int64_t *ino)
{
    char path[280];
    struct stat st;
    snprintf(path, sizeof path, "%s/%s", f->dir, name);
    if (stat(path, &st) != 0)
        memset(&st, 0, sizeof st);
#ifdef __APPLE__
    const struct timespec m = st.st_mtimespec;
#else
    const struct timespec m = st.st_mtim;
#endif
    const int64_t ns = (int64_t)m.tv_sec * 1000000000 + m.tv_nsec;
    if (ns == *mtime_ns && (int64_t)st.st_size == *size && (int64_t)st.st_ino == *ino)
        return 0;
    *mtime_ns = ns, *size = (int64_t)st.st_size, *ino = (int64_t)st.st_ino;
    return 1;
}
static int vrf_moved(vrset_file *f) { return vrf_other(f, "vr.ini", &f->mtime_ns, &f->size, &f->ino); }

static int vrf_take(vrset_file *f, int first)
{
    char text[4096], state[32], said[400], now = 0;
    float want[VRSET_N];
    const size_t n = vrf_read(f, "vr.ini", text, sizeof text);
    if (f->ino) {
        vrset_defaults(want);
        vrset_parse(text, n, f->side, want);
    } else {
        memcpy(want, f->old, sizeof want);
    }
    const uint32_t hash = vrset_hash(want);
    if (hash == f->hash && !first)
        return 0; /* the same settings, in force or left off */
    f->hash = hash;
    if (f->trial == 2) /* put aside by the player before they were proven: this run is alive, its mark says nothing */
        vrf_unmark(f);
    const size_t sn = vrf_read(f, "vr-trial.txt", state, sizeof state);
    const char was = vrset_trial_state(state, sn, hash);
    f->left_off = !vrset_trial_start(was, hash, &now);
    f->trial = now == 't';
    size_t o = 0;
    said[0] = 0;
    for (int i = 0; i < VRSET_N && o + 40 < sizeof said; i++)
        if (want[i] != vrset_defs[i].def)
            o += (size_t)snprintf(said + o, sizeof said - o, " %s %g", vrset_defs[i].key, (double)want[i]);
    if (f->left_off) {
        /* 'b': a crash on trial (vrf_over, or for a PC tile TGOVR's payload from the kernel's end, tile_trial_settle), or
         * an earlier start that found 't'. 't': the last start with them ended before they were proven and nothing said
         * how; a tile the player closed is settled by the payload, so this one had no payload or no end in the kernel. */
        if (was == 'b')
            VRF_SAY("settings: the game died right after these came on (%s/vr.ini:%s): all off until one is changed",
                    f->dir, said);
        else
            VRF_SAY("settings: the last start with these ended before %d frames went to the headset with them, and "
                    "nothing said how (%s/vr.ini:%s): taken for a crash, all off until one is changed",
                    VRSET_PROVEN, f->dir, said);
        vrset_defaults(want);
        if (now)
            vrf_mark(f, now);
        o = 0;
    }
    const int changed = memcmp(want, f->v, sizeof want) != 0;
    memcpy(f->v, want, sizeof want);
    if (o || changed)
        VRF_SAY("settings:%s", o ? said : " all as they come");
    return changed;
}

static int vrf_open(vrset_file *f, const char *dir, int side, const float *old)
{
    memset(f, 0, sizeof *f);
    f->side = side;
    vrset_defaults(f->v);
    if (old)
        memcpy(f->old, old, sizeof f->old);
    else
        vrset_defaults(f->old);
    if (!dir || !*dir || strlen(dir) >= sizeof f->dir)
        return 0;
    strcpy(f->dir, dir);
    vrf_moved(f);
    return vrf_take(f, 1);
}

static int vrf_poll(vrset_file *f) { return f->dir[0] && vrf_moved(f) && vrf_take(f, 0); }

static void vrf_on(vrset_file *f)
{
    if (f->trial == 1) {
        f->trial = 2;
        vrf_mark(f, 't');
    }
}

static void vrf_proven(vrset_file *f)
{
    if (f->trial == 2)
        vrf_mark(f, 'o');
    f->trial = 0;
}

static void vrf_over(vrset_file *f, int crashed)
{
    if (f->trial == 2 && crashed) {
        vrf_mark(f, 'b');
        VRF_SAY("settings: the game crashed right after they came on: off at its next start, until one is changed");
    } else if (f->trial == 2) {
        vrf_unmark(f);
    }
    f->trial = 0;
}

static inline int vrf_save(const vrset_file *f, const float v[VRSET_N])
{
    char text[64 * VRSET_N];
    size_t o = 0;
    if (!f->dir[0])
        return -1;
    for (int i = 0; i < VRSET_N; i++)
        if (v[i] != vrset_defs[i].def)
            o += (size_t)snprintf(text + o, sizeof text - o, "%s = %g\n", vrset_defs[i].key, (double)vrset_clamp(i, v[i]));
    /* a choice of the player's: tried afresh, also when a crash had put these very settings aside (the app's too) */
    vrf_unmark(f);
    return vrf_write(f, "vr.ini", text, o);
}

/* -- the button map -------------------------------------------------------------------------------------------- */
typedef struct {
    btn_map map;
    int read; /* looked at once */
    int64_t mtime_ns, size, ino;
} vrf_btn;

static int vrf_buttons(const vrset_file *f, vrf_btn *b)
{
    char text[2048];
    const btn_map was = b->map;
    const int first = !b->read;
    if (first)
        btn_plain(&b->map), b->read = 1;
    if (!*f->dir || !vrf_other(f, "buttons.txt", &b->mtime_ns, &b->size, &b->ino))
        return first;
    btn_parse(&b->map, text, vrf_read(f, "buttons.txt", text, sizeof text));
    if (!first && memcmp(&was, &b->map, sizeof was) == 0)
        return 0;
    VRF_SAY("buttons: %d changed for this game (%s/buttons.txt)", btn_changed(&b->map), f->dir);
    return 1;
}

#endif
