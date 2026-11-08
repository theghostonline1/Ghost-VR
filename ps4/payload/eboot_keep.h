/* The game's eboot.bin, kept for its reports (eboot_keep.c).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#define EBOOT_DIR "/data/tgovr/eboot"

/* Copies the running game's eboot.bin to EBOOT_DIR unless the copy there is already this file. */
void keep_eboot(const char *title, const char *version);
/* The same from any file to any folder (host tests): 0 when the folder holds it after the call. */
int keep_eboot_from(const char *src, const char *dir, const char *title, const char *version);
