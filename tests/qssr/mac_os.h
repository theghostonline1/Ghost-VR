/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * mac_os.h: qssr_os.h for the tests, an x86-64 Mac process. "Direct memory" is a file, so the simulated GPU, another
 * process, sees what the library put there and the other way round. */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>

static int t_file = -1, t_pro, t_no_memory, t_held; /* the direct memory's file; a PS5 Pro; none left; blocks taken */
static uint64_t t_next, t_most = UINT64_MAX; /* t_most: no bigger block is left */
static size_t t_library;
static struct { uint64_t va, at, size; } t_map[64];
static int t_maps;
static bool t_far_taken; /* as in a Quest game on the console: no room from 0xF800000000 up, where QSSR asks for its memory */

static PS_CALL int os_map(void **address, size_t size, int protection, int flags, int64_t at, size_t align)
{
    (void)protection, (void)flags;
    align = align < 0x4000 ? 0x4000 : align;
    if (!size || (size | (uint64_t)at) & 0x3FFF || (uintptr_t)*address & 0x3FFF) { /* whole pages of 16 KB, as the console has it */
        fprintf(stderr, "os_map: %zu bytes from %llx at %p\n", size, (unsigned long long)at, *address);
        return (int)0x80020016;
    }
    if (t_far_taken && (uintptr_t)*address >> 32 >= 0xF8)
        return (int)0x8002000C;
    static uint64_t high = 0xB00000000; /* the simulated GPU is a process of its own and needs the same addresses: far from what it has itself */
    uint8_t *const wide = *address ? NULL : mmap((void *)(uintptr_t)high, size + align, PROT_NONE, MAP_PRIVATE | MAP_ANON, -1, 0);
    high += *address ? 0 : (size + 2 * align + 0xFFFFFF) & ~(uint64_t)0xFFFFFF;
    if (wide == MAP_FAILED)
        return (int)0x80020016;
    uint8_t *const to = wide ? wide + (align - 1 - ((uintptr_t)wide + align - 1) % align) : *address;
    void *const p = mmap(to, size, PROT_READ | PROT_WRITE, MAP_SHARED | (wide ? MAP_FIXED : 0), t_file, at);
    if (p == MAP_FAILED || (uintptr_t)p & 0x3FFF)
        return (int)0x80020016;
    if (wide && to > wide)
        munmap(wide, (size_t)(to - wide));
    if (wide && to < wide + align)
        munmap(to + size, (size_t)(wide + align - to));
    *address = p;
    t_map[t_maps].va = (uint64_t)(uintptr_t)p, t_map[t_maps].at = (uint64_t)at, t_map[t_maps++].size = size;
    return 0;
}
static PS_CALL int os_unmap(void *address, size_t size)
{
    for (int i = 0; i < t_maps; i++)
        if (t_map[i].va == (uint64_t)(uintptr_t)address)
            t_map[i] = t_map[--t_maps];
    return munmap(address, size) ? (int)0x80020016 : 0;
}
static PS_CALL int os_protect(const void *address, size_t size, int protection)
{
    const uintptr_t from = (uintptr_t)address & ~(uintptr_t)0xFFF, to = ((uintptr_t)address + size + 0xFFF) & ~(uintptr_t)0xFFF;
    return mprotect((void *)from, to - from, (protection & 1 ? PROT_READ : 0) | (protection & 2 ? PROT_WRITE : 0) | (protection & 4 ? PROT_EXEC : 0));
}
static int os_take_memory(uint64_t size, uint64_t align, uint64_t *at)
{
    if (t_no_memory || size > t_most)
        return -1;
    t_next = (t_next + align - 1) & ~(align - 1);
    *at = t_next, t_next += (size + 0xFFFF) & ~UINT64_C(0xFFFF), t_held++;
    return ftruncate(t_file, (off_t)t_next);
}
static void os_give(void *base, uint64_t at, uint64_t size)
{
    (void)at, t_held--;
    if (base)
        munmap(base, size);
}
/* the library itself: private memory, a shared file's may not run here. The tests copy it out. */
static int os_take(uint64_t size, uint64_t *at, void **base)
{
    if (t_no_memory)
        return -1;
    *at = 0, t_library = size, *base = mmap((void *)0x900000000, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0), t_held++;
    return *base == MAP_FAILED ? -1 : 0;
}
static bool os_is_pro(void) { return t_pro != 0; }
/* the console's graphics queue: the tests read what came, the simulated GPU runs it later */
static uint32_t t_sent[8], t_sends, *t_words;
static int t_refuse; /* the queue takes nothing */
static void os_flush(const void *at, size_t size) { (void)at, (void)size; }
static bool t_blind; /* the driver's submissions can't be seen */
static void (*t_seen)(const uint32_t *words, uint32_t count);
static bool os_watch(void (*seen)(const uint32_t *words, uint32_t count)) { t_seen = t_blind ? NULL : seen; return !t_blind; }
static void os_unwatch(void) { t_seen = NULL; }
static void os_nap(void) { usleep(10); }
static int os_send(uint32_t *words, uint32_t count)
{
    if (t_refuse)
        return t_refuse;
    t_words = words, t_sent[t_sends++ & 7] = count;
    return 0;
}
