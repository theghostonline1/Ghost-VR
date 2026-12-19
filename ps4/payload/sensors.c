/* The console's own sensors for the performance view of a PS4 game (agent perf.c): temperatures, the processor's clock,
 * the chip's power and the fan. All of them only read, here and not in the game, and only while the player looks at
 * them. Looked up by name, so a firmware without one shows one number less. Their shapes: ps5-payload-sdk's
 * samples/hwinfo, drakmor's ps5-hwinfo (the power block: eight rails of milliwatts, millivolts, milliamperes in 0x70
 * bytes) and ps5upload's hw_info.c (the fan's duty).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <dlfcn.h>
#include <string.h>

#include "perf.h"
#include "sensors.h"

void sensors_read(prf_sensors *out, int power) {
  static int looked;
  static int (*cpu)(int *), (*soc)(int, int *), (*watts)(void *), (*fan)(uint16_t *, void *);
  static long (*hz)(void);
  if (!looked) {
    looked = 1;
    cpu = (int (*)(int *))dlsym(RTLD_DEFAULT, "sceKernelGetCpuTemperature");
    soc = (int (*)(int, int *))dlsym(RTLD_DEFAULT, "sceKernelGetSocSensorTemperature");
    hz = (long (*)(void))dlsym(RTLD_DEFAULT, "sceKernelGetCpuFrequency");
    watts = (int (*)(void *))dlsym(RTLD_DEFAULT, "sceKernelGetSocPowerConsumption");
    fan = (int (*)(uint16_t *, void *))dlsym(RTLD_DEFAULT, "sceKernelGetCurrentFanDuty");
  }
  int t = 0;
  out->cpu_c = cpu && cpu(&t) == 0 ? prf_sane(t, 10, 120) : 0;
  t = 0;
  out->gpu_c = soc && soc(0, &t) == 0 ? prf_sane(t, 10, 120) : 0;
  out->mhz = hz ? prf_sane(hz() / 1000000, 500, 6000) : 0;
  if (!power)
    return;
  static uint32_t block[64]; /* the power call fills 0x70 bytes; room for a longer one */
  long mw = 0;
  memset(block, 0, sizeof block);
  if (watts && watts(block) == 0)
    for (int rail = 0; rail < 8; rail++)
      mw += prf_sane((long)block[rail * 3], 0, 400000);
  out->watts = prf_sane(mw / 1000, 5, 450);
  uint16_t duty = 0;
  memset(block, 0, sizeof block);
  out->fan = fan && fan(&duty, block) == 0 ? prf_sane(duty <= 100 ? duty : (duty * 100 + 127) / 255, 1, 100) : 0;
}
