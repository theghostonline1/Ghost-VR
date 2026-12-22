/* PS5XR's PS VR2 start-up (psvr2.c, built for the Mac) against a simulated console whose headset fails at
 * one step: the player is told once, in a system notification naming the step and its code, and a start
 * that works tells nothing. tests/run.sh extracts psvr2.c's HMD2_FUNCS/VRTRACKER2_FUNCS into
 * psvr2_funcs.inc so the stand-ins have the real signatures.
 *
 *   test_psvr2_tell            every case, each in its own process (psvr2.c's state is once per process)
 *   test_psvr2_tell <case>     one case */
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
uint64_t sceKernelGetProcessTime(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
}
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

/* What each case should tell the player (the step and its code), "" for nothing. */
static const struct { const char *fault, *want; } kCases[] = {
    {"ok", ""},
    {"bind", "PS VR2 didn't start (libSceHmd2 0x80020002). Start the game again, and if it keeps happening send a report"},
    {"init", "PS VR2 didn't start (sceHmd2Initialize 0x80d10001). Check the headset is connected and turned on"},
    {"fov", "PS VR2 didn't start (sceHmd2GetFieldOfView 0x00000000). Check the headset"},
    {"open", "PS VR2 didn't start (sceHmd2Open 0x80d10003). Check the headset is connected and turned on"},
    {"tracker", "PS VR2 didn't start (sceVrTracker2Initialize 0x80d20004). Check the headset"},
    {"reproj", "PS VR2 didn't start (sceHmd2ReprojectionInitialize 0x80d30005). Start the game again"},
    {"vo", "PS VR2 didn't start (sceVideoOutOpen 0x80290001). Check the headset"},
    {"reg", "PS VR2 didn't start (sceVideoOutRegisterBuffers2 0x80290002). Start the game again"},
};

/* The tracker's end, three ways: a start that stopped at reprojection (the tracker was up), a full start,
 * and a process that exits with the headset still up and no shutdown call (the title's exit paths that
 * never reached one). Each must leave every Initialize finalized and every RegisterDevice unregistered. */
static void exit_check(void)
{
    const int ok = tracker_inits == 1 && tracker_finals == 1 && tracker_regs >= 1 && tracker_unregs == 1;
    printf("case exit: tracker %d init %d final, %d reg %d unreg at exit: %s\n", tracker_inits, tracker_finals,
           tracker_regs, tracker_unregs, ok ? "ok" : "FAIL");
    fflush(stdout);
    _exit(ok ? 0 : 1);
}

static int run_down(const char *which)
{
    static uint8_t eyes[3][2 * 64 * 64 * 4] __attribute__((aligned(256)));
    void *bufs[3] = {eyes[0], eyes[1], eyes[2]};
    if (!strcmp(which, "exit")) {
        fault = "ok";
        atexit(exit_check); /* made first, so it runs after PS5XR's own exit handler */
        psvr2_init();
        psvr2_init_output();
        if (psvr2_output_start(64, 64, bufs, 3, PSVR2_MODE_90) == 0) { /* exit with the headset up */ }
        exit(0);
    }
    fault = !strcmp(which, "reproj-down") ? "reproj" : "ok";
    psvr2_init();
    const int out = psvr2_init_output();
    if (out == 0 && psvr2_output_start(64, 64, bufs, 3, PSVR2_MODE_90) == 0) psvr2_output_stop();
    psvr2_shutdown();
    psvr2_shutdown(); /* twice: the exit handler calls it again */
    const int ok = tracker_inits == 1 && tracker_finals == 1 && tracker_regs == 1 && tracker_unregs == 1;
    printf("case %s: output init %d; tracker %d init %d final, %d reg %d unreg: %s\n", which, out, tracker_inits,
           tracker_finals, tracker_regs, tracker_unregs, ok ? "ok" : "FAIL");
    return ok ? 0 : 1;
}

static int run_case(const char *which)
{
    if (strstr(which, "-down") || !strcmp(which, "exit")) return run_down(which);
    fault = which;
    const char *want = NULL;
    for (size_t i = 0; i < sizeof kCases / sizeof *kCases; i++)
        if (!strcmp(kCases[i].fault, which)) want = kCases[i].want;
    if (!want) return 2;
    /* as xrGetSystem then xrCreateSession call it, twice each (OpenComposite restarts its session) */
    int rc1 = psvr2_init(), rc2 = psvr2_init();
    int rc3 = psvr2_init_output(), rc4 = psvr2_init_output();
    int out1 = 0, out2 = 0;
    if (rc3 == 0) {
        static uint8_t eyes[3][2 * 64 * 64 * 4] __attribute__((aligned(256)));
        void *bufs[3] = {eyes[0], eyes[1], eyes[2]};
        out1 = psvr2_output_start(64, 64, bufs, 3, PSVR2_MODE_90);
        if (out1 == 0) psvr2_output_stop();
        out2 = psvr2_output_start(64, 64, bufs, 3, PSVR2_MODE_90);
        if (out2 == 0) psvr2_output_stop();
    }
    const int ok = *want ? told == 1 && !strncmp(last_told, want, strlen(want)) : told == 0;
    printf("case %s: init %d %d, output init %d %d, output start %d %d; told %d: \"%s\": %s\n", which, rc1, rc2, rc3,
           rc4, out1, out2, told, last_told, ok ? "ok" : "FAIL");
    return ok ? 0 : 1;
}

int main(int argc, char **argv)
{
    if (argc > 1) return run_case(argv[1]);
    int fail = 0;
    for (size_t i = 0; i < sizeof kCases / sizeof *kCases; i++) {
        fflush(stdout);
        const pid_t pid = fork();
        if (pid == 0) {
            freopen("/dev/null", "w", stderr);
            execl(argv[0], argv[0], kCases[i].fault, (char *)NULL);
            _exit(127);
        }
        int status = 0;
        waitpid(pid, &status, 0);
        if (!WIFEXITED(status) || WEXITSTATUS(status)) fail = 1;
    }
    static const char *downs[] = {"reproj-down", "ok-down", "exit"};
    for (size_t i = 0; i < sizeof downs / sizeof *downs; i++) {
        fflush(stdout);
        const pid_t pid = fork();
        if (pid == 0) {
            freopen("/dev/null", "w", stderr);
            execl(argv[0], argv[0], downs[i], (char *)NULL);
            _exit(127);
        }
        int status = 0;
        waitpid(pid, &status, 0);
        if (!WIFEXITED(status) || WEXITSTATUS(status)) fail = 1;
    }
    printf("test_psvr2_tell: %s\n", fail ? "FAIL" : "PASS");
    return fail;
}
