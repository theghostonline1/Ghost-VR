/* SPDX-License-Identifier: GPL-3.0-or-later
 * ps4/agent/calib.c against a stand-in game: its code (the instructions that read the calibration's state) and its data in
 * one block of memory. What has to come out: one line when the state is found, a line for each change, nothing more while
 * it stays, no read of memory that went away, and nothing at all for another game. "front": the screen after the
 * calibration (1.10's instructions), read 20 times a second: a line when it or what its OPTIONS tap waits for changes and when
 * the game takes OPTIONS pressed, none while it stays. It is a copy beside two empty headers that stand for the agent's
 * (tests/run.sh makes them). */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint8_t u8;
typedef uint32_t u32;
typedef int32_t s32;
typedef uint64_t u64;

static struct { char title_id[16]; u64 hmd_open_us; } g_vr;
static u64 g_now = 1000000;
static u64 now_us(void) { return g_now; }
static char g_line[64][600];
static int g_lines;
static void say(const char *f, ...) {
    va_list v;
    va_start(v, f);
    vsnprintf(g_line[g_lines++ % 64], sizeof g_line[0], f, v);
    va_end(v);
}
#define LOG(...) say(__VA_ARGS__)
#define CALL_ORIG(type, name, ...) (((type)orig_##name)(__VA_ARGS__))

enum { CODE = 0x280000, DATA = 0x1000 };
static _Alignas(16) u8 mem[CODE + DATA];
static u8 heap[0x1000];      /* the game's objects: can go away */
static int heap_there = 1;
static int questions;
static s32 question_answer(const void *at, s32 flags, void *info, u64 size) {
    (void)flags;
    questions++;
    u64 a = (u64)at, *o = info;
    if (size != 0x48)
        return -1;
    if (a >= (u64)mem && a < (u64)mem + CODE)
        o[0] = (u64)mem, o[1] = (u64)mem + CODE, ((s32 *)o)[6] = 5;
    else if (a >= (u64)mem + CODE && a < (u64)mem + sizeof mem)
        o[0] = (u64)mem + CODE, o[1] = (u64)mem + sizeof mem, ((s32 *)o)[6] = 3;
    else if (heap_there && a >= (u64)heap && a < (u64)heap + sizeof heap)
        o[0] = (u64)heap, o[1] = (u64)heap + sizeof heap, ((s32 *)o)[6] = 3;
    else
        return (s32)0x8002000d;
    return 0;
}
static void *orig_sceKernelVirtualQuery = (void *)question_answer;

#define CODE_AT ((u64)mem)
#include "agent_calib.c"

static int bad, checks;
#define CHECK(x, ...) do { checks++; if (!(x)) { bad++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); puts(""); } } while (0)

static void put(u32 at, const char *b, unsigned n) { memcpy(mem + at, b, n); }
static void rip(u32 field, unsigned after, u32 target) {
    s32 d = (s32)(target - (field + 4 + after));
    memcpy(mem + field, &d, 4);
}
enum { V_HEAD = CODE + 0x100, V_TRACK = CODE + 0x120, V_STATUS = CODE + 0x130, V_STEP = CODE + 0x140, V_FEED = CODE + 0x150, V_KIND = CODE + 0x160 };
static void set32(u32 at, u32 v) { memcpy(mem + at, &v, 4); }
static const char *lastline(void) { return g_line[(g_lines - 1) % 64]; }
static void seconds(int n) {
    for (int i = 0; i < n * 10; i++)
        g_now += 100000, calib_tick();
}

static void hexput(u32 at, const char *h) {
    for (; h[0] && h[1]; h += 2, at++)
        sscanf(h, "%2hhx", &mem[at]);
}
static void setf(u8 *at, float v) { memcpy(at, &v, 4); }
static void looks(int n) { /* the screen is read 20 times a second */
    for (int i = 0; i < n; i++)
        g_now += 50000, calib_tick();
}
enum { V_FRONT = CODE + 0x200, V_SETTING = CODE + 0x210, V_OWNER = CODE + 0x220, V_ALLOW = CODE + 0x230, V_DONE = CODE + 0x240, V_LIST = CODE + 0x250 };

/* the game's GameInterface state, with only its instructions in the code */
static int front(void) {
    const u32 c = 0x1ffff8, t = 0x3000, gt = 0x4000, r = 0x5000;
    hexput(c, "48b80000803f0000803fc5f8100d1e20510048891d7f200001c5fa1105"), rip(c + 21, 0, V_FRONT);
    hexput(t, "c745c047da4835e887a31fff84c0740b41c7870803000000000000488d7db831f6c745b8d2efe04b4531ede863a31fff84c07435c4c17a108708030000"
              "c4c17a108f0c0300008a05f787000184c00f847e090000c5f82ec80f97c0803df287000100410f94c54120c5c5fa10458cc4c17a588708030000"
              "c4c17a118708030000418b871803000048"), rip(t + 93, 1, V_SETTING);
    hexput(gt, "4584ed0f84810100004183bf18030000070f85730100004180bffd020000000f8465010000e8f9a7d8ff84c00f8458010000488d3d4aadf500e8a5673300"
               "488b05fea0f5004885c0741280b82001000000752083b81c010000007517803d24edc00000488b0559adf5007407c60580aaf50001488d3d09adf500"
               "e854673300803d6daaf500010f85fe00000041c78718");
    rip(gt + 38, 0, r), rip(gt + 65, 0, V_OWNER), rip(gt + 94, 1, V_ALLOW), rip(gt + 110, 1, V_DONE);
    hexput(r, "554889e54157415641554154534883ec184c8b3d00000000488b3500000000b0014939f70f84"), rip(r + 20, 0, V_LIST), rip(r + 27, 0, V_LIST + 8);
    strcpy(g_vr.title_id, "CUSA11108"), g_vr.hmd_open_us = 1;
    looks(6);
    CHECK(g_lines >= 1 && strstr(g_line[0], "goes into this log") && !strstr(g_line[0], "the screen after it 0x0,"), "not found: %s", g_lines ? g_line[0] : "-");
    CHECK(g_lines == 2 && strstr(lastline(), "screen: no object"), "%d lines: %s", g_lines, lastline());

    /* the game plays (state 7), a tap would pause it */
    u8 *o = heap;
    u64 obj = (u64)o, owner = (u64)heap + 0x600;
    memcpy(mem + V_FRONT, &obj, 8);
    o[0x2fd] = 1, setf(o + 0x30c, 0.75f), setf(o + 0x308, 0.5f), memcpy(o + 0x318, &(u32){7}, 4), mem[V_ALLOW] = 1;
    int n = g_lines;
    looks(1);
    CHECK(g_lines == n + 1 && strstr(lastline(), "screen 7 (playing; the calibration screen goes on at a held Options); a quick OPTIONS tap (under 0.75 s) pauses: yes") &&
          strstr(lastline(), "bytes +0x2f8 00 00 00 00 00 01 00 00") && strstr(lastline(), "waiting list empty (0 bytes); 0.50 s"), "%s", lastline());
    /* time goes on and nothing else: no line */
    n = g_lines;
    for (int i = 0; i < 300; i++)
        setf(o + 0x308, 0.5f + 0.05f * (float)i), looks(1);
    CHECK(g_lines == n, "%d lines while it stays", g_lines - n);
    /* the game takes OPTIONS pressed: its time goes back to 0 */
    setf(o + 0x308, 0.011f), looks(1);
    CHECK(g_lines == n + 1 && strstr(lastline(), "the game took OPTIONS pressed") && strstr(lastline(), "0.01 s since"), "%s", lastline());
    /* what holds a tap, one at a time */
    memcpy(mem + V_OWNER, &owner, 8), heap[0x600 + 0x120] = 1, looks(1);
    CHECK(strstr(lastline(), "pauses: no, the object it waits for is busy") && strstr(lastline(), "object waited for there (busy 1, count 0)"), "%s", lastline());
    heap[0x600 + 0x120] = 0, looks(1);
    u64 list[2] = {(u64)heap + 0x900, (u64)heap + 0x910};
    memcpy(mem + V_LIST, list, 16), looks(1);
    CHECK(strstr(lastline(), "only if the game's waiting list empties") && strstr(lastline(), "not empty (16 bytes)"), "%s", lastline());
    memset(mem + V_LIST, 0, 16), o[0x2fd] = 0, looks(1);
    CHECK(strstr(lastline(), "doesn't allow a pause now") && strstr(lastline(), "bytes +0x2f8 00 00 00 00 00 00 00 00"), "%s", lastline());
    o[0x2fd] = 1, mem[V_SETTING] = 1, looks(1);
    CHECK(strstr(lastline(), "the game's own setting turns it off"), "%s", lastline());
    mem[V_SETTING] = 0, memcpy(o + 0x318, &(u32){5}, 4), mem[V_DONE] = 1, looks(1);
    CHECK(strstr(lastline(), "screen 5;") && strstr(lastline(), "not this screen") && strstr(lastline(), "done 1"), "%s", lastline());
    /* its object goes: nothing of it is read (the sanitizer and this) */
    heap_there = 0, looks(1);
    CHECK(strstr(lastline(), "its object can't be read"), "%s", lastline());
    memset(mem + V_FRONT, 0, 8), looks(1);
    CHECK(strstr(lastline(), "screen: no object"), "%s", lastline());
    /* and it never fills the log */
    heap_there = 1, memcpy(mem + V_FRONT, &obj, 8);
    for (int i = 0; i < 1000; i++)
        memcpy(o + 0x318, &(u32){(u32)i & 7}, 4), looks(1);
    CHECK(g_lines <= 201, "%d lines", g_lines);
    printf("calib (the screen after it): %d checks, %d failed\n", checks, bad);
    return bad != 0;
}

int main(int argc, char **argv) {
    memset(mem, 0xcc, CODE);
    if (argc > 1 && !strcmp(argv[1], "front"))
        return front();
    const u32 g = 0x1ffff0, s = 0x3000, f = 0x4000, k = 0x5000; /* the first across the border of two looks */
    put(g, "\x48\x8b\x0d", 3), rip(g + 3, 0, V_HEAD), put(g + 7, "\x48\x85\xc9\x0f\x84\xcb\x00\x00\x00", 9);
    put(g + 0x45, "\x80\x3d", 2), rip(g + 0x47, 1, V_TRACK), mem[g + 0x4b] = 0;
    put(g + 0x4c, "\x74\x5d\x8b\x05", 4), rip(g + 0x50, 0, V_STATUS), put(g + 0x54, "\x83\xc0\xfd\x83\xf8\x01\x77\x4d", 8);
    put(s, "\x8b\x05", 2), rip(s + 2, 0, V_STEP), put(s + 6, "\x83\xf8\x04\x0f\x85\xb2\x06\x00\x00\x49\x8b\x7f\x60\xe8", 14);
    put(f, "\x48\x8b\x1d", 3), rip(f + 3, 0, V_FEED), put(f + 7, "\x48\x85\xdb\x0f\x84\x5a\x01\x00\x00\x48\x8d\xb3\x60\x03\x00\x00", 16);
    put(k, "\x8b\x0d", 2), rip(k + 2, 0, V_KIND), put(k + 6, "\xb0\x01\x83\xf9\x01\x74\x56\x85\xc9\x0f\x85\x9f\x00\x00\x00\x80\xbf\x00\x02\x00\x00\x00", 22);

    strcpy(g_vr.title_id, argc > 1 ? "CUSA00001" : "CUSA11098");
    calib_tick();
    CHECK(!questions && !g_lines, "looked before the game opened the headset");
    g_vr.hmd_open_us = 1;
    if (argc > 1) { /* another game */
        seconds(5);
        CHECK(!questions && !g_lines, "another game was looked at");
        printf("calib (another game): %d checks, %d failed\n", checks, bad);
        return bad != 0;
    }
    for (int i = 0; i < 6; i++)
        calib_tick();
    CHECK(g_lines >= 1 && strstr(g_line[0], "goes into this log"), "not found: %s", g_lines ? g_line[0] : "-");

    /* nothing there yet: no head object, no scene */
    int n = g_lines;
    seconds(1);
    CHECK(g_lines == n + 1 || (n == 2 && g_lines == 2), "no first line");
    CHECK(strstr(lastline(), "step 0 (no calibration running)") && strstr(lastline(), "head object 0"), "%s", lastline());
    n = g_lines, seconds(50);
    CHECK(g_lines == n, "%d lines with no change", g_lines - n);

    /* the screen the players stand before: step 4, the head object there, no data from the headset */
    u64 ctl = (u64)heap, obj = (u64)heap + 0x40, scene = (u64)heap + 0x800;
    memcpy(heap, &obj, 8), memcpy(mem + V_HEAD, &ctl, 8), memcpy(mem + V_FEED, &scene, 8);
    set32(V_STEP, 4), set32(V_STATUS, 2);
    u32 sc[3] = {2, 2, 6};
    memcpy(heap + 0x800 + 0x2c0, sc, 12), heap[0x800 + 0x379] = 1;
    seconds(2);
    CHECK(g_lines == n + 1, "%d lines for one change", g_lines - n);
    CHECK(strstr(lastline(), "step 4 (waits for a tracked headset") && strstr(lastline(), "headset tracked 0, tracker 2") &&
          strstr(lastline(), "head object 1: data 0, good 0, good before 0") && strstr(lastline(), "camera picture 1: 2 2, square 6, shown 1; controllers 0"), "%s", lastline());
    /* it goes on */
    mem[V_TRACK] = 1, set32(V_STATUS, 4), set32(V_STEP, 0), set32(V_KIND, 1);
    heap[0x40 + 0x472] = 1, heap[0x40 + 0x473] = 1, heap[0x40 + 0x474] = 1;
    float t = 2.5f;
    memcpy(heap + 0x40 + 0x478, &t, 4);
    seconds(2);
    CHECK(strstr(lastline(), "headset tracked 1, tracker 4; head object 1: data 1, good 1, good before 1, for 2.5") && strstr(lastline(), "controllers 1"), "%s", lastline());
    /* only the time goes on: one line a minute */
    n = g_lines;
    for (int i = 0; i < 125; i++)
        t += 1.0f, memcpy(heap + 0x40 + 0x478, &t, 4), seconds(1);
    CHECK(g_lines == n + 2, "%d lines in 125 s without a change", g_lines - n);
    /* the game's objects are gone: their memory isn't read (the sanitizer and this) */
    heap_there = 0, seconds(2);
    CHECK(strstr(lastline(), "head object 0") && strstr(lastline(), "camera picture 0"), "%s", lastline());
    /* and it never fills the log */
    for (int i = 0; i < 1000; i++)
        set32(V_STEP, (u32)i & 3), seconds(1);
    CHECK(g_lines <= 201, "%d lines", g_lines);
    printf("calib: %d checks, %d failed\n", checks, bad);
    return bad != 0;
}
