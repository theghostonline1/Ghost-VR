// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
/* OVRPlugin 1.103's check through cmd.exe, off in every copy a game has (pc/vrtitle 0014, Paradiddle 625 659).
 * The files are made here, with only the bytes the step looks at. With a real OVRPlugin.dll as the argument, that too. */
#include "pw_ovrplugin.h"
#include <assert.h>
#include <stdlib.h>

static char top[PATH_MAX - 512];

static int copy_file(const char *src, const char *dst, int only_missing)
{
    static char buffer[1 << 16];
    struct stat st;
    ssize_t n;
    if (only_missing && stat(dst, &st) == 0) return 0;
    const int in = open(src, O_RDONLY), out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (in < 0 || out < 0) { if (in >= 0) close(in); if (out >= 0) close(out); return -1; }
    while ((n = read(in, buffer, sizeof(buffer))) > 0) assert(write(out, buffer, (size_t)n) == n);
    close(in);
    close(out);
    return 1;
}

static const char *at(const char *name)
{
    static char path[4][PATH_MAX];
    static int i;
    char *p = path[i++ & 3];
    snprintf(p, PATH_MAX, "%s/%s", top, name);
    return p;
}

static void make(const char *name, off_t size, const void *code, const char *url)
{
    char path[PATH_MAX];
    snprintf(path, sizeof(path), "%s", at(name));
    for (char *s = path + strlen(top) + 1; (s = strchr(s, '/')); *s++ = '/') { *s = 0; mkdir(path, 0755); }
    const int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    assert(fd >= 0 && ftruncate(fd, size) == 0);
    if (code) assert(pwrite(fd, code, 16, PW_OVRP_CHECK) == 16);
    if (url) assert(pwrite(fd, url, strlen(url) + 1, PW_OVRP_URL) == (ssize_t)strlen(url) + 1);
    close(fd);
}

static int answers_no(const char *name)
{
    unsigned char b[16] = {0};
    const int fd = open(at(name), O_RDONLY);
    assert(fd >= 0 && pread(fd, b, 16, PW_OVRP_CHECK) == 16);
    close(fd);
    /* the rest of the function stays as it was */
    if (memcmp(b, "\x32\xc0\xc3", 3) == 0) { assert(memcmp(b + 3, pw_ovrp_was + 3, 13) == 0); return 1; }
    return 0;
}

static int there(const char *name) { struct stat st; return stat(at(name), &st) == 0; }

int main(int argc, char **argv)
{
    static const char url[] = "curl https://www.facebook.com/should-use-devtel";
    static const char unity[] = "Paradiddle_Data/Plugins/x86_64/OVRPlugin.dll";
    static const char unreal[] = "Engine/Plugins/Runtime/OculusXR/OculusXR/Source/ThirdParty/OVRPlugin/OVRPlugin/Lib/Win64/OpenXR/OVRPlugin.dll";
    unsigned char other[16];
    unsigned changed = 0;

    snprintf(top, sizeof(top), "%s/ovrplugin-XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
    assert(mkdtemp(top));
    memcpy(other, pw_ovrp_was, 16);
    other[15] = 0x55;
    make(unity, PW_OVRP_SIZE, pw_ovrp_was, url);
    make(unreal, PW_OVRP_SIZE, pw_ovrp_was, url);
    make("lower/ovrplugin.dll", PW_OVRP_SIZE, pw_ovrp_was, url);
    make("size/OVRPlugin.dll", PW_OVRP_SIZE + 512, pw_ovrp_was, url);      /* another version */
    make("code/OVRPlugin.dll", PW_OVRP_SIZE, other, url);
    make("text/OVRPlugin.dll", PW_OVRP_SIZE, pw_ovrp_was, "something else");
    make("name/Other.dll", PW_OVRP_SIZE, pw_ovrp_was, url);
    make("small/OVRPlugin.dll", 100, NULL, NULL);

    assert(pw_ovrplugin_fix(top, copy_file, 0, &changed) == 0 && changed == 3);
    assert(answers_no(unity) && answers_no(unreal) && answers_no("lower/ovrplugin.dll"));
    assert(!answers_no("size/OVRPlugin.dll") && !answers_no("code/OVRPlugin.dll"));
    assert(!answers_no("text/OVRPlugin.dll") && !answers_no("name/Other.dll"));
    /* the file as it came is beside it, and only there */
    char orig[512];
    snprintf(orig, sizeof(orig), "%s.orig", unity);
    assert(there(orig) && !answers_no(orig));
    assert(!there("size/OVRPlugin.dll.orig") && !there("small/OVRPlugin.dll.orig"));

    /* the next start finds nothing to do */
    changed = 0;
    assert(pw_ovrplugin_fix(top, copy_file, 0, &changed) == 0 && changed == 0 && !answers_no(orig));

    /* a game that can't be written to (a disc image): said, and nothing half done */
    make("ro/OVRPlugin.dll", PW_OVRP_SIZE, pw_ovrp_was, url);
    assert(chmod(at("ro"), 0555) == 0);
    assert(pw_ovrplugin_fix(top, copy_file, 0, &changed) == -1 && changed == 0 && !answers_no("ro/OVRPlugin.dll"));
    assert(chmod(at("ro"), 0755) == 0);

    if (argc > 1) {
        assert(copy_file(argv[1], at("OVRPlugin.dll"), 0) == 1);
        changed = 0;
        assert(pw_ovrplugin_fix(top, copy_file, 0, &changed) == 0);
        assert(changed == 2 && answers_no("OVRPlugin.dll"));   /* this one and the folder made writable */
        puts("ok the real DLL");
    }
    char cmd[PATH_MAX + 16];
    snprintf(cmd, sizeof(cmd), "/bin/rm -r '%s'", top);
    assert(system(cmd) == 0);
    puts("ok OVRPlugin 1.103: the cmd.exe check is off in every copy, every other file as it was");
    return 0;
}
