/* SPDX-License-Identifier: GPL-3.0-or-later
 * calib_watch.h: the addresses of the calibration's state out of made-up code with the same instructions, across the
 * border of two pieces, with look-alikes beside them; the same for the game's GameInterface state and what its OPTIONS tap (a pause)
 * waits for (the bytes are 1.10's). With BT_EBOOT=<a decrypted eboot.bin of the game, 1.10 or 1.11> the real one is looked
 * through the way the agent does it. */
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

/* the GameInterface state, as 1.10 has it (its rip fields set by the callers) */
static uint8_t hexb(const char *h, uint8_t *out) {
    uint8_t n = 0;
    for (; h[0] && h[1]; h += 2)
        sscanf(h, "%2hhx", &out[n++]);
    return n;
}
static void ctor(uint32_t at, uint32_t front) {
    uint8_t b[64];
    put(at, (const char *)b, hexb("48b80000803f0000803fc5f8100d1e20510048891d7f200001c5fa1105", b));
    rip(at + 21, 0, front);
}
static const char *tick_hex = "c745c047da4835e887a31fff84c0740b41c7870803000000000000488d7db831f6c745b8d2efe04b4531ede863a31fff84c07435c4c17a108708030000"
                              "c4c17a108f0c0300008a05f787000184c00f847e090000c5f82ec80f97c0803df287000100410f94c54120c5c5fa10458cc4c17a588708030000"
                              "c4c17a118708030000418b871803000048";
static void tick(uint32_t at, uint32_t setting) {
    uint8_t b[160];
    put(at, (const char *)b, hexb(tick_hex, b));
    rip(at + 93, 1, setting);
}
static void gate2(uint32_t at, uint32_t ready, uint32_t owner, uint32_t allow, uint32_t done) {
    uint8_t b[160];
    put(at, (const char *)b, hexb("4584ed0f84810100004183bf18030000070f85730100004180bffd020000000f8465010000e8f9a7d8ff84c00f8458010000488d3d4aadf500e8a5673300"
                                  "488b05fea0f5004885c0741280b82001000000752083b81c010000007517803d24edc00000488b0559adf5007407c60580aaf50001488d3d09adf500"
                                  "e854673300803d6daaf500010f85fe00000041c78718", b));
    rip(at + 38, 0, ready), rip(at + 65, 0, owner), rip(at + 94, 1, allow), rip(at + 110, 1, done);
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

    /* the screen: look-alikes (another action, a state other than 7) first, then at every place around a piece's border */
    memset(code, 0xcc, sizeof code);
    tick(0x1000, 0x2e131d1), code[0x1000 + 3] = 0x48;
    gate2(0x2000, 0x41b95710, 0x2d65030, 0x2a19c74, 0x2d659e0), code[0x2000 + 16] = 6;
    ctor(0x3000, 0x2e130d8), code[0x3000 + 18] = 0x4c;
    w = look(code, SIZE, BASE, PIECE);
    CHECK(!w.screen && !w.done && !w.front, "a look-alike of the screen was taken");
    for (int d = -150; d <= 4; d++) {
        memset(code, 0xcc, sizeof code);
        ctor((uint32_t)(PIECE + d), 0x2e130d8);
        tick((uint32_t)(2 * PIECE + d), 0x2e131d1);
        gate2(0x200, BASE + 0x8000, 0x2d65030, 0x2a19c74, 0x2d659e0);
        w = look(code, SIZE, BASE, PIECE);
        CHECK(calib_front_found(&w) && !calib_found(&w), "the screen not found at %d", d);
        CHECK(w.front == 0x2e130d8 && w.timer == 0x308 && w.window == 0x30c && w.screen == 0x318 && w.setting == 0x2e131d1, "at %d: front %llx timer %x "
              "window %x screen %x setting %llx", d, (unsigned long long)w.front, w.timer, w.window, w.screen, (unsigned long long)w.setting);
        CHECK(w.tap == 0x2fd && w.ready == BASE + 0x8000 && w.owner == 0x2d65030 && w.busy == 0x120 && w.count == 0x11c && w.allow == 0x2a19c74 &&
              w.done == 0x2d659e0, "at %d: its tap", d);
    }
    /* the function asked next, and something else in its place */
    {
        uint8_t f[CALIB_READY + 4];
        uint64_t b = 0, e = 0;
        hexb("554889e54157415641554154534883ec184c8b3d282be601488b3529be2601b0014939f70f84", f);
        int32_t d1 = (int32_t)(0x2e01550 - (BASE + 0x1000 + 24)), d2 = (int32_t)(0x2e01558 - (BASE + 0x1000 + 31));
        memcpy(f + 20, &d1, 4), memcpy(f + 27, &d2, 4);
        CHECK(calib_ready_list(f, BASE + 0x1000, &b, &e) && b == 0x2e01550 && e == 0x2e01558, "its list: %llx %llx", (unsigned long long)b, (unsigned long long)e);
        f[33] = 0x39, f[34] = 0xc6;
        CHECK(!calib_ready_list(f, BASE + 0x1000, &b, &e), "another function's list taken");
    }
    /* what a tap does, by the game's checks in their order */
    calib_front fr = {7, 1, 0, 0, 1, 0, 0, 0, 0};
    CHECK(!strcmp(calib_tap_says(&fr), "yes"), "%s", calib_tap_says(&fr));
    fr.list = 1;
    CHECK(strstr(calib_tap_says(&fr), "waiting list empties"), "%s", calib_tap_says(&fr));
    fr.list = 0, fr.owner = 1, fr.count = 2;
    CHECK(strstr(calib_tap_says(&fr), "busy"), "%s", calib_tap_says(&fr));
    fr.done = 1;
    CHECK(!strcmp(calib_tap_says(&fr), "yes"), "done already set: %s", calib_tap_says(&fr));
    fr.done = 0, fr.owner = 0, fr.allow = 0;
    CHECK(strstr(calib_tap_says(&fr), "doesn't allow"), "%s", calib_tap_says(&fr));
    fr.allow = 1, fr.tap = 0;
    CHECK(strstr(calib_tap_says(&fr), "doesn't allow a pause"), "%s", calib_tap_says(&fr));
    fr.tap = 1, fr.setting = 1;
    CHECK(strstr(calib_tap_says(&fr), "setting"), "%s", calib_tap_says(&fr));
    fr.screen = 5;
    CHECK(!strcmp(calib_tap_says(&fr), "not this screen"), "%s", calib_tap_says(&fr));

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
                printf("  the screen 0x%llx (timer +0x%x, window +0x%x, screen +0x%x, tap +0x%x), setting 0x%llx, ready 0x%llx, owner 0x%llx "
                       "(+0x%x, +0x%x), allow 0x%llx, done 0x%llx\n", (unsigned long long)w.front, w.timer, w.window, w.screen, w.tap,
                       (unsigned long long)w.setting, (unsigned long long)w.ready, (unsigned long long)w.owner, w.busy, w.count,
                       (unsigned long long)w.allow, (unsigned long long)w.done);
                CHECK(calib_front_found(&w) && w.front == BASE + 0x2e130d8 && w.timer == 0x308 && w.window == 0x30c && w.screen == 0x318 &&
                      w.tap == 0x2fd && w.setting == BASE + 0x2e131d1 && w.owner == BASE + 0x2d65030 && w.busy == 0x120 && w.count == 0x11c &&
                      w.allow == BASE + 0x2a19c74 && w.done == BASE + 0x2d659e0, "the screen not as read by hand in the real game");
                uint64_t b = 0, en = 0;
                CHECK(w.ready >= va + BASE && w.ready + CALIB_READY <= va + BASE + fs &&
                      calib_ready_list(e + off + (w.ready - va - BASE), w.ready, &b, &en), "the function asked next isn't the one read by hand");
                printf("  its waiting list 0x%llx..0x%llx\n", (unsigned long long)b, (unsigned long long)en);
                CHECK(b == BASE + 0x2e01550 && en == BASE + 0x2e01558, "its list not as read by hand");
            }
            free(e);
        }
    }
    printf("calib_watch: %d checks, %d failed\n", checks, bad);
    return bad != 0;
}
