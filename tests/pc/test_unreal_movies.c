/* Unreal's movie player told to decode on the processor (pc/vrtitle/patches/0016, native/pw_unreal_movies.h): a game's
 * first start, an Engine.ini with the player's settings in it, the game's own "True", and what must be left alone. */
#include <errno.h>
#include <string.h>
#include <sys/stat.h>
#include <limits.h>
/* A sandbox whose mkdir of a folder that is there, above the game's own, doesn't answer EEXIST: one way the console could have
 * failed every Unreal game's Engine.ini (686, 687). The shell's log line names the failing step now. */
static char root[PATH_MAX], local[PATH_MAX + 64];
static int sandboxed;
static int sandbox_mkdir(const char *path, mode_t mode)
{
    struct stat st;
    if (sandboxed && strncmp(path, root, strlen(root)) && stat(path, &st) == 0) { errno = EPERM; return -1; }
    return mkdir(path, mode);
}
#define mkdir(path, mode) sandbox_mkdir(path, mode)
#include "pw_unreal_movies.h"
#undef mkdir
#include <assert.h>

static int failed;
static void expect(const char *what, int ok) { printf("%s %s\n", ok ? "ok  " : "FAIL", what); if (!ok) failed++; }
static void make(const char *path) { char p[PATH_MAX]; snprintf(p, sizeof(p), "%s/%s", root, path); assert(pw_unreal_mkdirs(p) == 0); }
static void put(const char *path, const char *text, size_t n) { FILE *f = fopen(path, "wb"); assert(f && fwrite(text, 1, n, f) == n); fclose(f); }
static const char *get(const char *path)
{
    static char text[8192];
    FILE *f = fopen(path, "rb");
    if (!f) return "(none)";
    text[fread(text, 1, sizeof(text) - 1, f)] = 0;
    fclose(f);
    return text;
}
static int run(const char *dir, const char *exe) { char d[PATH_MAX], p[PATH_MAX]; snprintf(d, sizeof(d), "%s/%s", root, dir); snprintf(p, sizeof(p), "%s/prefix", root); return pw_unreal_movies(p, d, exe); }
static const char *file(const char *project, const char *kind) { static char p[PATH_MAX * 2]; snprintf(p, sizeof(p), "%s/%s/Saved/Config/%s/Engine.ini", local, project, kind); return p; }

#define SECTION "[/Script/WmfMediaFactory.WmfMediaSettings]"
#define OFF "HardwareAcceleratedVideoDecoding=False"
int main(void)
{
    snprintf(root, sizeof(root), "%s/unreal-movies-XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
    assert(mkdtemp(root));
    snprintf(local, sizeof(local), "%s/prefix/drive_c/users/prospero/AppData/Local", root);
    make("EXD-Extra.Dimensional/EXD/Content/Paks"), make("prefix/drive_c/users/prospero");

    expect("a first start writes both folders' files", run("EXD-Extra.Dimensional", "EXD/Binaries/Win64/EXD-Win64-Shipping.exe") == 2);
    expect("Unreal 4's", !strcmp(get(file("EXD", "WindowsNoEditor")), SECTION "\n" OFF "\n"));
    expect("Unreal 5's", !strcmp(get(file("EXD", "Windows")), SECTION "\n" OFF "\n"));
    expect("the next start writes nothing", run("EXD-Extra.Dimensional", "EXD/Binaries/Win64/EXD-Win64-Shipping.exe") == 0);
    expect("a program by its backslashes, from inside the project", run("EXD-Extra.Dimensional/EXD", "Binaries\\Win64\\EXD-Win64-Shipping.exe") == 0);

    make("Walk/Moth/Content/Paks"), make("prefix/drive_c/users/prospero/AppData/Local/Moth/Saved/Config/Windows");
    static const char theirs[] = "[Core.System]\r\nPaths=../../../Engine/Content\r\n\r\n[SystemSettings]\r\nr.ShadowQuality=2";
    put(file("Moth", "Windows"), theirs, sizeof(theirs) - 1);
    expect("only the folder the game uses", run("Walk", "Moth/Binaries/Win64/Moth-Win64-Shipping.exe") == 1 && !strcmp(get(file("Moth", "WindowsNoEditor")), "(none)"));
    expect("what stood there stays, with its line ends", !strcmp(get(file("Moth", "Windows")),
        "[Core.System]\r\nPaths=../../../Engine/Content\r\n\r\n[SystemSettings]\r\nr.ShadowQuality=2\r\n\r\n" SECTION "\r\n" OFF "\r\n"));
    expect("once", run("Walk", "Moth/Binaries/Win64/Moth-Win64-Shipping.exe") == 0);

    static const char on[] = SECTION "\n  hardwareacceleratedvideodecoding = True\nAllowNonStandardCodecs=True\nHardwareAcceleratedVideoDecoding=True";
    put(file("Moth", "Windows"), on, sizeof(on) - 1);
    expect("the game's own True, twice, becomes one False", run("Walk", "Moth/Binaries/Win64/Moth-Win64-Shipping.exe") == 1 &&
        !strcmp(get(file("Moth", "Windows")), SECTION "\n" OFF "\nAllowNonStandardCodecs=True\n"));
    static const char least[] = "HardwareAcceleratedVideoDecoding=";
    put(file("Moth", "Windows"), least, sizeof(least) - 1);
    expect("a line with nothing after it", run("Walk", "Moth/Binaries/Win64/Moth-Win64-Shipping.exe") == 1 && !strcmp(get(file("Moth", "Windows")), OFF));

    static const char wide[] = "\xff\xfe[\0S\0]\0";
    put(file("Moth", "Windows"), wide, sizeof(wide) - 1);
    expect("a two-byte file is left as it is", run("Walk", "Moth/Binaries/Win64/Moth-Win64-Shipping.exe") == -1 && !memcmp(get(file("Moth", "Windows")), wide, sizeof(wide) - 1));

    make("Unity/Game_Data"), make("Tool/Engine/Content/Paks");
    expect("a game that isn't Unreal's", run("Unity", "Game.exe") == -2);
    expect("Unreal's own programs", run("Tool", "Engine/Binaries/Win64/CrashReportClient.exe") == -2);
    expect("a Binaries folder without Content/Paks", run("Unity", "Bin/Binaries/Win64/Game.exe") == -2);
    char temp[PATH_MAX * 2 + 16];
    snprintf(temp, sizeof(temp), "%s.ghostvr", file("Moth", "Windows"));
    expect("no file half written", !strcmp(get(temp), "(none)"));
    make("Ghost/Runner/Content/Paks");
    sandboxed = 1;
    expect("in the console's sandbox: the folders above that are there don't stop it (686, 687)",
        run("Ghost", "Runner/Binaries/Win64/Runner-Win64-Shipping.exe") == 2 && !strcmp(get(file("Runner", "Windows")), SECTION "\n" OFF "\n"));
    sandboxed = 0;
    make("Rebels/G/Content/Paks"), make("prefix/drive_c/users/prospero/AppData/Local/G/Saved");
    char config[PATH_MAX * 2];
    snprintf(config, sizeof(config), "%s/G/Saved/Config", local);
    put(config, "", 0);   /* a file where the folder goes */
    expect("what failed, for the log", run("Rebels", "G/Binaries/Win64/G-Win64-Shipping.exe") == -1 &&
        !strncmp(pw_unreal_why, "mkdir ", 6) && strstr(pw_unreal_why, "/G/Saved/Config") && (printf("     (%s)\n", pw_unreal_why), 1));
    put(file("Moth", "Windows"), wide, sizeof(wide) - 1);
    expect("a two-byte file, named", run("Walk", "Moth/Binaries/Win64/Moth-Win64-Shipping.exe") == -1 && !strncmp(pw_unreal_why, "two-byte ", 9));
    printf(failed ? "unreal movies: %d FAILED\n" : "unreal movies: all passed\n", failed);
    return failed != 0;
}
