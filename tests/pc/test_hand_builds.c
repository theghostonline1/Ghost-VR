/* PS5XR's hand tracking binding (psvr2.c, included here for its state) against every libSceVrHand build we
 * have, each mapped from its real bytes by tests/pc/hand_sim.c. For each build: a table in vr_exports.h
 * matches it by its anchor, the five sceVrHand* functions resolve to the build's own exports (its symbol
 * table, read by the simulation), the hand-model import is taken over (a slot holding an address in
 * VrTracker2's code) and left alone when the slot points elsewhere, and the work memory given is at least
 * what the build's sceVrHandInitialize checks InitializeParam +0x28 against. Self-checking: nothing here
 * repeats the tables' numbers.
 *
 *   test_hand_builds <libSceVrHand.sprx>...      every build, each in its own process (state is once per process)
 *   test_hand_builds one <path> <model_to_tracker> */
#include "psvr2.c"
#include <sys/wait.h>
#include <unistd.h>

struct sim_hand {
    uint8_t *base;
    size_t span;
    struct { uint64_t addr; uint32_t size; int32_t prot; } seg[4];
    unsigned nseg;
    uintptr_t exports[5];
    uintptr_t model_slot;
};
extern struct sim_hand g_hand;
int hand_sim_load(const char *path, int model_to_tracker);

/* the minimum sceVrHandInitialize checks InitializeParam +0x28 against: cmp dword [reg+0x28], imm32
 * (81 /7 with a disp8, optionally after a REX.B) in its first 0x200 bytes */
static uint32_t work_checked(const uint8_t *fn)
{
    for (int i = 0; i < 0x200; i++)
        if (fn[i] == 0x81 && fn[i + 1] >= 0x78 && fn[i + 1] <= 0x7f && fn[i + 2] == 0x28)
            return *(const uint32_t *)(fn + i + 3);
    return 0;
}

static int one(const char *path, int model_to_tracker)
{
    if (hand_sim_load(path, model_to_tracker) != 0) { printf("  %s: not loaded\n", path); return 1; }
    int bad = 0;
    const int ok = psvr2_hands_supported();
    void *got[5] = {(void *)sceVrHandInitialize, (void *)sceVrHandFinalize, (void *)sceVrHandStart,
                    (void *)sceVrHandStop, (void *)sceVrHandGetResult};
    int exports_ok = ok;
    for (int k = 0; k < 5; k++)
        exports_ok &= got[k] && (uintptr_t)got[k] == g_hand.exports[k];
    bad += !exports_ok;
    const size_t hb = hand_build();
    const uint32_t need = work_checked((const uint8_t *)g_hand.exports[0]);
    const uint32_t give = hb < COUNT(kHandBuilds) && kHandBuilds[hb].work > (64u << 20) ? kHandBuilds[hb].work : 64u << 20;
    const int work_ok = need && give >= need;
    bad += !work_ok;
    gv_hand_patch_models();
    const int patched = g_models_patched && *(uint64_t *)g_hand.model_slot == (uint64_t)(uintptr_t)gv_hand_model_read;
    const int patch_ok = model_to_tracker ? patched : !g_models_patched;
    bad += !patch_ok;
    printf("  %s: table %d, exports %s, work %u MB for its %u MB, model import %s%s\n", strrchr(path, '/') + 1,
           g_hand_fw, exports_ok ? "= its own" : "WRONG", give >> 20, need >> 20,
           patched ? "taken over" : "left alone", patch_ok ? "" : " (WRONG)");
    return bad ? 1 : 0;
}

int main(int argc, char **argv)
{
    if (argc == 4 && !strcmp(argv[1], "one")) return one(argv[2], atoi(argv[3]));
    if (argc < 2) { printf("test_hand_builds: no libSceVrHand builds given (GVR_FW_DUMPS), nothing checked\n"); return 0; }
    int fail = 0;
    for (int i = 1; i < argc; i++)
        for (int mt = 1; mt >= 0; mt--) {
            fflush(stdout);
            const pid_t pid = fork();
            if (pid == 0) {
                freopen("/dev/null", "w", stderr);
                char m[2] = {(char)('0' + mt), 0};
                execl(argv[0], argv[0], "one", argv[i], m, (char *)NULL);
                _exit(127);
            }
            int status = 0;
            waitpid(pid, &status, 0);
            if (!WIFEXITED(status) || WEXITSTATUS(status)) fail = 1;
        }
    printf("test_hand_builds: %d builds: %s\n", argc - 1, fail ? "FAIL" : "PASS");
    return fail;
}
