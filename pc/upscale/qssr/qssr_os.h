/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * qssr_os.h: the memory QSSR runs in. On the console direct memory both the CPU and the GPU see, as the Vulkan driver takes
 * its own; code gets its permission after it is written, as Wine does it there. The tests have theirs (tests/qssr). */
#ifndef QSSR_OS_H
#define QSSR_OS_H

#include "agc_pm4.h"

#ifdef QSSR_TEST_OS
#include QSSR_TEST_OS
#else
#include "xr_gpustart.h"

extern int sceKernelAllocateDirectMemory(int64_t start, int64_t end, size_t size, size_t align, int type, int64_t *at);
extern int sceKernelAllocateMainDirectMemory(size_t size, size_t align, int type, int64_t *at);
extern int sceKernelReleaseDirectMemory(int64_t at, size_t size);
extern int sceKernelMapDirectMemory(void **address, size_t size, int protection, int flags, int64_t at, size_t align);
extern int sceKernelMunmap(void *address, size_t size);
extern int sceKernelMprotect(const void *address, size_t size, int protection);
extern size_t sceKernelGetDirectMemorySize(void);

enum { OS_DIRECT_TYPE = 12, OS_ALL = 0x33, OS_CPU = 3, OS_RUN = 5 }; /* 12, the driver's: cached, seen by both; ALL: CPU and GPU read and write */

static PS_CALL int os_map(void **address, size_t size, int protection, int flags, int64_t at, size_t align)
{
    return sceKernelMapDirectMemory(address, size, protection, flags, at, align);
}
static PS_CALL int os_unmap(void *address, size_t size) { return sceKernelMunmap(address, size); }
/* 1 read, 2 write, 4 run, 0x10 and 0x20 the GPU's */
static PS_CALL int os_protect(const void *address, size_t size, int protection) { return sceKernelMprotect(address, size, protection); }

static int os_take_memory(uint64_t size, uint64_t align, uint64_t *at)
{
    int64_t p = 0;
    align = align < 0x10000 ? 0x10000 : align, size = (size + 0xFFFF) & ~UINT64_C(0xFFFF);
    if (sceKernelAllocateDirectMemory(0, (int64_t)sceKernelGetDirectMemorySize(), size, align, OS_DIRECT_TYPE, &p) &&
        sceKernelAllocateMainDirectMemory(size, align, OS_DIRECT_TYPE, &p)) /* where Wine takes the game's */
        return -1;
    *at = (uint64_t)p;
    return 0;
}
static void os_give(void *base, uint64_t at, uint64_t size)
{
    size = (size + 0xFFFF) & ~UINT64_C(0xFFFF);
    if (base)
        sceKernelMunmap(base, size);
    sceKernelReleaseDirectMemory((int64_t)at, size);
}
static int os_take(uint64_t size, uint64_t *at, void **base)
{
    if (os_take_memory(size, 0x10000, at))
        return -1;
    size = (size + 0xFFFF) & ~UINT64_C(0xFFFF);
    /* Code may not be mapped, only made of what is mapped (Wine's pw_wine_dmem_ps5.c). Tried on a page before anything is in
     * it; memory the GPU has no part in, should the console mind that. The library opens to the GPU what it needs itself */
    static const int ways[2] = {OS_ALL, OS_CPU};
    for (int i = 0; i < 2; i++) {
        *base = NULL;
        if (sceKernelMapDirectMemory(base, size, ways[i], 0, (int64_t)*at, 0x10000) || !*base)
            continue;
        if (!sceKernelMprotect(*base, 0x4000, OS_RUN) && !sceKernelMprotect(*base, 0x4000, ways[i]))
            return 0;
        sceKernelMunmap(*base, size);
    }
    sceKernelReleaseDirectMemory((int64_t)*at, size);
    return -1;
}
/* The console's own graphics queue, which the Vulkan driver's submissions go through too, in the order they come. JohninNL
 * showed that QSSR's commands run this way between a title's Vulkan work (PS5_QSSRProbe); the driver does it the same
 * (Mihawk's RADV for the PS5, radv_ps5_submit). It is found by name: a title that has no graphics library has no driver. */
static void os_flush(const void *at, size_t size) /* what the CPU wrote is in memory, what it has of it is forgotten */
{
    __builtin_ia32_mfence();
    for (uintptr_t p = (uintptr_t)at & ~(uintptr_t)63; p < (uintptr_t)at + size; p += 64)
        __builtin_ia32_clflush((const void *)p);
    __builtin_ia32_mfence();
}
static int os_send(uint32_t *words, uint32_t count)
{
    extern int sceKernelDlsym(int handle, const char *name, void **address);
    extern int psvr2_module_data(const char *file, int *handle, uintptr_t at[4], uint32_t size[4], int prot[4]); /* pc/ps5xr psvr2.c */
    static int (*submit)(const void *);
    if (!submit) {
        int module = -1, prot[4];
        uintptr_t at[4];
        uint32_t size[4];
        void *fn = NULL;
        if (psvr2_module_data("libSceAgcDriver.sprx", &module, at, size, prot) < 0 || sceKernelDlsym(module, "sceAgcDriverSubmitDcb", &fn) || !fn)
            return -1;
        memcpy(&submit, &fn, sizeof fn);
    }
    os_flush(words, count * 4u);
    const struct { void *words; uint32_t count; uint8_t flag, reserved[3]; } d = {.words = words, .count = count};
    return submit(&d);
}
/* `seen` gets every submission of the Vulkan driver's just before it goes to the GPU. false: that call isn't found */
static struct { gpustart_call call; void (*seen)(const uint32_t *words, uint32_t count); bool tried; } submits;
static int os_submits(const void *description)
{
    const struct { const uint32_t *words; uint32_t count; } *const d = description;
    if (d && d->words)
        submits.seen(d->words, d->count);
    return ((int (*)(const void *))submits.call.real)(description);
}
static bool os_watch(void (*seen)(const uint32_t *words, uint32_t count))
{
    if (submits.tried)
        return submits.call.slot;
    unsigned found = 0;
    submits.tried = true, submits.seen = seen;
    if (!gpustart_find(&submits.call, "libSceAgcDriver.sprx", "sceAgcDriverSubmitDcb", &found) || !gpustart_put(&submits.call, (void *)os_submits))
        submits.call.slot = NULL;
    return submits.call.slot;
}
static void os_unwatch(void)
{
    if (submits.call.slot)
        gpustart_put(&submits.call, submits.call.real);
    submits.call.slot = NULL, submits.tried = false;
}
static void os_nap(void) { extern int sceKernelUsleep(unsigned us); sceKernelUsleep(50); }
/* What sceKernelIsTrinityMode reads, which the SDK has no name for: the chip, then whether this title runs as a Pro's (from
 * JohninNL's notes on libkernel 14.42). A Pro that runs it as a standard PS5 answers no there, and so here. */
static bool os_is_pro(void)
{
    extern int sysctlbyname(const char *name, void *old, size_t *old_size, const void *new_value, size_t new_size);
    uint32_t chip = 0, mode = 0;
    size_t n = sizeof chip;
    if (sysctlbyname("hw.sce_main_socid", &chip, &n, NULL, 0) || (chip & ~0x1Fu) != 0x840FC0)
        return false;
    n = sizeof mode;
    return sysctlbyname("kern.gjevmtrb", &mode, &n, NULL, 0) || mode;
}
#endif
#endif
