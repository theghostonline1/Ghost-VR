/* SPDX-License-Identifier: GPL-3.0-or-later
 * Native device imports for the launcher.
 * Included by app_vr.c. */
typedef struct { uint64_t size, align; } SizeAlign;

int sceSysmoduleLoadModule(uint32_t id);
const char *sceKernelGetFsSandboxRandomWord(void);
int sceKernelLoadStartModule(const char *path, size_t argc, const void *argv, uint32_t flags,
                             void *opt, int *res);
int sceKernelDlsym(int handle, const char *name, void **addr);
int sceKernelAllocateDirectMemory(int64_t start, int64_t end, size_t len, size_t align, int type,
                                  int64_t *offset);
int sceKernelMapDirectMemory(void **addr, size_t len, int prot, int flags, int64_t offset,
                             size_t align);
size_t sceKernelGetDirectMemorySize(void);
int sceUserServiceGetInitialUser(int32_t *user_id);
int sceSystemServiceGetStatus(void *status);
typedef struct { void *data, *metadata, *reserved0, *reserved1; } vo_buffer_t;
typedef struct { uint8_t reserved[80]; } vo_attribute_t;
int sceVideoOutOpen(int user_id, int bus_type, int index, const void *param);
int sceVideoOutClose(int handle);
void sceVideoOutSetBufferAttribute2(void *attr, uint64_t format, uint32_t tiling, uint32_t width,
                                    uint32_t height, uint64_t option, uint32_t reserved0,
                                    uint64_t reserved1);
int sceVideoOutRegisterBuffers2(int handle, int set_index, int start_index, void *buffers,
                                int count, void *attr, int category, void *option);
int sceVideoOutUnregisterBuffers(int handle, int set_index);
int sceVideoOutSubmitFlip(int handle, int index, int flip_mode, int64_t flip_arg);
int sceVideoOutConfigureOutput(int handle, uint64_t mode, const void *options, const void *r0,
                               uint64_t r1);

int scePadInit(void);
int scePadOpen(int user, int type, int index, const void *param);
int scePadGetHandle(int user, int type, int index);
int scePadVrControllerReadState(int handle, void *state);
int sceVideoOutGetFlipStatus(int handle, void *status);

#define HMD2_FUNCS(X)                                                                        \
    X(int, sceHmd2Initialize, (const void *param))                                          \
    X(int, sceHmd2Open, (int user_id, int type, int index, const void *param))               \
    X(int, sceHmd2GetDeviceInformation, (void *info))                                        \
    X(int, sceHmd2GetFieldOfViewWithoutHandle, (void *fov))                                  \
    X(SizeAlign, sceHmd2ReprojectionQueryBufferSizeAlign, (void))                            \
    X(SizeAlign, sceHmd2ReprojectionQueryDisplayBufferSizeAlign, (void))                     \
    X(int, sceHmd2ReprojectionInitialize, (const void *param, const void *reserved))         \
    X(int, sceHmd2ReprojectionEnableVrMode, (uint64_t mode))                                 \
    X(int, sceHmd2ReprojectionDisableVrMode, (void))                                         \
    X(int, sceHmd2ReprojectionBeginFrame, (uint64_t frame))                                  \
    X(int, sceHmd2ReprojectionGetPredictedDisplayTime, (uint64_t frame, uint64_t *time))     \
    X(int, sceHmd2ReprojectionSetParam, (uint32_t buffer, uint64_t frame, const void *param, \
                                         const void *trace))                               \
    X(int, sceHmd2ReprojectionSetRenderConfig, (uint64_t half_rate, uint64_t r0, uint64_t r1)) \
    X(int, sceHmd2ReprojectionTerminate, (void))                                           \
    X(int, sceHmd2Close, (int handle))                                                     \
    X(int, sceHmd2Terminate, (void))
#define VRTRACKER2_FUNCS(X)                                                                  \
    X(int, sceVrTracker2QueryMemory, (const void *param, void *out))                         \
    X(int, sceVrTracker2Initialize, (const void *param))                                     \
    X(int, sceVrTracker2RegisterDevice, (int type, int handle))                              \
    X(int, sceVrTracker2GetResult, (const void *param, void *result))                        \
    X(int, sceVrTracker2UnregisterDevice, (int handle))                                      \
    X(int, sceVrTracker2Finalize, (void))
#define DECLARE_PTR(ret, name, args) static ret(*name) args;
HMD2_FUNCS(DECLARE_PTR)
VRTRACKER2_FUNCS(DECLARE_PTR)

#define SYSMODULE_HMD2 0x12a
#define SYSMODULE_VRTRACKER2 0x12b
#define VR_MODE_90HZ 0x2000c
#define VR_MODE_120HZ 0x2000f
#define VR_QUEUE_FULL ((int)0x8A72001A)
#define VO_BUSY ((int)0x80290009)


/* -- module binding (PS5VR's) ----------------------------------------------- */
typedef struct { const char *name; uint32_t offset; } export_sig_t;
/* A table's anchor: a C string (its NUL compared too) at va in the library's read-only data, or, with len, that
 * many bytes there. Bytes are for builds whose strings all sit where another build's do (6.02 and 6.50's
 * VrTracker2: same strings at the same places, exports 0xb0 apart), so only their other read-only data tells
 * them apart (gen_export_table.py --unlike). */
typedef struct { uint32_t va; const char *text; uint32_t len; } export_anchor_t;
typedef struct {
    int fw;
    const export_sig_t *exports;
    size_t count;
    const export_anchor_t *anchor;
} export_table_t;
#define COUNT(a) (sizeof(a) / sizeof *(a))
#include "../../pc/ps5xr/runtime/src/vr_exports.h" /* Existing, version-checked PS5XR device imports. */

typedef struct { const char *name; void **slot; } slot_t;
#define SLOT(ret, name, args) {#name, (void **)&name},
static slot_t kHmd2Slots[] = {HMD2_FUNCS(SLOT)};
static slot_t kVrTracker2Slots[] = {VRTRACKER2_FUNCS(SLOT)};

typedef struct {
    uint64_t size;
    char name[256];
    struct { uint64_t addr; uint32_t size; int32_t prot; } seg[4];
    uint32_t nseg;
    uint8_t fingerprint[20];
} module_info_t;
int sceKernelGetModuleInfo(int handle, module_info_t *info);
int sceKernelGetModuleList(int32_t *handles, size_t num, size_t *actual);
typedef struct { uint64_t size; char text[0x1c]; uint32_t version; } sw_version_t;
int sceKernelGetSystemSwVersion(sw_version_t *version);
static int load_sysmodule(uint32_t id, const char *name)
{
    sceSysmoduleLoadModule(id);
    char path[128];
    snprintf(path, sizeof path, "/%s/common/lib/%s.sprx", sceKernelGetFsSandboxRandomWord(), name);
    int res = 0;
    int h = sceKernelLoadStartModule(path, 0, NULL, 0, NULL, &res);
    return h;
}

static uintptr_t module_base(int h, const char *file, module_info_t *mi)
{
    memset(mi, 0, sizeof *mi);
    mi->size = sizeof *mi;
    if (sceKernelGetModuleInfo(h, mi) != 0)
        return 0;
    mi->name[sizeof mi->name - 1] = 0;
    const char *slash = strrchr(mi->name, '/');
    if (strcmp(slash ? slash + 1 : mi->name, file) != 0)
        return 0;
    uintptr_t base = 0;
    for (unsigned i = 0; i < mi->nseg && i < 4; i++)
        if (!base || mi->seg[i].addr < base)
            base = mi->seg[i].addr;
    return base;
}

static int anchor_matches(const module_info_t *mi, uintptr_t base, const export_anchor_t *anchor)
{
    const uintptr_t want = base + anchor->va;
    const size_t len = anchor->len ? anchor->len : strlen(anchor->text) + 1;
    for (unsigned i = 0; i < mi->nseg && i < 4; i++) {
        const uintptr_t lo = mi->seg[i].addr, hi = lo + mi->seg[i].size;
        if (want >= lo && want + len <= hi && (mi->seg[i].prot & 1))
            return memcmp((const void *)want, anchor->text, len) == 0;
    }
    return 0;
}

static int resolve_module(int h, const char *file, slot_t *slots, size_t n,
                          const export_table_t *tables, size_t tables_n)
{
    module_info_t mi;
    uintptr_t base = 0;
    const export_table_t *t = NULL;
    int tried_base = 0, ok = 1;
    for (size_t i = 0; i < n; i++) {
        if (sceKernelDlsym(h, slots[i].name, slots[i].slot) == 0 && *slots[i].slot)
            continue;
        if (!tried_base) {
            base = module_base(h, file, &mi);
            for (size_t k = 0; base && k < tables_n && !t; k++)
                if (anchor_matches(&mi, base, tables[k].anchor))
                    t = &tables[k];
            tried_base = 1;
        }
        *slots[i].slot = NULL;
        for (size_t j = 0; t && j < t->count; j++)
            if (!strcmp(t->exports[j].name, slots[i].name))
                *slots[i].slot = (void *)(base + t->exports[j].offset);
        if (!*slots[i].slot) ok = 0;
    }
    return ok ? 0 : -1;
}
