/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * mock_xess.h: the console a DirectX 11 game's QSSR (pc/upscale/gvr_xess.c) meets, for Windows or Wine; part of
 * mock_runtime.c with MOCK_XESS. DirectX 11 is a real DXVK there, so its passes run on this computer's GPU as they are. What
 * the console's side would have the GPU do between them (QSSR_SEND) is done here by the processor, on the same memory: the
 * words in the descriptors are its addresses, as they are on a PS5. The stand-in for the library is qssr_stand.hlsl once more.
 * Anything a console would not take is written to mock_said as "WRONG". MOCK_QSSR: nolib, nomake, nodraw (from the sixth on),
 * and sent: the driver has sent our commands off by the time it is asked, so nobody waits for them. */
#include <math.h>
#include <stdarg.h>
#include "qssr_ask.h"

__declspec(dllexport) struct { int32_t alive, makes, draws, sends, resets, late; uint32_t in[2], out[2], flags; float near_z, far_z; } mock_xess;

static void wrong(const char *format, ...)
{
    const size_t n = strlen(mock_said);
    va_list v;
    va_start(v, format);
    snprintf(mock_said + n, sizeof mock_said - n, "WRONG: ");
    vsnprintf(mock_said + strlen(mock_said), sizeof mock_said - strlen(mock_said), format, v);
    va_end(v);
    strncat(mock_said, "\n", sizeof mock_said - strlen(mock_said) - 1);
}
static bool told(const char *what)
{
    char v[64] = "";
    GetEnvironmentVariableA("MOCK_QSSR", v, sizeof v);
    return !strcmp(v, what);
}
/* quick ones: the processor does what a GPU should. GCC's own vectors, and no call for a half */
typedef float four __attribute__((vector_size(16)));
typedef union { float f; uint32_t u; } bits;
typedef int32_t mask __attribute__((vector_size(16)));
static inline four pick(mask m, four a, four b) { return (four)(((mask)a & m) | ((mask)b & ~m)); }
static inline four least_of(four a, four b) { return pick(a < b, a, b); }
static inline four most_of(four a, four b) { return pick(a > b, a, b); }
static inline float whole(uint16_t h)
{
    const bits big = {.u = (h & 0x7FFFu) << 13}, by = {.u = 0x77800000}; /* 2^112: tiny ones come out right too */
    return h >> 15 ? -(big.f * by.f) : big.f * by.f;
}
static inline uint16_t halved(float f)
{
    const bits by = {.u = 0x07800000}, v = {.f = (f > 0 ? f < 65504 ? f : 65504 : 0) * by.f};
    return (uint16_t)((v.u + 0x1000) >> 13);
}

typedef struct { uint8_t *at; uint32_t row; } plain; /* a texture's words, read back: where it is, and its rows in bytes */
static struct { uint32_t out[2]; four *hist[2]; int at; bool alive; } holders[16];
static struct { int holder; plain t[QSSR_TEXTURES]; uint32_t in[2]; float jitter[2], mv[2]; bool reset, waits; } next = {.holder = -1};
static DWORD watching;

static plain texture(const uint32_t *t, const char *name, uint32_t format, uint32_t bytes, uint32_t w, uint32_t h)
{
    const uint32_t tw = (t[1] >> 30 | (t[2] & 0xFFF) << 2) + 1, th = (t[2] >> 14 & 0x3FFF) + 1, row = (tw * bytes + 255) & ~255u;
    if ((t[1] >> 20 & 0x1FF) != format || t[3] >> 28 != 9 || t[3] >> 20 & 0x1F || (t[3] & 7) != 4 || !(t[2] >> 31) || t[4] || t[5] || t[6] || t[7] || tw != w || th != h)
        wrong("the %s's words %08x %08x %08x %08x for %ux%u", name, t[0], t[1], t[2], t[3], w, h);
    uint8_t *const at = (uint8_t *)(uintptr_t)(((uint64_t)(t[1] & 0xFF) << 32 | t[0]) << 8);
    MEMORY_BASIC_INFORMATION m;
    if (!VirtualQuery(at, &m, sizeof m) || !VirtualQuery(at + (size_t)row * th - 1, &m, sizeof m))
        wrong("the %s is nowhere (%p)", name, (void *)at);
    return (plain){at, row};
}
static void stand_in(void)
{
    const uint32_t *const in = next.in, *const out = holders[next.holder].out;
    const four *const had = holders[next.holder].hist[holders[next.holder].at];
    four *const keep = holders[next.holder].hist[holders[next.holder].at ^= 1];
    const float sx = (float)out[0] / (float)in[0], sy = (float)out[1] / (float)in[1];
    const int W = (int)out[0], H = (int)out[1];
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            const float mx = ((float)x + 0.5f) / sx + next.jitter[0], my = ((float)y + 0.5f) / sy + next.jitter[1], fx = floorf(mx), fy = floorf(my);
            const float ox = 1 - fabsf((mx - fx - 0.5f) * sx), oy = 1 - fabsf((my - fy - 0.5f) * sy), one = ox > 0 && oy > 0 ? ox * oy : 0;
            const int px = fx < 0 ? 0 : fx >= (float)in[0] ? (int)in[0] - 1 : (int)fx, py = fy < 0 ? 0 : fy >= (float)in[1] ? (int)in[1] - 1 : (int)fy;
            const uint16_t *const c = (const uint16_t *)(next.t[QSSR_T_COLOR].at + (size_t)py * next.t[QSSR_T_COLOR].row) + px * 4;
            const uint16_t *const m = (const uint16_t *)(next.t[QSSR_T_MOTION].at + (size_t)py * next.t[QSSR_T_MOTION].row) + px * 2;
            const float wx = (float)x + 0.5f + whole(m[0]) * next.mv[0] * sx, wy = (float)y + 0.5f + whole(m[1]) * next.mv[1] * sy;
            four h = {0};
            if (!next.reset && wx > 0.5f && wy > 0.5f && wx < (float)W - 0.5f && wy < (float)H - 0.5f) {
                const float cx = floorf(wx - 0.5f), cy = floorf(wy - 0.5f), f[2] = {wx - 0.5f - cx, wy - 0.5f - cy};
                four least = {65504, 65504, 65504, 65504}, most = {0};
                float w[2][4];
                for (int k = 0; k < 2; k++)
                    w[k][0] = f[k] * (-0.5f + f[k] * (1 - 0.5f * f[k])), w[k][1] = 1 + f[k] * f[k] * (-2.5f + 1.5f * f[k]),
                    w[k][2] = f[k] * (0.5f + f[k] * (2 - 1.5f * f[k])), w[k][3] = f[k] * f[k] * (-0.5f + 0.5f * f[k]);
                for (int i = 0; i < 16; i++) {
                    const int qx = (int)cx + (i & 3) - 1, qy = (int)cy + (i >> 2) - 1;
                    const four v = had[(size_t)(qy < 0 ? 0 : qy >= H ? H - 1 : qy) * (size_t)W + (size_t)(qx < 0 ? 0 : qx >= W ? W - 1 : qx)];
                    h += v * (w[0][i & 3] * w[1][i >> 2]), least = least_of(least, v), most = most_of(most, v);
                }
                h = most_of(least_of(h, most), least);
            }
            const float w = one + 0.002f, t = h[3] < 10 ? h[3] : 10;
            const four n = {whole(c[0]), whole(c[1]), whole(c[2]), 0};
            four v = (h * t + n * w) / (t + w);
            v[3] = t + w, keep[(size_t)y * (size_t)W + (size_t)x] = v;
            uint16_t *const r = (uint16_t *)(next.t[QSSR_T_OUT].at + (size_t)y * next.t[QSSR_T_OUT].row) + x * 4;
            for (int k = 0; k < 3; k++)
                r[k] = halved(v[k]);
            r[3] = 0x3C00;
        }
}
static int32_t no(qssr_ask *a, int32_t result, const char *what)
{
    snprintf(a->say, sizeof a->say, "%s", what);
    return a->result = result;
}
__declspec(dllexport) INT32 WINAPI gvrQssr(void *p)
{
    qssr_ask *a = p;
    static bool open;
    if (a->size != sizeof *a)
        return -1;
    a->result = 0, a->say[0] = 0;
    switch (a->op) {
    case QSSR_OPEN: {
        const char *name = strrchr(a->path, '/');
        if (!name || strcmp(name, "/libScePsmlMfsr2b.prx") || told("nolib"))
            return no(a, QSSR_E_FILE, "the library's file can't be opened");
        open = true;
        return no(a, 0, "QSSR's library is in (960 KB)");
    }
    case QSSR_MAKE:
        if (!open || a->out[0] > QSSR_MOST_W || a->out[1] > QSSR_MOST_H || !a->out[0] || !a->out[1] || (a->out[0] | a->out[1]) % QSSR_STEP)
            wrong("asked for %ux%u", a->out[0], a->out[1]);
        if (told("nomake"))
            return no(a, QSSR_E_MEMORY, "no memory for QSSR");
        for (int i = 0; i < 16; i++)
            if (!holders[i].alive) {
                holders[i].alive = true, memcpy(holders[i].out, a->out, 8);
                for (int k = 0; k < 2; k++)
                    holders[i].hist[k] = _aligned_malloc((size_t)a->out[0] * a->out[1] * sizeof(four), 16), memset(holders[i].hist[k], 0, (size_t)a->out[0] * a->out[1] * sizeof(four));
                mock_xess.makes++, mock_xess.alive++, a->handle = 100 + (uint64_t)i;
                return 0;
            }
        return no(a, QSSR_E_MEMORY, "16 contexts");
    case QSSR_WATCH:
        if (watching)
            wrong("watched twice");
        watching = GetCurrentThreadId();
        return 0;
    case QSSR_WATCHED:
        if (watching != GetCurrentThreadId())
            wrong("nobody watches");
        watching = 0;
        if (!told("sent"))
            return mock_xess.late++, no(a, QSSR_E_LATE, "");
        next.waits = true;
        return 0;
    case QSSR_SEND:
        if (watching)
            wrong("sent while it looks at the driver");
        if (next.holder < 0 || !holders[next.holder].alive)
            return 0;
        if (next.waits)
            Sleep(150); /* on a console the GPU takes them one after the other */
        stand_in();
        next.holder = -1, next.waits = false, a->used = 5985, mock_xess.sends++;
        return 0;
    default: break;
    }
    const int i = (int)a->handle - 100;
    if (i < 0 || i > 15 || !holders[i].alive) {
        wrong("a context nobody made: %llu", (unsigned long long)a->handle);
        return no(a, QSSR_E_ASK, "no such context");
    }
    const uint32_t *const out = holders[i].out;
    if (a->op == QSSR_FREE) {
        _aligned_free(holders[i].hist[0]), _aligned_free(holders[i].hist[1]);
        holders[i].alive = false, mock_xess.alive--;
        return 0;
    }
    if (a->op != QSSR_DRAW || a->words || a->room)
        wrong("question %d, %u words", a->op, a->room);
    if (told("nodraw") && mock_xess.draws > 5)
        return no(a, QSSR_E_LIBRARY, "QSSR draws no picture (0x8a8a000e)");
    if (next.holder >= 0 && mock_xess.draws)
        wrong("a picture was never sent");
    mock_xess.draws++, mock_xess.resets += a->reset != 0;
    memcpy(mock_xess.in, a->in, 8), memcpy(mock_xess.out, out, 8), mock_xess.flags = a->flags, mock_xess.near_z = a->near_z, mock_xess.far_z = a->far_z;
    if (a->in[0] > out[0] || a->in[1] > out[1] || a->in[0] * QSSR_LEAST_SHARE < out[0] || a->in[1] * QSSR_LEAST_SHARE < out[1])
        wrong("a picture of %ux%u for %ux%u", a->in[0], a->in[1], out[0], out[1]);
    if (!(a->near_z > 0) || !(a->far_z > a->near_z) || a->flags & ~(uint32_t)(QSSR_F_INVERTED | QSSR_F_AUTO_EXPOSURE) || a->pre_exposure != 1)
        wrong("near %g, far %g, flags %x", (double)a->near_z, (double)a->far_z, a->flags);
    next.holder = i, next.reset = a->reset != 0;
    memcpy(next.in, a->in, 8), memcpy(next.jitter, a->jitter, 8), memcpy(next.mv, a->mv_scale, 8);
    next.t[QSSR_T_OUT] = texture(a->t[QSSR_T_OUT], "finished picture", 71, 8, out[0], out[1]);
    next.t[QSSR_T_COLOR] = texture(a->t[QSSR_T_COLOR], "colour", 71, 8, a->in[0], a->in[1]);
    next.t[QSSR_T_MOTION] = texture(a->t[QSSR_T_MOTION], "motion", 29, 4, a->in[0], a->in[1]);
    next.t[QSSR_T_DEPTH] = texture(a->t[QSSR_T_DEPTH], "depth", 22, 4, a->in[0], a->in[1]);
    a->used = 5985;
    return 0;
}
