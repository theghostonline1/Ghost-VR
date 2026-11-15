// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// The Stream from PC client's video decoder (WiVRn client, PS5 build and its
// Mac stand-in): each stream's access units decode on libSceVideodec2 (one
// hardware decoder per stream, so both eyes decode at once) into NV12 in
// direct memory; a GPU copy puts each picture in a 2-plane image the stream
// scene samples through a BT.709 full-range YCbCr sampler, as WiVRn's own
// Android decoder reads the stock server's streams. The frame pool is
// imported as a VkBuffer (VK_EXT_external_memory_host, the GPU reads the
// decoder's memory in place); without the extension each picture is copied
// to a staging buffer first. Built on WiVRn's raw_decoder (GPL-3.0).
//
// Mac builds add one step: MoltenVK can't translate the stream scene's array of
// YCbCr samplers, so a compute pass converts each picture to RGBA8 (UNORM)
// through the same YCbCr sampler, and the scene samples that with a plain one.
#pragma once

#include "decoder/decoder.h"
#include "vk/allocation.h"

#include <array>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace gv::ps5
{
class vdec;
}

namespace wivrn::ps5
{
class decoder : public wivrn::decoder
{
	static constexpr int image_count = 5;
	struct image
	{
		image_allocation image;
		vk::raii::ImageView view = nullptr;
		vk::ImageLayout current_layout = vk::ImageLayout::eUndefined;
		std::atomic_bool free = true;
		vk::raii::Semaphore semaphore = nullptr;
		uint64_t semaphore_val = 0;
#ifndef GV_WIVRN_PS5
		// Mac: the RGBA copy the scene reads
		image_allocation rgba;
		vk::raii::ImageView rgba_view = nullptr;
		vk::ImageLayout rgba_layout = vk::ImageLayout::eUndefined;
		vk::DescriptorSet ds;
#endif
	};
	struct job
	{
		std::vector<uint8_t> au;
		uint64_t frame_index = 0;
		from_headset::feedback feedback{};
		to_headset::video_stream_data_shard::view_info_t view_info{};
	};

	vk::raii::Device & device;
	vk::raii::SamplerYcbcrConversion ycbcr_conversion = nullptr;
	vk::raii::Sampler sampler_ = nullptr;
	vk::raii::CommandPool command_pool = nullptr;
	vk::CommandBuffer cmd;
	vk::raii::Fence fence = nullptr;

	uint8_t stream_index;
	bool hevc = false;
	vk::Extent2D extent;
	std::array<image, image_count> image_pool;

	std::unique_ptr<gv::ps5::vdec> vd;
	// the frame pool as a buffer: imported (zero copy) or a staging copy
	vk::raii::Buffer pool_buffer = nullptr;
	vk::raii::DeviceMemory pool_memory = nullptr;
	buffer_allocation staging;
	bool imported = false;

	std::weak_ptr<scenes::stream> weak_scene;
	shard_accumulator * accumulator;

	// network thread -> decode thread
	std::vector<uint8_t> current; // the access unit being received
	uint64_t current_frame = UINT64_MAX;
	std::mutex m;
	std::condition_variable cv;
	std::deque<job> queue;
	std::vector<std::vector<uint8_t>> spare; // reused AU buffers
	bool stopping = false;
	bool need_key = false; // the queue overflowed: skip to the next key frame
	std::thread worker;

#ifndef GV_WIVRN_PS5
	vk::raii::Sampler rgba_sampler = nullptr;
	vk::raii::DescriptorSetLayout ds_layout = nullptr;
	vk::raii::DescriptorPool ds_pool = nullptr;
	vk::raii::PipelineLayout pipe_layout = nullptr;
	vk::raii::Pipeline pipeline = nullptr;
	void make_rgba_pass();
#endif

	std::atomic<uint64_t> n_decoded{0}, n_failed{0}, n_dropped{0}, n_flagged{0};
	uint64_t decode_us_sum = 0;

	void run();
	void decode_one(job & j);
	void report_drop(const job & j);
	image * get_free();

public:
	decoder(vk::raii::Device & device,
	        vk::raii::PhysicalDevice & physical_device,
	        uint32_t vk_queue_family_index,
	        const wivrn::to_headset::video_stream_description & description,
	        uint8_t stream_index,
	        std::weak_ptr<scenes::stream> scene,
	        shard_accumulator * accumulator);
	~decoder();

	void push_data(std::span<std::span<const uint8_t>> data, uint64_t frame_index, bool partial) override;

	void frame_completed(
	        const wivrn::from_headset::feedback & feedback,
	        const wivrn::to_headset::video_stream_data_shard::view_info_t & view_info) override;

	vk::Sampler sampler() override
	{
#ifndef GV_WIVRN_PS5
		return *rgba_sampler;
#else
		return *sampler_;
#endif
	}

	static void supported_codecs(std::vector<wivrn::video_codec> &);
};
} // namespace wivrn::ps5
