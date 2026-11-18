/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * What Unity's Mono does with every assembly, many times over: open the file, map it, close the file,
 * keep the section and the view. A PS5 title has about 249 open files and a mapping holds one for as
 * long as it lives, so Koikatsu with BepInEx ran out (/gvr 354: EMFILE, other=188). Run under a small
 * descriptor limit (run.sh). Every check prints what it found; exit 0 only if all of them hold.
 *
 * usage: wine_mapped_files.exe <dir> <mapped files> <plain files> <module.dll or ->
 */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

#define FILE_BYTES 8192

static int failures;

static void fail(const char *what, int index)
{
    printf("FAIL %s (%d): error %lu\n", what, index, GetLastError());
    failures++;
}

static void name_of(char *out, size_t size, const char *dir, const char *kind, int index)
{
    snprintf(out, size, "%s\\%s%05d.bin", dir, kind, index);
}

static void fill(unsigned char *data, int seed)
{
    for (int i = 0; i < FILE_BYTES; i++) data[i] = (unsigned char)(seed * 31 + i * 7);
}

static int same(const unsigned char *data, int seed)
{
    unsigned char want[FILE_BYTES];
    fill(want, seed);
    return !memcmp(data, want, FILE_BYTES);
}

static int make_file(const char *path, int seed)
{
    unsigned char data[FILE_BYTES];
    DWORD done = 0;
    HANDLE file = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (file == INVALID_HANDLE_VALUE) return 0;
    fill(data, seed);
    WriteFile(file, data, FILE_BYTES, &done, NULL);
    CloseHandle(file);
    return done == FILE_BYTES;
}

/* the file closed, section and view kept: Mono's mono_file_map */
static int map_file(const char *path, HANDLE *section, unsigned char **view)
{
    HANDLE file = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (file == INVALID_HANDLE_VALUE) return 0;
    *section = CreateFileMappingA(file, NULL, PAGE_READONLY, 0, 0, NULL);
    CloseHandle(file);
    if (!*section) return 0;
    *view = MapViewOfFile(*section, FILE_MAP_READ, 0, 0, 0);
    return *view != NULL;
}

int main(int argc, char **argv)
{
    if (argc < 5) return 2;
    const char *dir = argv[1];
    int count = atoi(argv[2]), plain = atoi(argv[3]);
    const char *module = argv[4];
    HANDLE *sections = calloc(count, sizeof(*sections));
    unsigned char **views = calloc(count, sizeof(*views));
    char path[MAX_PATH], other[MAX_PATH];
    int mapped = 0, bad = 0;

    for (int i = 0; i < count; i++) {
        name_of(path, sizeof(path), dir, "map", i);
        if (!make_file(path, i)) { fail("make mapped file", i); break; }
    }
    for (int i = 0; i < count; i++) {
        name_of(path, sizeof(path), dir, "map", i);
        if (!map_file(path, &sections[i], &views[i])) { fail("map", i); break; }
        mapped++;
    }
    printf("mapped %d of %d, section and view kept\n", mapped, count);

    /* the failure the game hit: opening anything else once the mappings hold every slot */
    int opened = 0;
    for (int i = 0; i < plain; i++) {
        name_of(path, sizeof(path), dir, "plain", i);
        if (!make_file(path, i + 100000)) { fail("create after mapping", i); break; }
        HANDLE file = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        unsigned char data[FILE_BYTES];
        DWORD done = 0;
        if (file == INVALID_HANDLE_VALUE) { fail("open after mapping", i); break; }
        if (!ReadFile(file, data, FILE_BYTES, &done, NULL) || done != FILE_BYTES || !same(data, i + 100000))
            fail("read after mapping", i);
        CloseHandle(file);
        opened++;
    }
    printf("opened and read %d of %d other files\n", opened, plain);

    for (int i = 0; i < mapped; i++) if (!same(views[i], i)) bad++;
    printf("views that still hold their file: %d of %d\n", mapped - bad, mapped);
    if (bad) { failures++; bad = 0; }

    /* a new view of a section whose descriptor was parked opens the file again */
    int again = 0;
    for (int i = 0; i < mapped; i += 3) {
        unsigned char *view = MapViewOfFile(sections[i], FILE_MAP_READ, 0, 0, 0);
        if (!view) { fail("second view", i); continue; }
        if (same(view, i)) again++; else fail("second view's data", i);
        UnmapViewOfFile(view);
    }
    printf("second views right: %d of %d\n", again, (mapped + 2) / 3);

    /* the section closed, only the view left: a new mapping of the same file must still work */
    int reopened = 0;
    for (int i = 1; i < mapped; i += 3) {
        HANDLE section; unsigned char *view;
        CloseHandle(sections[i]);
        sections[i] = NULL;
        if (!same(views[i], i)) { fail("view after its section closed", i); continue; }
        name_of(path, sizeof(path), dir, "map", i);
        if (!map_file(path, &section, &view)) { fail("map again", i); continue; }
        if (same(view, i)) reopened++; else fail("map again's data", i);
        UnmapViewOfFile(view);
        CloseHandle(section);
    }
    printf("mapped again after the section closed: %d of %d\n", reopened, (mapped + 1) / 3);

    /* renamed under a parked section: a new view follows the name */
    if (mapped > 2) {
        name_of(path, sizeof(path), dir, "map", 2);
        name_of(other, sizeof(other), dir, "moved", 2);
        if (!MoveFileA(path, other)) fail("rename a mapped file", 2);
        unsigned char *view = MapViewOfFile(sections[2], FILE_MAP_READ, 0, 0, 0);
        if (!view) fail("view after rename", 2);
        else {
            printf("view after rename right: %d\n", same(view, 2));
            if (!same(view, 2)) failures++;
            UnmapViewOfFile(view);
        }
    }

    /* deleted while mapped (Wine allows it for a data mapping): what is mapped stays, and so does the section */
    if (mapped > 5) {
        name_of(path, sizeof(path), dir, "map", 5);
        printf("deleting a mapped file: %s\n", DeleteFileA(path) ? "done" : "refused");
        if (!same(views[5], 5)) { printf("FAIL view changed by the delete\n"); failures++; }
        unsigned char *view = MapViewOfFile(sections[5], FILE_MAP_READ, 0, 0, 0);
        if (!view || !same(view, 5)) { printf("FAIL new view after the delete\n"); failures++; }
        else printf("new view after the delete right: 1\n");
        if (view) UnmapViewOfFile(view);
    }

    /* a writable mapping: what is written reaches the file, also through a view made after parking */
    {
        name_of(path, sizeof(path), dir, "write", 0);
        if (!make_file(path, 7)) fail("make writable file", 0);
        HANDLE file = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        HANDLE section = file == INVALID_HANDLE_VALUE ? NULL : CreateFileMappingA(file, NULL, PAGE_READWRITE, 0, 0, NULL);
        if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
        if (!section) fail("writable section", 0);
        else {
            for (int i = 0; i < 200; i++) {   /* push it out of the live files */
                HANDLE s; unsigned char *v;
                name_of(other, sizeof(other), dir, "plain", i % (plain ? plain : 1));
                if (plain && map_file(other, &s, &v)) { UnmapViewOfFile(v); CloseHandle(s); }
            }
            unsigned char *view = MapViewOfFile(section, FILE_MAP_WRITE, 0, 0, 0);
            if (!view) fail("writable view", 0);
            else {
                memset(view, 0x5a, 64);
                FlushViewOfFile(view, 64);
                UnmapViewOfFile(view);
            }
            CloseHandle(section);
            unsigned char data[64];
            DWORD done = 0;
            file = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
            ReadFile(file, data, 64, &done, NULL);
            CloseHandle(file);
            int right = done == 64;
            for (int i = 0; i < 64 && right; i++) right = data[i] == 0x5a;
            printf("write through a mapping reached the file: %d\n", right);
            if (!right) failures++;
        }
    }

    /* real image mappings: copies of a DLL loaded, called, freed, loaded again */
    if (strcmp(module, "-")) {
        enum { MODULES = 150 };
        static HMODULE loaded[MODULES];
        int good = 0, back = 0;
        for (int i = 0; i < MODULES; i++) {
            snprintf(path, sizeof(path), "%s\\mod%05d.dll", dir, i);
            if (!CopyFileA(module, path, FALSE)) { fail("copy module", i); break; }
            loaded[i] = LoadLibraryA(path);
            if (!loaded[i]) { fail("load module", i); break; }
            int (*value)(void) = (void *)GetProcAddress(loaded[i], "module_value");
            if (value && value() == 4242) good++; else fail("call module", i);
        }
        for (int i = 0; i < MODULES; i += 2) if (loaded[i]) { FreeLibrary(loaded[i]); loaded[i] = NULL; }
        for (int i = 0; i < MODULES; i += 2) {
            snprintf(path, sizeof(path), "%s\\mod%05d.dll", dir, i);
            loaded[i] = LoadLibraryA(path);
            int (*value)(void) = loaded[i] ? (void *)GetProcAddress(loaded[i], "module_value") : NULL;
            if (value && value() == 4242) back++; else fail("load module again", i);
        }
        printf("modules loaded and called: %d of %d, loaded again: %d of %d\n", good, MODULES, back, MODULES / 2);
    }

    for (int i = 0; i < mapped; i++) {
        if (views[i]) UnmapViewOfFile(views[i]);
        if (sections[i]) CloseHandle(sections[i]);
    }
    printf(failures ? "RESULT: %d failures\n" : "RESULT: ok\n", failures);
    return failures ? 1 : 0;
}
