/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * gpu_run.h: what the shaders gpu.py writes as C are made of: a wave's registers, numbers of 64 lanes, memory and pictures.
 * Every picture is laid out line after line here: nothing but the GPU reads the library's own. Memory lies at the addresses
 * the commands have, so an address is a pointer. */
#ifndef GPU_RUN_H
#define GPU_RUN_H

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint32_t vec __attribute__((vector_size(256)));
typedef int32_t veci __attribute__((vector_size(256)));
typedef float vecf __attribute__((vector_size(256)));
typedef _Float16 vech __attribute__((vector_size(256)));
typedef uint16_t vecs __attribute__((vector_size(256)));
typedef _Float16 half64 __attribute__((vector_size(128)));
typedef uint16_t short64 __attribute__((vector_size(128)));

typedef struct {
    uint32_t s[128];
    vec v[256];
    uint64_t code;
    uint32_t scc;
    uint32_t *lds;
    uint32_t lds_words;
} wave;

static void fail(const char *what) { fprintf(stderr, "gpu: %s\n", what), abort(); }

#define UI(x) ((vec)(x))
#define SI(x) ((veci)(x))
#define FL(x) ((vecf)(x))
#define HL(x) ((vech)(x))
#define ALL(x) ((vec){0} + (uint32_t)(x))
#define S64(i) ((uint64_t)s[(i) + 1] << 32 | s[i])
#define PUT64(i, x) do { const uint64_t p64 = (x); s[i] = (uint32_t)p64, s[(i) + 1] = (uint32_t)(p64 >> 32); } while (0)
#define EXEC (W32 ? s[126] : S64(126))
#define VCC (W32 ? s[106] : S64(106))
#define NEW_EXEC (em = LANES(EXEC))
#define PICK(m, a, b) (((a) & (m)) | ((b) & ~(m)))
#define SET(d, x) do { const vec set_ = (x); d = PICK(em, set_, d); } while (0)

static inline vec LANES(uint64_t m)
{
    static const vec bit = {1, 2, 4, 8, 16, 32, 64, 128, 256, 512, 1024, 2048, 4096, 8192, 16384, 32768, 1u << 16, 1u << 17, 1u << 18, 1u << 19,
        1u << 20, 1u << 21, 1u << 22, 1u << 23, 1u << 24, 1u << 25, 1u << 26, 1u << 27, 1u << 28, 1u << 29, 1u << 30, 1u << 31, 1, 2, 4, 8, 16, 32,
        64, 128, 256, 512, 1024, 2048, 4096, 8192, 16384, 32768, 1u << 16, 1u << 17, 1u << 18, 1u << 19, 1u << 20, 1u << 21, 1u << 22, 1u << 23,
        1u << 24, 1u << 25, 1u << 26, 1u << 27, 1u << 28, 1u << 29, 1u << 30, 1u << 31};
    if (m == ~0ull)
        return ~(vec){0};
    vec r;
    for (int i = 0; i < 64; i++)
        r[i] = (uint32_t)(m >> (i & 32));
    return UI((r & bit) != 0);
}
static inline uint64_t BITS(vec m)
{
    uint64_t r = 0;
    for (int i = 0; i < 64; i++)
        r |= (uint64_t)(m[i] & 1) << i;
    return r;
}
#define ADD_OVER(a, b) ((uint32_t)(~((a) ^ (b)) & ((a) ^ ((a) + (b)))) >> 31)
#define SUB_OVER(a, b) ((uint32_t)(((a) ^ (b)) & ((a) ^ ((a) - (b)))) >> 31)
static inline uint32_t SBFE(uint32_t a, uint32_t b)
{
    const uint32_t at = b & 31, n = b >> 16 & 127;
    return n >= 32 ? a >> at : a >> at & ((1u << n) - 1);
}

#define ABSF(x) FL(UI(x) & 0x7FFFFFFFu)
#define NEGF(x) FL(UI(x) ^ 0x80000000u)
/* a number and a NaN give the number, as the PS5's do */
#define MAXF(a, b) ({ const vecf ma = (a), mb = (b); const vec t = UI(ma > mb) | UI(mb != mb); FL(PICK(t, UI(ma), UI(mb))); })
#define MINF(a, b) ({ const vecf ma = (a), mb = (b); const vec t = UI(ma < mb) | UI(mb != mb); FL(PICK(t, UI(ma), UI(mb))); })
#define MED3F(a, b, c) ({ const vecf xa = (a), xb = (b), xc = (c); MAXF(MINF(xa, xb), MINF(MAXF(xa, xb), xc)); })
#define PICKH(m, a, b) HL(((vecs)(a) & (vecs)(m)) | ((vecs)(b) & ~(vecs)(m)))
#define MAXH(a, b) ({ const vech ma = (a), mb = (b); PICKH((vecs)(ma > mb) | (vecs)(mb != mb), ma, mb); })
#define MINH(a, b) ({ const vech ma = (a), mb = (b); PICKH((vecs)(ma < mb) | (vecs)(mb != mb), ma, mb); })
#define MED3H(a, b, c) ({ const vech xa = (a), xb = (b), xc = (c); MAXH(MINH(xa, xb), MINH(MAXH(xa, xb), xc)); })
#define MAXI(a, b) ({ const __auto_type ma = (a); const __auto_type mb = (b); const vec t = UI(ma > mb); (__typeof__(ma))PICK(t, UI(ma), UI(mb)); })
#define MINI(a, b) ({ const __auto_type ma = (a); const __auto_type mb = (b); const vec t = UI(ma < mb); (__typeof__(ma))PICK(t, UI(ma), UI(mb)); })
#define MED3(a, b, c) ({ const __auto_type xa = (a); const __auto_type xb = (b); const __auto_type xc = (c); MAXI(MINI(xa, xb), MINI(MAXI(xa, xb), xc)); })
#define FMA(a, b, c) __builtin_elementwise_fma(a, b, c)
#define FMAH(a, b, c) __builtin_elementwise_fma(a, b, c)
#define FLOOR(a) __builtin_elementwise_floor(a)
#define EVEN(a) __builtin_elementwise_roundeven(a)
#define RCP(a) (1.0f / (a))
#define FM(a) FL(a)
#define FINITE(a) UI((UI(a) & 0x7F800000u) != 0x7F800000u)
#define EACH(fn, a) ({ const vecf ea = (a); vecf er; for (int ei = 0; ei < 64; ei++) er[ei] = fn(ea[ei]); er; })
#define LOW2(x) ({ const vec lx = (x) & 0xFFFF; lx | lx << 16; })
#define HIGH2(x) ({ const vec hx = (x) >> 16; hx | hx << 16; })
#define SWAP(x) ({ const vec sx = (x); sx >> 16 | sx << 16; })
static inline vec PUT_HALF(vec had, vec half, int high) { return high ? (had & 0xFFFF) | half << 16 : (had & 0xFFFF0000u) | (half & 0xFFFF); }
static inline vecf FROM_HALF(vec x, int high)
{
    const short64 h = __builtin_convertvector(high ? x >> 16 : x & 0xFFFF, short64);
    return __builtin_convertvector((half64)h, vecf);
}
static inline vec TO_HALF(vecf x) { return __builtin_convertvector((short64)__builtin_convertvector(x, half64), vec); }
static inline vec HALF_INT(vec x, int high) { return high ? x >> 16 : x & 0xFFFF; }
static inline uint32_t half_rtz(float f) /* towards zero */
{
    _Float16 h = (_Float16)f;
    uint16_t u;
    memcpy(&u, &h, 2);
    if (fabsf((float)h) > fabsf(f))
        u--;
    return u;
}
static inline vec HALF_RTZ(vecf x) { vec r; for (int i = 0; i < 64; i++) r[i] = half_rtz(x[i]); return r; }
static inline vec TO_INT(vecf x)
{
    vec r;
    for (int i = 0; i < 64; i++)
        r[i] = x[i] != x[i] ? 0 : x[i] >= 2147483648.0f ? 0x7FFFFFFFu : x[i] <= -2147483648.0f ? 0x80000000u : (uint32_t)(int32_t)x[i];
    return r;
}
static inline vec TO_UINT(vecf x) { vec r; for (int i = 0; i < 64; i++) r[i] = !(x[i] > 0) ? 0 : x[i] >= 4294967296.0f ? ~0u : (uint32_t)x[i]; return r; }
static inline vec MULHI(vec a, vec b) { vec r; for (int i = 0; i < 64; i++) r[i] = (uint32_t)((uint64_t)a[i] * b[i] >> 32); return r; }
static inline vec BCNT(vec a) { vec r; for (int i = 0; i < 64; i++) r[i] = (uint32_t)__builtin_popcount(a[i]); return r; }
static inline vec BFE(vec a, vec b, vec c) { return a >> (b & 31) & ((ALL(1) << (c & 31)) - 1); }

/* -- memory ---------------------------------------------------------------------------------------------------------------- */
typedef struct { uint64_t at, size; } part;
__attribute__((weak)) part parts[16]; /* one for all the shaders' files */
__attribute__((weak)) int part_count;
static inline void *mem(uint64_t at, uint64_t size)
{
    for (int i = 0; i < part_count; i++)
        if (at - parts[i].at < parts[i].size && size <= parts[i].size - (at - parts[i].at))
            return (void *)(uintptr_t)at;
    fprintf(stderr, "gpu: nothing lies at %llx\n", (unsigned long long)at);
    abort();
}
#define LOAD(d, n, address) do { uint32_t t[16]; memcpy(t, mem((address) & ~3ull, 4 * (n)), 4 * (n)); memcpy(&s[d], t, 4 * (n)); } while (0)
#define EACH_LANE for (uint64_t left = EXEC, i = 0; left && (i = (uint64_t)__builtin_ctzll(left), 1); left &= left - 1)
#define GLOBAL_LOAD(d, n, base, at, off) do { const vec a_ = (at); const uint64_t b_ = (base); EACH_LANE { uint32_t t[4]; memcpy(t, mem(b_ + a_[i] + (off), 4 * (n)), 4 * (n)); for (int k = 0; k < (n); k++) v[(d) + k][i] = t[k]; } } while (0)
#define GLOBAL_STORE(d, n, base, at, off) do { const uint64_t b_ = (base); EACH_LANE { uint32_t t[4]; for (int k = 0; k < (n); k++) t[k] = v[(d) + k][i]; memcpy(mem(b_ + (at)[i] + (off), 4 * (n)), t, 4 * (n)); } } while (0)
/* past the end of the group's memory a read gives 0 and a write does nothing */
#define DS_READ(d, n, at, off) EACH_LANE for (uint32_t k = 0; k < (n); k++) { const uint32_t w_ = ((at)[i] + (off)) / 4 + k; v[(d) + k][i] = w_ < w->lds_words ? w->lds[w_] : 0; }
#define DS_WRITE(d, n, at, off) EACH_LANE for (uint32_t k = 0; k < (n); k++) { const uint32_t w_ = ((at)[i] + (off)) / 4 + k; if (w_ < w->lds_words) w->lds[w_] = v[(d) + k][i]; }

#define DS_ADD(d, n, at, off) EACH_LANE { const uint32_t w_ = ((at)[i] + (off)) / 4; if (w_ + (n) <= w->lds_words) { \
    if ((n) == 1) w->lds[w_] += v[d][i]; else { uint64_t t; memcpy(&t, &w->lds[w_], 8); t += (uint64_t)v[(d) + 1][i] << 32 | v[d][i]; memcpy(&w->lds[w_], &t, 8); } } }
#define ATOMIC_ADD64(d, address) do { uint64_t *const p_ = mem(address, 8); EACH_LANE __atomic_fetch_add(p_, (uint64_t)v[(d) + 1][i] << 32 | v[d][i], __ATOMIC_RELAXED); } while (0)
static inline void put64(vec *v, int d, uint64_t i, double x) { uint64_t u; memcpy(&u, &x, 8); v[d][i] = (uint32_t)u, v[d + 1][i] = (uint32_t)(u >> 32); }
static inline double get64(const vec *v, int d, uint64_t i) { const uint64_t u = (uint64_t)v[d + 1][i] << 32 | v[d][i]; double x; memcpy(&x, &u, 8); return x; }

/* -- pictures --------------------------------------------------------------------------------------------------------------- */
typedef struct { uint64_t at; uint32_t w, h, slices, first, format, size, row, sel[4]; } picture;
static inline uint32_t format_size(uint32_t f)
{
    switch (f) {
    case 1: case 5: return 1;
    case 7: case 11: case 13: case 14: case 18: return 2;
    case 20: case 22: case 23: case 24: case 27: case 29: case 36: case 50: case 56: case 57: case 60: case 132: return 4;
    case 65: case 66: case 69: case 71: case 62: case 64: return 8;
    case 75: case 77: return 16;
    }
    fprintf(stderr, "gpu: a picture of format %u\n", f);
    abort();
}
static inline picture picture_of(const uint32_t *t, bool small, bool array)
{
    picture p = {.at = ((uint64_t)(t[1] & 0xFF) << 32 | t[0]) << 8, .format = t[1] >> 20 & 0x1FF};
    p.w = (t[1] >> 30 | (t[2] & 0xFFF) << 2) + 1, p.h = (t[2] >> 14 & 0x3FFF) + 1;
    p.first = small ? 0 : t[4] >> 16 & 0x1FFF, p.slices = small || !array ? 1 : (t[4] & 0x1FFF) + 1 - p.first;
    p.size = format_size(p.format);
    p.row = t[3] >> 20 & 0x1F ? p.w * p.size : (p.w * p.size + 255) & ~255u; /* a linear one's rows start at every 256 bytes */
    for (int i = 0; i < 4; i++)
        p.sel[i] = t[3] >> 3 * i & 7;
    return p;
}
static inline uint8_t *texel(const picture *p, uint32_t x, uint32_t y, uint32_t z)
{
    if (x >= p->w || y >= p->h || z >= p->slices)
        return NULL;
    return (uint8_t *)(uintptr_t)(p->at + p->size * (uint64_t)x + p->row * (y + (uint64_t)p->h * (z + p->first)));
}
static inline float half_(const uint8_t *b) { _Float16 h; memcpy(&h, b, 2); return (float)h; }
static inline uint16_t u16_(const uint8_t *b) { uint16_t h; memcpy(&h, b, 2); return h; }
static inline uint32_t bits_(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static inline float unbits_(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }
static inline float small_float(uint32_t v, int m) /* 5 bits of exponent, m of the number */
{
    const uint32_t e = v >> m & 31, f = v & ((1u << m) - 1);
    return e == 31 ? (f ? NAN : INFINITY) : e ? ldexpf(1 + (float)f / (float)(1u << m), (int)e - 15) : ldexpf((float)f / (float)(1u << m), -14);
}
/* the numbers of a texel as the shader sees them: 32 bits each */
static inline void unpack(uint32_t f, const uint8_t *b, uint32_t c[4])
{
    c[0] = c[1] = c[2] = 0, c[3] = bits_(1);
    if (!b) {
        c[3] = 0;
        return;
    }
    switch (f) {
    case 1: c[0] = bits_(b[0] / 255.0f); break;
    case 5: c[0] = b[0], c[3] = 1; break;
    case 7: c[0] = bits_(u16_(b) / 65535.0f); break;
    case 11: c[0] = u16_(b), c[3] = 1; break;
    case 13: c[0] = bits_(half_(b)); break;
    case 14: c[0] = bits_(b[0] / 255.0f), c[1] = bits_(b[1] / 255.0f); break;
    case 20: memcpy(c, b, 4), c[3] = 1; break;
    case 22: memcpy(c, b, 4); break;
    case 23: c[0] = bits_(u16_(b) / 65535.0f), c[1] = bits_(u16_(b + 2) / 65535.0f); break;
    case 24: for (int i = 0; i < 2; i++) c[i] = bits_(fmaxf((int16_t)u16_(b + 2 * i) / 32767.0f, -1)); break;
    case 27: c[0] = u16_(b), c[1] = u16_(b + 2), c[3] = 1; break;
    case 29: c[0] = bits_(half_(b)), c[1] = bits_(half_(b + 2)); break;
    case 36: { uint32_t u; memcpy(&u, b, 4); c[0] = bits_(small_float(u & 0x7FF, 6)), c[1] = bits_(small_float(u >> 11 & 0x7FF, 6)), c[2] = bits_(small_float(u >> 22, 5)); break; }
    case 50: { uint32_t u; memcpy(&u, b, 4); c[0] = bits_((u & 1023) / 1023.0f), c[1] = bits_((u >> 10 & 1023) / 1023.0f), c[2] = bits_((u >> 20 & 1023) / 1023.0f), c[3] = bits_((u >> 30) / 3.0f); break; }
    case 56: for (int i = 0; i < 4; i++) c[i] = bits_(b[i] / 255.0f); break;
    case 57: for (int i = 0; i < 4; i++) c[i] = bits_(fmaxf((int8_t)b[i] / 127.0f, -1)); break;
    case 60: for (int i = 0; i < 4; i++) c[i] = b[i]; break;
    case 62: memcpy(c, b, 8), c[3] = 1; break;
    case 64: memcpy(c, b, 8); break;
    case 65: for (int i = 0; i < 4; i++) c[i] = bits_(u16_(b + 2 * i) / 65535.0f); break;
    case 66: for (int i = 0; i < 4; i++) c[i] = bits_(fmaxf((int16_t)u16_(b + 2 * i) / 32767.0f, -1)); break;
    case 69: for (int i = 0; i < 4; i++) c[i] = u16_(b + 2 * i); break;
    case 71: for (int i = 0; i < 4; i++) c[i] = bits_(half_(b + 2 * i)); break;
    case 75: case 77: memcpy(c, b, 16); break;
    case 132: { /* 5_9_9_9 */
        uint32_t u; memcpy(&u, b, 4);
        const float e = ldexpf(1, (int)(u >> 27) - 24);
        c[0] = bits_((u & 511) * e), c[1] = bits_((u >> 9 & 511) * e), c[2] = bits_((u >> 18 & 511) * e);
        break;
    }
    default: fail("a format that can't be read");
    }
}
static inline float sat(float x) { return x > 0 ? x < 1 ? x : 1 : 0; }
static inline void pack(uint32_t f, uint8_t *b, const uint32_t c[4], uint32_t given)
{
    #define N(i) unbits_(c[i])
    if (given != 1 && format_size(f) > 4 && given != 15)
        fail("a part of a texel written");
    switch (f) {
    case 1: b[0] = (uint8_t)lrintf(sat(N(0)) * 255); break;
    case 5: b[0] = (uint8_t)c[0]; break;
    case 7: { const uint16_t u = (uint16_t)lrintf(sat(N(0)) * 65535); memcpy(b, &u, 2); break; }
    case 11: { const uint16_t u = (uint16_t)c[0]; memcpy(b, &u, 2); break; }
    case 13: { const _Float16 h = (_Float16)N(0); memcpy(b, &h, 2); break; }
    case 20: case 22: case 132: memcpy(b, c, 4); break;
    case 27: for (int i = 0; i < 2; i++) { const uint16_t u = (uint16_t)c[i]; memcpy(b + 2 * i, &u, 2); } break;
    case 29: for (int i = 0; i < 2; i++) { const _Float16 h = (_Float16)N(i); memcpy(b + 2 * i, &h, 2); } break;
    case 56: for (int i = 0; i < 4; i++) b[i] = (uint8_t)lrintf(sat(N(i)) * 255); break;
    case 57: for (int i = 0; i < 4; i++) b[i] = (uint8_t)(int8_t)lrintf(fmaxf(-1, fminf(1, N(i))) * 127); break;
    case 65: for (int i = 0; i < 4; i++) { const uint16_t u = (uint16_t)lrintf(sat(N(i)) * 65535); memcpy(b + 2 * i, &u, 2); } break;
    case 66: for (int i = 0; i < 4; i++) { const int16_t u = (int16_t)lrintf(fmaxf(-1, fminf(1, N(i))) * 32767); memcpy(b + 2 * i, &u, 2); } break;
    case 71: for (int i = 0; i < 4; i++) { const _Float16 h = (_Float16)N(i); memcpy(b + 2 * i, &h, 2); } break;
    case 64: memcpy(b, c, 8); break;
    case 77: memcpy(b, c, 16); break;
    default: fail("a format that can't be written");
    }
    #undef N
}
static inline uint32_t half_bits(uint32_t f) { const _Float16 h = (_Float16)unbits_(f); uint16_t u; memcpy(&u, &h, 2); return u; }
static inline void swizzle(const uint32_t sel[4], uint32_t c[4])
{
    const uint32_t from[8] = {0, bits_(1), 0, 0, c[0], c[1], c[2], c[3]};
    for (int i = 0; i < 4; i++)
        c[i] = from[sel[i]];
}
static inline void give(vec *v, int d, uint32_t mask, bool halves, uint64_t i, const uint32_t c[4])
{
    int n = 0;
    for (int k = 0; k < 4; k++)
        if (mask >> k & 1) {
            if (!halves)
                v[d + n][i] = c[k];
            else if (n & 1)
                v[d + n / 2][i] = (v[d + n / 2][i] & 0xFFFF) | half_bits(c[k]) << 16;
            else
                v[d + n / 2][i] = (v[d + n / 2][i] & 0xFFFF0000u) | half_bits(c[k]);
            n++;
        }
}
#define IMAGE_LOAD(d, t, mask, halves, small, array) do { const picture p = picture_of(&s[t], small, array); mem(p.at, (uint64_t)p.size * p.w * p.h * (p.first + p.slices)); \
    EACH_LANE { uint32_t c[4]; unpack(p.format, texel(&p, X[i], Y[i], Z[i]), c); swizzle(p.sel, c); give(v, d, mask, halves, i, c); } } while (0)
#define IMAGE_STORE(d, t, mask, halves, small, array) do { const picture p = picture_of(&s[t], small, array); mem(p.at, (uint64_t)p.size * p.w * p.h * (p.first + p.slices)); \
    EACH_LANE { uint8_t *b = texel(&p, X[i], Y[i], Z[i]); uint32_t c[4] = {0}; int n = 0; \
        for (int k = 0; k < 4; k++) if ((mask) >> k & 1) { if (halves) { const uint16_t h = (uint16_t)(v[(d) + n / 2][i] >> 16 * (n & 1)); c[k] = bits_(half_((const uint8_t *)&h)); } else c[k] = v[(d) + n][i]; n++; } \
        if (b) pack(p.format, b, c, mask); } } while (0)
#define IMAGE_SAMPLE(d, t, mask, halves, small, array, sampler) do { const picture p = picture_of(&s[t], small, array); mem(p.at, (uint64_t)p.size * p.w * p.h); \
    EACH_LANE { uint32_t c[4]; sample(&p, &s[sampler], unbits_(X[i]), unbits_(Y[i]), c); swizzle(p.sel, c); give(v, d, mask, halves, i, c); } } while (0)
static inline uint32_t wrap(int32_t x, uint32_t n, uint32_t mode)
{
    if (mode == 0)
        return (uint32_t)((x % (int32_t)n + (int32_t)n) % (int32_t)n);
    return x < 0 ? 0 : (uint32_t)x >= n ? n - 1 : (uint32_t)x; /* to the edge */
}
static inline void sample(const picture *p, const uint32_t *k, float x, float y, uint32_t c[4])
{
    const uint32_t mx = k[0] & 7, my = k[0] >> 3 & 7;
    if ((mx != 2 && mx != 0) || (my != 2 && my != 0))
        fail("a sampler that does more than clamp");
    if (!(k[0] >> 15 & 1))
        x *= (float)p->w, y *= (float)p->h;
    if (!(k[2] >> 20 & 3)) { /* the nearest */
        unpack(p->format, texel(p, wrap((int32_t)floorf(x), p->w, mx), wrap((int32_t)floorf(y), p->h, my), 0), c);
        return;
    }
    x -= 0.5f, y -= 0.5f;
    const float fx = floorf(x), fy = floorf(y);
    const float a = roundf((x - fx) * 256) / 256, b = roundf((y - fy) * 256) / 256; /* the filter has 8 bits */
    float sum[4] = {0};
    for (int j = 0; j < 4; j++) {
        uint32_t q[4];
        unpack(p->format, texel(p, wrap((int32_t)fx + (j & 1), p->w, mx), wrap((int32_t)fy + (j >> 1), p->h, my), 0), q);
        const float g = (j & 1 ? a : 1 - a) * (j >> 1 ? b : 1 - b);
        for (int i = 0; i < 4; i++)
            sum[i] += g * unbits_(q[i]);
    }
    for (int i = 0; i < 4; i++)
        c[i] = bits_(sum[i]);
}
/* one number of the four texels around a place */
static inline void gather(const picture *p, const uint32_t *k, uint32_t offset, float x, float y, uint32_t mask, uint32_t c[4])
{
    static const int dx[4] = {0, 1, 1, 0}, dy[4] = {1, 1, 0, 0};
    if (!(k[0] >> 15 & 1))
        x *= (float)p->w, y *= (float)p->h;
    const int32_t x0 = (int32_t)floorf(x - 0.5f) + ((int32_t)(offset << 26) >> 26), y0 = (int32_t)floorf(y - 0.5f) + ((int32_t)(offset << 18) >> 26);
    for (int i = 0; i < 4; i++) {
        uint32_t q[4];
        unpack(p->format, texel(p, wrap(x0 + dx[i], p->w, k[0] & 7), wrap(y0 + dy[i], p->h, k[0] >> 3 & 7), 0), q);
        swizzle(p->sel, q);
        c[i] = q[__builtin_ctz(mask)];
    }
}
#define IMAGE_GATHER(d, t, mask, halves, small, sampler) do { const picture p = picture_of(&s[t], small, false); mem(p.at, (uint64_t)p.size * p.w * p.h); \
    EACH_LANE { uint32_t c[4]; gather(&p, &s[sampler], O[i], unbits_(X[i]), unbits_(Y[i]), mask, c); give(v, d, 15, halves, i, c); } } while (0)
/* a table of texels: the descriptor's format, its stride, its size */
#define BUFFER_FORMAT(d, halves, t, at, off, mask) do { const uint64_t b_ = S64(t) & 0xFFFFFFFFFFFFull; const uint32_t stride = s[(t) + 1] >> 16 & 0x3FFF, f_ = s[(t) + 3] >> 12 & 0x7F; \
    picture q_; for (int k = 0; k < 4; k++) q_.sel[k] = s[(t) + 3] >> 3 * k & 7; \
    EACH_LANE { uint32_t c[4]; unpack(f_, mem(b_ + (uint64_t)stride * (at)[i] + (off), format_size(f_)), c); swizzle(q_.sel, c); give(v, d, mask, halves, i, c); } } while (0)

#endif
