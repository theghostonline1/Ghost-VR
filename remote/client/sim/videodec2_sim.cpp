// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// Mac stand-in for libSceVideodec2 (ps5/sce_videodec2.h), for the Stream from
// PC client's decoder: the same calls, structs and sizes, decoding on
// VideoToolbox. What the console does and the decoder relies on:
//   - a compute queue (AllocateComputeQueue) is needed per decoder, and one
//     asked for after PS VR2's libraries load is refused (0x80d170ff): the
//     PS VR2 stand-in (tests/mac_runtime/hmd_psvr2.c) calls
//     gv_sim_hmd2_loaded() when the simulated Hmd2 comes up;
//   - Decode takes one whole Annex B access unit and writes the picture into
//     the frame buffer it is given: NV12, luma rows at a pitch padded to 256
//     bytes, rows padded to 16, CbCr right after the padded luma rows, the
//     samples as coded (no range conversion);
//   - a decoder is sized at create (max_width/height, codec), bigger pictures fail;
//   - and made for a level (max_level: H.264 level x10, HEVC general_level_idc = level x30): a stream
//     whose SPS declares a higher level fails every decode with 0x811d0302 (console 11-14: the Mac's
//     VideoToolbox wrote HEVC level 5.0, 150, for a 768x768 eye at 25 Mbps; the decoder was made for 123).
// Test switches: GV_SIM_VDEC_BUFFERED=1 Decode keeps each picture back and
// Flush hands it out (ProsperoLight's path); GV_SIM_VDEC_MS=N each decode takes
// at least N ms; GV_SIM_VDEC_FAIL_EVERY=N every Nth decode fails.
#include "../ps5/sce_videodec2.h"

#include <CoreMedia/CoreMedia.h>
#include <CoreVideo/CoreVideo.h>
#include <VideoToolbox/VideoToolbox.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

namespace
{
std::atomic<bool> hmd2_loaded{false};
std::atomic<int> queues{0};
constexpr int32_t err_queue_refused = int32_t(0x80d170ff);
constexpr int32_t err_invalid = int32_t(0x811d0101);
constexpr int32_t err_decode = int32_t(0x811d0201);
constexpr int32_t err_beyond_config = int32_t(0x811d0302); // the stream asks more than the decoder was made for

// The level an SPS NAL declares (its first bytes, emulation prevention removed); -1 if too short.
int sps_level(const uint8_t * p, size_t n, bool hevc)
{
	uint8_t raw[24];
	size_t k = 0, zeros = 0;
	for (size_t i = 0; i < n && k < sizeof raw; i++)
	{
		if (zeros >= 2 && p[i] == 3)
		{
			zeros = 0;
			continue;
		}
		zeros = p[i] ? 0 : zeros + 1;
		raw[k++] = p[i];
	}
	// HEVC: 2-byte NAL header, vps id/sub-layers/nesting (1), profile space/tier/idc (1), 32 compatibility
	// flags (4), 48 constraint flags (6), general_level_idc. H.264: NAL header, profile_idc, constraint flags,
	// level_idc.
	const size_t at = hevc ? 14 : 3;
	return k > at ? raw[at] : -1;
}

int env_int(const char * n, int fallback)
{
	const char * v = std::getenv(n);
	return v && *v ? std::atoi(v) : fallback;
}

uint32_t pitch_for(uint32_t w)
{
	return (w + 255) & ~255u;
}

uint32_t rows_for(uint32_t h)
{
	return (h + 15) & ~15u;
}

struct sim_queue
{
	int id;
};

struct nal
{
	const uint8_t * p;
	size_t n;
	int type;
};

struct sim_decoder
{
	uint32_t codec = 0, max_w = 0, max_h = 0;
	int32_t max_level = 0;
	bool hevc = false;
	bool level_refused = false; // the current SPS declares more than max_level
	CMVideoFormatDescriptionRef fmt = nullptr;
	VTDecompressionSessionRef session = nullptr;
	std::vector<uint8_t> vps, sps, pps;
	CVImageBufferRef last = nullptr; // set by the output callback
	OSStatus last_status = 0;
	// GV_SIM_VDEC_BUFFERED: the picture Decode kept back, handed out by Flush
	bool held = false;
	SceVideodec2FrameBuffer held_fb{};
	SceVideodec2OutputInfo held_out{};
	uint64_t n = 0;

	~sim_decoder()
	{
		if (session)
		{
			VTDecompressionSessionInvalidate(session);
			CFRelease(session);
		}
		if (fmt)
			CFRelease(fmt);
		if (last)
			CVBufferRelease(last);
	}
};

std::vector<nal> split(const uint8_t * p, size_t n, bool hevc)
{
	std::vector<nal> out;
	size_t i = 0, start = SIZE_MAX;
	auto push = [&](size_t end) {
		if (start == SIZE_MAX || end <= start)
			return;
		while (end > start && p[end - 1] == 0) // trailing zero bytes belong to the next start code
			end--;
		int t = hevc ? (p[start] >> 1) & 0x3f : p[start] & 0x1f;
		out.push_back({p + start, end - start, t});
	};
	while (i + 3 <= n)
	{
		if (p[i] == 0 && p[i + 1] == 0 && p[i + 2] == 1)
		{
			push(i);
			i += 3;
			start = i;
			continue;
		}
		i++;
	}
	push(n);
	return out;
}

void on_output(void * ref, void *, OSStatus status, VTDecodeInfoFlags, CVImageBufferRef image, CMTime, CMTime)
{
	auto * d = (sim_decoder *)ref;
	d->last_status = status;
	if (d->last)
		CVBufferRelease(d->last);
	d->last = image ? CVBufferRetain(image) : nullptr;
}

bool make_session(sim_decoder & d)
{
	if (d.session)
	{
		VTDecompressionSessionInvalidate(d.session);
		CFRelease(d.session);
		d.session = nullptr;
	}
	if (d.fmt)
	{
		CFRelease(d.fmt);
		d.fmt = nullptr;
	}
	OSStatus r;
	if (d.hevc)
	{
		const uint8_t * sets[] = {d.vps.data(), d.sps.data(), d.pps.data()};
		const size_t sizes[] = {d.vps.size(), d.sps.size(), d.pps.size()};
		r = CMVideoFormatDescriptionCreateFromHEVCParameterSets(nullptr, 3, sets, sizes, 4, nullptr, &d.fmt);
	}
	else
	{
		const uint8_t * sets[] = {d.sps.data(), d.pps.data()};
		const size_t sizes[] = {d.sps.size(), d.pps.size()};
		r = CMVideoFormatDescriptionCreateFromH264ParameterSets(nullptr, 2, sets, sizes, 4, &d.fmt);
	}
	if (r != noErr)
		return false;
	// the samples as coded: ask for the stream's own range so nothing converts them
	bool full = false;
	if (CFTypeRef v = CMFormatDescriptionGetExtension(d.fmt, kCMFormatDescriptionExtension_FullRangeVideo))
		full = CFGetTypeID(v) == CFBooleanGetTypeID() && CFBooleanGetValue((CFBooleanRef)v);
	int32_t pf = full ? kCVPixelFormatType_420YpCbCr8BiPlanarFullRange : kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange;
	CFNumberRef pfn = CFNumberCreate(nullptr, kCFNumberSInt32Type, &pf);
	const void * k[] = {kCVPixelBufferPixelFormatTypeKey};
	const void * v[] = {pfn};
	CFDictionaryRef attrs = CFDictionaryCreate(nullptr, k, v, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	VTDecompressionOutputCallbackRecord cb{on_output, &d};
	r = VTDecompressionSessionCreate(nullptr, d.fmt, nullptr, attrs, &cb, &d.session);
	CFRelease(attrs);
	CFRelease(pfn);
	return r == noErr;
}

// The picture VideoToolbox gave, laid out in the frame buffer as the console lays it out
bool write_picture(sim_decoder & d, SceVideodec2FrameBuffer * fb, SceVideodec2OutputInfo * out)
{
	CVPixelBufferRef pb = d.last;
	const uint32_t w = uint32_t(CVPixelBufferGetWidth(pb)), h = uint32_t(CVPixelBufferGetHeight(pb));
	const uint32_t pitch = pitch_for(w), rows = rows_for(h);
	const size_t need = size_t(pitch) * rows * 3 / 2;
	if (w > d.max_w || h > d.max_h || need > fb->buffer_size)
		return false;
	CVPixelBufferLockBaseAddress(pb, kCVPixelBufferLock_ReadOnly);
	auto * dst = (uint8_t *)fb->buffer;
	for (int plane = 0; plane < 2; plane++)
	{
		const auto * src = (const uint8_t *)CVPixelBufferGetBaseAddressOfPlane(pb, plane);
		const size_t sp = CVPixelBufferGetBytesPerRowOfPlane(pb, plane);
		const uint32_t ph = plane ? (h + 1) / 2 : h, prow = plane ? rows / 2 : rows;
		uint8_t * o = dst + (plane ? size_t(pitch) * rows : 0);
		for (uint32_t y = 0; y < prow; y++)
		{
			// padding rows repeat the last coded row, padding columns stay as they were
			std::memcpy(o + size_t(y) * pitch, src + size_t(std::min(y, ph - 1)) * sp, std::min<size_t>(sp, w));
		}
	}
	CVPixelBufferUnlockBaseAddress(pb, kCVPixelBufferLock_ReadOnly);
	fb->accepted = 1;
	out->valid = 1;
	out->error = 0;
	out->picture_count = 1;
	out->codec = d.codec;
	out->width = (w + 15) & ~15u;
	out->height = rows;
	out->pitch = pitch;
	out->pitch_bytes = pitch;
	out->buffer = fb->buffer;
	out->buffer_size = need;
	return true;
}
} // namespace

extern "C" {
// The PS VR2 stand-in's Hmd2 came up: compute queues asked for from now on are refused.
__attribute__((visibility("default"))) void gv_sim_hmd2_loaded(void)
{
	if (!hmd2_loaded.exchange(true))
		std::fprintf(stderr, "videodec2 sim: PS VR2's libraries loaded, new compute queues are refused from now\n");
}

int32_t sceVideodec2QueryComputeMemoryInfo(SceVideodec2ComputeMemoryInfo * m)
{
	if (!m || m->size != sizeof *m)
		return err_invalid;
	m->cpu_gpu_size = 0x10000;
	return 0;
}

int32_t sceVideodec2AllocateComputeQueue(const SceVideodec2ComputeConfigInfo * c, const SceVideodec2ComputeMemoryInfo * m, void ** q)
{
	if (!c || c->size != sizeof *c || !m || m->size != sizeof *m || !m->cpu_gpu || m->cpu_gpu_size < 0x10000 || !q)
		return err_invalid;
	if (hmd2_loaded)
	{
		std::fprintf(stderr, "videodec2 sim: AllocateComputeQueue after PS VR2's libraries loaded: refused (0x80d170ff)\n");
		return err_queue_refused;
	}
	*q = new sim_queue{++queues};
	return 0;
}

int32_t sceVideodec2ReleaseComputeQueue(void * q)
{
	delete (sim_queue *)q;
	return 0;
}

int32_t sceVideodec2QueryDecoderMemoryInfo(const SceVideodec2DecoderConfigInfo * c, SceVideodec2DecoderMemoryInfo * m)
{
	if (!c || c->size != sizeof *c || !m || m->size != sizeof *m || c->max_width <= 0 || c->max_height <= 0)
		return err_invalid;
	if (c->codec_type != SCE_VIDEODEC2_CODEC_AVC && c->codec_type != SCE_VIDEODEC2_CODEC_HEVC)
		return err_invalid;
	const size_t frame = size_t(pitch_for(uint32_t(c->max_width))) * rows_for(uint32_t(c->max_height)) * 3 / 2;
	m->cpu_size = 1 << 20;
	m->gpu_size = frame * 7; // a DPB's worth, as the console asks about
	m->cpu_gpu_size = 0x10000;
	m->max_frame_size = frame;
	m->frame_alignment = 0x100;
	return 0;
}

int32_t sceVideodec2CreateDecoder(const SceVideodec2DecoderConfigInfo * c, const SceVideodec2DecoderMemoryInfo * m, void ** dec)
{
	if (!c || c->size != sizeof *c || !m || m->size != sizeof *m || !dec)
		return err_invalid;
	if (!c->compute_queue || !m->gpu || (m->cpu_size && !m->cpu))
		return err_invalid;
	auto * d = new sim_decoder;
	d->codec = c->codec_type;
	d->hevc = c->codec_type == SCE_VIDEODEC2_CODEC_HEVC;
	d->max_w = uint32_t(c->max_width);
	d->max_h = uint32_t(c->max_height);
	d->max_level = c->max_level;
	*dec = d;
	return 0;
}

int32_t sceVideodec2DeleteDecoder(void * dec)
{
	delete (sim_decoder *)dec;
	return 0;
}

int32_t sceVideodec2MapDirectMemory(void *, const SceVideodec2DirectMemory *)
{
	return 0;
}

int32_t sceVideodec2Reset(void * dec)
{
	auto * d = (sim_decoder *)dec;
	if (!d)
		return err_invalid;
	d->held = false;
	return 0;
}

int32_t sceVideodec2Decode(void * dec, SceVideodec2InputData * in, SceVideodec2FrameBuffer * fb, SceVideodec2OutputInfo * out)
{
	auto * d = (sim_decoder *)dec;
	if (!d || !in || in->size != sizeof *in || !fb || fb->size != sizeof *fb || !out || out->size != sizeof *out || !in->au || !in->au_size)
		return err_invalid;
	const auto t0 = std::chrono::steady_clock::now();
	d->n++;
	if (int every = env_int("GV_SIM_VDEC_FAIL_EVERY", 0); every > 0 && d->n % uint64_t(every) == 0)
		return err_decode;
	const auto nals = split((const uint8_t *)in->au, in->au_size, d->hevc);
	bool new_sets = false;
	std::vector<uint8_t> sample;
	for (const auto & u: nals)
	{
		auto keep = [&](std::vector<uint8_t> & v) {
			if (v.size() != u.n || std::memcmp(v.data(), u.p, u.n))
			{
				v.assign(u.p, u.p + u.n);
				new_sets = true;
			}
		};
		if (d->hevc ? u.type == 32 : false)
			keep(d->vps);
		else if (d->hevc ? u.type == 33 : u.type == 7)
		{
			keep(d->sps);
			const int level = sps_level(u.p, u.n, d->hevc);
			const bool refused = level > d->max_level;
			if (refused && !d->level_refused)
				std::fprintf(stderr, "videodec2 sim: SPS level %d above the decoder's max_level %d: 0x811d0302\n", level,
				             d->max_level);
			d->level_refused = refused;
		}
		else if (d->hevc ? u.type == 34 : u.type == 8)
			keep(d->pps);
		else if (d->hevc ? u.type == 35 : u.type == 9)
			continue; // access unit delimiter
		else
		{
			const uint32_t len = uint32_t(u.n);
			const uint8_t be[4] = {uint8_t(len >> 24), uint8_t(len >> 16), uint8_t(len >> 8), uint8_t(len)};
			sample.insert(sample.end(), be, be + 4);
			sample.insert(sample.end(), u.p, u.p + u.n);
		}
	}
	if (d->level_refused)
		return err_beyond_config;
	if ((new_sets || !d->session) && !d->sps.empty() && !d->pps.empty() && (!d->hevc || !d->vps.empty()))
		if (!make_session(*d))
			return err_decode;
	if (!d->session || sample.empty())
		return err_decode; // no parameter sets yet (a P frame before the first IDR)
	CMBlockBufferRef block = nullptr;
	CMSampleBufferRef sb = nullptr;
	OSStatus r = CMBlockBufferCreateWithMemoryBlock(nullptr, sample.data(), sample.size(), kCFAllocatorNull, nullptr, 0, sample.size(), 0, &block);
	const size_t sizes[] = {sample.size()};
	if (r == noErr)
		r = CMSampleBufferCreateReady(nullptr, block, d->fmt, 1, 0, nullptr, 1, sizes, &sb);
	if (r == noErr)
	{
		if (d->last)
		{
			CVBufferRelease(d->last);
			d->last = nullptr;
		}
		VTDecodeInfoFlags flags = 0;
		r = VTDecompressionSessionDecodeFrame(d->session, sb, 0, nullptr, &flags);
		VTDecompressionSessionWaitForAsynchronousFrames(d->session);
	}
	if (sb)
		CFRelease(sb);
	if (block)
		CFRelease(block);
	if (r != noErr || d->last_status != noErr || !d->last)
		return err_decode;
	if (int ms = env_int("GV_SIM_VDEC_MS", 0); ms > 0)
		std::this_thread::sleep_until(t0 + std::chrono::milliseconds(ms));
	if (env_int("GV_SIM_VDEC_BUFFERED", 0))
	{
		// kept back: written into this frame buffer, handed out by Flush
		SceVideodec2OutputInfo tmp{};
		tmp.size = sizeof tmp;
		if (!write_picture(*d, fb, &tmp))
			return err_decode;
		d->held = true;
		d->held_fb = *fb;
		d->held_out = tmp;
		out->valid = 0;
		return 0;
	}
	if (!write_picture(*d, fb, out))
		return err_decode;
	return 0;
}

int32_t sceVideodec2Flush(void * dec, SceVideodec2FrameBuffer * fb, SceVideodec2OutputInfo * out)
{
	auto * d = (sim_decoder *)dec;
	if (!d || !fb || fb->size != sizeof *fb || !out || out->size != sizeof *out)
		return err_invalid;
	if (!d->held)
	{
		out->valid = 0;
		return 0;
	}
	d->held = false;
	*out = d->held_out;
	fb->accepted = 1;
	return 0;
}
}
