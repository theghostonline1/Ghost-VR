// SPDX-License-Identifier: GPL-3.0-or-later
// Ghost VR's backing store for PS5 React's process-lifetime mspace.
// Only the app_heap.c translation unit includes this file.
#pragma once
#include <stddef.h>
#include <stdint.h>

int64_t sceKernelGetDirectMemorySize(void);
int sceKernelAvailableDirectMemorySize(int64_t start, int64_t end, size_t alignment,
                                      int64_t *found, size_t *size);
int sceKernelAllocateDirectMemory(int64_t start, int64_t end, size_t bytes, size_t alignment,
                                 int type, int64_t *offset);
int sceKernelMapDirectMemory(void **address, size_t bytes, int prot, int flags,
                            int64_t offset, size_t alignment);
int sceKernelMunmap(void *address, size_t bytes);
int sceKernelReleaseDirectMemory(int64_t offset, size_t bytes);
void *sceLibcMspaceCreate(const char *name, void *base, size_t size, unsigned flags);

// Called once under the platform allocator's initialization guard, and only on a
// start for the loft (psvr2/mode.h). No malloc, C++ constructors or logging here.
// The 2880x1620 UI plus a full cover grid exhausted a 128 MiB flexible heap on
// PS5; on top of that come the loft's three UI snapshots (61 MB) and its letters.
// Leave flexible memory for system libraries and stacks, and keep at least 1 GiB
// of direct memory available for display buffers, including the three 4096x4096
// stereo pairs and the loft.
static int gv_direct_heap(void **base, size_t *size, void **mspace)
{
    const size_t mib = 1024u * 1024u, alignment = 2 * mib;
    const size_t bytes = 512 * mib, reserve = 1024 * mib;
    const int64_t end = sceKernelGetDirectMemorySize();
    int64_t found = 0, offset = 0;
    size_t available = 0;
    if (end <= 0 || sceKernelAvailableDirectMemorySize(0, end, alignment, &found, &available)
        || available < bytes + reserve)
        return 0;

    // Write-back, CPU read/write. Only the display's separate eye buffers
    // need GPU access. A failed attempt falls back to the platform heap.
    void *address = NULL;
    if (sceKernelAllocateDirectMemory(0, end, bytes, alignment, 12, &offset))
        return 0;
    if (sceKernelMapDirectMemory(&address, bytes, 0x03, 0, offset, alignment)) {
        sceKernelReleaseDirectMemory(offset, bytes);
        return 0;
    }
    void *space = sceLibcMspaceCreate("ghost-vr", address, bytes, 0);
    if (!space) {
        sceKernelMunmap(address, bytes);
        sceKernelReleaseDirectMemory(offset, bytes);
        return 0;
    }
    // The title owns the successful mapping until process exit. The same
    // heap must remain usable by the last C++ destructor after VR shutdown.
    *base = address;
    *size = bytes;
    *mspace = space;
    return 1;
}
