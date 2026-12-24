/* PS5XR's Sense trigger effect lookup (psvr2.c bind_trigger_effects and the helpers it uses, extracted
 * by tests/run.sh into pad_bind_src.inc) against a stand-in libScePad laid out as a firmware's: its
 * name lookup refused (as on the console), the anchor string in read-only data, the function in code.
 *
 *   12.40  anchor "/dev/ctrlp_sync" at 0x1b630, function at 0x84c0 (milpugeda, HLA-PSVR2 pull request 5)
 *   13.60  anchor "scePadCtrlpSyncInit Error ..." at 0x1f650, function at 0xa730
 *   other  no anchor: the exports file gv-tool wrote for this firmware, or nothing
 *   named  the name lookup answers
 *   not-listed, wrong-lib  the module list has no libScePad: found by its sandbox path, or refused
 *
 * bind_trigger_effects looks once per process, so each case runs in its own process: the binary
 * runs itself with the case as its argument. PAD_BIND_OLD expects what the code before 12.40 did. */
#define _GNU_SOURCE
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define XRLOG(...) (printf(__VA_ARGS__), putchar('\n'))
#define COUNT(a) (sizeof(a) / sizeof *(a))
#define EXPORTS_FILE exports_path
static char exports_path[512] = "/nonexistent/exports.txt";

typedef struct { uint32_t va; const char *text; uint32_t len; } export_anchor_t;
typedef struct {
    uint64_t size;
    char name[256];
    struct { uint64_t addr; uint32_t size; int32_t prot; } seg[4];
    uint32_t nseg;
    uint8_t fingerprint[20];
} module_info_t;
typedef struct { uint64_t size; char text[0x1c]; uint32_t version; } sw_version_t;

/* ---- the console, simulated ---- */
#define MOD_SIZE 0x30000
static uint32_t code_size = 0x18000; /* code first, read-only data after it, as libScePad is laid out */
static uint8_t *module;
static int dlsym_answers;
static uint32_t console_fw = 0x1240;
static void named_function(void) {}

/* A Wine title has hundreds of modules (case wine-title: 600, libScePad near the end), and the list is refused
 * when the caller's room is smaller (Beat Saber 390/403 on 13.60: `libScePad missing` though its pad calls
 * worked). Case full-path: names come as paths. */
static size_t list_size = 2;
static int full_paths;
/* Cases not-listed and wrong-lib: a Wine title's module list leaves libScePad out (asylumexp, pull request 6), so it is
 * loaded by its sandbox path, which answers with the handle of the copy that's already there, or of something else. */
static int not_listed, path_handle = 0x24;
const char *sceKernelGetFsSandboxRandomWord(void) { return "Xy12AbCdEf"; }
int sceKernelLoadStartModule(const char *path, size_t args, const void *argp, uint32_t flags, void *opt, int *res)
{
    (void)args; (void)argp; (void)flags; (void)opt; (void)res;
    return not_listed && !strcmp(path, "/Xy12AbCdEf/common/lib/libScePad.sprx") ? path_handle : (int)0x80020002;
}
int sceKernelGetModuleList(int32_t *handles, size_t num, size_t *actual)
{
    if (num < list_size) return (int)0x80020012;
    for (size_t i = 0; i < list_size; i++)
        handles[i] = 0x100 + (int32_t)i;
    handles[0] = 0x11;             /* libkernel.sprx */
    handles[list_size - 1] = not_listed ? 0x30 : 0x24; /* libScePad.sprx */
    *actual = list_size;
    return 0;
}
int sceKernelGetModuleInfo(int handle, module_info_t *mi)
{
    memset(mi, 0, sizeof *mi);
    mi->size = sizeof *mi;
    snprintf(mi->name, sizeof mi->name, "%s%s", full_paths ? "/system/common/lib/" : "",
             handle == 0x24 ? "libScePad.sprx" : handle == 0x11 ? "libkernel.sprx" : "libSceWine.prx");
    if (handle != 0x24) return 0;
    mi->nseg = 2;
    mi->seg[0].addr = (uint64_t)(uintptr_t)module;
    mi->seg[0].size = code_size;
    mi->seg[0].prot = 4; /* execute-only, as the console maps system code */
    mi->seg[1].addr = (uint64_t)(uintptr_t)module + code_size;
    mi->seg[1].size = MOD_SIZE - code_size;
    mi->seg[1].prot = 1;
    return 0;
}
int sceKernelDlsym(int handle, const char *name, void **out)
{
    (void)handle;
    if (dlsym_answers && !strcmp(name, "scePadVrControllerSetTriggerEffects")) {
        *out = (void *)named_function;
        return 0;
    }
    *out = NULL;
    return (int)0x80020003; /* the console's answer to an app asking a system library by name */
}
int sceKernelGetSystemSwVersion(sw_version_t *v)
{
    v->version = console_fw << 16;
    return 0;
}

#include "pad_bind_src.inc"

static int run_case(const char *which)
{
    module = aligned_alloc(0x4000, MOD_SIZE);
    memset(module, 0xcc, MOD_SIZE);
    uintptr_t want = 0;
    if (!strcmp(which, "12.40")) {
        memcpy(module + 0x1b630, "/dev/ctrlp_sync", 16);
#ifdef PAD_BIND_OLD
        want = 0; /* before: 13.60's offset or the exports file only */
#else
        want = 0x84c0;
#endif
    } else if (!strcmp(which, "13.60")) {
        console_fw = 0x1360;
        memcpy(module + 0x1f650, "scePadCtrlpSyncInit Error : cannot open [%08x]", 47);
        want = 0xa730;
    } else if (!strcmp(which, "other")) {
        console_fw = 0x1100;
        want = 0;
    } else if (!strcmp(which, "exports")) {
        console_fw = 0x1100;
        snprintf(exports_path, sizeof exports_path, "%s", getenv("PAD_BIND_EXPORTS"));
        want = 0x9a10;
    } else if (!strcmp(which, "named")) {
        dlsym_answers = 1;
    } else if (!strcmp(which, "wine-title") || !strcmp(which, "full-path")) {
        console_fw = 0x1360;
        memcpy(module + 0x1f650, "scePadCtrlpSyncInit Error : cannot open [%08x]", 47);
        if (!strcmp(which, "wine-title"))
            list_size = 600;
        else
            full_paths = 1;
#ifdef PAD_BIND_OLD
        want = 0; /* before: a 256-handle list and exact names */
#else
        want = 0xa730;
#endif
    } else if (!strcmp(which, "not-listed") || !strcmp(which, "wrong-lib")) {
        console_fw = 0x1360;
        memcpy(module + 0x1f650, "scePadCtrlpSyncInit Error : cannot open [%08x]", 47);
        not_listed = 1;
        if (!strcmp(which, "wrong-lib"))
            path_handle = 0x31; /* libSceWine.prx */
        else
            want = 0xa730;
    } else if (!strcmp(which, "12.40-short")) {
        /* the 12.40 string at its place, but 0x84c0 isn't code in this library: refused */
        code_size = 0x8000;
        memcpy(module + 0x1b630, "/dev/ctrlp_sync", 16);
        want = 0;
    }
    const int rc = bind_trigger_effects();
    const uintptr_t got = set_vr_trigger_effects ? (uintptr_t)set_vr_trigger_effects : 0;
    int ok;
    if (dlsym_answers)
        ok = rc == 0 && got == (uintptr_t)named_function;
    else
        ok = want ? rc == 0 && got == (uintptr_t)module + want : rc != 0 && !got;
    printf("case %s: rc %d, offset 0x%lx, want 0x%lx: %s\n", which, rc,
           (unsigned long)(got && !dlsym_answers ? got - (uintptr_t)module : 0), (unsigned long)want, ok ? "ok" : "FAIL");
    return ok ? 0 : 1;
}

int main(int argc, char **argv)
{
    if (argc > 1)
        return run_case(argv[1]);
    const char *cases[] = {"12.40", "12.40-short", "13.60", "other", "exports", "named", "wine-title", "full-path", "not-listed", "wrong-lib"};
    int fail = 0;
    for (size_t i = 0; i < COUNT(cases); i++) {
        fflush(stdout);
        pid_t pid = fork();
        if (pid == 0) {
            execl(argv[0], argv[0], cases[i], (char *)NULL);
            _exit(127);
        }
        int status = 0;
        waitpid(pid, &status, 0);
        if (!WIFEXITED(status) || WEXITSTATUS(status)) fail = 1;
    }
    printf("test_pad_bind%s: %s\n",
#ifdef PAD_BIND_OLD
           " (before)",
#else
           "",
#endif
           fail ? "FAIL" : "PASS");
    return fail;
}
