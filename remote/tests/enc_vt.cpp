// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// See enc_vt.h.
#include "enc_vt.h"

#include <CoreFoundation/CoreFoundation.h>
#include <CoreMedia/CoreMedia.h>
#include <CoreVideo/CoreVideo.h>
#include <VideoToolbox/VideoToolbox.h>

#include <cstring>
#include <mutex>

namespace gv::wivrn_remote::mac
{
namespace
{
struct frame_out
{
	std::vector<uint8_t> * out;
	bool hevc;
	bool idr = false;
	bool got = false;
	OSStatus status = 0;
};

void put_start_code(std::vector<uint8_t> & v)
{
	static const uint8_t sc[4] = {0, 0, 0, 1};
	v.insert(v.end(), sc, sc + 4);
}

void on_encoded(void *, void * frame_refcon, OSStatus status, VTEncodeInfoFlags flags, CMSampleBufferRef sample)
{
	auto * fo = static_cast<frame_out *>(frame_refcon);
	fo->status = status;
	if (status != noErr || !sample || (flags & kVTEncodeInfo_FrameDropped))
		return;

	bool sync = true;
	CFArrayRef att = CMSampleBufferGetSampleAttachmentsArray(sample, false);
	if (att && CFArrayGetCount(att) > 0)
	{
		auto d = (CFDictionaryRef)CFArrayGetValueAtIndex(att, 0);
		CFBooleanRef not_sync = nullptr;
		if (CFDictionaryGetValueIfPresent(d, kCMSampleAttachmentKey_NotSync, (const void **)&not_sync) && not_sync == kCFBooleanTrue)
			sync = false;
	}
	fo->idr = sync;

	CMFormatDescriptionRef fd = CMSampleBufferGetFormatDescription(sample);
	int nal_len_size = 4;
	if (sync && fd)
	{
		// Parameter sets (VPS/SPS/PPS or SPS/PPS) in front of the IDR, Annex B.
		size_t count = 0;
		int hdr = 4;
		if (fo->hevc)
			CMVideoFormatDescriptionGetHEVCParameterSetAtIndex(fd, 0, nullptr, nullptr, &count, &hdr);
		else
			CMVideoFormatDescriptionGetH264ParameterSetAtIndex(fd, 0, nullptr, nullptr, &count, &hdr);
		nal_len_size = hdr;
		for (size_t i = 0; i < count; i++)
		{
			const uint8_t * ps = nullptr;
			size_t ps_size = 0;
			OSStatus r = fo->hevc ? CMVideoFormatDescriptionGetHEVCParameterSetAtIndex(fd, i, &ps, &ps_size, nullptr, nullptr)
			                      : CMVideoFormatDescriptionGetH264ParameterSetAtIndex(fd, i, &ps, &ps_size, nullptr, nullptr);
			if (r == noErr && ps)
			{
				put_start_code(*fo->out);
				fo->out->insert(fo->out->end(), ps, ps + ps_size);
			}
		}
	}

	CMBlockBufferRef bb = CMSampleBufferGetDataBuffer(sample);
	if (!bb)
		return;
	size_t total = CMBlockBufferGetDataLength(bb);
	std::vector<uint8_t> avcc(total);
	if (CMBlockBufferCopyDataBytes(bb, 0, total, avcc.data()) != kCMBlockBufferNoErr)
		return;
	// Length-prefixed NAL units -> start codes
	size_t pos = 0;
	while (pos + nal_len_size <= total)
	{
		uint32_t len = 0;
		for (int i = 0; i < nal_len_size; i++)
			len = (len << 8) | avcc[pos + i];
		pos += nal_len_size;
		if (pos + len > total)
			break;
		put_start_code(*fo->out);
		fo->out->insert(fo->out->end(), avcc.begin() + pos, avcc.begin() + pos + len);
		pos += len;
	}
	fo->got = true;
}

void set_prop(VTCompressionSessionRef s, CFStringRef key, CFTypeRef value)
{
	VTSessionSetProperty(s, key, value);
}

void set_int(VTCompressionSessionRef s, CFStringRef key, int64_t v)
{
	CFNumberRef n = CFNumberCreate(nullptr, kCFNumberSInt64Type, &v);
	VTSessionSetProperty(s, key, n);
	CFRelease(n);
}

void set_float(VTCompressionSessionRef s, CFStringRef key, double v)
{
	CFNumberRef n = CFNumberCreate(nullptr, kCFNumberDoubleType, &v);
	VTSessionSetProperty(s, key, n);
	CFRelease(n);
}
} // namespace

vt_encoder::vt_encoder(const options & o) :
        opt(o)
{
	const void * spec_keys[] = {kVTVideoEncoderSpecification_EnableLowLatencyRateControl,
	                            kVTVideoEncoderSpecification_RequireHardwareAcceleratedVideoEncoder};
	const void * spec_vals[] = {kCFBooleanTrue, kCFBooleanTrue};
	CFDictionaryRef spec = CFDictionaryCreate(nullptr, spec_keys, spec_vals, 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);

	int32_t pixfmt = o.full_range ? kCVPixelFormatType_420YpCbCr8BiPlanarFullRange : kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange;
	CFNumberRef pf = CFNumberCreate(nullptr, kCFNumberSInt32Type, &pixfmt);
	CFDictionaryRef iosurf = CFDictionaryCreate(nullptr, nullptr, nullptr, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	const void * src_keys[] = {kCVPixelBufferPixelFormatTypeKey, kCVPixelBufferIOSurfacePropertiesKey};
	const void * src_vals[] = {pf, iosurf};
	CFDictionaryRef src = CFDictionaryCreate(nullptr, src_keys, src_vals, 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);

	VTCompressionSessionRef s = nullptr;
	OSStatus r = VTCompressionSessionCreate(nullptr, int32_t(o.width), int32_t(o.height), o.hevc ? kCMVideoCodecType_HEVC : kCMVideoCodecType_H264,
	                                        spec, src, nullptr, on_encoded, nullptr, &s);
	if (r != noErr)
	{
		// Low-latency rate control isn't offered for every codec / size: plain hardware session.
		CFRelease(spec);
		const void * k2[] = {kVTVideoEncoderSpecification_RequireHardwareAcceleratedVideoEncoder};
		const void * v2[] = {kCFBooleanTrue};
		spec = CFDictionaryCreate(nullptr, k2, v2, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
		r = VTCompressionSessionCreate(nullptr, int32_t(o.width), int32_t(o.height), o.hevc ? kCMVideoCodecType_HEVC : kCMVideoCodecType_H264,
		                               spec, src, nullptr, on_encoded, nullptr, &s);
	}
	CFRelease(spec);
	CFRelease(src);
	CFRelease(iosurf);
	CFRelease(pf);
	if (r != noErr)
	{
		err = "VTCompressionSessionCreate failed: " + std::to_string(r);
		return;
	}
	set_prop(s, kVTCompressionPropertyKey_RealTime, kCFBooleanTrue);
	set_prop(s, kVTCompressionPropertyKey_AllowFrameReordering, kCFBooleanFalse); // no B frames
	set_prop(s, kVTCompressionPropertyKey_ProfileLevel,
	         o.hevc ? kVTProfileLevel_HEVC_Main_AutoLevel : kVTProfileLevel_H264_High_AutoLevel);
	set_int(s, kVTCompressionPropertyKey_AverageBitRate, o.bitrate_bps);
	// BT.709 in the VUI (the range follows the pixel format)
	set_prop(s, kVTCompressionPropertyKey_ColorPrimaries, kCVImageBufferColorPrimaries_ITU_R_709_2);
	set_prop(s, kVTCompressionPropertyKey_TransferFunction, kCVImageBufferTransferFunction_ITU_R_709_2);
	set_prop(s, kVTCompressionPropertyKey_YCbCrMatrix, kCVImageBufferYCbCrMatrix_ITU_R_709_2);
	set_float(s, kVTCompressionPropertyKey_ExpectedFrameRate, o.fps);
	// "Only when asked" = a GOP longer than any test; Avcap2-like = every N frames
	set_int(s, kVTCompressionPropertyKey_MaxKeyFrameInterval, o.keyframe_interval > 0 ? o.keyframe_interval : 1'000'000);
	VTCompressionSessionPrepareToEncodeFrames(s);
	session = s;
}

vt_encoder::~vt_encoder()
{
	if (session)
	{
		auto s = (VTCompressionSessionRef)session;
		VTCompressionSessionCompleteFrames(s, kCMTimeInvalid);
		VTCompressionSessionInvalidate(s);
		CFRelease(s);
	}
}

bool vt_encoder::encode(const fill_fn & fill, uint64_t index, bool force_idr, std::vector<uint8_t> & out, bool & is_idr)
{
	if (!session)
		return false;
	auto s = (VTCompressionSessionRef)session;
	CVPixelBufferPoolRef pool = VTCompressionSessionGetPixelBufferPool(s);
	CVPixelBufferRef pb = nullptr;
	if (!pool || CVPixelBufferPoolCreatePixelBuffer(nullptr, pool, &pb) != kCVReturnSuccess)
		return false;
	CVPixelBufferLockBaseAddress(pb, 0);
	fill((uint8_t *)CVPixelBufferGetBaseAddressOfPlane(pb, 0), CVPixelBufferGetBytesPerRowOfPlane(pb, 0),
	     (uint8_t *)CVPixelBufferGetBaseAddressOfPlane(pb, 1), CVPixelBufferGetBytesPerRowOfPlane(pb, 1));
	CVPixelBufferUnlockBaseAddress(pb, 0);

	CFDictionaryRef props = nullptr;
	if (force_idr)
	{
		const void * k[] = {kVTEncodeFrameOptionKey_ForceKeyFrame};
		const void * v[] = {kCFBooleanTrue};
		props = CFDictionaryCreate(nullptr, k, v, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	}
	out.clear();
	frame_out fo{.out = &out, .hevc = opt.hevc};
	const int32_t scale = int32_t(opt.fps * 1000);
	OSStatus r = VTCompressionSessionEncodeFrame(s, pb, CMTimeMake(int64_t(index) * 1000, scale), CMTimeMake(1000, scale), props, &fo, nullptr);
	if (props)
		CFRelease(props);
	CVPixelBufferRelease(pb);
	if (r != noErr)
	{
		err = "VTCompressionSessionEncodeFrame failed: " + std::to_string(r);
		return false;
	}
	VTCompressionSessionCompleteFrames(s, kCMTimeInvalid);
	is_idr = fo.idr;
	return fo.got && !out.empty();
}

void draw_test_pattern(int eye, uint64_t index, uint32_t w, uint32_t h, uint8_t * y, size_t ys, uint8_t * uv, size_t uvs)
{
	// The static part (gradient 40..200, grid every 128 px, per-eye tint) is drawn once per
	// size and eye and copied in; only the bar and the barcode change per frame.
	struct base_t
	{
		uint32_t w = 0, h = 0;
		std::vector<uint8_t> y, uv;
	};
	static base_t base[2];
	base_t & b = base[eye & 1];
	if (b.w != w || b.h != h)
	{
		b.w = w, b.h = h;
		b.y.resize(size_t(w) * h);
		b.uv.resize(size_t(w) * (h / 2));
		for (uint32_t r = 0; r < h; r++)
		{
			const bool grid_row = (r % 128) < 2;
			for (uint32_t c = 0; c < w; c++)
				b.y[size_t(r) * w + c] = (grid_row || (c % 128) < 2) ? 220 : uint8_t(40 + (160 * c) / (w ? w : 1));
		}
		const uint8_t cb = eye ? 160 : 112, cr = eye ? 112 : 160; // left red, right blue
		for (size_t i = 0; i + 1 < b.uv.size(); i += 2)
			b.uv[i] = cb, b.uv[i + 1] = cr;
	}
	for (uint32_t r = 0; r < h; r++)
		std::memcpy(y + r * ys, b.y.data() + size_t(r) * w, w);
	for (uint32_t r = 0; r < h / 2; r++)
		std::memcpy(uv + r * uvs, b.uv.data() + size_t(r) * w, w);
	// Two bands of noise scrolling 13 px a frame (h/8..3h/8 and 5h/8..7h/8): content that
	// changes everywhere in them, so the encoder spends its bit rate like on a game.
	static std::vector<uint8_t> noise;
	static uint32_t noise_w = 0;
	static std::mutex noise_mutex; // both eyes draw at once
	const uint32_t nw = w + 1024, nh = 256;
	std::unique_lock noise_lock(noise_mutex);
	if (noise_w != nw)
	{
		noise_w = nw;
		noise.resize(size_t(nw) * nh);
		uint32_t x = 0x12345678u;
		for (auto & v: noise)
		{
			x = x * 1664525u + 1013904223u;
			v = uint8_t(48 + ((x >> 24) % 160));
		}
	}
	noise_lock.unlock(); // read-only from here (one size per run)
	const uint32_t shift = uint32_t((index * 13) % 1024);
	for (uint32_t band = 0; band < 2; band++)
		for (uint32_t r = h * (1 + 4 * band) / 8; r < h * (3 + 4 * band) / 8 && r < h; r++)
			std::memcpy(y + r * ys, noise.data() + size_t(r % nh) * nw + shift, w);
	// Moving bar, 16 px wide
	const uint32_t bar = uint32_t((index * 8) % (w > 16 ? w - 16 : 1));
	for (uint32_t r = 0; r < h; r++)
		std::memset(y + r * ys + bar, 235, 16);
	// Frame index barcode: 16 blocks of 40 px, MSB first, centred
	const uint32_t bs = 40, bx = w > 16 * bs ? (w - 16 * bs) / 2 : 0, by = h / 2 - bs / 2;
	for (int bit = 0; bit < 16; bit++)
	{
		const uint8_t v = (index >> (15 - bit)) & 1 ? 235 : 16;
		for (uint32_t r = by; r < by + bs && r < h; r++)
			std::memset(y + r * ys + bx + bit * bs, v, bs);
	}
}
} // namespace gv::wivrn_remote::mac
