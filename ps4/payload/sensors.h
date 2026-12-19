/* sensors.c. SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "perf.h"
void sensors_read(prf_sensors *out, int power); /* without `power` the watts and the fan stay as they are in out */