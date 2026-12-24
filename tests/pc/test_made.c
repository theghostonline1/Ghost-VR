/*
 * Made pictures (xr_made.c, shaders/made.comp) on the Mac's GPU.
 *
 *   test_made files <w> <h>    for judging recordings: reads lines "olderL newerL olderR newerR m t outL outR" (raw RGBA8
 *                              pictures of w/2 x h/2, one an eye) from stdin and writes what it makes; prints the GPU time
 *   test_made scenes <w> <h> [tenbit]   made pictures against the exact answer; a cut is seen
 *   test_made live <dir> <hz> [turbo|turns]  a whole session with a game of its own, every refresh looked at; dir: its vr.ini's
 *   test_made bench <w> <h>    the GPU's time for a pair, the older picture already taken in (as while playing)
 *   test_made short <dir> -     Frame generation 2x on a console without room for its buffers (707): the log says which
 *                              memory was short, the performance view says "off: memory", the game plays on without them
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <unistd.h>
#define main layers_main /* the Vulkan half of test_layers.c */
#include "test_layers.c"
#undef main

#define pthread_create exact_thread /* it has a headset's beat to keep */
#include "../../pc/ps5xr/runtime/src/xr_frames.c" /* its turn grid is tested too */
#undef pthread_create

static ps5xr_instance inst_;
static ps5xr_session ses_;
typedef struct { VkBuffer b; VkDeviceMemory m; uint8_t *p; } mbuf;
static mbuf shots[2 + MADE_MAX];

static mbuf host_buffer(VkDeviceSize size)
{
    mbuf b;
    VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = size;
    bi.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    VK(vkCreateBuffer(vkd, &bi, NULL, &b.b));
    VkMemoryRequirements mr;
    vkGetBufferMemoryRequirements(vkd, b.b, &mr);
    VkMemoryAllocateInfo ma = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ma.allocationSize = mr.size;
    ma.memoryTypeIndex = mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VK(vkAllocateMemory(vkd, &ma, NULL, &b.m));
    VK(vkBindBufferMemory(vkd, b.b, b.m, 0));
    void *p;
    VK(vkMapMemory(vkd, b.m, 0, VK_WHOLE_SIZE, 0, &p));
    b.p = p;
    return b;
}

static void start(uint32_t w, uint32_t h)
{
    vk_init();
    uint32_t n = 1;
    VkPhysicalDevice phys;
    vkEnumeratePhysicalDevices(vki, &n, &phys);
    vk_device(phys);
    inst_.vk_gipa = vkGetInstanceProcAddr;
    ses_.inst = &inst_;
    ses_.eye_w = w, ses_.eye_h = h;
    const XrGraphicsBindingVulkanKHR b = {XR_TYPE_GRAPHICS_BINDING_VULKAN_KHR, NULL, vki, vkp, vkd, qfam, 0};
    XR(vk_session_init(&ses_, &b));
    for (int i = 0; i < 2 + MADE_MAX; i++)
        shots[i] = host_buffer((VkDeviceSize)w * h * 8);
}

/* the made pictures of shots[0] -> shots[1] into shots[2..]; the GPU's time in ms */
static double make(made_job *j)
{
    static VkQueryPool q;
    static double ns;
    if (!q) {
        VkQueryPoolCreateInfo qi = {VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
        qi.queryCount = 2;
        VK(vkCreateQueryPool(vkd, &qi, NULL, &q));
        VkPhysicalDeviceProperties pp;
        vkGetPhysicalDeviceProperties(vkp, &pp);
        ns = (double)pp.limits.timestampPeriod;
    }
    j->older = shots[0].b, j->newer = shots[1].b;
    for (int i = 0; i < j->count; i++)
        j->out[i] = shots[2 + i].b;
    VkCommandBuffer cb = ses_.cmd[0];
    vkResetCommandBuffer(cb, 0);
    VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    vkBeginCommandBuffer(cb, &bi);
    vkCmdResetQueryPool(cb, q, 0, 2);
    vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, q, 0);
    made_record(&ses_, cb, j);
    vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, q, 1);
    VK(vkEndCommandBuffer(cb));
    VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cb;
    VK(vkQueueSubmit(vkq, 1, &si, VK_NULL_HANDLE));
    VK(vkQueueWaitIdle(vkq));
    uint64_t t[2] = {0, 0};
    vkGetQueryPoolResults(vkd, q, 0, 2, sizeof t, t, 8, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT);
    return (double)(t[1] - t[0]) * ns / 1e6;
}

/* Recordings are half the size of a headset's picture: w/2 x h/2 in the files, twice that here and back. */
static void eye_in(mbuf *b, int e, const char *path, uint32_t w, uint32_t h)
{
    const int fw = (int)w / 2, fh = (int)h / 2;
    static uint8_t *px;
    static float *mid;
    if (!px)
        px = malloc((size_t)fw * (size_t)fh * 4), mid = malloc((size_t)w * (size_t)fh * 12);
    FILE *f = fopen(path, "rb");
    if (!f || fread(px, 4, (size_t)fw * (size_t)fh, f) != (size_t)fw * (size_t)fh) {
        printf("FAIL: %s\n", path);
        exit(1);
    }
    fclose(f);
    static const float k[2][4] = {{-0.0234375f, 0.2265625f, 0.8671875f, -0.0703125f}, {-0.0703125f, 0.8671875f, 0.2265625f, -0.0234375f}};
#define C_(v, n) ((v) < 0 ? 0 : (v) >= (n) ? (n) - 1 : (v))
    for (int y = 0; y < fh; y++)
        for (int x = 0; x < (int)w; x++)
            for (int c = 0; c < 3; c++) {
                float v = 0;
                const int at = (x >> 1) - ((x & 1) ? 1 : 2);
                for (int i = 0; i < 4; i++)
                    v += k[x & 1][i] * px[((size_t)y * (size_t)fw + (size_t)C_(at + i, fw)) * 4 + (size_t)c];
                mid[((size_t)y * w + (size_t)x) * 3 + (size_t)c] = v;
            }
    for (int y = 0; y < (int)h; y++)
        for (int x = 0; x < (int)w; x++) {
            uint8_t *o = b->p + (((size_t)y * 2 + (size_t)e) * w + (size_t)x) * 4;
            for (int c = 0; c < 3; c++) {
                float v = 0.5f;
                const int at = (y >> 1) - ((y & 1) ? 1 : 2);
                for (int i = 0; i < 4; i++)
                    v += k[y & 1][i] * mid[((size_t)C_(at + i, fh) * w + (size_t)x) * 3 + (size_t)c];
                o[c] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
            }
            o[3] = 255;
        }
}
static void eye_out(const mbuf *b, int e, const char *path, uint32_t w, uint32_t h)
{
    FILE *f = fopen(path, "wb");
    for (uint32_t y = 0; y + 1 < h; y += 2) {
        const uint8_t *a = b->p + ((size_t)y * 2 + (size_t)e) * w * 4, *d = a + (size_t)w * 8;
        for (uint32_t x = 0; x + 1 < w; x += 2) {
            uint8_t o[4];
            for (uint32_t c = 0; c < 4; c++)
                o[c] = (uint8_t)((a[x * 4 + c] + a[x * 4 + 4 + c] + d[x * 4 + c] + d[x * 4 + 4 + c] + 2) / 4);
            fwrite(o, 4, 1, f);
        }
    }
    fclose(f);
}

/* -- scenes with an exact answer ------------------------------------------------------------------------------------ */
#include "../made_scenes.h"
/* The scene at time t, drawn for the head as it was at time q; the two eyes may have been drawn at their own times. */
static void paint2(mbuf *b, int what, const float t[2], const float q[2], uint32_t w, uint32_t h)
{
    for (int e = 0; e < 2; e++) {
        const scene sc = scene_at(what, t[e], q[e]);
        const warp_axis *wx = &ses_.warp[e][0], *wy = &ses_.warp[e][1];
        float *tx = malloc(sizeof(float) * (w + h)), *ty = tx + w;
        for (uint32_t x = 0; x < w; x++)
            tx[x] = (float)warp_u_of_w(wx, (x + 0.5) / w) * (wx->lo + wx->hi) - wx->lo;
        for (uint32_t y = 0; y < h; y++)
            ty[y] = wy->lo - (float)warp_u_of_w(wy, (y + 0.5) / h) * (wy->lo + wy->hi);
        for (uint32_t y = 0; y < h; y++)
            for (uint32_t x = 0; x < w; x++) {
                const float d[3] = {tx[x], ty[y], -1};
                float c[3];
                scene_colour(&sc, d, c);
                const float top = ses_.tenbit ? 1023.0f : 255.0f;
                const uint32_t r = (uint32_t)(c[0] * top + 0.5f), g = (uint32_t)(c[1] * top + 0.5f), bl = (uint32_t)(c[2] * top + 0.5f);
                ((uint32_t *)(void *)b->p)[((size_t)y * 2 + (size_t)e) * w + x] = ses_.tenbit ? r | g << 10 | bl << 20 | 3u << 30 : r | g << 8 | bl << 16 | 0xffu << 24;
            }
        free(tx);
    }
}
static void paint(mbuf *b, int what, float t, float q, uint32_t w, uint32_t h)
{
    paint2(b, what, (float[2]){t, t}, (float[2]){q, q}, w, h);
}
static void channels(uint32_t v, float c[3])
{
    for (int i = 0; i < 3; i++)
        c[i] = ses_.tenbit ? (float)((v >> (10 * i)) & 1023) / 1023.0f : (float)((v >> (8 * i)) & 255) / 255.0f;
}
/* PSNR over both eyes (or one of them), the outer tenth left out; box: only where the score hangs (head degrees, near the middle) */
static int only_eye = -1;
static double alike(const mbuf *a, const mbuf *b, uint32_t w, uint32_t h, int box)
{
    double e = 0, n = 0;
    for (uint32_t y = h / 10; y < h * 9 / 10; y++)
        for (uint32_t x = w / 10; x < 2 * w - w / 10; x++) {
            const uint32_t ex = x % w;
            if ((only_eye >= 0 && x / w != (uint32_t)only_eye) || ex < w / 10 || ex >= w * 9 / 10 || (box && !(y > h * 37 / 100 && y < h * 48 / 100 && ex > w * 40 / 100 && ex < w * 70 / 100)))
                continue;
            float p[3], q[3];
            channels(((const uint32_t *)(const void *)a->p)[(size_t)y * 2 * w + x], p);
            channels(((const uint32_t *)(const void *)b->p)[(size_t)y * 2 * w + x], q);
            for (int i = 0; i < 3; i++)
                e += (double)(p[i] - q[i]) * (double)(p[i] - q[i]);
            n += 3;
        }
    return -10 * log10(e / n + 1e-12);
}

/* A game that draws its eyes in turns: one had its pictures at 0 and 1, the other half a frame later. Both made pictures
 * of such a frame show one moment in both eyes, seen from the head as it was last. */
static uint32_t id_ = 1;
static void by_turns(uint32_t w, uint32_t h, mbuf *truth)
{
    static const struct { const char *name; int what, last; float part, atleast; } c[] = {
        {"half of it, right drawn last", BOTH_, 1, 0.5f, 30}, {"all of it", BOTH_, 1, 1, 30}, {"all of it, left drawn last", BOTH_, 0, 1, 30},
        {"the head turns", TURNS, 1, 1, 34}, {"a ball flies", MOVES, 1, 1, 33}, {"half of that", MOVES, 1, 0.5f, 33},
    };
    for (size_t i = 0; i < sizeof c / sizeof *c; i++) {
        const int l = c[i].last;
        eye_turns tt = {.mode = ET_PAIR, .last = l, .lag = 0.5f};
        float t0[2], t1[2], own[2][4], was[2][4], now[2][4], tan[2][4], at[2];
        t0[!l] = 0, t0[l] = 0.5f, t1[!l] = 1, t1[l] = 1.5f;
        paint2(&shots[0], c[i].what, t0, t0, w, h);
        paint2(&shots[1], c[i].what, t1, t1, w, h);
        paint2(truth, c[i].what, (float[2]){c[i].part, c[i].part}, (float[2]){1.5f, 1.5f}, w, h);
        for (int e = 0; e < 2; e++) {
            head_quat(c[i].what, t0[e], was[e]);
            head_quat(c[i].what, t1[e], own[e]);
            head_quat(c[i].what, 1.5f, now[e]);
            for (int a = 0; a < 2; a++)
                tan[e][a * 2] = ses_.warp[e][a].lo, tan[e][a * 2 + 1] = ses_.warp[e][a].hi;
        }
        et_times(&tt, c[i].part, at);
        made_job j = {.older_id = id_, .newer_id = id_ + 1, .m = 0.5f, .count = 1, .t = {{at[0], at[1]}}};
        j.turn = turn_grids(&ses_, F.turn, was, own, tan, tan) > 0.5f ? F.turn : NULL;
        j.seen = turn_grids(&ses_, F.seen, own, now, tan, tan) > 0.5f ? F.seen : NULL;
        id_ += 2;
        make(&j);
        const turn_found f = made_read(&ses_);
        double got[2], was_[2];
        for (int e = 0; e < 2; e++)
            only_eye = e, got[e] = alike(&shots[2], truth, w, h, 0), was_[e] = alike(&shots[1], truth, w, h, 0);
        only_eye = -1;
        printf("  in turns: %-30s left %.1f dB at %.2f, right %.1f dB at %.2f (the newest: %.1f, %.1f)\n", c[i].name, got[0], (double)at[0],
               got[1], (double)at[1], was_[0], was_[1]);
        CHECK(got[0] >= (double)c[i].atleast && got[1] >= (double)c[i].atleast, "in turns, %s: %.1f and %.1f dB", c[i].name, got[0], got[1]);
        CHECK(!turn_is_cut(&f), "in turns, %s: taken for a cut", c[i].name);
    }
}

static int scenes(uint32_t w, uint32_t h)
{
    mbuf truth = host_buffer((VkDeviceSize)w * h * 8);
    static const struct { const char *name; int what; float m, t, atleast, again; int box; } c[] = {
        {"nothing moves", STILL, 0.5f, 0.5f, 45, 99, 0},
        {"the head turns", TURNS, 0.5f, 0.5f, 34, 28, 0},
        {"a ball flies", MOVES, 0.5f, 0.5f, 34, 28, 0},
        {"a third of the way", MOVES, 0.5f, 1 / 3.0f, 33, 28, 0},
        {"all of it", BOTH_, 0.5f, 0.5f, 30, 28, 0},
        {"a score at the head", SCORE, 0.5f, 0.5f, 22, 20, 1},
        {"ahead: the head turns", TURNS, 1, 1.5f, 34, 28, 0},
        {"ahead: a ball flies", MOVES, 1, 1.5f, 31, 28, 0},
        {"ahead: all of it", BOTH_, 1, 1.5f, 28, 28, 0},
    };
    for (size_t i = 0; i < sizeof c / sizeof *c; i++) {
        paint(&shots[0], c[i].what, 0, 0, w, h);
        paint(&shots[1], c[i].what, 1, 1, w, h);
        paint(&truth, c[i].what, c[i].t, 1, w, h);
        float was[2][4], now[2][4], tan[2][4];
        for (int e = 0; e < 2; e++) {
            head_quat(c[i].what, 0, was[e]);
            head_quat(c[i].what, 1, now[e]);
            for (int a = 0; a < 2; a++)
                tan[e][a * 2] = ses_.warp[e][a].lo, tan[e][a * 2 + 1] = ses_.warp[e][a].hi;
        }
        const float far = turn_grids(&ses_, F.turn, was, now, tan, tan);
        made_job j = {.older_id = id_, .newer_id = id_ + 1, .m = c[i].m, .count = 1, .t = {{c[i].t, c[i].t}}, .turn = far > 0.5f ? F.turn : NULL};
        id_ += 2;
        make(&j);
        const turn_found f = made_read(&ses_);
        const double got = alike(&shots[2], &truth, w, h, c[i].box), was_ = alike(&shots[1], &truth, w, h, c[i].box);
        printf("  %-24s %.1f dB (the newer again: %.1f), lost %.1f%%, wrong %.1f%%, turned %.0f px\n", c[i].name, got, was_, 100.0 * f.lost / f.cells, 100.0 * f.wrong / (f.seen ? f.seen : 1), (double)far);
        CHECK(got >= (double)c[i].atleast, "%s: %.1f dB", c[i].name, got);
        CHECK(!turn_is_cut(&f), "%s: taken for a cut", c[i].name);
    }
    by_turns(w, h, &truth);
    /* another place */
    paint(&shots[0], STILL, 0, 0, w, h);
    paint(&shots[1], OTHER, 1, 1, w, h);
    made_job j = {.older_id = id_, .newer_id = id_ + 1, .m = 0.5f, .count = 1, .t = {{0.5f, 0.5f}}};
    make(&j);
    const turn_found f = made_read(&ses_);
    printf("  a cut: lost %.1f%%, wrong %.1f%%\n", 100.0 * f.lost / f.cells, 100.0 * f.wrong / f.seen);
    CHECK(turn_is_cut(&f), "a cut wasn't seen");
    return failures;
}

/* -- a game that plays ------------------------------------------------------------------------------------------------
 * A whole session on a headset that keeps its beat: the game draws a bright disc where it is at the time it is told,
 * and every refresh has to show it where it is at that refresh, made pictures and the game's own alike. */
enum { GAME_W = 640, GAME_H = 660, SEEN = 4096 };
static struct { uint64_t at; float x, x_later, right; int again, buf; } seen_[SEEN];
static volatile int nseen;
static uint32_t live_w, live_h;

static float disc_at(double us) /* across the left eye and back, 0..1 of its width: 12 % of the picture in a tenth of a second */
{
    const double s = fmod(us / 1e6 * 0.6, 1.0);
    return (float)(0.3 + 0.4 * (s < 0.5 ? s * 2 : 2 - s * 2));
}
static float disc_in(int buf, uint32_t eye) /* where a finished picture shows it: the middle of what is bright there */
{
    const uint32_t *p = g_null.buffers[buf];
    double sum = 0, n = 0;
    for (uint32_t y = live_h / 2 - 12; y < live_h / 2 + 12; y += 4)
        for (uint32_t x = 0; x < live_w; x++) {
            const uint32_t r = p[((size_t)y * 2 + eye) * live_w + x] & 255;
            if (r > 150)
                sum += (double)(r - 150) * (x + 0.5), n += r - 150;
        }
    return n > 0 ? (float)(sum / n / live_w) : -1;
}
static void on_shown(int buf, uint64_t display_us, int again)
{
    const int i = nseen;
    if (buf < 0 || i >= SEEN)
        return;
    const float x = disc_in(buf, 0);
    if (i) /* the one before was still itself when its time was over */
        seen_[i - 1].x_later = seen_[i - 1].buf == buf ? x : disc_in(seen_[i - 1].buf, 0);
    seen_[i].at = display_us, seen_[i].x = x, seen_[i].again = again, seen_[i].buf = buf, seen_[i].right = disc_in(buf, 1);
    nseen = i + 1;
}

static void settings(const char *dir, const char *lines)
{
    char a[600], b[600];
    snprintf(a, sizeof a, "%s/vr.ini.part", dir), snprintf(b, sizeof b, "%s/vr.ini", dir);
    FILE *f = fopen(a, "w");
    fputs(lines, f);
    fclose(f);
    rename(a, b);
}

/* A game's GPU work as games send it: queued, nobody waits for it. Both eyes' picture, then `gpu_us` of filling. */
enum { RING = 8, LOAD_MB = 16 };
static void game_gpu(VkImage img, const uint8_t *px, double gpu_us)
{
    static struct { VkCommandBuffer cb; VkFence f; mbuf b; } ring[RING];
    static VkBuffer load;
    static VkQueryPool q;
    static double fill_us; /* one fill */
    static unsigned n;
    if (!load) {
        for (int i = 0; i < RING; i++) {
            const VkCommandBufferAllocateInfo ai = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, NULL, pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
            const VkFenceCreateInfo fi = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, NULL, VK_FENCE_CREATE_SIGNALED_BIT};
            VK(vkAllocateCommandBuffers(vkd, &ai, &ring[i].cb));
            VK(vkCreateFence(vkd, &fi, NULL, &ring[i].f));
            VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
            bi.size = GAME_W * GAME_H * 4, bi.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
            VK(vkCreateBuffer(vkd, &bi, NULL, &ring[i].b.b));
            VkMemoryRequirements mr;
            vkGetBufferMemoryRequirements(vkd, ring[i].b.b, &mr);
            VkMemoryAllocateInfo ma = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, mr.size,
                                       mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)};
            VK(vkAllocateMemory(vkd, &ma, NULL, &ring[i].b.m));
            VK(vkBindBufferMemory(vkd, ring[i].b.b, ring[i].b.m, 0));
            VK(vkMapMemory(vkd, ring[i].b.m, 0, VK_WHOLE_SIZE, 0, (void **)&ring[i].b.p));
        }
        VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bi.size = LOAD_MB << 20, bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        VK(vkCreateBuffer(vkd, &bi, NULL, &load));
        VkMemoryRequirements mr;
        vkGetBufferMemoryRequirements(vkd, load, &mr);
        VkMemoryAllocateInfo ma = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, mr.size, mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)};
        VkDeviceMemory m;
        VK(vkAllocateMemory(vkd, &ma, NULL, &m));
        VK(vkBindBufferMemory(vkd, load, m, 0));
        VkQueryPoolCreateInfo qi = {VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        qi.queryType = VK_QUERY_TYPE_TIMESTAMP, qi.queryCount = 2 * RING;
        VK(vkCreateQueryPool(vkd, &qi, NULL, &q));
    }
    const unsigned i = n++ % RING;
    VK(vkWaitForFences(vkd, 1, &ring[i].f, VK_TRUE, 1000000000ull));
    uint64_t t[2];
    static int fills[RING];
    if (n > RING && fills[i] && vkGetQueryPoolResults(vkd, q, i * 2, 2, sizeof t, t, sizeof t[0], VK_QUERY_RESULT_64_BIT) == VK_SUCCESS && t[1] > t[0]) {
        VkPhysicalDeviceProperties pp;
        vkGetPhysicalDeviceProperties(vkp, &pp);
        const double us = (double)(t[1] - t[0]) * (double)pp.limits.timestampPeriod / 1e3 / fills[i];
        fill_us = fill_us ? fill_us * 0.8 + us * 0.2 : us;
    }
    VK(vkResetFences(vkd, 1, &ring[i].f));
    memcpy(ring[i].b.p, px, GAME_W * GAME_H * 4);
    VkCommandBuffer cb = ring[i].cb;
    vkResetCommandBuffer(cb, 0);
    const VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    vkBeginCommandBuffer(cb, &bi);
    VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    b.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = img;
    b.subresourceRange = (VkImageSubresourceRange){VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 2};
    if (img)
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &b);
    vkCmdResetQueryPool(cb, q, i * 2, 2);
    vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, q, i * 2);
    fills[i] = gpu_us > 0 ? (int)lround(gpu_us / (fill_us ? fill_us : 1000)) : 0;
    fills[i] = gpu_us > 0 && fills[i] < 1 ? 1 : fills[i] > 64 ? 64 : fills[i];
    for (int k = 0; k < fills[i]; k++) {
        vkCmdFillBuffer(cb, load, 0, VK_WHOLE_SIZE, n);
        const VkMemoryBarrier mb = {VK_STRUCTURE_TYPE_MEMORY_BARRIER, NULL, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT};
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
    }
    vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, q, i * 2 + 1);
    for (uint32_t l = 0; l < 2 && img; l++) { /* the picture last: shown too early, it would be the one before */
        VkBufferImageCopy c = {0};
        c.imageSubresource = (VkImageSubresourceLayers){VK_IMAGE_ASPECT_COLOR_BIT, 0, l, 1};
        c.imageExtent = (VkExtent3D){GAME_W, GAME_H, 1};
        vkCmdCopyBufferToImage(cb, ring[i].b.b, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
    }
    b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, b.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, b.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    if (img)
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL, 1, &b);
    vkEndCommandBuffer(cb);
    VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1, si.pCommandBuffers = &cb;
    VK(vkQueueSubmit(vkq, 1, &si, ring[i].f));
}

static uint8_t *back_;
static double load_us; /* the game's GPU work a frame */
static bool load_first; /* sent before the game's own work, not after it */
static const uint8_t *game_picture(double at_us) /* the disc where it is then */
{
    static uint8_t *px;
    if (!px)
        px = malloc(GAME_W * GAME_H * 4);
    memcpy(px, back_, GAME_W * GAME_H * 4);
    const float cx = disc_at(at_us) * GAME_W, cy = GAME_H / 2.0f, r = 24;
    for (int y = (int)(cy - r) - 1; y <= (int)(cy + r) + 1; y++)
        for (int x = (int)(cx - r) - 1; x <= (int)(cx + r) + 1; x++) {
            const float d = r + 0.5f - sqrtf((x + 0.5f - cx) * (x + 0.5f - cx) + (y + 0.5f - cy) * (y + 0.5f - cy));
            const float k = d < 0 ? 0 : d > 1 ? 1 : d;
            uint8_t *o = px + ((size_t)y * GAME_W + (size_t)x) * 4;
            for (int c = 0; c < 3; c++)
                o[c] = (uint8_t)(o[c] + (250 - o[c]) * k);
        }
    return px;
}
static void end_frame_of(swapchain *const eye[2], const uint32_t layer[2], const XrView *const view[2])
{
    layer_proj = (XrCompositionLayerProjection){XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    layer_proj.space = stage_space;
    layer_proj.viewCount = 2;
    layer_proj.views = pv;
    for (int e = 0; e < 2; e++) {
        pv[e] = (XrCompositionLayerProjectionView){XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW};
        pv[e].pose = view[e]->pose;
        pv[e].fov = view[e]->fov;
        pv[e].subImage = whole(eye[e], layer[e]);
    }
    const XrCompositionLayerBaseHeader *const ls[1] = {(const XrCompositionLayerBaseHeader *)&layer_proj};
    XrFrameEndInfo ei = {XR_TYPE_FRAME_END_INFO};
    ei.displayTime = frame_time;
    ei.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    ei.layerCount = 1;
    ei.layers = ls;
    XR(xrEndFrame(ss, &ei));
}

/* One eye at a time, as UEVR's Alternating and REFramework's Use AFR do it (ET_PAIR: an OpenXR frame for every two ticks of
 * the game, a swapchain an eye) and as others do it (ET_EACH: a frame a tick, the other eye's old picture again). A tick
 * takes work_us; the eye drawn first shows the game a tick earlier than the other. both: as a game that draws both eyes at
 * once, in two swapchains all the same, does it. */
static swapchain eye_sc[2];
static int turns_kind; /* 0: the game isn't one of those */
static bool turns_at_once;
static void tick(int e, double at_us, unsigned work_us)
{
    const uint64_t in = psvr2_now_us();
    swapchain *sc = &eye_sc[e];
    uint32_t idx;
    XR(xrAcquireSwapchainImage(sc->h, NULL, &idx));
    XrSwapchainImageWaitInfo wi = {XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    wi.timeout = XR_INFINITE_DURATION;
    XR(xrWaitSwapchainImage(sc->h, &wi));
    const uint8_t *px = game_picture(at_us);
    const uint64_t spent = psvr2_now_us() - in;
    if (spent < work_us)
        usleep((unsigned)(work_us - spent));
    game_gpu(sc->img[idx], px, 0);
    XrSwapchainImageReleaseInfo ri = {XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    XR(xrReleaseSwapchainImage(sc->h, &ri));
}
static void play_turns(unsigned work_us)
{
    static XrView of[2];
    static int e;
    begin(stage_space);
    const double t = (double)frame_time / 1e3;
    if (turns_at_once) {
        tick(0, t, work_us), tick(1, t, 0);
        of[0] = views_in[0], of[1] = views_in[1];
    } else if (turns_kind == ET_PAIR) {
        tick(0, t - work_us, work_us), tick(1, t, work_us);
        of[0] = views_in[0], of[1] = views_in[1];
    } else {
        static bool two;
        if (!two) /* the first frame has no old picture for the other eye */
            tick(!e, t, 0), of[!e] = views_in[!e], two = true;
        tick(e, t, work_us);
        of[e] = views_in[e];
        e = !e;
    }
    end_frame_of((swapchain *const[2]){&eye_sc[0], &eye_sc[1]}, (const uint32_t[2]){0, 0}, (const XrView *const[2]){&of[0], &of[1]});
}

static double lead_us; /* how long before its refresh a frame of the game's starts: summed */
static int leads;
static void play_frame(swapchain *sc, unsigned work_us, int turn)
{
    if (turns_kind || turns_at_once) {
        play_turns(work_us);
        return;
    }
    begin(stage_space);
    const uint64_t in = psvr2_now_us();
    lead_us += (double)frame_time / 1e3 - (double)in, leads++;
    if (turn)
        frames_cut();
    uint32_t idx;
    XR(xrAcquireSwapchainImage(sc->h, NULL, &idx));
    XrSwapchainImageWaitInfo wi = {XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    wi.timeout = XR_INFINITE_DURATION;
    XR(xrWaitSwapchainImage(sc->h, &wi));
    const uint8_t *px = game_picture((double)frame_time / 1e3);
    if (load_first)
        game_gpu(VK_NULL_HANDLE, px, load_us);
    const uint64_t spent = psvr2_now_us() - in;
    if (spent < work_us)
        usleep((unsigned)(work_us - spent));
    game_gpu(sc->img[idx], px, load_first ? 0 : load_us);
    XrSwapchainImageReleaseInfo ri = {XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    XR(xrReleaseSwapchainImage(sc->h, &ri));
    end_frame_of((swapchain *const[2]){sc, sc}, (const uint32_t[2]){0, 1}, (const XrView *const[2]){&views_in[0], &views_in[1]});
}

typedef struct { double real, made, again, off, worst, torn, apart, behind, lead; } played;
/* Plays `settle` seconds, then `secs` that count: pictures a second of each kind, and how far off the disc was (its mean
 * and worst tenth, in parts of the picture's width). */
static played play(swapchain *sc, double settle, double secs, unsigned work_us)
{
    uint64_t t0 = psvr2_now_us();
    while (psvr2_now_us() - t0 < (uint64_t)(settle * 1e6))
        play_frame(sc, work_us, 0);
    frames_count a, b;
    frames_counts(&a);
    nseen = 0, lead_us = leads = 0;
    g_null.shown = on_shown;
    t0 = psvr2_now_us();
    while (psvr2_now_us() - t0 < (uint64_t)(secs * 1e6))
        play_frame(sc, work_us, 0);
    g_null.shown = NULL;
    const double t = (double)(psvr2_now_us() - t0) / 1e6;
    frames_counts(&b);
    played p = {(double)(b.real - a.real) / t, (double)(b.made - a.made) / t, (double)(b.again - a.again) / t, 0, 0, 0, 0, 0};
    p.lead = leads ? lead_us / leads : 0;
    int n = 0, over = 0;
    if (turns_kind || turns_at_once) { /* how far behind the pictures are, all by the same */
        double least = 1e9;
        for (int d = 0; d < 80000; d += 250) {
            double sum = 0;
            for (int i = 0; i + 1 < nseen; i++)
                sum += fabs((double)seen_[i].x - (double)disc_at((double)seen_[i].at - d));
            if (sum < least)
                least = sum, p.behind = d;
        }
    }
    for (int i = 0; i + 1 < nseen; i++) {
        const double off = fabs((double)seen_[i].x - (double)disc_at((double)seen_[i].at - p.behind));
        p.apart += fabs((double)seen_[i].x - (double)seen_[i].right);
        p.off += off, n++;
        over += off > 0.004;
        p.torn += fabsf(seen_[i].x - seen_[i].x_later) > 1e-5f;
    }
    p.off /= n ? n : 1, p.apart /= n ? n : 1;
    p.worst = n ? (double)over / n : 1;
    return p;
}

static void live_turns(const char *dir, double H)
{
    const double P = 1e6 / H;
    for (int e = 0; e < 2; e++)
        eye_sc[e] = make_swapchain(VK_FORMAT_R8G8B8A8_UNORM, GAME_W, GAME_H, 1, 0);
    /* tick: refreshes the game needs for one eye; from..to: refreshes a frame it may end up with, as fast as this Mac is */
    static const struct { const char *name, *set; int kind; bool at_once; double tick; int from, to; } c[] = {
        {"both eyes at once", "eyes = 1\nframes = 0\n", 0, true, 0.2, 1, 1},
        {"a frame for both eyes, as it comes", "eyes = 0\nframes = 0\n", ET_PAIR, false, 0.8, 2, 2},
        {"the same, filled in", "eyes = 1\nframes = 0\n", ET_PAIR, false, 0.8, 2, 3},
        {"slower", "eyes = 1\nframes = 0\n", ET_PAIR, false, 1.7, 3, 6},
        {"with made pictures", "eyes = 1\nframes = 4\n", ET_PAIR, false, 1.1, 3, 4},
        {"the same, ahead", "eyes = 1\nframes = 4\nmadeway = 1\n", ET_PAIR, false, 1.1, 3, 4},
        {"one eye a frame, as it comes", "eyes = 0\nframes = 0\n", ET_EACH, false, 0.6, 1, 2},
        {"the same, filled in", "eyes = 1\nframes = 0\n", ET_EACH, false, 0.6, 1, 2},
        {"slower, with made pictures", "eyes = 1\nframes = 1\n", ET_EACH, false, 1.6, 2, 4},
    };
    for (size_t i = 0; i < sizeof c / sizeof *c; i++) {
        settings(dir, c[i].set);
        turns_kind = c[i].kind, turns_at_once = c[i].at_once;
        const bool filled = strstr(c[i].set, "eyes = 1") && !c[i].at_once, all = !strstr(c[i].set, "frames = 0"), ahead = strstr(c[i].set, "madeway = 1");
        const double apart = ahead ? 0.003 : 0.002; /* what an eye's picture to come is guessed from is older */
        played p;
        bool good = false;
        for (int tries = 0; tries < 5 && !good; tries++) {
            p = play(NULL, i == 0 && !tries ? 1.8 : 2.4, 1, (unsigned)(c[i].tick * P));
            const int n = (int)lround(H / p.real), each = filled ? all || n == 1 ? n : c[i].kind == ET_EACH ? 1 : n == 3 ? 3 : 2 : 1; /* pictures a frame */
            good = filled || c[i].at_once ? n >= c[i].from && n <= c[i].to && fabs(p.real - H / n) < H * 0.07 && fabs(p.real + p.made - H / n * each) < H * 0.1 &&
                   (!filled || (p.off < 0.003 && p.apart < apart)) : p.made == 0 && p.apart > c[i].tick * P / 1e6 * 0.4; /* what it is without: at any speed */
        }
        printf("  %-36s real %.0f, made %.0f, again %.0f a second; the eyes %.2f apart, the disc off by %.2f px in 1000, %.0f%% by more than 4, %.1f ms behind\n",
               c[i].name, p.real, p.made, p.again, p.apart * 1000, p.off * 1000, p.worst * 100, p.behind / 1e3);
        CHECK(good, "%s: %.0f of the game's and %.0f made a second, the eyes %.2f apart", c[i].name, p.real, p.made, p.apart * 1000);
        CHECK(p.torn == 0, "%s: %.0f pictures changed while the headset had them", c[i].name, p.torn);
    }
}

static int live(const char *dir, const char *hz, const char *what)
{
    const bool turbo_run = !strcmp(what, "turbo"), turns_run = !strcmp(what, "turns");
    setvbuf(stdout, NULL, _IOLBF, 0);
    setenv("PW_PS5XR_VR_DIR", dir, 1);
    setenv("PW_PS5XR_REFRESH", hz, 1);
    setenv("PW_PS5XR_WARP", "0", 1);
    settings(dir, turns_run ? "eyes = 1\n" : turbo_run ? "turbo = 1\nframes = 2\n" : "frames = 1\n"); /* what has to be there from the start on */
    g_null.paced = 1;
    exact_timers();
    vk_init();
    xr_init();
    swapchain sc = make_swapchain(VK_FORMAT_R8G8B8A8_UNORM, GAME_W, GAME_H, 2, 0);
    live_w = g_null.eye_w, live_h = g_null.eye_h;
    back_ = malloc(GAME_W * GAME_H * 4);
    for (int y = 0; y < GAME_H; y++)
        for (int x = 0; x < GAME_W; x++) {
            const uint8_t v = (uint8_t)(40 + 70 * noise(x * 0.05f, y * 0.05f));
            uint8_t *o = back_ + ((size_t)y * GAME_W + (size_t)x) * 4;
            o[0] = v, o[1] = (uint8_t)(v / 2 + 30), o[2] = (uint8_t)(160 - v), o[3] = 255;
        }
    const double H = atof(hz), P = 1e6 / H;
    /* what every refresh has to be whatever the Mac is busy with; the rates get five tries */
    typedef struct { const char *name, *set; double refreshes, gpu; int from, to; bool first; double settle; } kase;
    static const kase made_c[] = {
        {"auto, 1.1 refreshes a frame", "frames = 1\n", 1.1, 0, 2, 3},
        {"the same, ahead", "frames = 1\nmadeway = 1\n", 1.1, 0, 2, 3},
        {"3x", "frames = 3\n", 1.1, 0, 3, 3},
        {"auto, a game at full rate", "frames = 1\n", 0.2, 0, 1, 1},
        {"switched off while it runs", "frames = 0\n", 1.1, 0, 2, 3},
    };
    static const kase turbo_c[] = {
        {"game and GPU in turns", "turbo = 0\n", 0.6, 0.6, 2, 2},
        {"turbo: at the same time", "turbo = 1\n", 0.6, 0.6, 1, 1},
        {"turbo, the GPU too slow for it", "turbo = 1\n", 0.2, 1.25, 2, 2},
        {"the same, found by trying", "turbo = 1\n", 0.4, 1.15, 2, 2, true, 12},
        {"turbo with made pictures", "turbo = 1\nframes = 2\n", 1.1, 0.9, 2, 2},
    };
    /* The GPU's time is learned from the pictures. It may change at any moment, and a picture that comes too late tells
     * how much too little was counted on: else every one of them stays a refresh late from then on. */
    static const struct { const char *name; double before, hitch, gpu; } change_c[] = {
        {"turbo: steady", 0.6, 0, 0.6},
        {"turbo: light, then heavier", 0.05, 0, 0.6},
        {"turbo: one long hitch", 0.3, 8, 0.3},
        {"turbo: heavy, then light", 0.6, 0, 0.05},
    };
    for (size_t i = 0; turbo_run && i < sizeof change_c / sizeof *change_c; i++) {
        settings(dir, "turbo = 1\n");
        load_first = false;
        played p;
        bool good = false;
        for (int tries = 0; tries < 4 && !good; tries++) {
            load_us = change_c[i].before * P;
            play(&sc, 1.2, 0.1, (unsigned)(0.5 * P));
            if (change_c[i].hitch) {
                load_us = change_c[i].hitch * P;
                play_frame(&sc, (unsigned)(0.5 * P), 0);
            }
            load_us = change_c[i].gpu * P;
            p = play(&sc, 1.2, 1, (unsigned)(0.5 * P));
            good = fabs(p.real - H) < H * 0.07 && p.off < 0.003 && p.worst < 0.15 && p.lead < 2.7 * P;
        }
        printf("  %-28s real %.0f a second; the disc off by %.2f px in 1000, %.0f%% by more than 4; a frame starts %.1f refreshes ahead\n",
               change_c[i].name, p.real, p.off * 1000, p.worst * 100, p.lead / P);
        CHECK(good, "%s: %.0f a second, %.2f thousandths off, %.1f refreshes ahead", change_c[i].name, p.real, p.off * 1000, p.lead / P);
    }
    const kase *c = turbo_run ? turbo_c : made_c;
    if (turns_run)
        live_turns(dir, H);
    const size_t count = turns_run ? 0 : turbo_run ? sizeof turbo_c / sizeof *turbo_c : H > 100 ? sizeof made_c / sizeof *made_c : 2;
    for (size_t i = 0; i < count; i++) {
        const bool off = !strstr(c[i].set, "frames = ") || strstr(c[i].set, "frames = 0");
        load_us = c[i].gpu * P, load_first = c[i].first;
        settings(dir, c[i].set);
        played p;
        int n = 1, good = 0;
        for (int tries = 0; tries < 5 && !good; tries++) {
            p = play(&sc, c[i].settle && !tries ? c[i].settle : i == 0 && !tries ? 1.8 : 2.4, 1, (unsigned)(c[i].refreshes * P));
            n = (int)lround(H / p.real);
            good = n >= c[i].from && n <= c[i].to && fabs(p.real - H / n) < H * 0.07 && fabs(p.made - (off ? 0 : H - H / n)) < H * 0.1 &&
                   fabs(p.real + p.made + p.again - H) < H * 0.03 && ((off && n > 1) || (p.off < 0.003 && p.worst < 0.15)); /* else the Mac was busy: what stays wrong fails */
        }
        printf("  %-28s real %.0f, made %.0f, again %.0f a second; the disc off by %.2f px in 1000, %.0f%% by more than 4\n", c[i].name,
               p.real, p.made, p.again, p.off * 1000, p.worst * 100);
        CHECK(good, "%s: %.0f of the game's and %.0f made a second", c[i].name, p.real, p.made);
        CHECK(fabs(p.real + p.made + p.again - H) < H * 0.03, "%s: %.1f pictures for %.0f refreshes", c[i].name, p.real + p.made + p.again, H);
        const bool still = off && n > 1; /* the game's picture again: the headset turns it, the disc stays */
        CHECK(still || p.off < 0.003, "%s: the disc is %.2f thousandths off", c[i].name, p.off * 1000);
        CHECK(still || p.worst < 0.15, "%s: %.0f%% of the pictures show it elsewhere", c[i].name, p.worst * 100);
        CHECK(p.torn == 0, "%s: %.0f pictures changed while the headset had them", c[i].name, p.torn);
    }
    load_us = 0, load_first = false;
    frames_count a, b;
    frames_counts(&b);
    if (!turns_run) { /* a turn in steps: nothing is made across it */
        settings(dir, "frames = 2\n");
        play(&sc, 1.5, 0.2, (unsigned)(1.1 * P));
        frames_counts(&a);
        for (int i = 0; i < 20; i++)
            play_frame(&sc, (unsigned)(1.1 * P), 1);
        frames_counts(&b);
        CHECK(b.made - a.made <= 2, "%d made across turns", (int)(b.made - a.made));
    }
    printf("  GPU %.2f ms for one made picture at %ux%u an eye\n", (double)b.gpu_ms, live_w, live_h);
    /* and the session ends with its thread gone, every refresh answered */
    const int before = g_null.submits + g_null.repeats;
    XR(xrDestroySession(ss));
    CHECK(!frames_on(), "the thread is still there");
    usleep(50000);
    const int after = g_null.submits + g_null.repeats;
    usleep(50000);
    CHECK(after == g_null.submits + g_null.repeats, "pictures after the session");
    (void)before;
    printf("test_made live at %s Hz: %s\n", hz, failures ? "FAILED" : "all ok");
    return failures != 0;
}

/* Report 707 (RE2, 1.4.9): "settings: frames 2 perf 2", then only "made pictures: memory for 4 output buffers of 5", three
 * buffers to the headset ("RegisterBuffers2 6784x3456 x3") and no other line about made pictures; its player: "with fg 2x
 * doing nothing". Here the console's direct memory is short at the start; the GPU's budget is told apart by output_room. */
static bool in_file(const char *path, const char *what, char *line, size_t cap)
{
    FILE *f = fopen(path, "r");
    bool found = false;
    line[0] = 0;
    while (f && !found && fgets(line, (int)cap, f))
        found = strstr(line, what) != NULL;
    if (f)
        fclose(f);
    if (!found)
        line[0] = 0;
    return found;
}

static int short_of_memory(const char *dir)
{
    char log[600], line[1200];
    snprintf(log, sizeof log, "%s/log.txt", dir);
    setvbuf(stdout, NULL, _IOLBF, 0);
    if (!freopen(log, "w", stderr))
        return 2;
    setenv("PW_PS5XR_VR_DIR", dir, 1);
    setenv("PW_PS5XR_REFRESH", "120", 1);
    setenv("PW_PS5XR_WARP", "0", 1);
    settings(dir, "frames = 2\nperf = 2\n");
    g_null.paced = 1;
    exact_timers();
    g_null.dmem_largest = 400ull << 20; /* less than a buffer and the game's 512 MB */
    vk_init();
    xr_init(); /* begins the session: the output starts there */
    g_null.dmem_largest = 0;
    CHECK(in_file(log, "made pictures: memory for 3 output buffers of 5: direct memory's largest free block is 400 MB, one more takes ",
                  line, sizeof line), "the buffers that weren't made say which memory was short: %s", line);
    CHECK(in_file(log, "made pictures off: Frame generation 2x asks for 5 output buffers of ", line, sizeof line) &&
              strstr(line, "direct memory's largest free block is 400 MB") && strstr(line, "the game plays without them"),
          "a line says frame generation is off this run, and why: %s", line);
    CHECK(!in_file(log, "made pictures on", line, sizeof line), "nothing says they are on: %s", line);
    swapchain sc = make_swapchain(VK_FORMAT_R8G8B8A8_UNORM, GAME_W, GAME_H, 2, 0);
    back_ = calloc((size_t)GAME_W * GAME_H, 4);
    const int sent = g_null.submits;
    frames_count a, b;
    frames_counts(&a);
    const uint64_t t0 = psvr2_now_us();
    while (psvr2_now_us() - t0 < 1200000u)
        play_frame(&sc, 9000, 0);
    frames_counts(&b);
    CHECK(g_null.submits - sent > 30, "the game plays on: %d pictures to the headset in 1.2 s", g_null.submits - sent);
    CHECK(b.made == a.made, "%llu pictures made", (unsigned long long)(b.made - a.made));
#ifndef OLD_RUNTIME
    prf_numbers o;
    perf_look(&o);
    CHECK(o.made_off && !strcmp(o.made_off, "off: memory"), "the performance view says %s", o.made_off ? o.made_off : "nothing");
    /* the GPU's budget (DXVK and vkd3d allocate inside it) short with direct memory to spare, as 707's start may have been:
     * its direct memory's largest free block was 3556 MB just after */
    char why[240];
    const uint64_t MB = 1ull << 20, buf = 93782016; /* 6784x3456, 707's */
    CHECK(output_room(buf, 3556 * MB, 1, 6000 * MB, 8192 * MB, why, sizeof why), "room in both: %s", why);
    CHECK(!output_room(buf, 3556 * MB, 1, 7700 * MB, 8192 * MB, why, sizeof why) &&
              !strcmp(why, "the GPU's memory has 7700 of its 8192 MB in use, one more takes 601 MB (the buffer and 512 MB left for the game)"),
          "the GPU's memory short: %s", why);
    CHECK(output_room(buf, 3556 * MB, 0, 7700 * MB, 8192 * MB, why, sizeof why), "no budget from the driver: only direct memory counts");
    CHECK(!output_room(buf, 500 * MB, 1, 0, 8192 * MB, why, sizeof why) &&
              !strcmp(why, "direct memory's largest free block is 500 MB, one more takes 601 MB (the buffer and 512 MB left for the game)"),
          "direct memory short: %s", why);
#endif
    XR(xrDestroySession(ss));
    printf("test_made short of memory: %s\n", failures ? "FAILED" : "all ok");
    return failures != 0;
}

int main(int argc, char **argv)
{
    if (argc < 4)
        return 2;
    if (!strcmp(argv[1], "short"))
        return short_of_memory(argv[2]);
    if (!strcmp(argv[1], "live"))
        return live(argv[2], argv[3], argc > 4 ? argv[4] : "");
    const uint32_t w = (uint32_t)atoi(argv[2]), h = (uint32_t)atoi(argv[3]);
    ses_.tenbit = argc > 4 && !strcmp(argv[4], "tenbit");
    psvr2_info hi;
    psvr2_get_info(&hi);
    for (int e = 0; e < 2; e++)
        warp_eye(hi.fov, e, 1, ses_.warp[e]);
    start(w, h);
    for (int e = 0; e < 2; e++)
        for (int a = 0; a < 2; a++)
            for (int i = 0; i <= TURN_LUT; i++)
                F.w_of_u[e][a][i] = (float)warp_w_of_u(&ses_.warp[e][a], (double)i / TURN_LUT);
    if (!made_ready(&ses_)) {
        printf("FAIL: not ready\n");
        return 1;
    }
    if (!strcmp(argv[1], "scenes")) {
        scenes(w, h);
        printf("test_made %s: %s\n", ses_.tenbit ? "(10-bit)" : "(8-bit)", failures ? "FAILED" : "all ok");
        return failures != 0;
    }
    if (!strcmp(argv[1], "bench")) {
        for (size_t i = 0; i < (size_t)w * h * 2; i++)
            for (int k = 0; k < 2; k++) {
                const uint32_t x = (uint32_t)(i % (2 * w)) + (uint32_t)k * 6, y = (uint32_t)(i / (2 * w));
                ((uint32_t *)(void *)shots[k].p)[i] = 0xff000000u | ((x * x / 97 + y * 3) & 255) | (((x ^ y) & 255) << 8) | ((y * y / 301 & 255) << 16);
            }
        static float turn[2][TURN_GRID][TURN_GRID][2];
        const struct { const char *what; int count, turned; } c[5] = {{"matching only", 0, 0}, {"one picture", 1, 0}, {"two", 2, 0}, {"three", 3, 0}, {"one, the head turned", 1, 1}};
        for (int i = 0; i < 5; i++) {
            double best = 1e9;
            for (int k = 0; k < 24; k++) {
                static uint32_t id = 1000;
                made_job j = {.older_id = id, .newer_id = id + 1, .m = 0.5f, .count = c[i].count, .t = {{0.33f, 0.33f}, {0.5f, 0.5f}, {0.66f, 0.66f}}, .turn = c[i].turned ? turn : NULL};
                id++;
                const double t = make(&j);
                best = k > 3 && t < best ? t : best;
            }
            printf("%-22s %.2f ms\n", c[i].what, best);
        }
        return 0;
    }
    char f[8][400];
    double ms = 0;
    int n = 0;
    uint32_t id = 1;
    while (scanf("%399s %399s %399s %399s %399s %399s %399s %399s", f[0], f[1], f[2], f[3], f[4], f[5], f[6], f[7]) == 8) {
        eye_in(&shots[0], 0, f[0], w, h), eye_in(&shots[1], 0, f[1], w, h);
        eye_in(&shots[0], 1, f[2], w, h), eye_in(&shots[1], 1, f[3], w, h);
        made_job j = {.older_id = id, .newer_id = id + 1, .m = (float)atof(f[4]), .count = 1, .t = {{(float)atof(f[5]), (float)atof(f[5])}}};
        id += 2;
        make(&j);
        made_forget(&ses_);
        j.older_id = id++;
        j.newer_id = id++;
        const double all = make(&j); /* the caches and pipelines warm */
        ms += all, n++;
        const turn_found o = made_read(&ses_);
        fprintf(stderr, "found %s: lost %.1f%%, seen %.1f%%, wrong %.1f%%\n", strrchr(f[0], '/') + 1, 100.0 * o.lost / (o.cells ? o.cells : 1), 100.0 * o.seen / (o.cells ? o.cells : 1), 100.0 * o.wrong / (o.seen ? o.seen : 1));
        eye_out(&shots[2], 0, f[6], w, h), eye_out(&shots[2], 1, f[7], w, h);
    }
    printf("%d pairs, %.2f ms each (both eyes, both pictures taken in)\n", n, n ? ms / n : 0);
    return failures != 0;
}
