/* The installed DLC for the Steam emulator (pc/vrtitle/patches/0020, native/pw_steam_dlc.h, Gal*Gun 2 692):
 * DepotDownloader's depot.config read back for every kind of deflate block zlib writes (the cases are made by
 * tests/run.sh: <n>.config and the depot ids it holds in <n>.ids), cut short or damaged without reading past its
 * buffers, and the configs.app.ini the shell wrote told from one the player changed. */
#include "pw_steam_dlc.h"
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <sys/stat.h>

static int failed;
static void expect(const char *what, int ok) { if (!ok) { printf("FAIL %s\n", what); failed++; } }
static void put(const char *path, const void *data, size_t n) { FILE *f = fopen(path, "wb"); assert(f && (n == 0 || fwrite(data, 1, n, f) == n)); fclose(f); }
static int pw_dlc_mkdirs_for_test(const char *path)
{
    char p[PATH_MAX];
    snprintf(p, sizeof(p), "%s", path);
    for (char *c = p + 1; *c; c++)
        if (*c == '/') { *c = 0; mkdir(p, 0777); *c = '/'; }
    return mkdir(p, 0777) == 0 || errno == EEXIST ? 0 : -1;
}

int main(int argc, char **argv)
{
    char path[PATH_MAX], tmp[PATH_MAX];
    static unsigned char bytes[65536];
    unsigned ids[PW_DLC_MAX];
    int cases = 0, damaged = 0;

    if (argc < 2) return 2;
    snprintf(tmp, sizeof(tmp), "%s/cut.config", argv[1]);
    DIR *d = opendir(argv[1]);
    assert(d);
    for (struct dirent *item; (item = readdir(d)) != NULL;) {
        const size_t length = strlen(item->d_name);
        unsigned want[PW_DLC_MAX];
        int wanted = 0;
        if (length < 7 || strcmp(item->d_name + length - 7, ".config") || !strcmp(item->d_name, "cut.config")) continue;
        snprintf(path, sizeof(path), "%s/%.*s.ids", argv[1], (int)(length - 7), item->d_name);
        FILE *f = fopen(path, "r");
        assert(f);
        while (wanted < PW_DLC_MAX && fscanf(f, "%u", &want[wanted]) == 1) wanted++;
        fclose(f);
        snprintf(path, sizeof(path), "%s/%s", argv[1], item->d_name);
        const int n = pw_dlc_depots(path, ids, PW_DLC_MAX);
        expect(item->d_name, n == wanted && !memcmp(ids, want, sizeof(unsigned) * (size_t)wanted));
        cases++;
        /* Cut short at every length, and every byte changed once: never past the buffers (ASan), never a crash. */
        f = fopen(path, "rb");
        const size_t size = fread(bytes, 1, sizeof(bytes), f);
        fclose(f);
        for (size_t cut = 0; cut < size; cut++) {
            put(tmp, bytes, cut);
            expect("cut short is not a list", pw_dlc_depots(tmp, ids, PW_DLC_MAX) == -1);
        }
        for (size_t at = 0; at < size && at < 400; at++) {
            bytes[at] ^= 0x5a;
            put(tmp, bytes, size);
            const int got = pw_dlc_depots(tmp, ids, PW_DLC_MAX);
            expect("a damaged one stays in bounds", got >= -1 && got <= PW_DLC_MAX);
            bytes[at] ^= 0x5a;
            damaged++;
        }
    }
    closedir(d);
    expect("the cases are there", cases >= 8);
    snprintf(path, sizeof(path), "%s/none.config", argv[1]);
    expect("no depot.config, no depots", pw_dlc_depots(path, ids, PW_DLC_MAX) == 0);

    /* The list: dlc/<prefix><id>.pak and the depots, the game's own app id left out, each DLC once, and a list
     * longer than the file holds cut at a whole line. */
    char game[PATH_MAX], text[4096], small[100];
    unsigned files, depots, want[PW_DLC_MAX];
    int depot_file, wanted = 0;
    snprintf(game, sizeof(game), "%s/game", argv[1]);
    snprintf(path, sizeof(path), "%s/dlc", game);
    assert(pw_dlc_mkdirs_for_test(path) == 0);
    snprintf(path, sizeof(path), "%s/.DepotDownloader", game);
    assert(pw_dlc_mkdirs_for_test(path) == 0);
    snprintf(path, sizeof(path), "%s/3.ids", argv[1]);
    FILE *f = fopen(path, "r");
    assert(f);
    while (wanted < PW_DLC_MAX && fscanf(f, "%u", &want[wanted]) == 1) wanted++;
    fclose(f);
    snprintf(path, sizeof(path), "%s/3.config", argv[1]);
    f = fopen(path, "rb");
    const size_t size = fread(bytes, 1, sizeof(bytes), f);
    fclose(f);
    snprintf(path, sizeof(path), "%s/.DepotDownloader/depot.config", game);
    put(path, bytes, size);
    snprintf(path, sizeof(path), "%s/dlc/re_dlc_stm_%u.pak", game, want[1]);
    put(path, "", 0);
    snprintf(path, sizeof(path), "%s/dlc/re_dlc_stm_42.pak", game);
    put(path, "", 0);
    snprintf(path, sizeof(path), "%s/dlc/re_dlc_stm_x42.pak", game);
    put(path, "", 0);
    const unsigned listed = pw_dlc_list(game, "re_dlc_stm_", want[0], text, sizeof(text), &files, &depots, &depot_file);
    snprintf(path, sizeof(path), "\n%u=DLC %u\n", want[0], want[0]);
    expect("list: the game's own id left out", !strstr(text, path));
    snprintf(path, sizeof(path), "\n%u=DLC %u\n", want[1], want[1]);
    expect("list: a DLC in both, once", strstr(text, path) && !strstr(strstr(text, path) + 1, path));
    expect("list: the dlc/ file", strstr(text, "\n42=DLC 42\n") != NULL);
    expect("list: counts", files == 2 && depots == (unsigned)wanted - 2 && depot_file == 1 && listed == files + depots);
    expect("list: the header", !strncmp(text, PW_DLC_HEADER, strlen(PW_DLC_HEADER)));
    const unsigned fit = pw_dlc_list(game, "re_dlc_stm_", want[0], small, sizeof(small), &files, &depots, &depot_file);
    expect("list: cut at a whole line", fit < listed && small[strlen(small) - 1] == '\n' && strlen(small) < sizeof(small));
    expect("list: no prefix, no dlc/ files", pw_dlc_list(game, "", want[0], text, sizeof(text), &files, &depots,
                                                         &depot_file) == (unsigned)wanted - 1 && files == 0);

    /* The shell's own file and the player's. */
    static const struct { const char *text; int ours; } inis[] = {
        { "", 1 },
        { "[app::dlcs]\nunlock_all=0\n", 1 },
        { "[app::dlcs]\r\nunlock_all=0\r\n1234567=DLC 1234567\r\n", 1 },
        { "[app::dlcs]\nunlock_all=0\n920010=DLC 920010\n920020=DLC 920020\n", 1 },
        { "[app::dlcs]\nunlock_all=1\n", 0 },
        { "[app::dlcs]\nunlock_all=0\n920010=Swimsuit Pack\n", 0 },
        { "[app::dlcs]\nunlock_all=0\n920010=DLC 920020\n", 0 },
        { "[app::dlcs]\nunlock_all=0\n920010=DLC 920010 \n", 0 },
        { "; mine\n[app::dlcs]\nunlock_all=0\n", 0 },
        { "[app::dlcs]\nunlock_all=0\n\n", 0 },
        { "[app::dlcs]\nunlock_all=0\n 920010=DLC 920010\n", 0 },
    };
    snprintf(path, sizeof(path), "%s/configs.app.ini", argv[1]);
    for (size_t i = 0; i < sizeof(inis) / sizeof(inis[0]); i++) {
        put(path, inis[i].text, strlen(inis[i].text));
        expect(inis[i].text, pw_dlc_ini_ours(path) == inis[i].ours);
    }
    snprintf(path, sizeof(path), "%s/no-such.ini", argv[1]);
    expect("no file is the shell's to write", pw_dlc_ini_ours(path) == 1);

    if (failed) { printf("steam dlc: %d failed\n", failed); return 1; }
    printf("steam dlc: all passed (%d depot.config cases, %d damaged)\n", cases, damaged);
    return 0;
}
