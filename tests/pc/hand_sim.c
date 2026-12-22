/* The console for tests/pc/test_hand_builds.c: PS5XR's platform calls (test_psvr2_tell's stand-ins) plus a
 * libSceVrHand made from a real build's bytes. hand_sim_load maps a decrypted libSceVrHand.sprx's loadable
 * segments as the system loader would, binds every import in its JMPREL to code outside it (the VrTracker2
 * model export, 9R6W33Au4B4, into a stand-in VrTracker2's code, or elsewhere when asked), and reads its five
 * sceVrHand* exports from its symbol table, so the test checks PS5XR's tables against the build itself.
 * sceKernelDlsym refuses VrHand's names, as on the console, so the tables are what resolves them. */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "psvr2.h"

/* ---- libSceVrHand from a real build, and a stand-in VrTracker2 ---- */
#include <CommonCrypto/CommonDigest.h>
#include <sys/mman.h>
#define HAND_HANDLE 0x40
#define TRACKER_HANDLE 0x31
typedef struct { uint64_t addr; uint32_t size; int32_t prot; } sim_seg_t;
struct sim_hand {
    uint8_t *base;
    size_t span;
    sim_seg_t seg[4];
    unsigned nseg;
    uintptr_t exports[5];
    uintptr_t model_slot;
};
struct sim_hand g_hand;
static uint8_t g_tracker_code[0x10000] __attribute__((aligned(0x4000)));
static uint8_t g_tracker_data[0x4000] __attribute__((aligned(0x4000)));
static uint8_t g_other_code[0x1000];
uintptr_t g_tracker_model_export(void) { return (uintptr_t)g_tracker_code + 0x7f50; }

static void sim_nid(const char *name, char out[12])
{
    static const uint8_t salt[16] = {0x51, 0x8D, 0x64, 0xA6, 0x35, 0xDE, 0xD8, 0xC1, 0xE6, 0xB0, 0x39, 0xB1, 0xC3, 0xE5, 0x52, 0x30};
    uint8_t buf[256], md[20], h[8];
    size_t n = strlen(name);
    memcpy(buf, name, n); memcpy(buf + n, salt, 16);
    CC_SHA1(buf, (CC_LONG)(n + 16), md);
    for (int i = 0; i < 8; i++) h[i] = md[7 - i];
    static const char *b64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+-";
    int o = 0;
    for (int i = 0; i < 9; i += 3) {
        uint32_t v = (uint32_t)h[i] << 16 | (i + 1 < 8 ? (uint32_t)h[i + 1] << 8 : 0) | (i + 2 < 8 ? h[i + 2] : 0);
        out[o++] = b64[(v >> 18) & 63]; out[o++] = b64[(v >> 12) & 63];
        if (i + 1 < 8) out[o++] = b64[(v >> 6) & 63];
        if (i + 2 < 8) out[o++] = b64[v & 63];
    }
    out[11] = 0;
}

struct ph { uint32_t type, flags; uint64_t off, va, pa, filesz, memsz, align; };
static const uint8_t *g_file;
static size_t g_file_len;
static const struct ph *ph(unsigned i) { return (const struct ph *)(g_file + *(const uint64_t *)(g_file + 0x20) + i * 56); }
static unsigned phnum(void) { return *(const uint16_t *)(g_file + 0x38); }
/* a dynamic-table value as elfdyn.py reads it: a VA inside a loaded segment, else a file offset */
static const uint8_t *at(uint64_t x)
{
    for (unsigned i = 0; i < phnum(); i++)
        if (ph(i)->type == 1 && x >= ph(i)->va && x < ph(i)->va + ph(i)->filesz)
            return g_file + ph(i)->off + (x - ph(i)->va);
    return g_file + x;
}

/* 0 ok; model_to_tracker: bind 9R6W33Au4B4 into VrTracker2's code (else into other code) */
int hand_sim_load(const char *path, int model_to_tracker)
{
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END); g_file_len = (size_t)ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *d = malloc(g_file_len);
    if (fread(d, 1, g_file_len, f) != g_file_len) { fclose(f); return -1; }
    fclose(f);
    g_file = d;
    uint64_t end = 0;
    for (unsigned i = 0; i < phnum(); i++)
        if (ph(i)->type == 1 && ph(i)->va + ph(i)->memsz > end) end = ph(i)->va + ph(i)->memsz;
    g_hand.span = (end + 0x3fff) & ~(uint64_t)0x3fff;
    g_hand.base = mmap(NULL, g_hand.span, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (g_hand.base == MAP_FAILED) return -1;
    g_hand.nseg = 0;
    for (unsigned i = 0; i < phnum(); i++) {
        const struct ph *p = ph(i);
        if (p->type != 1) continue;
        memcpy(g_hand.base + p->va, g_file + p->off, p->filesz);
        if (g_hand.nseg < 4) {
            sim_seg_t *s = &g_hand.seg[g_hand.nseg++];
            s->addr = (uint64_t)(uintptr_t)(g_hand.base + p->va);
            s->size = (uint32_t)p->memsz;
            s->prot = ((p->flags & 4) ? 1 : 0) | ((p->flags & 2) ? 2 : 0) | ((p->flags & 1) ? 4 : 0);
        }
    }
    uint64_t symtab = 0, strtab = 0, strsz = 0x100000, jmprel = 0, jmpsz = 0;
    for (unsigned i = 0; i < phnum(); i++) {
        if (ph(i)->type != 2) continue;
        for (uint64_t o = 0; o + 16 <= ph(i)->filesz; o += 16) {
            const int64_t tag = *(const int64_t *)(g_file + ph(i)->off + o);
            const uint64_t val = *(const uint64_t *)(g_file + ph(i)->off + o + 8);
            if (tag == 0) break;
            if (tag == 6) symtab = val;
            if (tag == 5) strtab = val;
            if (tag == 10) strsz = val;
            if (tag == 0x17) jmprel = val;
            if (tag == 2) jmpsz = val;
        }
    }
    const char *strs = (const char *)at(strtab);
    static const char *api[5] = {"sceVrHandInitialize", "sceVrHandFinalize", "sceVrHandStart", "sceVrHandStop",
                                 "sceVrHandGetResult"};
    char want[5][12];
    for (int k = 0; k < 5; k++) sim_nid(api[k], want[k]);
    for (unsigned i = 1; i < 20000; i++) {
        const uint8_t *st = at(symtab) + i * 24;
        const uint32_t name = *(const uint32_t *)st;
        if (name >= strsz) break;
        const uint16_t shndx = *(const uint16_t *)(st + 6);
        const uint64_t value = *(const uint64_t *)(st + 8);
        if (!shndx || !value) continue;
        for (int k = 0; k < 5; k++)
            if (!strncmp(strs + name, want[k], 11) && (strs[name + 11] == '#' || !strs[name + 11]))
                g_hand.exports[k] = (uintptr_t)g_hand.base + value;
    }
    unsigned bound = 0;
    g_hand.model_slot = 0;
    for (uint64_t o = 0; o + 24 <= jmpsz; o += 24) {
        const uint8_t *r = at(jmprel) + o;
        const uint64_t off = *(const uint64_t *)r, info = *(const uint64_t *)(r + 8);
        const uint8_t *st = at(symtab) + (info >> 32) * 24;
        const char *nm = strs + *(const uint32_t *)st;
        uint64_t *slot = (uint64_t *)(g_hand.base + off);
        if (!strncmp(nm, "9R6W33Au4B4", 11)) {
            *slot = model_to_tracker ? g_tracker_model_export() : (uint64_t)(uintptr_t)(g_other_code + 0x10);
            g_hand.model_slot = (uintptr_t)slot;
        } else
            *slot = (uint64_t)(uintptr_t)(g_other_code + (bound % 0x100) * 8);
        bound++;
    }
    return g_hand.model_slot ? 0 : -2;
}

typedef struct { uint64_t size, align; } SizeAlign;
static const char *fault = "ok";
static int told;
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
    sim_seg_t seg[4];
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
    if (handle == HAND_HANDLE) { *out = NULL; return (int)0x80020003; } /* as on the console: not by name */
    if (!strcmp(name, "sceHmd2GetFieldOfViewWithoutHandle")) { *out = (void *)fov_call; return 0; }
    for (size_t i = 0; i < sizeof kFuncs / sizeof *kFuncs; i++)
        if (!strcmp(kFuncs[i].name, name)) { *out = kFuncs[i].fn; return 0; }
    *out = NULL;
    return (int)0x80020003;
}
int sceKernelLoadStartModule(const char *path, size_t a, const void *p, uint32_t f, void *o, int *res)
{
    (void)a; (void)p; (void)f; (void)o; *res = 0;
    if (strstr(path, "libSceVrHand")) return g_hand.base ? HAND_HANDLE : (int)0x80020002;
    if (!strcmp(fault, "bind") && strstr(path, "libSceHmd2")) return (int)0x80020002;
    return strstr(path, "Tracker") ? 0x31 : 0x30;
}
int sceKernelGetModuleList(int32_t *handles, size_t num, size_t *actual)
{
    *actual = 0;
    if (num >= 2) { handles[0] = TRACKER_HANDLE; handles[1] = HAND_HANDLE; *actual = 2; }
    return 0;
}
int sceKernelGetModuleInfo(int h, module_info_t *mi)
{
    memset(mi, 0, sizeof *mi);
    mi->size = sizeof *mi;
    if (h == TRACKER_HANDLE) {
        snprintf(mi->name, sizeof mi->name, "libSceVrTracker2.sprx");
        mi->seg[0].addr = (uint64_t)(uintptr_t)g_tracker_code; mi->seg[0].size = sizeof g_tracker_code; mi->seg[0].prot = 5;
        mi->seg[1].addr = (uint64_t)(uintptr_t)g_tracker_data; mi->seg[1].size = sizeof g_tracker_data; mi->seg[1].prot = 3;
        mi->nseg = 2;
        return 0;
    }
    if (h == HAND_HANDLE && g_hand.base) {
        snprintf(mi->name, sizeof mi->name, "libSceVrHand.sprx");
        for (unsigned i = 0; i < g_hand.nseg && i < 4; i++) mi->seg[i] = g_hand.seg[i];
        mi->nseg = g_hand.nseg;
        return 0;
    }
    return -1;
}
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

