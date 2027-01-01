/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * qssr.c: Sony's QSSR upscaler for the standard PS5, from the player's own copy of its library (libScePsmlMfsr2b.prx, in
 * games that use it). Nothing of it is in Ghost VR. JohninNL found what it exports, what its calls take and what it
 * refuses; this file loads it (psmod.h), gives it the few functions it needs (agc_pm4.h) and asks it for a picture's GPU
 * commands, which the back end hands to the Vulkan driver.
 *
 * Whose findings are where (no code of theirs is in it):
 *   JohninNL  the library's calls and what they take (context_ask, draw_ask, k_exports): the QSSR manual's
 *             MFSR2B_API_CONTRACT.md and FUNCTION_REFERENCE.md, and PS5_QSSRProbe, examples/qssrprobe/qssrprobe.cpp;
 *             the driver's scratch memory put back (`scratch`): Project Hyrule: Time Edition, gpu/vk/qssr_stream.cpp
 *   mtp       a network smaller than the finished picture (`network`): qssr-bridge, core/qssr_sizes.h and agent/qssr.c
 *
 * A back end inside a game puts them into the game's command list (gvr_qssr.c). The headset runtime, which has pictures of
 * any game (xr_qssr.c), has them collected here and sent to the GPU between two of its own submissions.
 *
 * It runs on a thread's own big stack: the library keeps 40 KB on it, more than a Wine thread may have left. One call at a
 * time. */
#include "qssr_ask.h"
#include "agc_pm4.h"
#include "psmod.h"
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>
#include "qssr_os.h"

/* -- the library's calls: C++ names, known by their hashes ----------------------------------------------------------------- */
typedef struct { uint64_t size, align, count; } need;
typedef struct { uint64_t at, size; } block; /* the console's direct memory */
typedef struct {                             /* sce::Psml::Mfsr2::ContextInitParameters */
    uint32_t profile, reserved0;
    uint64_t unknown8;
    const block *blocks;
    uint64_t block_count;
    const char *name;
    uint16_t out_w, out_h;
    uint32_t color_space;
} context_ask;
_Static_assert(offsetof(context_ask, blocks) == 0x10 && offsetof(context_ask, name) == 0x20 && offsetof(context_ask, color_space) == 0x2C, "the library's");
typedef struct { /* sce::Psml::Mfsr2::DispatchParameters */
    const uint32_t *out, *color, *motion, *depth, *exposure, *small;
    float pre_exposure;
    uint32_t rect[4];
    float jitter[2], mv_scale[2], mv_add[2], near_z, far_z;
    uint8_t reset, reserved, encoding, small_bits;
    uint32_t flags;
    float sharpness;
    uint8_t more[0x40]; /* never read as far as seen: zeroes */
} draw_ask;
_Static_assert(offsetof(draw_ask, rect) == 0x34 && offsetof(draw_ask, near_z) == 0x5C && offsetof(draw_ask, reset) == 0x64 &&
               offsetof(draw_ask, flags) == 0x68 && offsetof(draw_ask, sharpness) == 0x6C, "the library's");
typedef struct { /* what the calls with more to say take beside it (version 4: all of the finished size unless told) */
    uint32_t version;
    uint16_t network_w, network_h; /* the network's own picture, in steps of 8; 0 the finished one's */
    int32_t stretch;               /* how it becomes the finished one: -1 the library's choice */
    uint8_t shares_memory, reserved[3];
    const char *weights;           /* NULL its own choice; both sets it has draw as well as each other */
    uint64_t reserved18;
} context_more;
_Static_assert(offsetof(context_more, stretch) == 8 && offsetof(context_more, weights) == 0x10 && sizeof(context_more) == 0x20, "the library's");
static struct {
    int (PS_CALL *init)(void);
    int (PS_CALL *context_need)(need *, const context_ask *);
    int (PS_CALL *context_make)(void **, const context_ask *);
    int (PS_CALL *draw)(void *, pm4_buffer *, const draw_ask *);
    int (PS_CALL *context_free)(void *);
    int (PS_CALL *context_need_more)(need *, const context_ask *, const context_more *);
    int (PS_CALL *context_make_more)(void **, const context_ask *, const context_more *);
} lib;
enum { MUST = 5 }; /* the last two are for a smaller network alone */
static const struct { const char *nid; void *to; } k_exports[] = {
    {"qK6Ll0jePDs", &lib.init}, {"+f2lu7RLR8w", &lib.context_need}, {"TYJO30eBgDU", &lib.context_make},
    {"PZazHznDmRk", &lib.draw}, {"SRRwSchoJ8Q", &lib.context_free},
    {"uRTsFXYzZDM", &lib.context_need_more}, {"BUEzu5r4sfE", &lib.context_make_more},
};

/* -- what it calls -------------------------------------------------------------------------------------------------------- */
static uint64_t guard = UINT64_C(0x5147764752307371);
static char last_said[120];
static void heard(const char *format, va_list v)
{
    char line[200];
    vsnprintf(line, sizeof line, format, v);
    line[strcspn(line, "\r\n")] = 0;
    if (line[0] && !strstr(line, "ERROR") && strlen(line) > 12) /* its reason follows a line with the call's name */
        snprintf(last_said, sizeof last_said, "%s", line);
}
static PS_CALL int c_printf(const char *format, ...) { va_list v; va_start(v, format); heard(format, v); va_end(v); return 0; }
static PS_CALL int c_puts(const char *s) { return c_printf("%s", s); }
static PS_CALL int c_snprintf(char *b, size_t n, const char *f, ...) { va_list v; va_start(v, f); const int r = vsnprintf(b, n, f, v); va_end(v); return r; }
static PS_CALL void *c_memcpy(void *a, const void *b, size_t n) { return memcpy(a, b, n); }
static PS_CALL void *c_memmove(void *a, const void *b, size_t n) { return memmove(a, b, n); }
static PS_CALL void *c_memset(void *a, int v, size_t n) { return memset(a, v, n); }
static PS_CALL int c_memcmp(const void *a, const void *b, size_t n) { return memcmp(a, b, n); }
static PS_CALL int c_strcmp(const char *a, const char *b) { return strcmp(a, b); }
static PS_CALL size_t c_strlen(const char *a) { return strlen(a); }
static PS_CALL char *c_strncpy(char *a, const char *b, size_t n) { return strncpy(a, b, n); }
static PS_CALL float c_exp2f(float x) { return exp2f(x); }
static PS_CALL int c_finite(float x) { return isfinite(x) != 0; }
static PS_CALL int c_infinite(float x) { return isinf(x) != 0; }
static PS_CALL uint32_t c_most(const uint32_t *a, const uint32_t *b) { uint32_t m = 0; for (; a < b; a++) m = *a > m ? *a : m; return m; }
static PS_CALL const uint64_t *c_find(const uint64_t *a, const uint64_t *b, uint64_t v) { while (a < b && *a != v) a++; return a; }
static PS_CALL int c_nothing(void) { return 0; }
/* It asks for its memory at 0xF800000000, in the last 32 GB a game can have. The Lab leaves those free; in a Quest game no
 * room is left there (Open Brush, 1.5.7: 0x8002000c, out of memory, with 5 GB free). It is only a wish (the flag for "there
 * or nowhere", 0x10, isn't set), and the library goes on with the address it gets: so then wherever there is room. */
static PS_CALL int c_map(void **address, size_t size, int protection, int flags, int64_t at, size_t align)
{
    void *const wish = *address;
    int r = os_map(address, size, protection, flags, at, align);
    if (r && wish && !(flags & 0x10)) {
        *address = NULL;
        r = os_map(address, size, protection, flags, at, align);
    }
    return r;
}
static PS_CALL void c_smashed(void) { abort(); }
static PS_CALL void c_base_into(uint8_t *a) { *a = 0; } /* the same through the graphics library */
/* the console's starting values for its drawing registers, looked up by name at the start: QSSR only computes, so none */
static PS_CALL const void *c_no_registers(void) { static const uint64_t none[16]; return none; }
static PS_CALL int c_base(void) { return 0; } /* "is this a PS5 Pro": asked for real before the library is loaded */

/* Everything a picture needs. The library imports 190 more, for drawing it never does; those answer 0 and are counted. */
static const struct { char nid[PSMOD_NID + 1]; const void *fn; } k_gives[] = {
    {"23LRUSvYu1M", (void *)agc_start}, {"f3dg2CSgRKY", (void *)agc_shader}, {"LtTouSCZjHM", (void *)agc_nop},
    {"s+VGAMDQ0AQ", (void *)agc_payload}, {"V++UgBtQhn0", (void *)agc_payload_at}, {"+kSrjIVxKFE", (void *)agc_marker},
    {"H7uZqCoNuWk", (void *)agc_marker}, {"-HOOCn0JY48", (void *)agc_load_sh}, {"n2fD4A+pb+g", (void *)agc_set_sh},
    {"k3GhuSNmBLU", (void *)agc_dispatch}, {"aJf+j5yntiU", (void *)agc_event}, {"57labkp+rSQ", (void *)agc_acquire},
    {"wr23dPKyWc0", (void *)agc_release}, {"VmW0Tdpy420", (void *)agc_wait}, {"6nths4DHNrs", (void *)agc_fill},
    {"WmAc2MEj6Io", (void *)agc_dma},
    {"2JtWUUiYBXs", (void *)c_no_registers}, {"wRbq6ZjNop4", (void *)c_no_registers},
    {"vSMAm3cxYTY", (void *)os_protect}, {"L-Q3LEjIbgA", (void *)c_map}, {"cQke9UuBQOk", (void *)os_unmap},
    {"tU5e3f9gSiU", (void *)c_base}, {"BfBDZGbti7A", (void *)c_base_into}, {"1jfXLRVzisc", (void *)c_nothing},
    {"8zTFvBIAIN8", (void *)c_memset}, {"Q3VBxCXhUHs", (void *)c_memcpy}, {"+P6FRGH4LfA", (void *)c_memmove},
    {"5TjaJwkLWxE", (void *)c_memcmp}, {"Ovb2dSJOAuE", (void *)c_strcmp}, {"6sJWiWSRuqk", (void *)c_strncpy},
    {"j4ViWNHEgww", (void *)c_strlen}, {"3BytPOQgVKc", (void *)c_snprintf}, {"eLdDw6l0-bU", (void *)c_snprintf},
    {"hcuQgD53UxM", (void *)c_printf}, {"YQ0navp+YIc", (void *)c_puts}, {"wuAQt-j+p4o", (void *)c_exp2f},
    {"Q8pvJimUWis", (void *)c_finite}, {"rDMyAf1Jhug", (void *)c_infinite}, {"fxmF53LHALE", (void *)c_most},
    {"3sssb+7Wn9M", (void *)c_find}, {"f7uOxY9mM1U", &guard}, {"Ou3iL1abvng", (void *)c_smashed},
};
static uint32_t strangers; /* calls of a function nobody gave */
static PS_CALL uint64_t stranger(void) { strangers++; return 0; }
static uint64_t gives(void *context, const char nid[PSMOD_NID])
{
    (void)context;
    for (size_t i = 0; i < sizeof k_gives / sizeof *k_gives; i++)
        if (!memcmp(k_gives[i].nid, nid, PSMOD_NID))
            return (uint64_t)(uintptr_t)k_gives[i].fn;
#ifdef QSSR_TEST_FIND /* the tests put the console's own functions here */
    const uint64_t own = QSSR_TEST_FIND(nid);
    if (own)
        return own;
#endif
    return (uint64_t)(uintptr_t)stranger;
}

/* -- the work ------------------------------------------------------------------------------------------------------------- */
typedef struct { void *context; uint64_t at, size; uint32_t after; } piece; /* after: with which picture it may go */
enum { WENT = 8, GPU_BEHIND = 8 }; /* pictures the GPU is behind at most: no door keeps what it uses longer */
typedef struct {
    piece now, went[WENT];
    uint32_t out[2], space, work, net[2], drawn; /* net: the biggest picture `now` takes */
} holder;
static int opened; /* 1 loaded, else the answer to give again */
static char why_not[160];

static int refuse(qssr_ask *a, int result, uint32_t code, const char *what)
{
    a->code = code;
    if (code)
        snprintf(a->say, sizeof a->say, "%s (0x%08x%s%.100s)", what, code, last_said[0] ? ": " : "", last_said);
    else
        snprintf(a->say, sizeof a->say, "%s", what);
    return result;
}

static int open_library(qssr_ask *a)
{
    if (os_is_pro())
        return refuse(a, QSSR_E_CONSOLE, 0, "QSSR is for the standard PS5; a PS5 Pro has PSSR");
    /* where it is; else where the app puts it (upscaling.js), and where players have it: this project's folder and those
     * of the QSSR mods for GTA VI */
    static const char *const known[] = {"/data/ghostvr/upscale/qssr/", "/data/ghostvr/mods/qssr/", "/data/QSSR/", "/data/VI-QSSR/"};
    a->path[sizeof a->path - 1] = 0;
    int fd = a->path[0] ? open(a->path, O_RDONLY) : -1;
    for (size_t i = 0; i < sizeof known / sizeof *known && fd < 0 && !a->path[0]; i++) {
        char path[64];
        snprintf(path, sizeof path, "%slibScePsmlMfsr2b.prx", known[i]);
        fd = open(path, O_RDONLY);
    }
    struct stat st;
    if (fd < 0 || fstat(fd, &st) || st.st_size < 0x200 || st.st_size > (64 << 20)) {
        if (fd >= 0)
            close(fd);
        return refuse(a, QSSR_E_FILE, 0, "the library's file can't be opened");
    }
    const size_t size = (size_t)st.st_size;
    uint8_t *file = malloc(size);
    size_t have = 0;
    while (file && have < size) {
        const ssize_t n = read(fd, file + have, size - have);
        if (n <= 0)
            break;
        have += (size_t)n;
    }
    close(fd);
    psmod m = {0};
    int result = 0;
    uint8_t *base = NULL;
    uint64_t at = 0;
    if (!file || have != size)
        result = refuse(a, QSSR_E_FILE, 0, "the library's file can't be read");
    else if (!psmod_open(&m, file, size))
        result = refuse(a, QSSR_E_FILE, 0, m.why);
    else if (os_take(m.span, &at, (void **)&base))
        result = refuse(a, QSSR_E_MEMORY, 0, "no memory for the library");
    else {
        memset(base, 0, m.span);
        if (!psmod_place(&m, base) || !psmod_link(&m, gives, NULL))
            result = refuse(a, QSSR_E_FILE, 0, m.why);
        for (size_t i = 0; i < sizeof k_exports / sizeof *k_exports && !result; i++) {
            void *const fn = psmod_export(&m, k_exports[i].nid);
            memcpy(k_exports[i].to, &fn, sizeof fn);
            if (!fn && i < MUST)
                result = refuse(a, QSSR_E_FILE, 0, "not QSSR's library (libScePsmlMfsr2b.prx), or another version of it");
        }
        /* its code runs from here on; what the GPU reads (shaders, their tables) it opens itself in init() */
        for (int i = 0; i < m.segments && !result; i++)
            if (m.seg[i].flags & 1 && os_protect(base + m.seg[i].va, (m.seg[i].in_memory + 0x3FFF) & ~UINT64_C(0x3FFF), 5))
                result = refuse(a, QSSR_E_MEMORY, 0, "the library's code may not run here");
        if (!result) {
            if (m.start) /* its own constructors: the weights' tables */
                ((int (PS_CALL *)(uint64_t, const void *, void *))(void *)(base + m.start))(0, NULL, NULL);
            const uint32_t code = (uint32_t)lib.init();
            if (code)
                result = refuse(a, QSSR_E_LIBRARY, code, "QSSR doesn't start");
        }
        if (result)
            os_give(base, at, m.span);
    }
    free(file);
    if (!result)
        snprintf(a->say, sizeof a->say, "QSSR's library is in (%u KB)", (unsigned)(m.span >> 10));
    return result;
}

static bool fits(const uint32_t out[2])
{
    return out[0] && out[1] && out[0] <= QSSR_MOST_W && out[1] <= QSSR_MOST_H && !((out[0] | out[1]) % QSSR_STEP);
}
/* The size its network works at: as much as `work` says, and no less than the game's picture. False for all of it. */
static bool network(const uint32_t out[2], const uint32_t in[2], uint32_t work, uint32_t net[2])
{
    const bool can = work && work < QSSR_ALL && lib.context_need_more && lib.context_make_more;
    for (int i = 0; i < 2; i++) {
        const uint32_t part = (out[i] * work / 100 + QSSR_STEP / 2) / QSSR_STEP * QSSR_STEP, game = (in[i] + QSSR_STEP - 1) / QSSR_STEP * QSSR_STEP;
        const uint32_t side = part > game ? part : game;
        net[i] = !can || side > out[i] ? out[i] : side ? side : QSSR_STEP;
    }
    return net[0] != out[0] || net[1] != out[1];
}
static uint32_t size_of(const uint32_t out[2], const uint32_t net[2], uint32_t space, context_ask *c, context_more *m, need *n)
{
    *c = (context_ask){.out_w = (uint16_t)out[0], .out_h = (uint16_t)out[1], .color_space = space != 0, .name = "ghostvr"};
    *m = (context_more){.version = 4, .stretch = -1, .shares_memory = 1, .network_w = (uint16_t)net[0], .network_h = (uint16_t)net[1]};
    return (uint32_t)(net[0] != out[0] || net[1] != out[1] ? lib.context_need_more(n, c, m) : lib.context_need(n, c));
}
static int context_size(qssr_ask *a)
{
    context_ask c;
    context_more m;
    need n = {0};
    uint32_t net[2];
    if (!fits(a->out))
        return refuse(a, QSSR_E_ASK, 0, "QSSR draws pictures of up to 3840x2160, in steps of 8");
    network(a->out, a->in, a->work, net);
    const uint32_t code = size_of(a->out, net, a->space, &c, &m, &n);
    if (code)
        return refuse(a, QSSR_E_LIBRARY, code, "QSSR takes no pictures of this size");
    a->bytes = n.size;
    return 0;
}
static void piece_free(piece *p)
{
    if (p->context) {
        lib.context_free(p->context); /* unmaps it */
        os_give(NULL, p->at, p->size);
    }
    *p = (piece){0};
}
/* A context for game pictures of up to in[], with `work` of its network, or less where the memory is too small */
static int piece_make(qssr_ask *a, holder *h, const uint32_t in[2], uint32_t work, piece *p)
{
    int r = 0;
    for (uint32_t w = work, net[2]; ; w = qssr_lighter(w)) {
        context_ask c;
        context_more m;
        need n = {0};
        const bool part = network(h->out, in, w, net);
        uint32_t code = size_of(h->out, net, h->space, &c, &m, &n);
        if (code)
            return refuse(a, QSSR_E_LIBRARY, code, "QSSR takes no pictures of this size");
        *p = (piece){.size = n.size};
        r = os_take_memory(n.size, n.align, &p->at) ? refuse(a, QSSR_E_MEMORY, 0, "no memory for QSSR") : 0;
        if (r && in[0] && qssr_lighter(w))
            continue;
        if (r)
            return r;
        const block b = {p->at, p->size};
        c.blocks = &b, c.block_count = 1;
        code = (uint32_t)(part ? lib.context_make_more(&p->context, &c, &m) : lib.context_make(&p->context, &c));
        if (code || !p->context) {
            os_give(NULL, p->at, p->size);
            *p = (piece){0};
            return refuse(a, QSSR_E_LIBRARY, code, "QSSR's context can't be made");
        }
        memcpy(h->net, net, sizeof net);
        snprintf(a->say, sizeof a->say, "QSSR draws %ux%u, its network at %ux%u%s (%u MB)", h->out[0], h->out[1], net[0], net[1],
                 w == work ? "" : ", less than asked: no memory for more", (unsigned)(p->size >> 20));
        return 0;
    }
}
static int make(qssr_ask *a)
{
    const int r = context_size(a);
    if (r)
        return r;
    holder *const h = calloc(1, sizeof *h);
    if (!h)
        return refuse(a, QSSR_E_MEMORY, 0, "no memory for QSSR");
    memcpy(h->out, a->out, sizeof h->out), h->space = a->space, h->work = a->work ? a->work : QSSR_ALL;
    uint32_t net[2];
    if (a->in[0] || !network(h->out, a->in, h->work, net)) { /* (else with the first picture, which says how big it has to be) */
        const int made = piece_make(a, h, a->in, h->work, &h->now);
        if (made && (made != QSSR_E_MEMORY || a->in[0] || !lib.context_make_more)) {
            free(h);
            return made;
        }
    }
    a->handle = (uint64_t)(uintptr_t)h;
    return 0;
}
/* Before a picture: a context that takes one of this size, and as much work as is asked for by now. The one before stays until
 * the GPU is through with it. True in `fresh`: it has seen no picture yet */
static int ready(qssr_ask *a, holder *h, bool *fresh)
{
    bool waits = false;
    h->drawn++;
    for (int i = 0; i < WENT; i++)
        if (h->went[i].context) {
            if ((int32_t)(h->drawn - h->went[i].after) >= 0)
                piece_free(&h->went[i]);
            else
                waits = true;
        }
    const bool had = h->now.context != NULL, small = had && (a->in[0] > h->net[0] || a->in[1] > h->net[1]);
    const bool other = had && a->work && a->work != h->work && !waits; /* (the player's pick: one at a time) */
    if (had && !small && !other)
        return 0;
    for (int i = 0; i < 2 && small; i++)
        if (a->in[i] > h->out[i])
            return 0; /* (the library says it better) */
    if (a->work)
        h->work = a->work;
    uint32_t in[2] = {a->in[0], a->in[1]};
    for (int i = 0; i < 2 && small && !other; i++) /* a game that changes its size goes on changing it: a few steps at most */
        in[i] = in[i] + h->out[i] / 8 < h->out[i] ? in[i] + h->out[i] / 8 : h->out[i];
    int free_place = 0;
    while (free_place < WENT && h->went[free_place].context)
        free_place++;
    if (had && free_place == WENT)
        return refuse(a, QSSR_E_MEMORY, 0, "the game changes its size faster than the GPU draws");
    piece fit;
    const int r = piece_make(a, h, in, h->work, &fit);
    if (r && had && !small) { /* what it has still does */
        snprintf(a->say, sizeof a->say, "QSSR goes on as it was: no memory for the other pick");
        return 0;
    }
    if (r)
        return r;
    if (had)
        h->went[free_place] = h->now, h->went[free_place].after = h->drawn + GPU_BEHIND;
    h->now = fit, *fresh = true;
    return 0;
}
/* -- commands of ours to the GPU, for a game whose own command list can't take them ------------------------------------------ */
enum { LISTS = 6, LIST_ROOM = 4 * QSSR_ROOM, LIST_BYTES = (LIST_ROOM * 4 + 64 + 0x3FFF) & ~0x3FFF }; /* (the console maps whole pages of 16 KB) */
static struct {
    uint8_t *lists;  /* LISTS of them: words, then the number the GPU puts there when it is through with them */
    uint64_t at;
    uint32_t which, used, sent[LISTS], count;
} own;
static uint32_t *own_words(void) { return (uint32_t *)(void *)(own.lists + own.which * LIST_BYTES); }
static volatile uint32_t *own_mark(uint32_t list) { return (volatile uint32_t *)(void *)(own.lists + list * LIST_BYTES + LIST_ROOM * 4); }
/* What came before is done, and the shaders see it: the words the library puts between its own steps */
static uint32_t settle(uint32_t *w)
{
    static const uint32_t k[] = {0xC0004600, 0x407, 0xC0065800, 0, 0xFFFFFFFE, 0xFF, 1, 0, 0x19, 0x380};
    memcpy(w, k, sizeof k);
    return sizeof k / 4;
}
static int own_open(qssr_ask *a)
{
    if (!own.lists) {
        void *base = NULL;
        uint64_t at = 0;
        if (os_take_memory(LISTS * LIST_BYTES, 0x10000, &at))
            return refuse(a, QSSR_E_MEMORY, 0, "no memory for QSSR's commands");
        if (os_map(&base, LISTS * LIST_BYTES, 0x33, 0, (int64_t)at, 0x10000)) {
            os_give(NULL, at, LISTS * LIST_BYTES);
            return refuse(a, QSSR_E_MEMORY, 0, "no memory for QSSR's commands");
        }
        memset(base, 0, LISTS * LIST_BYTES);
        own.lists = base, own.at = at;
    }
    if (!own.used) { /* the GPU is long through with it: LISTS - 1 others were sent since */
        for (int i = 0; os_flush((const void *)own_mark(own.which), 4), *own_mark(own.which) != own.sent[own.which]; i++) {
            if (i > 20000)
                return refuse(a, QSSR_E_LIBRARY, 0, "the GPU doesn't get to QSSR's commands");
            os_nap();
        }
        own.used = settle(own_words());
    }
    return own.used + QSSR_ROOM + 32 > LIST_ROOM ? refuse(a, QSSR_E_ASK, 0, "too many pictures at once") : 0;
}
static int own_send(qssr_ask *a)
{
    a->used = 0;
    if (!own.used)
        return 0;
    uint32_t *const w = own_words();
    const uint32_t list = own.which;
    const uint64_t mark = (uint64_t)(uintptr_t)own_mark(list);
    own.used += settle(w + own.used);
    pm4_buffer b = {.bottom = w, .top = w + LIST_ROOM, .at = w + own.used, .end = w + LIST_ROOM};
    own.sent[list] = ++own.count ? own.count : ++own.count;
    agc_release(&b, 0x14, 0x30C, 0, 0, mark, 1, own.sent[list], 0, 0, 0, 0); /* all is done: the number, 32 bits of it */
    const uint32_t n = (uint32_t)(b.at - w);
    own.used = 0;
    const int code = os_send(w, n);
    if (code) {
        *own_mark(list) = own.sent[list]; /* nobody will */
        return refuse(a, QSSR_E_LIBRARY, (uint32_t)code, "the console doesn't take QSSR's commands");
    }
    own.which = (list + 1) % LISTS, a->used = n;
    return 0;
}

/* -- commands in the middle of the driver's ---------------------------------------------------------------------------------
 * A game's command list takes QSSR's among its own, and most registers they change the driver sets again with its next
 * shader. Two it does not: the first two words a compute shader starts with, where the driver has its scratch memory. It
 * sets them once, where a submission starts (radv_emit_compute_scratch), so a shader of the game's that needs scratch would
 * write anywhere at all after QSSR. JohninNL's Ocarina of Time port found this on a real PS5 and showed the way out: the last command
 * loads them from a table that gets the driver's own values as each submission leaves. The other way round, the driver may
 * leave its last dispatch's first group behind, which QSSR takes for its own: that is set to 0 first. */
enum { SH_START = 0x204, SH_USER = 0x240, TAIL = 5 };
typedef uint32_t two_pairs[4] __attribute__((aligned(16)));
static struct { two_pairs *table; uint64_t at; } scratch;

static bool draws(uint32_t op) /* DISPATCH_... and DRAW_... */
{
    static const uint8_t k[] = {0x15, 0x16, 0x24, 0x25, 0x27, 0x2C, 0x2D, 0x30, 0x35, 0x38};
    return memchr(k, (int)op, sizeof k) != NULL;
}
/* On the driver's own thread, one submission at a time. */
static void driver_sends(const uint32_t *w, uint32_t count)
{
    for (uint32_t i = 0, n; i + 3 < count && i < 16384; i += n) {
        const uint32_t op = w[i] >> 8 & 0xFF;
        n = w[i] >> 30 == 2 || w[i] >> 16 == 0xFFFF ? 1 : (w[i] >> 16 & 0x3FFF) + 2;
        if (n == 1)
            continue;
        if (w[i] >> 30 != 3 || draws(op))
            return;
        if (op != 0x76 || (w[i + 1] & 0xFFFF) != SH_USER || n < 4 || !(w[i + 3] >> 31)) /* (bit 31: laid out by thread, as scratch is) */
            continue;
        const two_pairs now = {SH_USER, w[i + 2], SH_USER + 1, w[i + 3]};
        if (memcmp(scratch.table[0], now, sizeof now)) {
            typedef uint32_t v4 __attribute__((vector_size(16)));
            for (int k = 0; k < 2; k++) /* (the GPU may be reading it for the picture before: both change in one store) */
                *(volatile v4 *)(void *)scratch.table[k] = *(const v4 *)(const void *)now;
            os_flush(scratch.table, 2 * sizeof now);
        }
        return;
    }
}
static int scratch_open(qssr_ask *a)
{
    if (!scratch.table) {
        void *base = NULL;
        if (os_take_memory(0x4000, 0x10000, &scratch.at))
            return refuse(a, QSSR_E_MEMORY, 0, "no memory for QSSR's commands");
        if (os_map(&base, 0x4000, 0x33, 0, (int64_t)scratch.at, 0x10000)) {
            os_give(NULL, scratch.at, 0x4000);
            return refuse(a, QSSR_E_MEMORY, 0, "no memory for QSSR's commands");
        }
        two_pairs *const t = base;
        for (int k = 0; k < 2; k++)
            t[k][0] = SH_USER, t[k][1] = 0, t[k][2] = SH_USER + 1, t[k][3] = 0;
        os_flush(t, 2 * sizeof *t);
        scratch.table = t;
    }
    return os_watch(driver_sends) ? 0 : refuse(a, QSSR_E_LIBRARY, 0, "the Vulkan driver's submissions can't be seen, and QSSR would take its scratch memory");
}

static int draw(qssr_ask *a)
{
    holder *const h = (holder *)(uintptr_t)a->handle;
    const bool ours = h && !a->words;
    if (ours) {
        const int r = own_open(a);
        if (r)
            return r;
        a->words = (uint64_t)(uintptr_t)(own_words() + own.used), a->room = QSSR_ROOM;
    }
    if (!h || !a->words || a->words & 3 || a->room < QSSR_ROOM)
        return refuse(a, QSSR_E_ASK, 0, "no room for QSSR's commands");
    bool fresh = false;
    int r = ours ? 0 : scratch_open(a);
    if (!r)
        r = ready(a, h, &fresh);
    if (r)
        return r;
    uint32_t *const words = (uint32_t *)(uintptr_t)a->words;
    pm4_buffer b = {.bottom = words, .top = words + a->room, .at = words, .end = words + a->room};
    if (!ours)
        agc_set_sh(&b, SH_START, (const uint32_t[3]){0}, 3);
    draw_ask d = {.out = a->t[QSSR_T_OUT], .color = a->t[QSSR_T_COLOR], .motion = a->t[QSSR_T_MOTION], .depth = a->t[QSSR_T_DEPTH]};
    d.exposure = a->t[QSSR_T_EXPOSURE][3] ? a->t[QSSR_T_EXPOSURE] : NULL;
    d.small = a->t[QSSR_T_LOST][3] ? a->t[QSSR_T_LOST] : NULL, d.small_bits = d.small ? 255 : 0;
    d.pre_exposure = a->pre_exposure > 0 ? a->pre_exposure : 1.0f;
    d.rect[2] = a->in[0], d.rect[3] = a->in[1];
    memcpy(d.jitter, a->jitter, sizeof d.jitter), memcpy(d.mv_scale, a->mv_scale, sizeof d.mv_scale);
    memcpy(d.mv_add, a->mv_add, sizeof d.mv_add);
    d.near_z = a->near_z, d.far_z = a->far_z, d.reset = a->reset || fresh;
    d.flags = a->flags, d.sharpness = a->flags & QSSR_F_SHARPEN ? a->sharpness : 0;
    const uint32_t before = strangers;
    const uint32_t code = (uint32_t)lib.draw(h->now.context, &b, &d);
    if (code)
        return refuse(a, QSSR_E_LIBRARY, code, "QSSR draws no picture");
    if (strangers != before)
        return refuse(a, QSSR_E_LIBRARY, 0, "QSSR asked for a function nobody here has");
    a->used = (uint32_t)(b.at - words);
    /* it fills its 12288 words up with one long NOP: that much needn't be copied and read */
    for (uint32_t i = 0, n; i < a->used; i += n) {
        n = (words[i] >> 16 & 0x3FFF) + 2;
        if (words[i] >> 30 != 3)
            return refuse(a, QSSR_E_LIBRARY, 0, "QSSR's commands don't read as commands");
        if ((words[i] >> 8 & 0xFF) == 0x10 && i + n >= a->used)
            a->used = i;
    }
    if (!ours) {
        if (a->room - a->used < TAIL)
            return refuse(a, QSSR_E_ASK, 0, "no room for QSSR's commands");
        b.at = words + a->used;
        agc_load_sh(&b, (uint64_t)(uintptr_t)scratch.table, 4); /* (the two pairs twice: whichever way the count is meant, both are loaded) */
        a->used += TAIL;
    }
    if (ours)
        own.used += a->used, a->words = 0;
    return 0;
}
static int let_go(qssr_ask *a)
{
    holder *const h = (holder *)(uintptr_t)a->handle;
    if (!h)
        return QSSR_E_ASK;
    piece_free(&h->now);
    for (int i = 0; i < WENT; i++)
        piece_free(&h->went[i]);
    free(h);
    a->handle = 0;
    return 0;
}

/* -- one thread of its own ------------------------------------------------------------------------------------------------ */
static pthread_mutex_t one = PTHREAD_MUTEX_INITIALIZER, hand = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t came = PTHREAD_COND_INITIALIZER, done = PTHREAD_COND_INITIALIZER;
static qssr_ask *now;
static bool answered, running, quit;
static pthread_t thread;

static void work(qssr_ask *a)
{
    a->say[0] = 0, a->code = 0, last_said[0] = 0;
    if (a->op == QSSR_OPEN) {
        if (!opened) {
            const int r = open_library(a);
            opened = r ? r : 1;
            snprintf(why_not, sizeof why_not, "%s", r ? a->say : "");
        } else if (opened < 0) {
            snprintf(a->say, sizeof a->say, "%s", why_not);
        }
        a->result = opened == 1 ? 0 : opened;
        return;
    }
    if (opened != 1)
        a->result = QSSR_E_ASK;
    else
        a->result = a->op == QSSR_NEED ? context_size(a) : a->op == QSSR_MAKE ? make(a) : a->op == QSSR_DRAW ? draw(a)
                  : a->op == QSSR_FREE ? let_go(a) : a->op == QSSR_SEND ? own_send(a) : QSSR_E_ASK;
}
static void *worker(void *unused)
{
    (void)unused;
    pthread_mutex_lock(&hand);
    for (;;) {
        while (!quit && (!now || answered))
            pthread_cond_wait(&came, &hand);
        if (quit)
            break;
        qssr_ask *const a = now;
        pthread_mutex_unlock(&hand);
        work(a);
        pthread_mutex_lock(&hand);
        answered = true;
        pthread_cond_signal(&done);
    }
    pthread_mutex_unlock(&hand);
    return NULL;
}
/* Its code may be unloaded next. What it loaded stays; the next question starts it again. */
void qssr_stop(void)
{
    pthread_mutex_lock(&one);
    if (running) {
        pthread_mutex_lock(&hand);
        quit = true;
        pthread_cond_signal(&came);
        pthread_mutex_unlock(&hand);
        pthread_join(thread, NULL);
        running = quit = false;
        os_unwatch();
    }
    pthread_mutex_unlock(&one);
}

int32_t qssr_answer(qssr_ask *a)
{
    if (!a || a->size < sizeof *a)
        return QSSR_E_ASK;
    pthread_mutex_lock(&one);
    if (!running) {
        pthread_attr_t at;
        pthread_attr_init(&at);
        pthread_attr_setstacksize(&at, 1 << 20);
        running = !pthread_create(&thread, &at, worker, NULL);
        pthread_attr_destroy(&at);
    }
    if (!running) {
        a->result = QSSR_E_MEMORY;
        snprintf(a->say, sizeof a->say, "no thread for QSSR");
    } else {
        pthread_mutex_lock(&hand);
        now = a, answered = false;
        pthread_cond_signal(&came);
        while (!answered)
            pthread_cond_wait(&done, &hand);
        now = NULL;
        pthread_mutex_unlock(&hand);
    }
    pthread_mutex_unlock(&one);
    return a->result;
}
