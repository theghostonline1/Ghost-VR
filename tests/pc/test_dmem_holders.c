/*
 * What holds the process's direct memory, in PS5XR's log (core/dmem_holders.h, xr_instance.c probe_watch).
 * G-Rebels 693 (1.4.6): the largest free block went 2358 MB at the session's start, 1526, 1399, 718, 489, then 0 in
 * 22 s while Unreal's movie player started three movies; Wine's own direct memory stayed at 2.7 GB, DXVK's device held
 * 192 MB and the driver said 13.5 GB in use on heap 1. Which allocations those were wasn't in the log.
 *
 *   census    allocations grouped by exact size and type, the change between two walks, largest first
 *   holders   mappings by name, protection and type, with the change and those gone
 *   due       when a line is logged, with 693's own largest-free blocks
 *   session   PS5XR hosted on the Mac against simulated direct memory: 693's three movies, each keeping 58 frames
 *             of a 4K NV12 picture (12441600 bytes, 12451840 in 64 KB pages), show in the log as what grew
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "dmem_holders.h"
#include "ps5xr_host.h"
#include "psvr2_null.h"

void render_size(const char *app, uint32_t *w, uint32_t *h);
void render_probe_start(void);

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

#define MB (1ull << 20)
#define FRAME 12451840ull /* a 4K NV12 picture, 3840x2160x1.5 = 12441600 bytes, in 64 KB pages */

/* ---- simulated memory: a list the walks read ---- */
typedef struct { dh_block b[NULL_DMEM_MAX]; unsigned nb; dh_map m[NULL_DMEM_MAX]; unsigned nm; int64_t next; } sim;

static void sim_add(sim *s, uint64_t size, int type, const char *name, int prot)
{
    dh_block *b = &s->b[s->nb++];
    b->start = s->next, b->end = s->next + (int64_t)size, b->type = type;
    if (name) {
        dh_map *m = &s->m[s->nm++];
        memset(m, 0, sizeof *m);
        m->start = 0x1000000000ull + (uint64_t)s->next, m->end = m->start + size, m->offset = s->next;
        m->prot = prot, m->type = type, m->flags = 2 | 16;
        snprintf(m->name, sizeof m->name, "%s", name);
    }
    s->next += (int64_t)size + (int64_t)(64u << 10); /* a page between: the kernel doesn't join them */
}

static int sim_block(void *ctx, int64_t at, dh_block *out)
{
    sim *s = ctx;
    for (unsigned i = 0; i < s->nb; i++)
        if (s->b[i].end > at) {
            *out = s->b[i];
            return 0;
        }
    return -1;
}

static int sim_map(void *ctx, uint64_t at, dh_map *out)
{
    sim *s = ctx;
    for (unsigned i = 0; i < s->nm; i++)
        if (s->m[i].end > at) {
            *out = s->m[i];
            return 0;
        }
    return -1;
}

static sim a, b;
static dh_census ca, cb;
static dh_holders ha, hb;

static void baseline(sim *s)
{
    memset(s, 0, sizeof *s);
    for (int i = 0; i < 10; i++)
        sim_add(s, 256 * MB, 3, "", 0x33); /* the game's heaps */
    for (int i = 0; i < 40; i++)
        sim_add(s, 2 * MB, 0, "", 0x3); /* Wine's own */
    sim_add(s, 89 * MB + 448 * 1024, 3, "ps5xr output", 0x33);
    sim_add(s, 64 * MB, 3, NULL, 0); /* allocated, mapped nowhere here */
}

static void test_census(void)
{
    baseline(&a);
    b = a;
    for (int i = 0; i < 58; i++)
        sim_add(&b, FRAME, 3, "", 0x33);
    sim_add(&b, 256 * MB, 3, "", 0x33);
    dh_census_walk(&ca, (uint64_t)INT64_MAX, sim_block, &a);
    dh_census_walk(&cb, (uint64_t)INT64_MAX, sim_block, &b);
    CHECK(ca.blocks == 52 && ca.n == 4, "baseline: 52 blocks in 4 sizes (%u in %u)", ca.blocks, ca.n);
    CHECK(ca.allocated == 2560 * MB + 80 * MB + 89 * MB + 448 * 1024 + 64 * MB, "baseline: the sizes add up (%llu)",
          (unsigned long long)ca.allocated);
    dh_change top[DH_TOP];
    unsigned n = dh_census_diff(&ca, &cb, top, DH_TOP);
    CHECK(n == 2, "two sizes changed (%u)", n);
    CHECK(n >= 1 && top[0].size == FRAME && top[0].blocks == 58 && top[0].type == 3,
          "largest change first: 58 frames (%llu x %lld)", n ? (unsigned long long)top[0].size : 0ull,
          n ? (long long)top[0].blocks : 0ll);
    char text[600];
    dh_changes_text(text, sizeof text, top, n);
    CHECK(strstr(text, "+58 x 11.9 MB (12451840, type 3)") && strstr(text, "+1 x 256 MB (268435456, type 3)"),
          "changes text: %s", text);
    n = dh_census_diff(&cb, &ca, top, DH_TOP);
    dh_changes_text(text, sizeof text, top, n);
    CHECK(strstr(text, "-58 x 11.9 MB (12451840, type 3)"), "freed: %s", text);
    n = dh_census_diff(NULL, &ca, top, DH_TOP);
    dh_changes_text(text, sizeof text, top, n);
    CHECK(!strncmp(text, "+10 x 256 MB (268435456, type 3)", 32), "first line: the largest holders first: %s", text);

    /* more distinct sizes than the table holds: the rest add up as other sizes */
    static sim many;
    memset(&many, 0, sizeof many);
    for (unsigned i = 0; i < DH_SIZES + 10; i++)
        sim_add(&many, (uint64_t)(i + 1) << 16, 3, NULL, 0);
    static dh_census cm;
    dh_census_walk(&cm, (uint64_t)INT64_MAX, sim_block, &many);
    CHECK(cm.n == DH_SIZES && cm.other_blocks == 10 && cm.blocks == DH_SIZES + 10, "overflow: %u sizes, %u other",
          cm.n, cm.other_blocks);
    n = dh_census_diff(&ca, &cm, top, DH_TOP);
    dh_changes_text(text, sizeof text, top, n);
    CHECK(strstr(text, "other sizes +10 blocks +") != NULL, "overflow text: %s", text);

    /* a walk stops at the pool's end and at an answer that doesn't move on */
    dh_census_walk(&cm, 1, sim_block, &a);
    CHECK(cm.blocks == 1, "pool of 1 byte: one walk step (%u)", cm.blocks);
}

static void test_holders(void)
{
    dh_holders_walk(&ha, sim_map, &a);
    dh_holders_walk(&hb, sim_map, &b);
    CHECK(ha.n == 3, "baseline: three holders (%u)", ha.n);
    CHECK(ha.mapped == ca.allocated - 64 * MB, "the unmapped block isn't mapped (%llu)", (unsigned long long)ha.mapped);
    char text[900];
    dh_holders_text(text, sizeof text, &ha, &hb, 8);
    const char *first = "'-' prot 0x33 type 3 3505 MB in 69 (+945 MB), 'ps5xr output'";
    CHECK(!strncmp(text, first, strlen(first)), "holders, largest first: %s", text);
    CHECK(strstr(text, "'ps5xr output' prot 0x33 type 3 89.4 MB in 1") && !strstr(text, "'ps5xr output' prot 0x33 type 3 89.4 MB in 1 ("),
          "an unchanged holder has no change: %s", text);
    /* a holder that went */
    static sim c;
    c = a;
    c.nm--; /* "ps5xr output" unmapped */
    static dh_holders hc;
    dh_holders_walk(&hc, sim_map, &c);
    dh_holders_text(text, sizeof text, &ha, &hc, 8);
    CHECK(strstr(text, "'ps5xr output' prot 0x33 type 3 gone (-89.4 MB)") != NULL, "gone: %s", text);
    /* stack and flexible mappings aren't direct memory */
    static sim d;
    memset(&d, 0, sizeof d);
    sim_add(&d, 4 * MB, 0, "stack", 0x3);
    d.m[0].flags = 4;
    sim_add(&d, 8 * MB, 0, "pool", 0x33);
    d.m[1].flags = 8;
    static dh_holders hd;
    dh_holders_walk(&hd, sim_map, &d);
    CHECK(hd.n == 1 && hd.h[0].pooled && hd.mapped == 8 * MB, "pooled counts, the stack doesn't (%u, %llu)", hd.n,
          (unsigned long long)hd.mapped);
}

static void test_due(void)
{
    dh_trigger t;
    memset(&t, 0, sizeof t);
    /* 693's largest free blocks, about every 5 s from the session's start */
    const struct { uint64_t mb; int why; } steps[] = {
        {2358, DH_FIRST}, {2358, DH_NO}, {1526, DH_STEP_DOWN}, {1399, DH_NO}, {1100, DH_NO},
        {718, DH_STEP_DOWN}, {489, DH_NO}, {455, DH_STEP_DOWN}, {0, DH_UNDER_LOW}, {0, DH_NO},
    };
    for (unsigned i = 0; i < sizeof steps / sizeof steps[0]; i++) {
        const int why = dh_due(&t, steps[i].mb * MB, 0);
        CHECK(why == steps[i].why, "693 step %u (%llu MB): %d, wanted %d", i, (unsigned long long)steps[i].mb, why,
              steps[i].why);
    }
    CHECK(dh_due(&t, 0, 1) == DH_FORCED, "forced: a line whatever the block");
    /* a level frees its memory, then fills it again: seen again */
    CHECK(dh_due(&t, 3000 * MB, 0) == DH_NO, "the block grew: the mark moves up, no line");
    CHECK(dh_due(&t, 2600 * MB, 0) == DH_NO, "400 MB down from 3000: not a step yet");
    CHECK(dh_due(&t, 2400 * MB, 0) == DH_STEP_DOWN, "600 MB down from 3000: a line");
    /* unknown (no answer from the kernel): a first line, then nothing until it reads */
    memset(&t, 0, sizeof t);
    CHECK(dh_due(&t, UINT64_MAX, 0) == DH_FIRST, "unknown: the first line still");
    CHECK(dh_due(&t, UINT64_MAX, 0) == DH_NO, "unknown again: nothing");
    CHECK(dh_due(&t, 1000 * MB, 0) == DH_NO, "the first reading sets the mark");
    CHECK(dh_due(&t, 700 * MB, 0) == DH_STEP_DOWN, "300 MB down under 1 GB: a line");
    /* capped */
    unsigned lines = 0;
    memset(&t, 0, sizeof t);
    for (int i = 0; i < 200; i++)
        lines += dh_due(&t, 0, 1) != DH_NO;
    CHECK(lines == DH_LINES, "at most %u lines a session (%u)", DH_LINES, lines);
}

/* ---- PS5XR hosted: its probe thread logs the census ---- */
static char log_path[300];

static int logged(const char *what, char *line, size_t cap)
{
    fflush(stderr);
    FILE *f = fopen(log_path, "r");
    int found = 0;
    while (f && !found && fgets(line, (int)cap, f))
        found = strstr(line, what) != NULL;
    if (f)
        fclose(f);
    return found;
}

static void sim_publish(const sim *s)
{
    pthread_mutex_lock(&g_null_dmem.lock);
    memcpy(g_null_dmem.blocks, s->b, sizeof s->b[0] * s->nb);
    g_null_dmem.nblocks = s->nb;
    memcpy(g_null_dmem.maps, s->m, sizeof s->m[0] * s->nm);
    g_null_dmem.nmaps = s->nm;
    pthread_mutex_unlock(&g_null_dmem.lock);
}

static void test_session(void)
{
    char dir[256], ini[300];
    snprintf(dir, sizeof dir, "%s/gvr-dmem-holders-XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
    if (!mkdtemp(dir)) {
        CHECK(0, "no temp dir");
        return;
    }
    snprintf(ini, sizeof ini, "%s/ps5xr.ini", dir);
    snprintf(log_path, sizeof log_path, "%s/log.txt", dir);
    fclose(fopen(ini, "w"));
    if (!freopen(log_path, "w", stderr)) {
        CHECK(0, "no log file");
        return;
    }
    ps5xr_host_config cfg = {0};
    cfg.config_path = ini;
    cfg.host_owns_dualsense = cfg.host_owns_tv = 1;
    ps5xr_set_host(&cfg);

    static sim s;
    baseline(&s);
    sim_publish(&s);
    g_null.dmem_largest = 2358 * MB;
    uint32_t w, h;
    render_size("G_Rebels", &w, &h);
    render_probe_start();
    usleep(1300000);
    char line[1100];
    CHECK(logged("memory: the session started: direct 2793 MB allocated in 52 blocks, largest free 2358 MB", line,
                 sizeof line),
          "the session's first census: %s", line);
    CHECK(logged("allocated but not mapped here 64 MB", line, sizeof line), "the unmapped block: %s", line);
    CHECK(logged("the most: +10 x 256 MB (268435456, type 3)", line, sizeof line), "what it holds the most: %s", line);
    CHECK(logged("memory holders (mapped direct memory by name, protection and type): '-' prot 0x33 type 3 2560 MB in 10",
                 line, sizeof line),
          "the first holders line: %s", line);

    /* the first movie: 58 frames kept, the block down 832 MB */
    for (int i = 0; i < 58; i++)
        sim_add(&s, FRAME, 3, "", 0x33);
    sim_publish(&s);
    g_null.dmem_largest = 1526 * MB;
    usleep(1200000);
    CHECK(logged("memory: the largest free block fell another step: direct 3482 MB allocated in 110 blocks, largest "
                 "free 1526 MB",
                 line, sizeof line),
          "a step down: %s", line);
    CHECK(logged("): +58 x 11.9 MB (12451840, type 3)", line, sizeof line), "the movie's frames named: %s", line);
    CHECK(logged("'-' prot 0x33 type 3 3249 MB in 68 (+689 MB)", line, sizeof line), "the holder that grew: %s", line);

    /* a small change isn't a line */
    sim_add(&s, 2 * MB, 0, "", 0x3);
    sim_publish(&s);
    g_null.dmem_largest = 1399 * MB;
    usleep(1200000);
    CHECK(!logged("largest free 1399 MB", line, sizeof line), "127 MB down: no line: %s", line);

    /* the third movie runs it out */
    for (int i = 0; i < 116; i++)
        sim_add(&s, FRAME, 3, "", 0x33);
    sim_publish(&s);
    g_null.dmem_largest = 100 * MB; /* 0 is "unknown" to the null headset */
    usleep(1200000);
    CHECK(logged("memory: the largest free block is under 256 MB", line, sizeof line), "under 256 MB: %s", line);
    CHECK(logged("): +116 x 11.9 MB (12451840, type 3), +1 x 2.0 MB (2097152, type 0)", line, sizeof line),
          "what the last movies kept: %s", line);
    g_null.dmem_largest = 0;
}

/* ---- what the console maps at one address, through PS5XR's own entry (xrAddressPS5XR, for wineopenxr's fault line):
 * G-Rebels 712 read 0x100fc1d902 75 s in, Unreal's handler caught it, and nothing said what was there ---- */
PFN_xrVoidFunction ps5xr_proc(const char *name);

static void null_map(unsigned i, uint64_t start, uint64_t end, int prot)
{
    dh_map *m = &g_null_dmem.maps[i];
    memset(m, 0, sizeof *m);
    m->start = start, m->end = end, m->prot = prot, m->type = 12, m->flags = 2 | 16;
    snprintf(m->name, sizeof m->name, "anon");
}

static void test_address(void)
{
    PFN_xrAddressPS5XR address = (PFN_xrAddressPS5XR)ps5xr_proc(PS5XR_ADDRESS_NAME);
    char text[256];
    CHECK(address != NULL, "PS5XR gives out %s", PS5XR_ADDRESS_NAME);
    if (!address)
        return;
    pthread_mutex_lock(&g_null_dmem.lock);
    const unsigned nmaps = g_null_dmem.nmaps;
    dh_map saved[3];
    memcpy(saved, g_null_dmem.maps, sizeof saved);
    null_map(0, 0x100fc00000ull, 0x100fc1a000ull, 0x3);
    null_map(1, 0x100fc20000ull, 0x100fc30000ull, 0x33);
    null_map(2, 0x100fd00000ull, 0x100fd10000ull, 0x30);
    g_null_dmem.nmaps = 3;
    pthread_mutex_unlock(&g_null_dmem.lock);

    uint64_t n = address(0x100fc1d902ull, 0, text, sizeof text);
    CHECK(n == strlen(text) && !strcmp(text, "the console maps nothing there (the next mapping, 'anon' prot 0x33 type 12, starts 9.7 KB above, at 0x100fc20000)"),
          "712's address: %s", text);
    address(0x100fc00010ull, 0, text, sizeof text);
    CHECK(!strcmp(text, "the console maps it: 'anon' prot 0x3 type 12 (direct, committed) 0x100fc00000..0x100fc1a000, the CPU may read it"),
          "inside, read: %s", text);
    address(0x100fc00010ull, 8, text, sizeof text);
    CHECK(strstr(text, "the CPU may not run it") != NULL, "inside, run: %s", text);
    address(0x100fd00010ull, 0, text, sizeof text);
    CHECK(strstr(text, "prot 0x30 type 12") && strstr(text, "the CPU may not read it"), "the GPU's only: %s", text);
    address(0x2000000000ull, 1, text, sizeof text);
    CHECK(!strcmp(text, "the console maps nothing there or above"), "above all: %s", text);
    n = address(0x100fc1d902ull, 0, text, 16);
    CHECK(n == 15 && strlen(text) == 15, "a short buffer: cut, ends in a 0 (%llu, '%s')", (unsigned long long)n, text);
    CHECK(address(0x100fc1d902ull, 0, NULL, 64) == 0 && address(0x100fc1d902ull, 0, text, 0) == 0, "no buffer: nothing");

    pthread_mutex_lock(&g_null_dmem.lock);
    memcpy(g_null_dmem.maps, saved, sizeof saved);
    g_null_dmem.nmaps = nmaps;
    pthread_mutex_unlock(&g_null_dmem.lock);
}

int main(int argc, char **argv)
{
    const char *only = argc > 1 ? argv[1] : NULL;
    if (!only || !strcmp(only, "census"))
        test_census();
    if (!only || !strcmp(only, "holders")) {
        if (only)
            test_census();
        test_holders();
    }
    if (!only || !strcmp(only, "due"))
        test_due();
    if (!only || !strcmp(only, "session"))
        test_session();
    if (!only || !strcmp(only, "address"))
        test_address();
    printf("%s: %d failure(s)\n", failures ? "FAIL" : "PASS", failures);
    return failures != 0;
}
