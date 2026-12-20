/*
 * PS5XR's per-game render size when the console's direct memory runs out (xr_instance.c probe_watch / render_size).
 * Kayak 318/322/370, Titanic 324/372/373, HL:A 358, RE2 359/382: `DxvkMemoryAllocator: Memory allocation failed`,
 * with the size learner already down to 2137x2180 / 2608x2660 and held at 2000x2040 at the lowest.
 *
 *   decision  a failure that came with memory run out lets the next size go below 2000x2040; without it, it doesn't
 *   watch     the largest free direct memory block below 256 MB counts against the size now, frames or not, worn
 *             or not (HL:A 499: the headset read "off" from open to exit, memory under 256 MB for 25 s, then DXVK's
 *             allocations failed and the game was gone), and the record says it was memory
 *   format    a record from before (five columns) still reads, as no memory failure
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "ps5xr_host.h"
#include "psvr2_null.h"

void render_size(const char *app, uint32_t *w, uint32_t *h);
void render_size_asked(const char *game, uint32_t ask_w, uint32_t ask_h, uint32_t *w, uint32_t *h);
void render_probe_start(void);
void render_learn_speed(const char *app, double app_gpu_ms, double comp_gpu_ms, double frame_ms, double refresh_ms);
void render_probe_frame(uint64_t frames);
#include <stdbool.h>
bool probe_loop_alive(uint64_t now, uint64_t last_end_out);
uint32_t texture_limit_at(uint64_t left, bool ran_out_before);
PFN_xrVoidFunction ps5xr_proc(const char *name);

static int failures;
#define CHECK(c, ...)                                                                                                \
    do {                                                                                                             \
        if (!(c)) {                                                                                                  \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                              \
            printf(__VA_ARGS__);                                                                                     \
            printf("\n");                                                                                            \
            failures++;                                                                                              \
        }                                                                                                            \
    } while (0)

static char dir[256], probe_file[300];

static void put(const char *line)
{
    FILE *f = fopen(probe_file, "a");
    fputs(line, f);
    fclose(f);
}

static int record(const char *app, float *fail, int *mem)
{
    char line[512];
    FILE *f = fopen(probe_file, "r");
    int found = 0;
    const size_t len = strlen(app);
    float ok, tried;
    int pending;
    *mem = -1;
    while (f && !found && fgets(line, sizeof line, f))
        found = !strncmp(line, app, len) && line[len] == '\t' &&
                sscanf(line + len + 1, "%f\t%f\t%f\t%d\t%d", &ok, fail, &tried, &pending, mem) >= 4;
    if (f)
        fclose(f);
    return found;
}

int main(void)
{
    snprintf(dir, sizeof dir, "%s/gvr-mem-learn-XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
    if (!mkdtemp(dir))
        return 1;
    char ini[300];
    snprintf(ini, sizeof ini, "%s/ps5xr.ini", dir);
    snprintf(probe_file, sizeof probe_file, "%s/ps5xr-probe.txt", dir);
    fclose(fopen(ini, "w"));
    ps5xr_host_config cfg = {0};
    cfg.config_path = ini;
    cfg.host_owns_dualsense = cfg.host_owns_tv = 1;
    ps5xr_set_host(&cfg);

    /* base = 1/1.7 (2000x2040); both games failed at 0.60 (2040x2081) and rendered nothing above the floor */
    put("memgame\t0.0000\t0.6000\t0.6000\t0\t1\n");
    put("plaingame\t0.0000\t0.6000\t0.6000\t0\t0\n");
    put("oldgame\t0.0000\t0.6000\t0.6000\t0\n"); /* written by 1.0.9 */
    /* Titanic 421: rendered at 3182x3245 (0.936), ran out at 3289x3355 (0.967) after 3400x3468: no more tries between */
    put("titanic\t0.9360\t0.9670\t0.9670\t0\t1\n");
    put("titanic-silent\t0.9360\t0.9670\t0.9670\t0\t0\n");
    uint32_t w, h;
    render_size("memgame", &w, &h);
    CHECK(w < 2000 && w >= 1440, "memory failure near the floor: next size %ux%u, below 2000x2040, not below 1440", w, h);
    render_size("plaingame", &w, &h);
    CHECK(w == 2000 && h == 2040, "failure without memory: stays at 2000x2040 (%ux%u)", w, h);
    render_size("oldgame", &w, &h);
    CHECK(w == 2000 && h == 2040, "a five-column record reads as no memory failure (%ux%u)", w, h);
    render_size("titanic", &w, &h);
    CHECK(w == 3182 && (h == 3245 || h == 3246), "after memory ran out: the largest that rendered, 3182x3245 (%ux%u)", w, h);
    render_size("titanic-silent", &w, &h);
    CHECK(w > 3182 && w < 3289, "a stop without memory running out still tries between (%ux%u)", w, h);

    /* HL:A 424: its level load ended frames with no layers for 34 s; only a loop that stopped ending frames counts */
    CHECK(probe_loop_alive(50000000, 49500000), "xrEndFrame 0.5 s ago: the loop runs (a loading screen)");
    CHECK(probe_loop_alive(50000000, 50000100), "xrEndFrame returned just after now was read: the loop runs");
    CHECK(!probe_loop_alive(50000000, 29600000), "xrEndFrame 20.4 s ago: the frames really stopped");
    CHECK(!probe_loop_alive(50000000, 0), "no xrEndFrame yet: not running");

    /* A launch at the target, then the console's memory runs out while it renders */
    g_null.dmem_largest = 0;
    render_size("watchgame", &w, &h);
    render_probe_start();
    usleep(1300000);
    float fail = 0;
    int mem = 0;
    CHECK(!record("watchgame", &fail, &mem) || mem == 0, "plenty of memory: no memory failure yet");
    /* one low second is a dip; two in a row count */
    g_null.dmem_largest = 100ull << 20;
    usleep(1100000);
    g_null.dmem_largest = 0;
    usleep(1100000);
    CHECK(!record("watchgame", &fail, &mem) || mem == 0, "a one-second dip doesn't count");
    g_null.dmem_largest = 100ull << 20;
    usleep(2600000);
    CHECK(record("watchgame", &fail, &mem) && mem == 1 && fail <= 1.0f,
          "100 MB largest free: the size failed with memory (fail %.3f, mem %d)", fail, mem);
    g_null.dmem_largest = 0;

    /* HL:A 499 (a4_c17_zoo, 3400x3468): the headset read "off" the whole launch, though it was played (recentred,
     * 50 fps); direct memory went under 256 MB and stayed there 25 s until DXVK failed. The memory verdict counts. */
    g_null.unworn = 1;
    render_size("othergame", &w, &h);
    render_size("hla499", &w, &h);
    render_probe_start();
    render_probe_frame(300);
    CHECK(w == 3400, "499: first launch at the target (%ux%u)", w, h);
    g_null.dmem_largest = 149ull << 20;
    usleep(2600000);
    CHECK(record("hla499", &fail, &mem) && mem == 1 && fail <= 1.0f,
          "499: headset read off, 149 MB largest free: the size failed with memory (fail %.3f, mem %d)", fail, mem);
    g_null.dmem_largest = 0;
    render_size("othergame", &w, &h);
    render_size("hla499", &w, &h);
    CHECK(w < 3400 && w >= 1440, "499: the next launch is smaller (%ux%u)", w, h);
    g_null.unworn = 0;

    /* Moss VR 518: frames stopped at the menu and the player closed it ~10 s later, before the 20 s verdict, with
     * nothing logged about where the frame loop was: 3 s into a stop it says so, once */
    {
        FILE *cap = tmpfile();
        const int saved = dup(2);
        fflush(stderr);
        dup2(fileno(cap), 2);
        render_size("othergame", &w, &h);
        render_size("stopgame", &w, &h);
        render_probe_start();
        render_probe_frame(50);
        usleep(1300000);  /* the watch sees frame 50 */
        usleep(3600000);  /* then nothing for over 3 s */
        fflush(stderr);
        dup2(saved, 2);
        close(saved);
        char text[16384] = "";
        rewind(cap);
        const size_t n = fread(text, 1, sizeof text - 1, cap);
        text[n] = 0;
        fclose(cap);
        const char *line = strstr(text, "\"stopgame\" has handed no frame for 3 s");
        CHECK(line != NULL, "518: 3 s into a stop the log says so (%s)", n ? "log captured" : "nothing captured");
        CHECK(line && strstr(line, "where the app was") != NULL, "518: and where the frame loop was");
        CHECK(line && !strstr(line + 20, "has handed no frame"), "518: once per stop");
    }

    /* speed: Moss II 384 at the target, 33.5 fps with 24.9 ms of GPU work a frame */
    render_size("slowgame", &w, &h);
    render_probe_frame(300);
    CHECK(w == 3400, "a first launch tries the target (%ux%u)", w, h);
    render_learn_speed("slowgame", 24.9, 1.6, 29.8, 8.34);
    render_size("othergame", &w, &h);
    render_probe_frame(300); /* another game's launch between, as the size is decided once per launch */
    render_size("slowgame", &w, &h);
    render_probe_frame(300);
    /* aimed at 2 refreshes with ours beside it: 0.85 x 16.68 - 1.6 = 12.6 ms of its own, ~2400 wide */
    CHECK(w < 2500 && w > 2300, "33.5 fps on 24.9 ms of GPU work: the next launch is smaller (%ux%u)", w, h);
    const uint32_t capped = w;
    render_learn_speed("slowgame", 14.0, 1.6, 16.7, 8.34); /* now 60 fps: nothing to change */
    render_size("othergame", &w, &h);
    render_probe_frame(300);
    render_size("slowgame", &w, &h);
    render_probe_frame(300);
    CHECK(w == capped, "60 fps at the cap: it stays (%ux%u, cap %u)", w, h, capped);
    render_learn_speed("slowgame", 6.0, 1.6, 8.3, 8.34); /* lots of room: grows back */
    render_size("othergame", &w, &h);
    render_probe_frame(300);
    render_size("slowgame", &w, &h);
    render_probe_frame(300);
    CHECK(w > capped, "120 fps with 6 ms of GPU work: it grows back (%ux%u)", w, h);
    /* never below 2000x2040 for speed */
    render_learn_speed("slowgame", 80.0, 1.6, 90.0, 8.34);
    render_size("othergame", &w, &h);
    render_probe_frame(300);
    render_size("slowgame", &w, &h);
    render_probe_frame(300);
    CHECK(w == 2000, "11 fps: down to 2000x2040, not lower (%ux%u)", w, h);
    /* THRASHER 386: 15.65 ms of its GPU work and 1.62 of ours, 17.3 ms against the 16.7 of 2 refreshes, held to 3
     * (25 ms frames, 40 fps): its work aims at 2 refreshes with ours beside it, ~12.6 ms */
    render_size("thrasher", &w, &h);
    render_probe_frame(300);
    render_learn_speed("thrasher", 15.65, 1.62, 25.0, 8.34);
    render_size("othergame", &w, &h);
    render_probe_frame(300);
    render_size("thrasher", &w, &h);
    render_probe_frame(300);
    CHECK(w < 3200 && w > 2900, "17.3 ms of GPU work held to 40 fps: the next launch fits 60 (%ux%u)", w, h);
    /* refresh not known: only the 75% rule, which 25 ms frames with 15.65 ms of GPU work don't meet */
    render_size("thrasher2", &w, &h);
    render_probe_frame(300);
    render_learn_speed("thrasher2", 15.65, 1.62, 25.0, 0.0);
    render_size("othergame", &w, &h);
    render_probe_frame(300);
    render_size("thrasher2", &w, &h);
    render_probe_frame(300);
    CHECK(w == 3400, "refresh not known: the size stays (%ux%u)", w, h);
    /* a game held back by something else (8 ms of GPU work in 25 ms frames): no change */
    render_size("cpugame", &w, &h);
    render_probe_frame(300);
    render_learn_speed("cpugame", 8.0, 1.62, 25.0, 8.34);
    render_size("othergame", &w, &h);
    render_probe_frame(300);
    render_size("cpugame", &w, &h);
    render_probe_frame(300);
    CHECK(w == 3400, "not GPU bound: the size stays (%ux%u)", w, h);

    /* MADiSON 472: a streamed Quest 3 asks 2476x2594 per eye; the learner starts there, its memory watch runs, and what
     * it learns stays apart from the same game's PS VR2 record */
    g_null.dmem_largest = 0;
    render_size_asked("streamgame", 2476, 2594, &w, &h);
    render_probe_start();
    CHECK(w == 2476 && h == 2594, "a streamed headset's first launch: the size it asks (%ux%u)", w, h);
    g_null.dmem_largest = 100ull << 20;
    usleep(2600000);
    CHECK(record("streamgame@stream", &fail, &mem) && mem == 1 && fail <= 1.0f,
          "streamed: 100 MB largest free counts against the asked size (fail %.3f, mem %d)", fail, mem);
    g_null.dmem_largest = 0;
    render_size("othergame", &w, &h);
    render_probe_frame(300);
    render_size_asked("streamgame", 2476, 2594, &w, &h);
    CHECK(w < 2476 && h < 2594 && w >= 1000, "streamed: after memory ran out the next launch is smaller (%ux%u)", w, h);
    render_size("othergame", &w, &h);
    render_size("streamgame", &w, &h);
    CHECK(w == 3400, "the same game on PS VR2 keeps its own record (%ux%u)", w, h);
    render_size("othergame", &w, &h);
    render_size_asked("streamgame", 2476, 2594, &w, &h);
    render_probe_frame(300);
    render_learn_speed("streamgame", 30.0, 1.6, 33.4, 8.34);
    const uint32_t before_speed = w;
    render_size("othergame", &w, &h);
    render_size_asked("streamgame", 2476, 2594, &w, &h);
    CHECK(w < before_speed, "streamed: the speed learner reads the same record (%u after %u)", w, before_speed);

    /* how large a new texture may be (xrTextureLimitPS5XR): by the memory left, sooner for a game that ran out before */
    CHECK(texture_limit_at(UINT64_MAX, false) == 0 && texture_limit_at(UINT64_MAX, true) == 0, "memory not known: any size");
    CHECK(texture_limit_at(5000ull << 20, false) == 0 && texture_limit_at(3000ull << 20, false) == 2048 &&
          texture_limit_at(2000ull << 20, false) == 1024 && texture_limit_at(600ull << 20, false) == 512, "the limit by memory left");
    CHECK(texture_limit_at(6200ull << 20, true) == 0 && texture_limit_at(5000ull << 20, true) == 2048 &&
          texture_limit_at(1000ull << 20, true) == 512, "2 GB sooner after a run that ran out");
    uint32_t (*limit)(void) = (uint32_t (*)(void))ps5xr_proc(PS5XR_TEXTURE_LIMIT_NAME);
    CHECK(limit != NULL, "given out by name");
    render_size("texgame", &w, &h);
    const struct { uint64_t mb; uint32_t want; } steps[] = {{9000, 0}, {3500, 2048}, {8000, 2048}, {1500, 1024}, {300, 512}, {9000, 512}};
    for (size_t i = 0; i < sizeof steps / sizeof *steps; i++) {
        g_null.dmem_largest = steps[i].mb << 20;
        usleep(60000);
        const uint32_t got = limit ? limit() : 1;
        CHECK(got == steps[i].want, "%llu MB left: %u a side, not %u (it only goes down)", (unsigned long long)steps[i].mb, steps[i].want, got);
    }
    g_null.dmem_largest = 0;

    printf(failures ? "mem learn: %d failure(s)\n"
                    : "mem learn: ok (memory run out counts against the size and lets it go below 2000x2040; slow GPU work caps it)\n",
           failures);
    return failures != 0;
}
