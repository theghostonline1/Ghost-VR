/* SPDX-License-Identifier: GPL-3.0-or-later
 * calib_watch.h: the addresses of the calibration's state out of made-up code with the same instructions, across the
 * border of two pieces, with look-alikes beside them. With BT_EBOOT=<a decrypted eboot.bin of the game, 1.10 or 1.11> the
 * real one is looked through the way the agent does it. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "calib_watch.h"

static int bad, checks;
#define CHECK(x, ...) do { checks++; if (!(x)) { bad++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); puts(""); } } while (0)

enum { BASE = 0x400000, SIZE = 0x30000, PIECE = 0x10000 };
static uint8_t code[SIZE];

static void put(uint32_t at, const char *b, unsigned n) { memcpy(code + at, b, n); }
static void rip(uint32_t field, unsigned after, uint32_t target) {
    int32_t d = (int32_t)(target - (BASE + field + 4 + after));
    memcpy(code + field, &d, 4);
}

static void gate(uint32_t at, uint32_t head, uint32_t tracking, uint32_t status) {
    put(at, "\x48\x8b\x0d", 3), rip(at + 3, 0, head);
    put(at + 7, "\x48\x85\xc9\x0f\x84\xcb\x00\x00\x00", 9);
    put(at + 0x45, "\x80\x3d", 2), rip(at + 0x47, 1, tracking), code[at + 0x4b] = 0;
    put(at + 0x4c, "\x74\x5d\x8b\x05", 4), rip(at + 0x50, 0, status);
    put(at + 0x54, "\x83\xc0\xfd\x83\xf8\x01\x77\x4d", 8);
}
static void step(uint32_t at, uint32_t v) {
    put(at, "\x8b\x05", 2), rip(at + 2, 0, v);
    put(at + 6, "\x83\xf8\x04\x0f\x85\xb2\x06\x00\x00\x49\x8b\x7f\x60\xe8", 14);
}
static void feed(uint32_t at, uint32_t v) {
    put(at, "\x48\x8b\x1d", 3), rip(at + 3, 0, v);
    put(at + 7, "\x48\x85\xdb\x0f\x84\x5a\x01\x00\x00\x48\x8d\xb3\x60\x03\x00\x00", 16);
}
static void kind(uint32_t at, uint32_t v) {
    put(at, "\x8b\x0d", 2), rip(at + 2, 0, v);
    put(at + 6, "\xb0\x01\x83\xf9\x01\x74\x56\x85\xc9\x0f\x85\x9f\x00\x00\x00\x80\xbf\x00\x02\x00\x00\x00", 22);
}

/* as ps4/agent/calib.c goes through it */
static calib_where look(const uint8_t *p, uint64_t size, uint64_t va, uint64_t piece) {
    calib_where w;
    memset(&w, 0, sizeof w);
    for (uint64_t at = 0; at < size; at += piece) {
        uint64_t n = size - at < piece + CALIB_SPAN ? size - at : piece + CALIB_SPAN;
        if (n >= CALIB_SPAN)
            calib_scan(&w, p + at, n, va + at);
    }
    return w;
}

int main(void) {
    /* look-alikes: the same gate without the head before it, a step compared with 3, another object's entity */
    gate(0x100, 0x500000, 0x500010, 0x500020), code[0x100] = 0x90;
    step(0x400, 0x500030), code[0x408] = 3;
    feed(0x600, 0x500040), code[0x600 + 19] = 0x61;
    calib_where w = look(code, SIZE, BASE, PIECE);
    CHECK(!calib_found(&w) && !w.head && !w.step && !w.feed && !w.kind, "a look-alike was taken");

    /* the real ones at every place around a piece's border */
    for (int d = -100; d <= 4; d++) {
        memset(code, 0xcc, sizeof code);
        gate((uint32_t)(PIECE + d), 0x2e2bf60, 0x2d383e1, 0x2d38654);
        step((uint32_t)(2 * PIECE + d), 0x2e2bf38);
        feed(0x300, 0x2e2d9d8), kind(0x500, 0x2a1b458);
        w = look(code, SIZE, BASE, PIECE);
        CHECK(calib_found(&w), "not found at %d", d);
        CHECK(w.head == 0x2e2bf60 && w.tracking == 0x2d383e1 && w.status == 0x2d38654, "at %d: head %llx tracking %llx status %llx", d,
              (unsigned long long)w.head, (unsigned long long)w.tracking, (unsigned long long)w.status);
        CHECK(w.step == 0x2e2bf38 && w.feed == 0x2e2d9d8 && w.kind == 0x2a1b458, "at %d: step %llx feed %llx kind %llx", d,
              (unsigned long long)w.step, (unsigned long long)w.feed, (unsigned long long)w.kind);
    }
    /* an address below the code (a negative distance), and the end of the code */
    memset(code, 0xcc, sizeof code);
    step(0x2000, 0x3ff000), gate(SIZE - CALIB_SPAN, 0x2e2bf60, 0x2d383e1, 0x2d38654);
    w = look(code, SIZE, BASE, PIECE);
    CHECK(w.step == 0x3ff000 && w.head == 0x2e2bf60, "below the code or at its end");
    /* code shorter than one look */
    w = look(code, CALIB_SPAN - 1, BASE, PIECE);
    CHECK(!calib_found(&w), "found in nothing");
    CHECK(!strcmp(calib_step_says(0), "no calibration running") && strstr(calib_step_says(4), "centre") && !strcmp(calib_step_says(9), "unknown"), "words");

    const char *real = getenv("BT_EBOOT");
    if (real) {
        FILE *f = fopen(real, "rb");
        CHECK(f != 0, "can't open %s", real);
        if (f) {
            fseek(f, 0, SEEK_END);
            long size = ftell(f);
            rewind(f);
            uint8_t *e = malloc((size_t)size);
            CHECK(fread(e, 1, (size_t)size, f) == (size_t)size, "short read");
            fclose(f);
            uint64_t ph;
            uint16_t n;
            memcpy(&ph, e + 32, 8), memcpy(&n, e + 56, 2);
            for (int i = 0; i < n; i++) {
                uint32_t t, fl;
                uint64_t off, va, fs;
                memcpy(&t, e + ph + 56 * (unsigned)i, 4), memcpy(&fl, e + ph + 56 * (unsigned)i + 4, 4);
                memcpy(&off, e + ph + 56 * (unsigned)i + 8, 8), memcpy(&va, e + ph + 56 * (unsigned)i + 16, 8), memcpy(&fs, e + ph + 56 * (unsigned)i + 32, 8);
                if (t != 1 || !(fl & 1))
                    continue;
                w = look(e + off, fs, va + BASE, 0x100000);
                printf("  %s: step 0x%llx tracking 0x%llx status 0x%llx head 0x%llx feed 0x%llx kind 0x%llx\n", real, (unsigned long long)w.step,
                       (unsigned long long)w.tracking, (unsigned long long)w.status, (unsigned long long)w.head, (unsigned long long)w.feed,
                       (unsigned long long)w.kind);
                CHECK(calib_found(&w) && w.feed && w.kind, "not all found in the real game");
            }
            free(e);
        }
    }
    printf("calib_watch: %d checks, %d failed\n", checks, bad);
    return bad != 0;
}
