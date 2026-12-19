/* The console's own sensors for the performance view (xr_perf.h): temperatures, the processor's clock and the chip's
 * power. All of them only read. The functions are looked up by name, so a firmware without one shows one number less.
 * Their shapes: ps5-payload-sdk's samples/hwinfo and drakmor's ps5-hwinfo (the power block: eight rails of
 * milliwatts, millivolts, milliamperes in 0x70 bytes). Console only; host builds have xr_perf.c's empty one.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "xr_internal.h"
#include "xr_perf.h"

const char *sceKernelGetFsSandboxRandomWord(void);
int sceKernelLoadStartModule(const char *path, size_t argc, const void *argv, uint32_t flags, void *opt, int *res);
int sceKernelDlsym(int handle, const char *name, void **addr);

static struct {
    bool looked;
    int (*cpu)(int *);
    int (*soc)(int, int *);
    long (*clock)(void);
    int (*power)(void *);
} F;

static void look(void)
{
    F.looked = true;
    char path[96];
    const char *word = sceKernelGetFsSandboxRandomWord();
    /* loaded long ago: this hands back its handle (LESSONS.md, libScePad) */
    snprintf(path, sizeof path, "/%s/common/lib/libkernel.sprx", word ? word : "system");
    const int h = sceKernelLoadStartModule(path, 0, NULL, 0, NULL, NULL);
    static const char *const name[4] = {"sceKernelGetCpuTemperature", "sceKernelGetSocSensorTemperature",
                                        "sceKernelGetCpuFrequency", "sceKernelGetSocPowerConsumption"};
    void *fn[4] = {0};
    for (int i = 0; h > 0 && i < 4; i++)
        if (sceKernelDlsym(h, name[i], &fn[i]) != 0)
            fn[i] = NULL;
    F.cpu = (int (*)(int *))fn[0];
    F.soc = (int (*)(int, int *))fn[1];
    F.clock = (long (*)(void))fn[2];
    F.power = (int (*)(void *))fn[3];
    XRLOG("sensors: libkernel 0x%x: CPU temperature %s, chip %s, clock %s, power %s", h, fn[0] ? "yes" : "no",
          fn[1] ? "yes" : "no", fn[2] ? "yes" : "no", fn[3] ? "yes" : "no");
}

void perf_sensors(prf_sensors *out, bool power)
{
    memset(out, 0, sizeof *out);
    if (!F.looked)
        look();
    int t = 0;
    if (F.cpu && F.cpu(&t) == 0)
        out->cpu_c = prf_sane(t, 10, 120);
    t = 0;
    if (F.soc && F.soc(0, &t) == 0)
        out->gpu_c = prf_sane(t, 10, 120);
    if (F.clock)
        out->mhz = prf_sane(F.clock() / 1000000, 500, 6000);
    if (power && F.power) {
        static uint32_t block[64]; /* the call fills 0x70 bytes; room for a longer one */
        long mw = 0;
        memset(block, 0, sizeof block);
        if (F.power(block) == 0)
            for (int rail = 0; rail < 8; rail++)
                mw += prf_sane((long)block[rail * 3], 0, 400000);
        out->watts = prf_sane(mw / 1000, 5, 450);
    }
}
