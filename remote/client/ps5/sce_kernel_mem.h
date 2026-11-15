/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * The libkernel memory calls the Videodec2 decoder needs (direct memory for the
 * decoder, its compute queue and the frame pool; flexible memory for its CPU
 * workspace), declared as the PS5's libkernel exports them. On the Mac they
 * come from remote/client/sim/kernel_sim.cpp (page-aligned anonymous mappings).
 */
#ifndef GV_SCE_KERNEL_MEM_H
#define GV_SCE_KERNEL_MEM_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

int64_t sceKernelGetDirectMemorySize(void);
int sceKernelAllocateDirectMemory(int64_t search_start, int64_t search_end, size_t len, size_t alignment, int memory_type,
                                  int64_t *phys_out);
int sceKernelMapDirectMemory(void **addr, size_t len, int prot, int flags, int64_t phys, size_t alignment);
int sceKernelReleaseDirectMemory(int64_t phys, size_t len);
int sceKernelMunmap(void *addr, size_t len);
int sceKernelMapNamedFlexibleMemory(void **addr, size_t len, int prot, int flags, const char *name);
int sceKernelReleaseFlexibleMemory(void *addr, size_t len);
int sceSysmoduleLoadModule(uint16_t id);

#ifdef __cplusplus
}
#endif

#endif
