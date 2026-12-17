/* The tile shell's media step (pc/vrtitle/patches/0010-runtime-media.patch: tile_reg_merge and tile_media, extracted
 * into tile_media.inc by tests/run.sh): a prefix from a template older than its runtime gets winegstreamer.dll in both
 * system folders and the runtime's registration, once; what the prefix has stays; a runtime without it changes nothing.
 *   test_tile_media <winegstreamer.reg>              the checks
 *   test_tile_media apply <kit folder> <prefix>      does the step (the box's Wine test runs a game's sound after it)
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static char tile_kit[PATH_MAX];
static char logged[512];
#define PS5LOG_LOG(...) snprintf(logged, sizeof(logged), __VA_ARGS__)
static int tile_copy_file(const char *src, const char *dst, int only_missing)
{
    char data[4096];
    struct stat st;
    FILE *in, *out;
    size_t n;
    if (only_missing && stat(dst, &st) == 0) return 0;
    if (!(in = fopen(src, "rb"))) return -1;
    if (!(out = fopen(dst, "wb"))) { fclose(in); return -1; }
    while ((n = fread(data, 1, sizeof(data), in)) > 0) fwrite(data, 1, n, out);
    fclose(in);
    return fclose(out) ? -1 : 1;
}
#include "tile_media.inc"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s (%s)\n", __FILE__, __LINE__, #c, logged); failures++; } } while (0)
static char root[PATH_MAX], path[PATH_MAX];
static const char *at(const char *rel) { snprintf(path, sizeof(path), "%s/%s", root, rel); return path; }
static void put(const char *rel, const char *text) { FILE *f = fopen(at(rel), "w"); if (f) { fputs(text, f); fclose(f); } else failures++; }
static char *slurp(const char *rel)
{
    static char text[1 << 18];
    FILE *f = fopen(at(rel), "r");
    size_t n = f ? fread(text, 1, sizeof(text) - 1, f) : 0;
    if (f) fclose(f);
    text[n] = 0;
    return text;
}
static int count(const char *text, const char *what) { int n = 0; while ((text = strstr(text, what))) { n++; text++; } return n; }

int main(int argc, char **argv)
{
    if (argc == 4 && !strcmp(argv[1], "apply")) {
        snprintf(tile_kit, sizeof(tile_kit), "%s", argv[2]);
        tile_media(argv[3]);
        puts(logged);
        return strstr(logged, "=-1") != NULL;
    }
    if (argc != 2) return 2;
    char reg[PATH_MAX];
    if (!realpath(argv[1], reg)) return 2;
    strcpy(root, "/tmp/test_tile_media_XXXXXX");
    if (!mkdtemp(root)) return 2;
    char command[PATH_MAX * 4];
    snprintf(command, sizeof(command), "cd %s && mkdir -p kit/win/wine/lib/wine/x86_64-windows kit/win/wine/lib/wine/i386-windows "
             "kit/pcvr/prefix-registry p/drive_c/windows/system32 p/drive_c/windows/syswow64 && cp '%s' kit/pcvr/prefix-registry/", root, reg);
    if (system(command)) return 2;
    snprintf(tile_kit, sizeof(tile_kit), "%s/kit", root);
    char prefix[PATH_MAX];
    snprintf(prefix, sizeof(prefix), "%s/p", root);
    const char *before = "WINE REGISTRY Version 2\n;; All keys relative to \\\\Machine\n\n"
        "[Software\\\\Classes\\\\CLSID\\\\{5b4d4e54-0620-4cf9-94ae-7823965c28b6}] 1700000000\n#time=1da0000000000000\n@=\"kept\"\n\n"
        "[Software\\\\Classes\\\\CLSID\\\\{E7889A8A-2083-4844-8370-5EE349B14503}X] 1700000000\n@=\"not the key\"\n";
    put("p/system.reg", before);

    tile_media(prefix);   /* a runtime without winegstreamer */
    CHECK(!strcmp(slurp("p/system.reg"), before));
    CHECK(strstr(logged, "winegstreamer=0 copied=0 keys=0"));

    put("kit/win/wine/lib/wine/x86_64-windows/winegstreamer.dll", "sixty-four");
    put("kit/win/wine/lib/wine/i386-windows/winegstreamer.dll", "thirty-two");
    const int keys = count(slurp("kit/pcvr/prefix-registry/winegstreamer.reg"), "[Software");
    CHECK(keys > 60);
    tile_media(prefix);
    CHECK(strstr(logged, "winegstreamer=1 copied=2"));
    CHECK(!strcmp(slurp("p/drive_c/windows/system32/winegstreamer.dll"), "sixty-four"));
    CHECK(!strcmp(slurp("p/drive_c/windows/syswow64/winegstreamer.dll"), "thirty-two"));
    const char *text = slurp("p/system.reg");
    CHECK(!strncmp(text, before, strlen(before)));
    CHECK(count(text, "\n[Software") == 2 + keys - 1);   /* the one it had, in other case, isn't added again */
    CHECK(strstr(text, "@=\"kept\"") && !strstr(text, "@=\"wg_wma_decoder\"\n#"));
    CHECK(strstr(text, "{E7889A8A-2083-4844-8370-5EE349B14503}] ") != NULL);
    CHECK(strstr(text, "{E7889A8A-2083-4844-8370-5EE349B14503}\\\\InprocServer32] ") != NULL);
    CHECK(strstr(text, "@=\"C:\\\\windows\\\\syswow64\\\\winegstreamer.dll\"\n\"ThreadingModel\"=\"Both\"\n") != NULL);
    CHECK(count(text, "\n#time=") >= keys - 1);
    for (const char *p = strchr(text, '['); p; p = strstr(p + 1, "\n["))   /* every key line ends as Wine writes it */
        CHECK(strchr(p + 1, ']') && strchr(p + 1, ']') < strchr(p + 1, '\n'));

    char *first = strdup(text);
    put("p/drive_c/windows/system32/winegstreamer.dll", "its own");
    tile_media(prefix);   /* the second start */
    CHECK(!strcmp(slurp("p/system.reg"), first));
    CHECK(strstr(logged, "copied=0 keys=0"));
    CHECK(!strcmp(slurp("p/drive_c/windows/system32/winegstreamer.dll"), "its own"));
    free(first);
    remove(at("p/system.reg"));
    tile_media(prefix);
    CHECK(strstr(logged, "keys=-1"));
    snprintf(command, sizeof(command), "rm -rf '%s'", root);
    if (system(command)) return 2;
    printf("test_tile_media: %s\n", failures ? "FAILED" : "all passed");
    return failures != 0;
}
