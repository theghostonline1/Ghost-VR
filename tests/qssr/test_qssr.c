/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * test_qssr.c: runs the player's own libScePsmlMfsr2b.prx on the Mac (x86-64 under Rosetta) through pc/upscale/qssr and
 * checks every answer, then writes out what a GPU needs to draw the pictures: tests/qssr/gpu.py makes a simulated one.
 *
 *     test_qssr <the library> [<folder for the GPU> <width> <height> <finished width> <finished height> <pictures> [flags]] */
#define QSSR_TEST_OS "mac_os.h"
#include "../../pc/upscale/qssr/qssr.c"
#include "scene.h"

static int bad;
#define CHECK(x, ...) do { if (!(x)) { bad++; printf("qssr: FAIL " __VA_ARGS__); printf(" (%s:%d)\n", __FILE__, __LINE__); } } while (0)

static qssr_ask ask(int op) { qssr_ask a; memset(&a, 0, sizeof a); a.size = sizeof a, a.op = op; return a; }

/* a linear 2D picture for the GPU: its descriptor */
static void texture(uint32_t t[8], uint64_t va, uint32_t w, uint32_t h, uint32_t format, bool one)
{
    memset(t, 0, 32);
    t[0] = (uint32_t)(va >> 8), t[1] = (uint32_t)(va >> 40) & 0xFF;
    t[1] |= format << 20 | ((w - 1) & 3) << 30;
    t[2] = (w - 1) >> 2 | (h - 1) << 14 | 1u << 31;
    t[3] = (one ? 4u | 0 << 3 | 0 << 6 | 1 << 9 : 4u | 5 << 3 | 6 << 6 | 7 << 9) | 9u << 28;
}

static void save(const char *folder, const char *name, const void *p, size_t size)
{
    char path[1200];
    snprintf(path, sizeof path, "%s/%s", folder, name);
    FILE *f = fopen(path, "wb");
    if (!f || fwrite(p, 1, size, f) != size)
        perror(path), exit(2);
    fclose(f);
}

/* the commands are the ones a console gets: what JohninNL's PS5_QSSRProbe counted on a base PS5 (13.60) for 1920x1080 in and
 * out without options. Ours differ on purpose in three things: no markers for a profiler, one fill by the command processor
 * and not by a shader, and the long NOP at the end cut off; and two packets are ours, around them: qssr.c scratch_open */
static void like_the_console(const qssr_ask *a)
{
    const uint32_t *const w = (const uint32_t *)(uintptr_t)a->words;
    static const struct { uint8_t op; int here, there; } k[] = {{0x15, 125, 126}, {0x50, 1, 0}, {0x46, 4, 4}, {0x49, 120, 120},
                                                                {0x58, 4, 4}, {0x63, 24, 23}, {0x76, 126, 136}, {0x93, 114, 114}, {0x79, 0, 230}};
    int n[256] = {0};
    uint32_t nops[4] = {0};
    for (uint32_t i = 0, len; i < a->used; i += len) {
        len = (w[i] >> 16 & 0x3FFF) + 2;
        const uint32_t op = w[i] >> 8 & 0xFF;
        if (op == 0x10 && n[op] < 4)
            nops[n[op]] = len;
        n[op]++;
    }
    for (size_t i = 0; i < sizeof k / sizeof *k; i++)
        CHECK(n[k[i].op] == k[i].here, "packet %02x: %d here, %d expected (%d on the console)", k[i].op, n[k[i].op], k[i].here, k[i].there);
    CHECK(n[0x10] == 2 && nops[0] == 588 && nops[1] == 1756, "the room for its constants: %d, %u and %u words", n[0x10], nops[0], nops[1]);
}

/* The driver sends a submission: its start as RADV writes it (radv_emit_graphics, radv_emit_compute, radv_emit_compute_scratch),
 * then the game's work, where the same registers mean something else. */
enum { SCRATCH_LO = 0x12340000, SCRATCH_HI = (int)0x80000009 };
static void driver_submits(uint32_t lo, uint32_t hi, bool has)
{
    uint32_t w[64], n = 0;
#define PUT(...) do { const uint32_t p[] = {__VA_ARGS__}; memcpy(w + n, p, sizeof p), n += sizeof p / 4; } while (0)
    PUT(0xC0012800, 0x80000000, 0x80000000); /* CONTEXT_CONTROL */
    PUT(0x80000000, 0xFFFF1000);             /* fillers */
    PUT(0xC0027900, 0x7B, 0x20, 0);
    PUT(0xC0037600, SH_START, 0, 0, 0);
    PUT(0xC0027600, SH_USER + 2, 0x77770000, 0x80000001);
    if (has)
        PUT(0xC0027600, SH_USER, lo, hi, 0xC0017600, 0x218, 0x1234);
    PUT(0xC0027600, SH_USER, 0x5555, 0x6666); /* no scratch: not laid out by thread */
    PUT(0xC0031500, 8, 8, 1, 0x41);
    PUT(0xC0027600, SH_USER, 0x99990000, 0x80000002);
#undef PUT
    for (uint32_t cut = 0; cut <= n && has; cut++) { /* short ones are read no further than they go */
        uint32_t *const page = mmap(NULL, 0x8000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0), *const at = page + 0x1000 - cut;
        mprotect(page + 0x1000, 0x4000, PROT_NONE);
        memcpy(at, w, cut * 4u);
        t_seen(at, cut);
        munmap(page, 0x8000);
    }
    t_seen(w, n);
}
static void scratch_kept(void)
{
    const uint32_t *const t = scratch.table[0];
#define HAS(lo, hi) (t[0] == SH_USER && t[1] == (lo) && t[2] == SH_USER + 1 && t[3] == (hi) && !memcmp(t, t + 4, 16))
    CHECK(t_seen && HAS(0, 0), "before any submission");
    driver_submits(0x111, 0x80000001, false);
    CHECK(HAS(0, 0), "a driver without scratch memory: %x %x", t[1], t[3]);
    driver_submits(0xABC0000, 0x80000003, true);
    CHECK(HAS(0xABC0000, 0x80000003), "its scratch memory: %x %x", t[1], t[3]);
    driver_submits(0x111, 0x80000001, false);
    CHECK(HAS(0xABC0000, 0x80000003), "and it stays: %x %x", t[1], t[3]);
    driver_submits(SCRATCH_LO, (uint32_t)SCRATCH_HI, true);
    CHECK(HAS(SCRATCH_LO, (uint32_t)SCRATCH_HI), "more of it: %x %x", t[1], t[3]);
#undef HAS
}

/* how many groups of threads a picture's commands start: its time on a PS5 follows that (12 ns each, in mtp-24/qssr-bridge's
 * two sizes) */
static uint64_t groups(const uint32_t *w, uint32_t used)
{
    uint64_t all = 0;
    for (uint32_t i = 0; i < used; i += (w[i] >> 16 & 0x3FFF) + 2)
        if ((w[i] >> 8 & 0xFF) == 0x15)
            all += (uint64_t)w[i + 1] * w[i + 2] * w[i + 3];
    return all;
}
/* The network's size: as much of the finished picture as is asked for, and never below the game's picture, which the library
 * refuses (DLAA with "less, faster"); a game that changes its size; the player's pick, changed in the middle; short memory. */
static void sizes_follow(uint32_t *words, uint8_t *pix)
{
    const int held = t_held;
    qssr_ask a = ask(QSSR_MAKE), d = ask(QSSR_DRAW);
    const uint32_t out[2] = {1920, 1080};
    memcpy(a.out, out, sizeof out), a.work = QSSR_LESS;
    CHECK(!qssr_answer(&a) && a.handle && t_held == held, "without the game's size it waits for the first picture: %s", a.say);
    const holder *const h = (const holder *)(uintptr_t)a.handle;
    d.handle = a.handle, d.words = (uint64_t)(uintptr_t)words, d.room = QSSR_ROOM, d.near_z = SCENE_NEAR, d.far_z = SCENE_FAR;
    uint32_t was[2] = {0};
    int made = 0;
    static const uint16_t sizes[][2] = {{1280, 720}, {1280, 720}, {960, 540}, {1440, 808}, {1472, 828}, {1600, 900}, {1700, 956}, {1280, 720}, {1920, 1080}, {960, 540}, {1906, 1077}};
    for (size_t i = 0; i < sizeof sizes / sizeof *sizes; i++) {
        d.in[0] = sizes[i][0], d.in[1] = sizes[i][1];
        for (int k = 0; k < 4; k++)
            texture(d.t[k], (uint64_t)(uintptr_t)pix, k ? d.in[0] : out[0], k ? d.in[1] : out[1], (const uint32_t[4]){71, 71, 29, 22}[k], k == 3);
        d.work = i < 4 ? 0 : QSSR_LESS;
        CHECK(!qssr_answer(&d) && d.used, "%ux%u: %s", d.in[0], d.in[1], d.say);
        CHECK(h->net[0] >= d.in[0] && h->net[1] >= d.in[1] && h->net[0] >= was[0] && h->net[0] <= out[0] && h->net[1] <= out[1], "the network, %ux%u", h->net[0], h->net[1]);
        CHECK(!!d.say[0] == (was[0] != h->net[0]), "it is told once: %s", d.say);
        made += was[0] != h->net[0];
        was[0] = h->net[0];
        if (!i)
            CHECK(h->net[0] == 1440 && h->net[1] == 808 && t_held == held + 1, "three quarters of it: %ux%u", h->net[0], h->net[1]);
    }
    CHECK(made == 3 && h->net[0] == 1920, "a few steps: %d", made);
    for (uint32_t i = 0; i < GPU_BEHIND; i++)
        CHECK(!qssr_answer(&d), "%s", d.say);
    CHECK(t_held == held + 1, "what was before is given back: %d", t_held - held);
    /* the player picks something else, then back: each from the next picture on, one at a time */
    d.in[0] = 960, d.in[1] = 540, d.work = QSSR_LEAST;
    CHECK(!qssr_answer(&d) && h->net[0] == 960 && h->net[1] == 544 && t_held == held + 2, "the least: %ux%u %s", h->net[0], h->net[1], d.say);
    d.work = QSSR_ALL;
    CHECK(!qssr_answer(&d) && h->net[0] == 960, "not before the GPU is through: %s", d.say);
    for (uint32_t i = 0; i < GPU_BEHIND; i++)
        CHECK(!qssr_answer(&d), "%s", d.say);
    CHECK(h->net[0] == 1920 && h->net[1] == 1080, "all of it again: %ux%u", h->net[0], h->net[1]);
    /* no memory for what is asked now: what it has goes on */
    for (uint32_t i = 0; i < GPU_BEHIND; i++)
        qssr_answer(&d);
    t_no_memory = 1, d.work = QSSR_LESS;
    CHECK(!qssr_answer(&d) && h->net[0] == 1920 && strstr(d.say, "as it was"), "no memory: what it had: %s", d.say);
    CHECK(!qssr_answer(&d) && !d.say[0], "told once: %s", d.say);
    t_no_memory = 0;
    d.in[0] = out[0] + 8;
    CHECK(qssr_answer(&d) == QSSR_E_LIBRARY && d.say[0] && h->net[0] == 1920, "bigger than the finished one");
    a.op = QSSR_FREE;
    CHECK(!qssr_answer(&a) && t_held == held, "free: %d", t_held - held);

    /* too little memory for all of it: less, the least, none. Where the game's size isn't known yet, with the first picture */
    static const struct { uint32_t mb, side; } k_left[] = {{64, 1920}, {40, 1440}, {16, 960}, {4, 0}};
    for (int known = 0; known < 2; known++)
        for (size_t i = 0; i < sizeof k_left / sizeof *k_left; i++) {
            t_most = (uint64_t)k_left[i].mb << 20;
            a = ask(QSSR_MAKE), memcpy(a.out, out, sizeof out), a.in[0] = known ? 960 : 0, a.in[1] = known ? 540 : 0;
            const bool can = k_left[i].side || !known;
            CHECK((qssr_answer(&a) == 0) == can, "%u MB, %d: %s", k_left[i].mb, known, a.say);
            if (!a.result) {
                d.handle = a.handle, d.in[0] = 960, d.in[1] = 540, d.work = 0;
                CHECK(qssr_answer(&d) == (k_left[i].side ? 0 : QSSR_E_MEMORY) && d.result + (int)((const holder *)(uintptr_t)a.handle)->net[0] == (k_left[i].side ? (int)k_left[i].side : QSSR_E_MEMORY),
                      "%u MB: %s", k_left[i].mb, d.say);
                a.op = QSSR_FREE, qssr_answer(&a);
            }
            CHECK(t_held == held, "%u MB: memory stays taken", k_left[i].mb);
        }
    t_most = UINT64_MAX;

    /* what that saves */
    static const uint16_t eyes[][4] = {{1920, 1080, 3840, 2160}, {1000, 1020, 2000, 2040}, {2560, 1440, 3840, 2160}};
    for (size_t i = 0; i < sizeof eyes / sizeof *eyes; i++) {
        uint64_t n[3], bytes[3];
        for (int k = 0; k < 3; k++) {
            a = ask(QSSR_MAKE), d = ask(QSSR_DRAW), a.work = qssr_work((float)k);
            for (int q = 0; q < 2; q++)
                a.in[q] = d.in[q] = eyes[i][q], a.out[q] = eyes[i][2 + q];
            CHECK(!qssr_answer(&a) && a.say[0], "make: %s", a.say);
            bytes[k] = ((const holder *)(uintptr_t)a.handle)->now.size;
            d.handle = a.handle, d.words = (uint64_t)(uintptr_t)words, d.room = QSSR_ROOM, d.near_z = SCENE_NEAR, d.far_z = SCENE_FAR;
            for (int q = 0; q < 4; q++)
                texture(d.t[q], (uint64_t)(uintptr_t)pix, q ? d.in[0] : a.out[0], q ? d.in[1] : a.out[1], (const uint32_t[4]){71, 71, 29, 22}[q], q == 3);
            CHECK(!qssr_answer(&d), "draw: %s", d.say);
            n[k] = groups(words, d.used);
            a.op = QSSR_FREE, qssr_answer(&a);
        }
        CHECK(n[1] < n[0] && n[2] <= n[1] && bytes[1] < bytes[0] && bytes[2] <= bytes[1], "less is less");
        printf("qssr: %ux%u to %ux%u: %llu groups and %.1f MB, less %.0f %% and %.1f, the least %.0f %% and %.1f\n", eyes[i][0], eyes[i][1], eyes[i][2], eyes[i][3],
               (unsigned long long)n[0], (double)bytes[0] / 1048576, 100.0 * (double)n[1] / (double)n[0], (double)bytes[1] / 1048576, 100.0 * (double)n[2] / (double)n[0], (double)bytes[2] / 1048576);
    }
    CHECK(t_held == held, "memory stays taken");
}
int main(int c, char **v)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    if (c < 2)
        return 2;
    const char *folder = c > 7 ? v[2] : NULL;
    char path[1200];
    snprintf(path, sizeof path, "%s/direct.mem", folder ? folder : "/tmp");
    if (!folder)
        snprintf(path, sizeof path, "/tmp/qssr-XXXXXX"), t_file = mkstemp(path), unlink(path);
    else
        t_file = open(path, O_RDWR | O_CREAT | O_TRUNC, 0600);
    if (t_file < 0)
        return perror(path), 2;

    /* what it refuses before there is a library */
    qssr_ask a = ask(QSSR_MAKE);
    a.out[0] = 3840, a.out[1] = 2160;
    CHECK(qssr_answer(&a) == QSSR_E_ASK, "a context without a library");
    a.size = 8;
    CHECK(qssr_answer(&a) == QSSR_E_ASK, "a question that is too short");
    CHECK(qssr_answer(NULL) == QSSR_E_ASK, "no question");
    /* every way it can fail to open is told again at the next try: each in a process of its own */
    static const char *const names[] = {"pro", "memory", "none", "text"};
    if (!folder)
        for (int i = 0; i < 4; i++) {
            const pid_t p = fork();
            if (!p) {
                bad = 0;
                t_pro = i == 0, t_no_memory = i == 1;
                a = ask(QSSR_OPEN);
                snprintf(a.path, sizeof a.path, "%s", i == 2 ? "/nonexistent" : i == 3 ? v[0] : v[1]);
                /* this process has the parent's locks but not its thread: ask the work itself */
                work(&a);
                const int want = i == 0 ? QSSR_E_CONSOLE : i == 1 ? QSSR_E_MEMORY : QSSR_E_FILE;
                CHECK(a.result == want && a.say[0], "%s: %d %s", names[i], a.result, a.say);
                char first[160];
                memcpy(first, a.say, sizeof first);
                a.say[0] = 0, work(&a);
                CHECK(a.result == want && !strcmp(first, a.say), "%s, asked again: %d %s", names[i], a.result, a.say);
                CHECK(!t_held, "%s: memory stays taken", names[i]);
                _exit(bad != 0);
            }
            int status = 1;
            extern int waitpid(int, int *, int);
            waitpid(p, &status, 0);
            CHECK(!status, "%s", names[i]);
        }

    a = ask(QSSR_OPEN);
    snprintf(a.path, sizeof a.path, "%s", v[1]);
    CHECK(!qssr_answer(&a), "open: %s", a.say);
    if (a.result)
        return 1;
    printf("qssr: %s\n", a.say);
    CHECK(!qssr_answer(&a), "open again");
    int held = t_held;

    static const uint16_t sizes[][2] = {{3840, 2160}, {2560, 1440}, {1920, 1080}, {2000, 2040}, {1280, 720}, {640, 360}};
    for (size_t i = 0; i < sizeof sizes / sizeof *sizes && !folder; i++) {
        a = ask(QSSR_NEED);
        a.out[0] = sizes[i][0], a.out[1] = sizes[i][1];
        CHECK(!qssr_answer(&a) && a.bytes, "%ux%u: %s", a.out[0], a.out[1], a.say);
        printf("qssr: %ux%u takes %.1f MB\n", a.out[0], a.out[1], (double)a.bytes / 1048576);
    }
    for (uint32_t work = 40; work <= 100 && !folder; work += 5) { /* less of it drawn by the network: less memory */
        a = ask(QSSR_NEED), a.out[0] = 2112, a.out[1] = 2160;
        CHECK(!qssr_answer(&a), "all of it: %s", a.say);
        const uint64_t all = a.bytes;
        a.work = work;
        CHECK(!qssr_answer(&a) && (work == 100 ? a.bytes == all : a.bytes < all), "%u %% of it takes %.1f MB: %s", work, (double)a.bytes / 1048576, a.say);
        if (work == 75)
            printf("qssr: 2112x2160 takes %.1f MB, %.1f with 75 %% of a side's work\n", (double)all / 1048576, (double)a.bytes / 1048576);
    }
    a = ask(QSSR_NEED);
    a.out[0] = 3842, a.out[1] = 2160;
    CHECK(qssr_answer(&a) == QSSR_E_ASK, "wider than 3840");
    a.out[0] = 0;
    CHECK(qssr_answer(&a) == QSSR_E_ASK, "no width");
    a.out[0] = 1920, a.out[1] = 1084;
    CHECK(qssr_answer(&a) == QSSR_E_ASK, "not a multiple of 8");
    for (uint32_t w = 1280; w < 1344 && !folder; w += QSSR_STEP) { /* every multiple of 8 will do, on both sides */
        a.out[0] = w, a.out[1] = w;
        CHECK(!qssr_answer(&a), "%ux%u: %s", w, w, a.say);
    }

    const uint32_t in_w = folder ? (uint32_t)atoi(v[3]) : 1280, in_h = folder ? (uint32_t)atoi(v[4]) : 720;
    const uint32_t out_w = folder ? (uint32_t)atoi(v[5]) : 1920, out_h = folder ? (uint32_t)atoi(v[6]) : 1080;
    if (folder && ((in_w | out_w * 2) % 64 || (strchr(c > 8 ? v[8] : "", 'p') && in_w % 256)))
        return printf("qssr: widths whose rows fill 256 bytes, please\n"), 2;
    const uint32_t pictures = folder ? (uint32_t)atoi(v[7]) : 3;
    const char *how = c > 8 ? v[8] : ""; /* what to do differently: the simulated GPU tells which convention is right */

    t_far_taken = true;
    a = ask(QSSR_MAKE), a.out[0] = 1488, a.out[1] = 1536, a.in[0] = 496, a.in[1] = 512;
    CHECK(!qssr_answer(&a) && a.handle, "no room where QSSR asks for its memory: %s", a.say);
    a.op = QSSR_FREE;
    CHECK(!a.handle || !qssr_answer(&a), "free: %s", a.say);
    t_far_taken = strchr(how, 'f') != NULL;
    a = ask(QSSR_MAKE);
    a.out[0] = out_w, a.out[1] = out_h, a.space = strchr(how, 'l') != NULL, a.work = strchr(how, 'w') ? QSSR_LESS : strchr(how, 'k') ? QSSR_LEAST : 0, a.in[0] = in_w, a.in[1] = in_h;
    CHECK(!qssr_answer(&a) && a.handle, "make: %s", a.say);
    if (a.result)
        return 1;
    const uint64_t handle = a.handle;
    CHECK(t_held == held + 1, "one block of memory");

    /* the pictures: the game's, and room for the finished one */
    const size_t part[5] = {(size_t)out_w * out_h * 8, (size_t)in_w * in_h * 8, (size_t)in_w * in_h * 4, (size_t)in_w * in_h * 4, (size_t)in_w * in_h};
    size_t each = 0, at[5];
    for (int i = 0; i < 5; i++)
        at[i] = each, each += (part[i] + 0xFFFF) & ~(size_t)0xFFFF;
    snprintf(path, sizeof path, "%s/pictures.mem", folder ? folder : "/tmp");
    int pf = folder ? open(path, O_RDWR | O_CREAT | O_TRUNC, 0600) : -1;
    if (folder && (pf < 0 || ftruncate(pf, (off_t)(each * pictures))))
        return perror(path), 2;
    uint8_t *const pix = mmap((void *)0x400000000, each * pictures, PROT_READ | PROT_WRITE, folder ? MAP_SHARED : MAP_PRIVATE | MAP_ANON, pf, 0);
    const size_t words_size = (size_t)pictures * QSSR_ROOM * 4;
    uint32_t *const words = mmap((void *)0x500000000, words_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (pix == MAP_FAILED || words == MAP_FAILED)
        return perror("memory"), 2;

    /* c: what JohninNL's PS5_QSSRProbe gave QSSR on a real PS5 (13.60), so that the simulated GPU can be held to the console's
     * own picture: a ramp, no depth, no motion, all of 8 bits, and one whole pixel of jitter */
    const bool probe = strchr(how, 'c') != NULL;
    const uint32_t format[4] = {probe ? 56 : 71, probe ? 56 : 71, probe ? 56 : 29, probe ? 56 : 22};
    FILE *list = NULL;
    if (folder) {
        snprintf(path, sizeof path, "%s/frames.txt", folder);
        list = fopen(path, "w");
    }
    for (uint32_t n = 0; n < pictures; n++) {
        uint8_t *const p = pix + n * each;
        qssr_ask d = ask(QSSR_DRAW);
        for (int i = 0; i < 4; i++)
            texture(d.t[i], (uint64_t)(uintptr_t)(p + at[i]), i ? in_w : out_w, i ? in_h : out_h, format[i], i == 3 && !probe);
        float jx, jy;
        scene_jitter(n, &jx, &jy);
        if (folder && strchr(how, 'r')) /* near is 1 and far is 0 */
            scene_reversed = true;
        if (folder && strchr(how, 'h')) /* bright: 16 times */
            scene_bright = 16;
        if (probe)
            for (uint32_t y = 0; y < in_h; y++)
                for (uint32_t x = 0; x < in_w; x++)
                    ((uint32_t *)(void *)(p + at[1]))[y * in_w + x] = 0xFF000000 | ((x >> 8 & 15) | (y >> 8 & 15) << 4) << 16 | (y & 255) << 8 | (x & 255);
        else if (folder)
            scene_draw(n, in_w, in_h, jx, jy, (scene_half *)(void *)(p + at[1]), (scene_half *)(void *)(p + at[2]), (float *)(void *)(p + at[3]));
        if (strchr(how, 'p')) { /* the thing in front moves unlike it says, and is marked */
            texture(d.t[QSSR_T_LOST], (uint64_t)(uintptr_t)(p + at[4]), in_w, in_h, 1, true);
            for (size_t i = 0; i < (size_t)in_w * in_h; i++)
                if ((p + at[4])[i] = ((float *)(void *)(p + at[3]))[i] < ((float *)(void *)(p + at[3]))[0] ? 255 : 0, (p + at[4])[i])
                    memcpy(p + at[2] + i * 4, p + at[2], 4);
        }
        const bool sent = strchr(how, 'o') != NULL; /* through its own list, as the headset runtime has it: two pictures at a time */
        d.handle = handle, d.words = sent ? 0 : (uint64_t)(uintptr_t)(words + n * QSSR_ROOM), d.room = QSSR_ROOM;
        d.in[0] = in_w, d.in[1] = in_h;
        /* as FSR has it: how far the picture is moved, which is the other way than where it is sampled */
        d.pre_exposure = 1, d.jitter[0] = strchr(how, 'j') ? jx : -jx, d.jitter[1] = strchr(how, 'j') ? jy : -jy;
        d.mv_scale[0] = d.mv_scale[1] = strchr(how, 'm') ? -1 : 1;
        if (strchr(how, '2'))
            d.mv_scale[0] = d.mv_scale[1] = 2;
        if (strchr(how, 'u')) /* motion as a share of the picture */
            d.mv_scale[0] /= (float)in_w, d.mv_scale[1] /= (float)in_h;
        d.near_z = SCENE_NEAR, d.far_z = SCENE_FAR;
        d.flags = strchr(how, 'i') ? QSSR_F_INVERTED : 0;
        d.flags |= strchr(how, 'a') ? QSSR_F_AUTO_EXPOSURE : 0;
        if (strchr(how, 's'))
            d.flags |= QSSR_F_SHARPEN, d.sharpness = 0.5f;
        d.reset = n == 0;
        if (probe)
            d.jitter[0] = 1, d.jitter[1] = 0, d.mv_scale[0] = 1, d.mv_scale[1] = 0, d.reset = 0;
        if (!n && !sent) { /* where the driver can't be seen, no picture: a game's shaders would lose their memory */
            qssr_ask b = d;
            t_blind = true;
            CHECK(qssr_answer(&b) == QSSR_E_LIBRARY && b.say[0], "the driver can't be seen: %s", b.say);
            t_blind = false;
        }
        CHECK(!qssr_answer(&d), "picture %u: %s", n, d.say);
        if (!n && !sent)
            scratch_kept();
        CHECK(d.used > 4000 && d.used < QSSR_ROOM, "picture %u: %u words", n, d.used);
        if (sent && n & 1) {
            qssr_ask g = ask(QSSR_SEND);
            CHECK(!qssr_answer(&g) && g.used > 2 * d.used && t_sent[n / 2 & 7] == g.used, "sent %u: %u words, %s", n / 2, g.used, g.say);
            CHECK(t_words[0] == 0xC0004600 && t_words[g.used - 8] == 0xC0064900 && t_words[g.used - 3] == n / 2 + 1, "what is around them");
            memcpy(words + n * QSSR_ROOM - QSSR_ROOM, t_words, g.used * 4u);
            *own_mark((own.which + LISTS - 1) % LISTS) = n / 2 + 1; /* the GPU does it later */
            fprintf(list, "%llx %u %llx %llx\n", (unsigned long long)(uintptr_t)(words + n * QSSR_ROOM - QSSR_ROOM), g.used, (unsigned long long)(uintptr_t)(p + at[0]), (unsigned long long)(uintptr_t)(p + at[1]));
            CHECK(!qssr_answer(&g) && !g.used, "an empty list");
        }
        if (list && !(sent && n & 1)) /* (the first of two waits for the second: no words yet) */
            fprintf(list, "%llx %u %llx %llx %x %x\n", (unsigned long long)(sent ? (uintptr_t)words : d.words), sent ? 0 : d.used, (unsigned long long)(uintptr_t)(p + at[0]), (unsigned long long)(uintptr_t)(p + at[1]),
                    sent ? 0 : SCRATCH_LO, sent ? 0 : (unsigned)SCRATCH_HI); /* (among the driver's: what it needs back) */
        if (probe)
            like_the_console(&d);
        if (!n && !folder) { /* what it can't be asked */
            qssr_ask b = d;
            b.room = QSSR_ROOM - 1;
            CHECK(qssr_answer(&b) == QSSR_E_ASK, "too little room");
            b = d, b.in[0] = out_w / 6;
            CHECK(qssr_answer(&b) == QSSR_E_LIBRARY && b.code && b.say[0], "less than a fifth");
            printf("qssr: it says \"%s\"\n", b.say);
            b = d, b.in[0] = out_w + 1;
            CHECK(qssr_answer(&b) == QSSR_E_LIBRARY, "more than the finished picture");
            b = d, b.far_z = INFINITY;
            CHECK(!qssr_answer(&b), "no far plane: %s", b.say);
        }
    }
    if (!folder)
        printf("qssr: %u pictures, %u calls of a function nobody has\n", pictures, strangers);
    if (list) {
        fclose(list);
        save(folder, "words.mem", words, words_size);
        save(folder, "library.mem", (void *)0x900000000, t_library);
        snprintf(path, sizeof path, "%s/memory.txt", folder);
        FILE *m = fopen(path, "w");
        fprintf(m, "900000000 %zx 0 library.mem\n500000000 %zx 0 words.mem\n%llx %zx 0 pictures.mem\n", t_library, words_size, (unsigned long long)(uintptr_t)pix, each * pictures);
        for (int i = 0; i < t_maps; i++)
            fprintf(m, "%llx %llx %llx direct.mem\n", (unsigned long long)t_map[i].va, (unsigned long long)t_map[i].size, (unsigned long long)t_map[i].at);
        fclose(m);
        return bad != 0; /* the GPU still needs the context's memory */
    }
    a = ask(QSSR_FREE), a.handle = handle;
    CHECK(!qssr_answer(&a) && !a.handle, "free");
    held += 1; /* the scratch table stays */
    CHECK(t_maps == 1 && t_held == held, "memory stays taken");
    /* the list of its own: many pictures, more than it holds, a console that takes none, a GPU that never gets there */
    a = ask(QSSR_MAKE), a.out[0] = out_w, a.out[1] = out_h;
    CHECK(!qssr_answer(&a), "make again: %s", a.say);
    qssr_ask d = ask(QSSR_DRAW), g = ask(QSSR_SEND);
    d.handle = a.handle, d.in[0] = in_w, d.in[1] = in_h, d.near_z = SCENE_NEAR, d.far_z = SCENE_FAR;
    for (int i = 0; i < 4; i++)
        texture(d.t[i], (uint64_t)(uintptr_t)(pix + at[i]), i ? in_w : out_w, i ? in_h : out_h, (const uint32_t[4]){71, 71, 29, 22}[i], i == 3);
    CHECK(!qssr_answer(&g) && !g.used && !t_sends, "nothing to send");
    for (uint32_t n = 0; n < 10; n++) {
        CHECK(!qssr_answer(&d) && !d.words, "drawn %u: %s", n, d.say);
        CHECK(!qssr_answer(&g) && t_sends == n + 1, "sent %u: %s", n, g.say);
        *own_mark((own.which + LISTS - 1) % LISTS) = t_words[g.used - 3];
    }
    for (int i = 0; i < 12; i++)
        qssr_answer(&d);
    CHECK(d.result == QSSR_E_ASK, "as many as the list holds");
    t_refuse = (int)0x80020016;
    CHECK(qssr_answer(&g) == QSSR_E_LIBRARY && g.code == 0x80020016 && g.say[0], "a console that takes none: %s", g.say);
    t_refuse = 0;
    for (int i = 0; i < LISTS; i++)
        CHECK(!qssr_answer(&d) && !qssr_answer(&g), "and then does: %s%s", d.say, g.say);
    CHECK(qssr_answer(&d) == QSSR_E_LIBRARY && d.say[0], "a GPU that never gets there: %s", d.say);
    a.op = QSSR_FREE;
    CHECK(!qssr_answer(&a), "free");
    held += 1; /* the lists stay */
    CHECK(qssr_answer(&a) == QSSR_E_ASK, "free nothing");
    sizes_follow(words, pix);
    for (int i = 0; i < 20 && !bad; i++) { /* a game that changes its size again and again */
        a = ask(QSSR_MAKE), a.out[0] = 1280 + 16u * (uint32_t)i, a.out[1] = 720;
        CHECK(!qssr_answer(&a), "make %d: %s", i, a.say);
        a.op = QSSR_FREE;
        CHECK(!qssr_answer(&a), "free %d", i);
        t_next = 0;
    }
    CHECK(t_held == held, "memory stays taken after 20 sizes");
    if (!bad)
        printf("qssr: ok, the library runs through our own calls\n");
    return bad != 0;
}
