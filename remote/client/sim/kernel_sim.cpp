// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// Mac stand-in for the libkernel memory calls the Stream from PC client's
// decoder makes (ps5/sce_kernel_mem.h): direct memory is page-aligned
// anonymous memory at the alignment asked (16 KiB, the Mac's page too, so the
// frame pool imports into Vulkan as on the console), counted against the
// console's limit; flexible memory the same. sceSysmoduleLoadModule always works.
#include "../ps5/sce_kernel_mem.h"

#include <sys/mman.h>

#include <atomic>
#include <cstdio>
#include <map>
#include <mutex>

namespace
{
std::mutex m;
std::map<int64_t, size_t> direct; // "physical" start -> length
std::map<void *, int64_t> mapped;
int64_t next_phys = 0x100000000;
std::atomic<uint64_t> in_use{0};
constexpr int64_t limit = 4500ll << 20; // what a title gets on the console, about
} // namespace

extern "C" {
int64_t sceKernelGetDirectMemorySize(void)
{
	return limit;
}

int sceKernelAllocateDirectMemory(int64_t, int64_t, size_t len, size_t alignment, int, int64_t * phys_out)
{
	std::lock_guard lock(m);
	if (!len || (len & 0x3fff) || in_use + len > uint64_t(limit))
		return int(0x80020016); // EINVAL / ENOMEM as the kernel answers
	alignment = alignment ? alignment : 0x4000;
	next_phys = (next_phys + int64_t(alignment) - 1) & ~(int64_t(alignment) - 1);
	*phys_out = next_phys;
	direct[next_phys] = len;
	next_phys += int64_t(len);
	in_use += len;
	return 0;
}

int sceKernelMapDirectMemory(void ** addr, size_t len, int, int, int64_t phys, size_t)
{
	std::lock_guard lock(m);
	auto it = direct.find(phys);
	if (it == direct.end() || it->second < len)
		return int(0x80020016);
	void * p = mmap(nullptr, len, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
	if (p == MAP_FAILED)
		return int(0x8002000c);
	mapped[p] = phys;
	*addr = p;
	return 0;
}

int sceKernelReleaseDirectMemory(int64_t phys, size_t len)
{
	std::lock_guard lock(m);
	if (direct.erase(phys))
		in_use -= len;
	return 0;
}

int sceKernelMunmap(void * addr, size_t len)
{
	std::lock_guard lock(m);
	mapped.erase(addr);
	return munmap(addr, len) == 0 ? 0 : int(0x80020016);
}

int sceKernelMapNamedFlexibleMemory(void ** addr, size_t len, int, int, const char *)
{
	void * p = mmap(nullptr, len, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
	if (p == MAP_FAILED)
		return int(0x8002000c);
	*addr = p;
	return 0;
}

int sceKernelReleaseFlexibleMemory(void * addr, size_t len)
{
	return munmap(addr, len) == 0 ? 0 : int(0x80020016);
}

int sceSysmoduleLoadModule(uint16_t)
{
	return 0;
}
}
