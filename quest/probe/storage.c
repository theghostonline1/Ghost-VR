// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The headset's storage from ARM code, as a port's own engine reads it: list, stat, read, and write a file back.
#include <dirent.h>
#include <errno.h>
#include <jni.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

static char text[4096];
#define SAY(...) do { size_t n = strlen(text); snprintf(text + n, sizeof text - n, __VA_ARGS__); } while (0)

JNIEXPORT jstring JNICALL Java_com_ghostvr_probe_Probe_nativeStorage(JNIEnv *env, jclass self)
{
    static const char *const files[] = { "/sdcard/Download/vcop.zip", "/storage/emulated/0/Port/base/a.pk3",
        "/storage/emulated/0/Android/data/com.ghostvr.probe/files/config.txt" };
    (void)self;
    text[0] = 0;
    for (unsigned i = 0; i < sizeof files / sizeof *files; i++) {
        char body[64] = "";
        struct stat st;
        FILE *f = fopen(files[i], "rb");
        if (!f) { SAY("%s = no (%s)\n", files[i], strerror(errno)); continue; }
        body[fread(body, 1, sizeof body - 1, f)] = 0;
        body[strcspn(body, "\n")] = 0;
        fclose(f);
        SAY("%s = %s, %lld bytes\n", files[i], body, stat(files[i], &st) ? -1LL : (long long)st.st_size);
    }
    DIR *d = opendir("/sdcard/Download");
    SAY("/sdcard/Download lists");
    if (d) for (struct dirent *e; (e = readdir(d));) if (e->d_name[0] != '.') SAY(" %s", e->d_name);
    if (d) closedir(d); else SAY(" nothing (%s)", strerror(errno));
    FILE *f = fopen("/sdcard/Download/saved.txt", "wb");
    SAY("\nwrite = %s\n", f && fputs("saved\n", f) >= 0 && !fclose(f) ? "ok" : strerror(errno));
    return (*env)->NewStringUTF(env, text);
}
