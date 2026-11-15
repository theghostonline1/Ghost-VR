// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
#include "gv_vdec.h"

#include "sce_kernel_mem.h"
#include "sce_videodec2.h"

#include <spdlog/spdlog.h>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

namespace gv::ps5
{
namespace
{
constexpr size_t align16k(size_t v)
{
	return (v + 0x3fff) & ~size_t(0x3fff);
}

constexpr int memory_type = 12;   // as EVO Player and ProsperoLight allocate it
constexpr int prot_cpu_gpu = 0x33; // CPU r/w + GPU all
constexpr size_t input_bytes = 0x800000; // one access unit, 8 MiB (a 4K IDR is a few hundred KB)

struct reserved_queue
{
	void * queue = nullptr;
	int64_t phys = -1;
	void * mem = nullptr;
	size_t len = 0;
	bool used = false;
};

std::mutex pool_mutex;
std::array<reserved_queue, 6> pool;
int pool_count = 0;
bool module_loaded = false;
std::string last_error;

void set_error(const std::string & e)
{
	last_error = e;
	spdlog::warn("vdec: {}", e);
}

std::string hex(int rc)
{
	char b[16];
	std::snprintf(b, sizeof b, "0x%08x", unsigned(rc));
	return b;
}

int alloc_direct(size_t len, int64_t & phys, void *& ptr)
{
	phys = -1;
	ptr = nullptr;
	int rc = sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(), len, 0x4000, memory_type, &phys);
	if (rc != 0)
		return rc;
	rc = sceKernelMapDirectMemory(&ptr, len, prot_cpu_gpu, 0, phys, 0x4000);
	if (rc != 0)
	{
		sceKernelReleaseDirectMemory(phys, len);
		phys = -1;
		ptr = nullptr;
	}
	return rc;
}

bool load_module()
{
	if (module_loaded)
		return true;
	int rc = sceSysmoduleLoadModule(SCE_SYSMODULE_VIDEODEC2);
	if (rc != 0)
	{
		set_error("sceSysmoduleLoadModule(Videodec2) " + hex(rc));
		return false;
	}
	module_loaded = true;
	return true;
}

int env_int(const char * name, int fallback)
{
	const char * v = std::getenv(name);
	return v && *v ? std::atoi(v) : fallback;
}
} // namespace

int vdec_reserve(int n)
{
	std::lock_guard lock(pool_mutex);
	if (!load_module())
		return pool_count;
	while (pool_count < n && pool_count < int(pool.size()))
	{
		auto & q = pool[pool_count];
		SceVideodec2ComputeMemoryInfo cm{};
		cm.size = sizeof cm;
		int rc = sceVideodec2QueryComputeMemoryInfo(&cm);
		if (rc != 0)
		{
			set_error("QueryComputeMemoryInfo " + hex(rc));
			break;
		}
		q.len = align16k(size_t(cm.cpu_gpu_size));
		if ((rc = alloc_direct(q.len, q.phys, q.mem)) != 0)
		{
			set_error("compute queue memory " + hex(rc));
			break;
		}
		cm.cpu_gpu = q.mem;
		cm.cpu_gpu_size = q.len;
		SceVideodec2ComputeConfigInfo cc{};
		cc.size = sizeof cc;
		rc = sceVideodec2AllocateComputeQueue(&cc, &cm, &q.queue);
		if (rc != 0 || !q.queue)
		{
			set_error("AllocateComputeQueue " + hex(rc) + (pool_count ? "" : " (asked before PS VR2's libraries?)"));
			sceKernelMunmap(q.mem, q.len);
			sceKernelReleaseDirectMemory(q.phys, q.len);
			q = {};
			break;
		}
		pool_count++;
	}
	spdlog::info("vdec: {} compute queue(s) reserved", pool_count);
	return pool_count;
}

int vdec_free_queues()
{
	std::lock_guard lock(pool_mutex);
	int n = 0;
	for (int i = 0; i < pool_count; i++)
		n += !pool[i].used;
	return n;
}

std::string vdec_last_error()
{
	std::lock_guard lock(pool_mutex);
	return last_error;
}

std::unique_ptr<vdec> vdec::create(vcodec c, uint32_t max_w, uint32_t max_h, std::string & error)
{
	std::unique_ptr<vdec> d(new vdec);
	d->codec = c;
	{
		std::lock_guard lock(pool_mutex);
		for (int i = 0; i < pool_count; i++)
			if (!pool[i].used)
			{
				pool[i].used = true;
				d->queue = i;
				break;
			}
	}
	if (d->queue < 0)
	{
		error = "no reserved compute queue left (vdec_reserve before PS VR2's libraries)";
		return nullptr;
	}
	const uint32_t w = (max_w + 15) & ~15u, h = (max_h + 15) & ~15u;
	SceVideodec2DecoderConfigInfo config{};
	config.size = sizeof config;
	config.resource_type = SCE_VIDEODEC2_RESOURCE_COMPUTE;
	if (c == vcodec::h264)
	{
		config.codec_type = SCE_VIDEODEC2_CODEC_AVC;
		config.profile = 100; // High (covers Main and Constrained Baseline streams)
		// The level the stream declares, not what its size needs: Videodec2 refuses an SPS above max_level
		// (0x811d0302 on every frame), and PC encoders pick the level from the bitrate. 5.2 = EVO Player's 4K.
		config.max_level = 52;
	}
	else
	{
		config.codec_type = SCE_VIDEODEC2_CODEC_HEVC;
		config.profile = 1; // Main
		// general_level_idc (x30), the level the stream declares rather than what its size needs: Videodec2
		// refuses an SPS above max_level (0x811d0302 on every frame), and PC encoders pick it from the bitrate
		// (console 11-14: the Mac server's VideoToolbox wrote 5.0 = 150 for a 768x768 eye at 25 Mbps, 5.2 = 156
		// at 50; NVENC/VAAPI/x265 go up to 6.x). 6.1 = 183, as EVO Player runs its largest pictures.
		config.max_level = 183;
	}
	config.max_width = int32_t(w);
	config.max_height = int32_t(h);
	config.max_dpb_frames = -1; // the decoder sizes its DPB (EVO Player's production setting)
	config.pipeline_depth = uint32_t(env_int("GV_VDEC_DEPTH", 1)); // a live stream: one in flight
	{
		std::lock_guard lock(pool_mutex);
		config.compute_queue = uint64_t(uintptr_t(pool[d->queue].queue));
	}
	config.cpu_affinity = 0x3f;
	config.cpu_priority = 700;
	config.optimize_progressive = 1;

	SceVideodec2DecoderMemoryInfo mem{};
	mem.size = sizeof mem;
	int rc = sceVideodec2QueryDecoderMemoryInfo(&config, &mem);
	if (rc != 0)
	{
		error = "QueryDecoderMemoryInfo " + hex(rc);
		return nullptr;
	}
	d->cpu_len = align16k(size_t(mem.cpu_size));
	if (d->cpu_len)
	{
		rc = sceKernelMapNamedFlexibleMemory(&d->cpu, d->cpu_len, 0x03, 0, "GvVdecCpu");
		if (rc != 0 || !d->cpu)
		{
			error = "decoder CPU memory " + hex(rc);
			d->cpu = nullptr;
			return nullptr;
		}
	}
	mem.cpu = d->cpu;
	d->gpu.len = align16k(size_t(mem.gpu_size));
	d->cpu_gpu.len = align16k(size_t(mem.cpu_gpu_size));
	d->frame_bytes = align16k(size_t(mem.max_frame_size));
	d->input.len = input_bytes;
	d->frame.len = d->frame_bytes * frame_slots;
	if (!d->frame_bytes)
	{
		error = "decoder asks for no frame memory";
		return nullptr;
	}
	for (auto * r: {&d->gpu, &d->cpu_gpu, &d->input, &d->frame})
	{
		if (!r->len)
			continue;
		if ((rc = alloc_direct(r->len, r->phys, r->ptr)) != 0)
		{
			error = "direct memory (" + std::to_string(r->len >> 10) + " KB) " + hex(rc);
			return nullptr;
		}
	}
	mem.gpu = d->gpu.ptr;
	mem.gpu_size = d->gpu.len;
	if (d->cpu_gpu.len)
	{
		mem.cpu_gpu = d->cpu_gpu.ptr;
		mem.cpu_gpu_size = d->cpu_gpu.len;
	}
	d->frames = (uint8_t *)d->frame.ptr;
	rc = sceVideodec2CreateDecoder(&config, &mem, &d->decoder);
	if (rc != 0 || !d->decoder)
	{
		error = "CreateDecoder " + hex(rc);
		d->decoder = nullptr;
		return nullptr;
	}
	if ((rc = sceVideodec2Reset(d->decoder)) != 0)
	{
		error = "Reset " + hex(rc);
		return nullptr;
	}
	spdlog::info("vdec: {} decoder up to {}x{} (level {}), frame {} KB x {}, gpu {} KB", c == vcodec::h264 ? "H.264" : "HEVC", w, h,
	             config.max_level, d->frame_bytes >> 10, frame_slots, d->gpu.len >> 10);
	return d;
}

void vdec::release(region & r)
{
	if (r.ptr)
		sceKernelMunmap(r.ptr, r.len);
	if (r.phys >= 0)
		sceKernelReleaseDirectMemory(r.phys, r.len);
	r = {};
}

vdec::~vdec()
{
	if (decoder)
		sceVideodec2DeleteDecoder(decoder);
	for (auto * r: {&frame, &input, &cpu_gpu, &gpu})
		release(*r);
	if (cpu)
		sceKernelReleaseFlexibleMemory(cpu, cpu_len);
	if (queue >= 0)
	{
		std::lock_guard lock(pool_mutex);
		pool[queue].used = false; // the queue stays reserved for the next decoder
	}
}

void vdec::reset()
{
	if (decoder)
		sceVideodec2Reset(decoder);
}

bool vdec::decode(std::span<const uint8_t> au, uint64_t pts, vdec_picture & pic, std::string & error)
{
	error.clear();
	if (au.empty())
		return false;
	if (au.size() > input.len)
	{
		error = "access unit of " + std::to_string(au.size()) + " bytes";
		return false;
	}
	std::memcpy(input.ptr, au.data(), au.size());
	const int slot = int(n_in++ % frame_slots);
	SceVideodec2InputData in{};
	in.size = sizeof in;
	in.au = input.ptr;
	in.au_size = au.size();
	in.pts = pts;
	in.dts = UINT64_MAX;
	SceVideodec2FrameBuffer fb{};
	fb.size = sizeof fb;
	fb.buffer = frames + size_t(slot) * frame_bytes;
	fb.buffer_size = frame_bytes;
	SceVideodec2OutputInfo out{};
	out.size = sizeof out;
	int rc = sceVideodec2Decode(decoder, &in, &fb, &out);
	if (rc == 0 && !out.valid && env_int("GV_VDEC_FLUSH", 1))
	{
		// kept back: drain it (ProsperoLight's live-stream path)
		std::memset(&out, 0, sizeof out);
		out.size = sizeof out;
		rc = sceVideodec2Flush(decoder, &fb, &out);
	}
	if (rc != 0)
	{
		error = "Decode " + hex(rc);
		return false;
	}
	if (!out.valid || !out.buffer)
		return false;
	const uint8_t * p = (const uint8_t *)out.buffer;
	if (p < frames || p >= frames + frame.len)
	{
		error = "picture outside the frame pool";
		return false;
	}
	pic.offset = size_t(p - frames);
	pic.slot = int(pic.offset / frame_bytes);
	pic.width = out.width;
	pic.height = out.height;
	pic.pitch = out.pitch_bytes ? out.pitch_bytes : out.pitch;
	pic.chroma_offset = size_t(pic.pitch) * out.height; // the CbCr plane follows the padded luma rows
	pic.error = out.error != 0;
	if (out.pitch_bytes && out.pitch_bytes >= out.pitch * 2u)
	{
		error = "10-bit picture from an 8-bit decoder";
		return false;
	}
	n_out++;
	return true;
}
} // namespace gv::ps5
