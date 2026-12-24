/* A console run's stand-in headset in PS5XR (psvr2.c, built for the Mac, on test_psvr2_tell.c's simulated console;
 * core/standin.h): with the run's file a game is told the headset is worn while nobody wears it, the eye tracker
 * still goes by the sensor, the run's head turns from where the headset looked level, and all of it ends with the
 * file or once its time is up. */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "psvr2.h"

typedef struct { uint64_t size, align; } SizeAlign;
static const char *fault = "ok";
static int gaze_starts, gaze_reads;
static int told;
/* the tracker's lifetime as the console saw it (psvr2_shutdown must undo what a start brought up) */
static int tracker_inits, tracker_finals, tracker_regs, tracker_unregs;
static char last_told[3075];

/* ---- the headset's libraries: every function answers, the faulted one with an error ---- */
static void answer(const char *name, void *ret, size_t size)
{
    if (size == sizeof(SizeAlign)) {
        ((SizeAlign *)ret)->size = 0x10000;
        ((SizeAlign *)ret)->align = 0x10000;
        return;
    }
    int rc = 0;
    if (!strcmp(name, "sceHmd2InternalGazeStart")) gaze_starts++;
    if (!strcmp(name, "sceHmd2GazeGetResult")) gaze_reads++;
    if (!strcmp(name, "sceVrTracker2Initialize") && strcmp(fault, "tracker")) tracker_inits++;
    if (!strcmp(name, "sceVrTracker2Finalize")) tracker_finals++;
    if (!strcmp(name, "sceVrTracker2RegisterDevice")) tracker_regs++;
    if (!strcmp(name, "sceVrTracker2UnregisterDevice")) tracker_unregs++;
    if (!strcmp(name, "sceHmd2Initialize") && !strcmp(fault, "init")) rc = (int)0x80d10001;
    if (!strcmp(name, "sceHmd2Open")) rc = !strcmp(fault, "open") ? (int)0x80d10003 : 7;
    if (!strcmp(name, "sceVrTracker2Initialize") && !strcmp(fault, "tracker")) rc = (int)0x80d20004;
    if (!strcmp(name, "sceHmd2ReprojectionInitialize") && !strcmp(fault, "reproj")) rc = (int)0x80d30005;
    memcpy(ret, &rc, size < sizeof rc ? size : sizeof rc);
}
static int g_worn_real;              /* the attachment sensor */
static float g_head_q[4] = {0, 0.25881905f, 0, 0.96592583f}; /* the headset looks 30 degrees left */
static uint64_t g_now = 1000000;
static int devinfo_call(void *info)
{
    uint8_t *b = info;
    memset(b, 0, 64);
    *(uint32_t *)b = 1; /* ready */
    b[20] = (uint8_t)g_worn_real, b[21] = 64;
    return 0;
}
static int result_call(const void *param, void *result)
{
    (void)param;
    uint8_t *r = result;
    *(uint32_t *)(r + 4) = 1;
    const float pos[3] = {0.2f, 1.3f, -0.4f};
    memcpy(r + 0x60, pos, 12);
    memcpy(r + 0x70, g_head_q, 16);
    return 0;
}
static int fov_call(void *fov)
{
    float *f = fov;
    const float v = strcmp(fault, "fov") ? 1.0f : 0.0f;
    for (int i = 0; i < 16; i++) f[i] = v;
    return 0;
}
#define STUB(ret, name, args) static ret stub_##name args { ret r; memset(&r, 0, sizeof r); answer(#name, &r, sizeof r); return r; }
#include "psvr2_funcs.inc"
HMD2_FUNCS(STUB)
VRTRACKER2_FUNCS(STUB)
#define ENTRY(ret, name, args) {#name, (void *)stub_##name},
static const struct { const char *name; void *fn; } kFuncs[] = {HMD2_FUNCS(ENTRY) VRTRACKER2_FUNCS(ENTRY)};

/* ---- the console's kernel, video out, user service and pads ---- */
typedef struct {
    uint64_t size;
    char name[256];
    struct { uint64_t addr; uint32_t size; int32_t prot; } seg[4];
    uint32_t nseg;
    uint8_t fingerprint[20];
} module_info_t;

int sceKernelSendNotificationRequest(int device, const void *request, size_t size, int blocking)
{
    (void)device; (void)blocking;
    if (size != 3120) { printf("notification of %zu bytes, not 3120\n", size); exit(2); }
    told++;
    snprintf(last_told, sizeof last_told, "%s", (const char *)request + 45);
    return 0;
}
int sceKernelDlsym(int handle, const char *name, void **out)
{
    (void)handle;
    if (!strcmp(name, "sceHmd2GetFieldOfViewWithoutHandle")) { *out = (void *)fov_call; return 0; }
    if (!strcmp(name, "sceHmd2GetDeviceInformation")) { *out = (void *)devinfo_call; return 0; }
    if (!strcmp(name, "sceVrTracker2GetResult")) { *out = (void *)result_call; return 0; }
    for (size_t i = 0; i < sizeof kFuncs / sizeof *kFuncs; i++)
        if (!strcmp(kFuncs[i].name, name)) { *out = kFuncs[i].fn; return 0; }
    *out = NULL;
    return (int)0x80020003;
}
int sceKernelLoadStartModule(const char *path, size_t a, const void *p, uint32_t f, void *o, int *res)
{
    (void)a; (void)p; (void)f; (void)o; *res = 0;
    if (!strcmp(fault, "bind") && strstr(path, "libSceHmd2")) return (int)0x80020002;
    return strstr(path, "Tracker") ? 0x31 : 0x30;
}
int sceKernelGetModuleList(int32_t *handles, size_t num, size_t *actual) { (void)handles; (void)num; *actual = 0; return 0; }
int sceKernelGetModuleInfo(int h, module_info_t *mi) { (void)h; memset(mi, 0, sizeof *mi); return -1; }
const char *sceKernelGetFsSandboxRandomWord(void) { return "sim0000001"; }
int sceSysmoduleLoadModule(uint32_t id) { (void)id; return 0; }
int sceKernelAllocateDirectMemory(int64_t lo, int64_t hi, size_t size, size_t align, int type, int64_t *off)
{
    (void)lo; (void)hi; (void)type;
    void *p = NULL;
    if (posix_memalign(&p, align, size)) return -1;
    *off = (int64_t)(intptr_t)p;
    return 0;
}
int sceKernelMapDirectMemory(void **va, size_t size, int prot, int flags, int64_t off, size_t align)
{
    (void)size; (void)prot; (void)flags; (void)align;
    *va = (void *)(intptr_t)off;
    return 0;
}
int sceKernelAvailableDirectMemorySize(int64_t a, int64_t b, size_t c, int64_t *d, size_t *e) { (void)a; (void)b; (void)c; *d = 0; *e = 1u << 30; return 0; }
int sceKernelDirectMemoryQuery(int64_t a, int b, void *c, size_t d) { (void)a; (void)b; (void)c; (void)d; return -1; }
/* psvr2.c walks the mappings too (core/dmem_holders.h, 84d15d1): no answer on the host */
int sceKernelVirtualQuery(const void *a, int b, void *c, size_t d) { (void)a; (void)b; (void)c; (void)d; return -1; }
size_t sceKernelGetDirectMemorySize(void) { return (size_t)12 << 30; }
int sceKernelGetAppInfo(int pid, void *info) { (void)pid; (void)info; return -1; }
uint64_t sceKernelGetProcessTime(void) { return g_now; }
int sceKernelGetSystemSwVersion(void *v) { (void)v; return -1; }
int sceKernelUsleep(unsigned us) { (void)us; return 0; }
int sceUserServiceInitialize(const void *p) { (void)p; return 0; }
int sceUserServiceGetInitialUser(int32_t *user) { *user = 0x10000101; return 0; }
static uint64_t vblanks;
int sceVideoOutOpen(int user, int bus, int index, const void *param)
{
    (void)user; (void)bus; (void)index; (void)param;
    return !strcmp(fault, "vo") ? (int)0x80290001 : 5;
}
int sceVideoOutClose(int h) { (void)h; return 0; }
int sceVideoOutConfigureOutput(int h, uint64_t m, void *a, void *b, int c) { (void)h; (void)m; (void)a; (void)b; (void)c; return 0; }
int sceVideoOutGetVblankStatus(int h, uint64_t *st) { (void)h; st[0] = vblanks++; return 0; }
int sceVideoOutRegisterBuffers2(int h, int a, int b, const void *bufs, int n, const void *attr, int cat, void *o)
{
    (void)h; (void)a; (void)b; (void)bufs; (void)n; (void)attr; (void)cat; (void)o;
    return !strcmp(fault, "reg") ? (int)0x80290002 : 0;
}
void sceVideoOutSetBufferAttribute2(void *attr, uint64_t a, int b, uint32_t w, uint32_t h, int c, int d, int e) { (void)attr; (void)a; (void)b; (void)w; (void)h; (void)c; (void)d; (void)e; }
int sceVideoOutSubmitFlip(int h, int b, int m, int64_t a) { (void)h; (void)b; (void)m; (void)a; return 0; }
int sceVideoOutUnregisterBuffers(int h, int set) { (void)h; (void)set; return 0; }
int scePadInit(void) { return 0; }
int scePadGetHandle(int user, int type, int index) { (void)user; (void)type; (void)index; return -1; }
int scePadOpen(int user, int type, int index, const void *p) { (void)user; (void)type; (void)index; (void)p; return -1; }
int scePadReadState(int h, void *d) { (void)h; (void)d; return -1; }
int scePadSetMotionSensorState(int h, int on) { (void)h; (void)on; return -1; }
int scePadSetVibration(int h, const void *v) { (void)h; (void)v; return -1; }
int scePadSetTriggerEffect(int h, const void *e) { (void)h; (void)e; return -1; }
int scePadSetVibrationMode(int h, int m) { (void)h; (void)m; return -1; }
int scePadVrControllerReadState(int h, void *d) { (void)h; (void)d; return -1; }


static int fails;
#define CHECK(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } } while (0)
static void file(long long until)
{
    FILE *f = fopen(STANDIN_FILE, "w");
    if (until) fprintf(f, "until=%lld\n", until);
    fclose(f);
}
static void later(uint64_t us) { g_now += us; }
static int near(float a, float b) { return a - b < 1e-4f && b - a < 1e-4f; }

int main(void)
{
    unlink(STANDIN_FILE);
    CHECK("psvr2_init", psvr2_init() == 0);
    const long long now = (long long)time(NULL);
    g_worn_real = 0;
    later(2000000);
    CHECK("nobody, no run: not worn", psvr2_worn() == 0);
    file(now + 600);
    later(1100000); /* the file is read once a second */
    CHECK("the run's file: worn", psvr2_worn() == 1);
    psvr2_info info;
    psvr2_get_info(&info);
    CHECK("the sensor still says not worn", info.worn == 0);
    /* the eye tracker: 20 s of frames with the stand-in on and nobody's eyes in the headset */
    float t[2];
    for (int i = 0; i < 2000; i++) {
        later(10000);
        psvr2_gaze_tan(t, g_now);
    }
    CHECK("no eye tracker on empty lenses", gaze_starts == 0 && gaze_reads == 0);
    /* the head: tracker gives 30 degrees left at (0.2, 1.3, -0.4); the run asks for 0 then 45 left, 10 up */
    psvr2_pose dev, eyes[2], p;
    float lv[3] = {1, 1, 1}, av[3] = {1, 1, 1};
    CHECK("the tracker's head", psvr2_head(0, &dev, eyes, lv, av) == 1 && near(dev.quat[1], g_head_q[1]));
    memset(&p, 0, sizeof p);
    p.quat[3] = 1;
    psvr2_inject(2, 1, &p, -1, NULL, g_now + 60000000);
    CHECK("head 0 0: tracked", psvr2_head(0, &dev, eyes, lv, av) == 1);
    CHECK("head 0 0: where the headset looked, level", near(dev.quat[1], g_head_q[1]) && near(dev.quat[3], g_head_q[3]) &&
                                                          near(dev.quat[0], 0) && near(dev.quat[2], 0));
    CHECK("head 0 0: at the headset's place", near(dev.pos[0], 0.2f) && near(dev.pos[1], 1.3f) && near(dev.pos[2], -0.4f));
    CHECK("head: still, no speed", lv[0] == 0 && av[0] == 0 && lv[1] == 0 && av[2] == 0);
    CHECK("head: the eyes half the IPD to each side", near(eyes[1].pos[1], 1.3f) &&
          near((eyes[1].pos[0] - eyes[0].pos[0]) * (eyes[1].pos[0] - eyes[0].pos[0]) +
               (eyes[1].pos[2] - eyes[0].pos[2]) * (eyes[1].pos[2] - eyes[0].pos[2]), 0.064f * 0.064f));
    const float s = sinf(45.0f * 3.14159265f / 360.0f), c = cosf(45.0f * 3.14159265f / 360.0f);
    p.quat[0] = 0, p.quat[1] = s, p.quat[2] = 0, p.quat[3] = c;
    psvr2_inject(2, 1, &p, -1, NULL, g_now + 60000000);
    psvr2_head(0, &dev, NULL, NULL, NULL);
    const float yaw = 2 * atan2f(dev.quat[1], dev.quat[3]) * 57.29578f;
    CHECK("head 45: 30 + 45 degrees left", near(yaw, 75.0f) || (yaw > 74.9f && yaw < 75.1f));
    g_head_q[1] = 0, g_head_q[3] = 1; /* the real headset turns: the run's head doesn't */
    psvr2_head(0, &dev, NULL, NULL, NULL);
    CHECK("the headset moving doesn't move the run's head", 2 * atan2f(dev.quat[1], dev.quat[3]) * 57.29578f > 74.9f);
    later(61000000);
    psvr2_head(0, &dev, NULL, NULL, NULL);
    CHECK("the head's time is up: the tracker's again", near(dev.quat[1], 0) && near(dev.quat[3], 1));
    psvr2_inject(2, 1, &p, -1, NULL, g_now + 60000000);
    psvr2_inject(2, 0, NULL, -1, NULL, 0);
    psvr2_head(0, &dev, NULL, NULL, NULL);
    CHECK("head off: the tracker's", near(dev.quat[3], 1));
    /* the run ends */
    psvr2_inject(2, 1, &p, -1, NULL, g_now + 60000000);
    unlink(STANDIN_FILE);
    later(1100000);
    CHECK("no file: not worn", psvr2_worn() == 0);
    psvr2_head(0, &dev, NULL, NULL, NULL);
    CHECK("no file: no stand-in head", near(dev.quat[3], 1));
    file(now - 10);
    later(1100000);
    CHECK("a file whose time is up: not worn", psvr2_worn() == 0);
    file(now + 600);
    later(1100000);
    g_worn_real = 1;
    later(600000);
    CHECK("the player puts it on too: worn", psvr2_worn() == 1);
    for (int i = 0; i < 2000; i++) {
        later(10000);
        psvr2_gaze_tan(t, g_now);
    }
    CHECK("a real head: the eye tracker comes on", gaze_starts + gaze_reads > 0);
    unlink(STANDIN_FILE);
    printf("test_psvr2_standin: %s\n", fails ? "FAIL" : "PASS");
    return fails != 0;
}
