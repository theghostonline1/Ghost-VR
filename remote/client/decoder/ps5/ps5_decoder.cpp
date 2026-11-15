// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
#include "ps5_decoder.h"

#include "application.h"
#include "scenes/stream.h"
#include "vk/shader.h"
#include "../../ps5/gv_vdec.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <chrono>
#include <cstring>

namespace
{
struct ps5_blit_handle : public wivrn::decoder::blit_handle
{
	std::atomic_bool & free;

	ps5_blit_handle(const wivrn::from_headset::feedback & feedback,
	                const wivrn::to_headset::video_stream_data_shard::view_info_t & view_info,
	                vk::ImageView image_view,
	                vk::Image image,
	                vk::Extent2D extent,
	                vk::ImageLayout & current_layout,
	                vk::Semaphore semaphore,
	                uint64_t & semaphore_val,
	                std::atomic_bool & free) :
	        wivrn::decoder::blit_handle{feedback, view_info, image_view, image, extent, current_layout, semaphore, &semaphore_val},
	        free(free)
	{}
	~ps5_blit_handle()
	{
		free = true;
	}
};

// A key frame: H.264 IDR (NAL 5), HEVC IRAP (NAL 16-23).
bool is_key(std::span<const uint8_t> au, bool hevc)
{
	for (size_t i = 0; i + 3 < au.size(); i++)
	{
		if (au[i] || au[i + 1] || au[i + 2] != 1)
			continue;
		const uint8_t h = au[i + 3];
		if (hevc ? ((h >> 1) & 0x3f) >= 16 && ((h >> 1) & 0x3f) <= 23 : (h & 0x1f) == 5)
			return true;
		i += 3;
	}
	return false;
}

bool has_extension(const char * name)
{
	for (const char * e: application::get_vk_device_extensions())
		if (!std::strcmp(e, name))
			return true;
	return false;
}

// access units waiting; more (a third of a second at 90 fps) and the decoder can't keep up
constexpr size_t max_queue = 30;
} // namespace

namespace wivrn::ps5
{
decoder::decoder(vk::raii::Device & device,
                 vk::raii::PhysicalDevice & physical_device,
                 uint32_t vk_queue_family_index,
                 const wivrn::to_headset::video_stream_description & description,
                 uint8_t stream_index,
                 std::weak_ptr<scenes::stream> scene,
                 shard_accumulator * accumulator) :
        device(device),
        stream_index(stream_index),
        extent{description.width, description.height},
        weak_scene(scene),
        accumulator(accumulator)
{
	const auto codec = description.codec[stream_index];
	if (codec != video_codec::h264 && codec != video_codec::h265)
		throw std::runtime_error("PS5 decoder: H.264 and HEVC only");
	hevc = codec == video_codec::h265;

	std::string err;
	vd = gv::ps5::vdec::create(hevc ? gv::ps5::vcodec::hevc : gv::ps5::vcodec::h264, extent.width, extent.height, err);
	if (!vd)
		throw std::runtime_error("PS5 decoder for stream " + std::to_string(stream_index) + ": " + err);

	// WiVRn's stock encoders: BT.709, full range (the Android client reads every stream so)
	const auto format = vk::Format::eG8B8R82Plane420Unorm;
	const auto features = physical_device.getFormatProperties(format).optimalTilingFeatures;
	const bool linear = bool(features & vk::FormatFeatureFlagBits::eSampledImageYcbcrConversionLinearFilter);
	const vk::Filter filter = linear ? vk::Filter::eLinear : vk::Filter::eNearest;
	// 4:2:0 chroma sited as H.264 / HEVC default (left: cosited across, between rows down)
	const auto x_offset = features & vk::FormatFeatureFlagBits::eCositedChromaSamples ? vk::ChromaLocation::eCositedEven : vk::ChromaLocation::eMidpoint;
	const auto y_offset = features & vk::FormatFeatureFlagBits::eMidpointChromaSamples ? vk::ChromaLocation::eMidpoint : vk::ChromaLocation::eCositedEven;
	ycbcr_conversion = vk::raii::SamplerYcbcrConversion(device, vk::SamplerYcbcrConversionCreateInfo{
	                                                                    .format = format,
	                                                                    .ycbcrModel = vk::SamplerYcbcrModelConversion::eYcbcr709,
	                                                                    .ycbcrRange = vk::SamplerYcbcrRange::eItuFull,
	                                                                    .xChromaOffset = x_offset,
	                                                                    .yChromaOffset = y_offset,
	                                                                    .chromaFilter = filter,
	                                                            });
	vk::SamplerYcbcrConversionInfo conv{.conversion = *ycbcr_conversion};
	sampler_ = vk::raii::Sampler(device, vk::SamplerCreateInfo{
	                                             .pNext = &conv,
	                                             .magFilter = filter,
	                                             .minFilter = filter,
	                                             .mipmapMode = vk::SamplerMipmapMode::eNearest,
	                                             .addressModeU = vk::SamplerAddressMode::eClampToEdge,
	                                             .addressModeV = vk::SamplerAddressMode::eClampToEdge,
	                                             .addressModeW = vk::SamplerAddressMode::eClampToEdge,
	                                             .maxAnisotropy = 1,
	                                     });
	command_pool = vk::raii::CommandPool(device, vk::CommandPoolCreateInfo{
	                                                     .flags = vk::CommandPoolCreateFlagBits::eResetCommandBuffer,
	                                                     .queueFamilyIndex = vk_queue_family_index,
	                                             });
	cmd = device.allocateCommandBuffers(vk::CommandBufferAllocateInfo{.commandPool = *command_pool, .commandBufferCount = 1})[0].release();
	fence = vk::raii::Fence(device, vk::FenceCreateInfo{.flags = vk::FenceCreateFlagBits::eSignaled});

	for (auto & item: image_pool)
	{
		item.image = image_allocation(device,
		                              vk::ImageCreateInfo{
		                                      .imageType = vk::ImageType::e2D,
		                                      .format = format,
		                                      .extent = {extent.width, extent.height, 1},
		                                      .mipLevels = 1,
		                                      .arrayLayers = 1,
		                                      .tiling = vk::ImageTiling::eOptimal,
		                                      .usage = vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eTransferDst,
		                              },
		                              {.usage = VMA_MEMORY_USAGE_AUTO},
		                              "ps5 decoder image");
		item.view = vk::raii::ImageView(device, vk::ImageViewCreateInfo{
		                                                .pNext = &conv,
		                                                .image = item.image,
		                                                .viewType = vk::ImageViewType::e2D,
		                                                .format = format,
		                                                .subresourceRange = {.aspectMask = vk::ImageAspectFlagBits::eColor, .levelCount = 1, .layerCount = 1},
		                                        });
		item.semaphore = vk::raii::Semaphore(device, vk::StructureChain{vk::SemaphoreCreateInfo{}, vk::SemaphoreTypeCreateInfo{.semaphoreType = vk::SemaphoreType::eTimeline}}.get());
	}

	// The frame pool, read by the GPU where the decoder wrote it
	// (GV_VDEC_IMPORT=0: always copy, the fallback's test)
	const char * want_import = std::getenv("GV_VDEC_IMPORT");
	if (has_extension(VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME) && !(want_import && !std::atoi(want_import)))
	{
		try
		{
			void * ptr = const_cast<uint8_t *>(vd->frame_pool());
			const auto type = vk::ExternalMemoryHandleTypeFlagBits::eHostAllocationEXT;
			auto props = device.getMemoryHostPointerPropertiesEXT(type, ptr);
			vk::ExternalMemoryBufferCreateInfo ext{.handleTypes = type};
			pool_buffer = vk::raii::Buffer(device, vk::BufferCreateInfo{
			                                               .pNext = &ext,
			                                               .size = vd->frame_pool_size(),
			                                               .usage = vk::BufferUsageFlagBits::eTransferSrc,
			                                       });
			auto req = pool_buffer.getMemoryRequirements();
			const uint32_t bits = props.memoryTypeBits & req.memoryTypeBits;
			if (!bits)
				throw std::runtime_error("no memory type for the frame pool");
			vk::ImportMemoryHostPointerInfoEXT import{.handleType = type, .pHostPointer = ptr};
			pool_memory = vk::raii::DeviceMemory(device, vk::MemoryAllocateInfo{
			                                                     .pNext = &import,
			                                                     .allocationSize = vd->frame_pool_size(),
			                                                     .memoryTypeIndex = uint32_t(__builtin_ctz(bits)),
			                                             });
			pool_buffer.bindMemory(*pool_memory, 0);
			imported = true;
		}
		catch (std::exception & e)
		{
			spdlog::warn("PS5 decoder: frame pool import failed ({}), copying each picture", e.what());
			pool_buffer = nullptr;
			pool_memory = nullptr;
		}
	}
	if (!imported)
	{
		staging = buffer_allocation(device,
		                            {.size = vd->frame_size(), .usage = vk::BufferUsageFlagBits::eTransferSrc},
		                            {.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT, .usage = VMA_MEMORY_USAGE_AUTO},
		                            "ps5 decoder staging");
		staging.map();
	}
#ifndef GV_WIVRN_PS5
	make_rgba_pass();
#endif
	spdlog::info("PS5 decoder: stream {} {} {}x{}, {} chroma, frame pool {}", stream_index, hevc ? "HEVC" : "H.264", extent.width,
	             extent.height, linear ? "linear" : "nearest", imported ? "imported (zero copy)" : "copied through staging");
	worker = std::thread([this] { run(); });
}

decoder::~decoder()
{
	{
		std::lock_guard lock(m);
		stopping = true;
	}
	cv.notify_all();
	if (worker.joinable())
		worker.join();
	auto res = device.waitForFences(*fence, true, UINT64_MAX);
	(void)res;
	spdlog::info("PS5 decoder: stream {} done: {} decoded, {} failed, {} flagged, {} dropped{}", stream_index, n_decoded.load(),
	             n_failed.load(), n_flagged.load(), n_dropped.load(),
	             n_decoded ? ", decode " + std::to_string(decode_us_sum / n_decoded / 1000.0).substr(0, 5) + " ms on average" : "");
}

void decoder::push_data(std::span<std::span<const uint8_t>> data, uint64_t frame_index, bool partial)
{
	if (frame_index != current_frame)
	{
		current.clear();
		current_frame = frame_index;
	}
	for (const auto & d: data)
		current.insert(current.end(), d.begin(), d.end());
}

void decoder::frame_completed(const wivrn::from_headset::feedback & feedback, const wivrn::to_headset::video_stream_data_shard::view_info_t & view_info)
{
	if (current.empty())
		return;
	{
		std::lock_guard lock(m);
		if (queue.size() >= max_queue)
		{
			// behind: drop what waits; the reference chain is broken until a key frame
			n_dropped += queue.size();
			for (auto & j: queue)
			{
				report_drop(j);
				spare.push_back(std::move(j.au));
			}
			queue.clear();
			need_key = true;
		}
		job j{.frame_index = current_frame, .feedback = feedback, .view_info = view_info};
		if (!spare.empty())
		{
			j.au = std::move(spare.back());
			spare.pop_back();
		}
		j.au.swap(current);
		current.clear();
		queue.push_back(std::move(j));
	}
	cv.notify_one();
}

void decoder::run()
{
	while (true)
	{
		job j;
		{
			std::unique_lock lock(m);
			cv.wait(lock, [this] { return stopping || !queue.empty(); });
			if (stopping)
				return;
			j = std::move(queue.front());
			queue.pop_front();
		}
		decode_one(j);
		std::lock_guard lock(m);
		j.au.clear();
		if (spare.size() < max_queue)
			spare.push_back(std::move(j.au));
	}
}

void decoder::decode_one(job & j)
{
	{
		std::lock_guard lock(m);
		if (need_key && !is_key(j.au, hevc))
		{
			n_dropped++;
			report_drop(j);
			return;
		}
		need_key = false;
	}
	gv::ps5::vdec_picture pic;
	std::string err;
	const auto t0 = std::chrono::steady_clock::now();
	if (!vd->decode(j.au, j.frame_index, pic, err))
	{
		if (!err.empty())
		{
			if (n_failed++ < 5)
				spdlog::warn("PS5 decoder: stream {} frame {}: {}", stream_index, j.frame_index, err);
			report_drop(j);
			std::lock_guard lock(m);
			need_key = true;
		}
		return;
	}
	decode_us_sum += std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
	n_decoded++;
	if (pic.error && n_flagged++ < 5)
		spdlog::warn("PS5 decoder: stream {} frame {}: picture flagged by the decoder", stream_index, j.frame_index);
	if (pic.width < extent.width || pic.height < extent.height)
	{
		if (n_failed++ < 5)
			spdlog::warn("PS5 decoder: picture {}x{} smaller than the stream {}x{}", pic.width, pic.height, extent.width, extent.height);
		return;
	}

	auto item = get_free();
	if (!item)
	{
		spdlog::warn("PS5 decoder: no image free, frame {} dropped", j.frame_index);
		return;
	}
#ifndef GV_WIVRN_PS5
	auto handle = std::make_shared<ps5_blit_handle>(j.feedback, j.view_info, *item->rgba_view, item->rgba, extent, item->rgba_layout, *item->semaphore,
	                                                item->semaphore_val, item->free);
#else
	auto handle = std::make_shared<ps5_blit_handle>(j.feedback, j.view_info, *item->view, item->image, extent, item->current_layout, *item->semaphore,
	                                                item->semaphore_val, item->free);
#endif

	if (device.waitForFences(*fence, true, UINT64_MAX) != vk::Result::eSuccess)
		spdlog::warn("PS5 decoder: waitForFences failed");

	vk::Buffer src;
	vk::DeviceSize base = 0;
	if (imported)
	{
		src = *pool_buffer;
		base = pic.offset;
	}
	else
	{
		// the picture's rows, at the decoder's pitch, into the staging buffer
		auto * dst = staging.data<uint8_t>();
		const uint8_t * p = vd->frame_pool() + pic.offset;
		std::memcpy(dst, p, size_t(pic.pitch) * extent.height);
		std::memcpy(dst + pic.chroma_offset, p + pic.chroma_offset, size_t(pic.pitch) * (extent.height / 2));
		src = vk::Buffer(staging);
	}

	cmd.reset();
	cmd.begin({.flags = vk::CommandBufferUsageFlagBits::eOneTimeSubmit});
	if (item->current_layout != vk::ImageLayout::eTransferDstOptimal)
	{
		vk::ImageMemoryBarrier barrier{
		        .srcAccessMask = vk::AccessFlagBits::eNone,
		        .dstAccessMask = vk::AccessFlagBits::eTransferWrite,
		        .oldLayout = vk::ImageLayout::eUndefined,
		        .newLayout = vk::ImageLayout::eTransferDstOptimal,
		        .image = item->image,
		        .subresourceRange = {.aspectMask = vk::ImageAspectFlagBits::eColor, .levelCount = 1, .layerCount = 1},
		};
		item->current_layout = vk::ImageLayout::eTransferDstOptimal;
		cmd.pipelineBarrier(vk::PipelineStageFlagBits::eAllCommands, vk::PipelineStageFlagBits::eTransfer, {}, {}, {}, barrier);
	}
	// bufferRowLength is in texels of each plane's format: R8 (1 byte), R8G8 (2 bytes)
	std::array regions{
	        vk::BufferImageCopy{
	                .bufferOffset = base,
	                .bufferRowLength = pic.pitch,
	                .bufferImageHeight = pic.height,
	                .imageSubresource = {.aspectMask = vk::ImageAspectFlagBits::ePlane0, .layerCount = 1},
	                .imageExtent = {extent.width, extent.height, 1},
	        },
	        vk::BufferImageCopy{
	                .bufferOffset = base + pic.chroma_offset,
	                .bufferRowLength = pic.pitch / 2,
	                .bufferImageHeight = pic.height / 2,
	                .imageSubresource = {.aspectMask = vk::ImageAspectFlagBits::ePlane1, .layerCount = 1},
	                .imageExtent = {extent.width / 2, extent.height / 2, 1},
	        },
	};
	cmd.copyBufferToImage(src, item->image, vk::ImageLayout::eTransferDstOptimal, regions.size(), regions.data());
	vk::ImageMemoryBarrier barrier{
	        .srcAccessMask = vk::AccessFlagBits::eTransferWrite,
	        .dstAccessMask = vk::AccessFlagBits::eShaderRead,
	        .oldLayout = vk::ImageLayout::eTransferDstOptimal,
	        .newLayout = vk::ImageLayout::eShaderReadOnlyOptimal,
	        .image = item->image,
	        .subresourceRange = {.aspectMask = vk::ImageAspectFlagBits::eColor, .levelCount = 1, .layerCount = 1},
	};
	item->current_layout = barrier.newLayout;
#ifndef GV_WIVRN_PS5
	// Mac: to RGBA through the YCbCr sampler, for the scene's plain sampler
	cmd.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eComputeShader, {}, {}, {}, barrier);
	vk::ImageMemoryBarrier to_general{
	        .srcAccessMask = vk::AccessFlagBits::eShaderRead,
	        .dstAccessMask = vk::AccessFlagBits::eShaderWrite,
	        .oldLayout = vk::ImageLayout::eUndefined,
	        .newLayout = vk::ImageLayout::eGeneral,
	        .image = item->rgba,
	        .subresourceRange = {.aspectMask = vk::ImageAspectFlagBits::eColor, .levelCount = 1, .layerCount = 1},
	};
	cmd.pipelineBarrier(vk::PipelineStageFlagBits::eFragmentShader, vk::PipelineStageFlagBits::eComputeShader, {}, {}, {}, to_general);
	cmd.bindPipeline(vk::PipelineBindPoint::eCompute, *pipeline);
	cmd.bindDescriptorSets(vk::PipelineBindPoint::eCompute, *pipe_layout, 0, item->ds, {});
	cmd.dispatch((extent.width + 15) / 16, (extent.height + 15) / 16, 1);
	vk::ImageMemoryBarrier to_read{
	        .srcAccessMask = vk::AccessFlagBits::eShaderWrite,
	        .dstAccessMask = vk::AccessFlagBits::eShaderRead,
	        .oldLayout = vk::ImageLayout::eGeneral,
	        .newLayout = vk::ImageLayout::eShaderReadOnlyOptimal,
	        .image = item->rgba,
	        .subresourceRange = {.aspectMask = vk::ImageAspectFlagBits::eColor, .levelCount = 1, .layerCount = 1},
	};
	item->rgba_layout = to_read.newLayout;
	cmd.pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader, vk::PipelineStageFlagBits::eFragmentShader, {}, {}, {}, to_read);
#else
	cmd.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eFragmentShader, {}, {}, {}, barrier);
#endif
	cmd.end();

	device.resetFences(*fence);
	application::get_queue().lock()->submit(
	        vk::StructureChain{
	                vk::SubmitInfo{
	                        .commandBufferCount = 1,
	                        .pCommandBuffers = &cmd,
	                        .signalSemaphoreCount = 1,
	                        .pSignalSemaphores = &*item->semaphore,
	                },
	                vk::TimelineSemaphoreSubmitInfo{
	                        .signalSemaphoreValueCount = 1,
	                        .pSignalSemaphoreValues = &++item->semaphore_val,
	                },
	        }
	                .get(),
	        *fence);

	if (auto scene = weak_scene.lock())
		scene->push_blit_handle(accumulator, std::move(handle));
}

#ifndef GV_WIVRN_PS5
void decoder::make_rgba_pass()
{
	rgba_sampler = vk::raii::Sampler(device, vk::SamplerCreateInfo{
	                                                 .magFilter = vk::Filter::eLinear,
	                                                 .minFilter = vk::Filter::eLinear,
	                                                 .mipmapMode = vk::SamplerMipmapMode::eNearest,
	                                                 .addressModeU = vk::SamplerAddressMode::eClampToEdge,
	                                                 .addressModeV = vk::SamplerAddressMode::eClampToEdge,
	                                                 .addressModeW = vk::SamplerAddressMode::eClampToEdge,
	                                                 .maxAnisotropy = 1,
	                                         });
	vk::Sampler immutable = *sampler_;
	std::array bindings{
	        vk::DescriptorSetLayoutBinding{
	                .binding = 0,
	                .descriptorType = vk::DescriptorType::eCombinedImageSampler,
	                .descriptorCount = 1,
	                .stageFlags = vk::ShaderStageFlagBits::eCompute,
	                .pImmutableSamplers = &immutable,
	        },
	        vk::DescriptorSetLayoutBinding{
	                .binding = 1,
	                .descriptorType = vk::DescriptorType::eStorageImage,
	                .descriptorCount = 1,
	                .stageFlags = vk::ShaderStageFlagBits::eCompute,
	        },
	};
	ds_layout = vk::raii::DescriptorSetLayout(device, vk::DescriptorSetLayoutCreateInfo{.bindingCount = bindings.size(), .pBindings = bindings.data()});
	std::array sizes{
	        vk::DescriptorPoolSize{.type = vk::DescriptorType::eCombinedImageSampler, .descriptorCount = image_count},
	        vk::DescriptorPoolSize{.type = vk::DescriptorType::eStorageImage, .descriptorCount = image_count},
	};
	ds_pool = vk::raii::DescriptorPool(device, vk::DescriptorPoolCreateInfo{.maxSets = image_count, .poolSizeCount = sizes.size(), .pPoolSizes = sizes.data()});
	vk::DescriptorSetLayout l = *ds_layout;
	pipe_layout = vk::raii::PipelineLayout(device, vk::PipelineLayoutCreateInfo{.setLayoutCount = 1, .pSetLayouts = &l});
	auto shader = load_shader(device, "nv12_to_rgba.comp");
	pipeline = vk::raii::Pipeline(device, nullptr, vk::ComputePipelineCreateInfo{
	                                                       .stage = {.stage = vk::ShaderStageFlagBits::eCompute, .module = **shader, .pName = "main"},
	                                                       .layout = *pipe_layout,
	                                               });
	for (auto & item: image_pool)
	{
		item.rgba = image_allocation(device,
		                             vk::ImageCreateInfo{
		                                     .imageType = vk::ImageType::e2D,
		                                     .format = vk::Format::eR8G8B8A8Unorm,
		                                     .extent = {extent.width, extent.height, 1},
		                                     .mipLevels = 1,
		                                     .arrayLayers = 1,
		                                     .tiling = vk::ImageTiling::eOptimal,
		                                     .usage = vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eStorage,
		                             },
		                             {.usage = VMA_MEMORY_USAGE_AUTO},
		                             "ps5 decoder rgba (Mac)");
		item.rgba_view = vk::raii::ImageView(device, vk::ImageViewCreateInfo{
		                                                     .image = item.rgba,
		                                                     .viewType = vk::ImageViewType::e2D,
		                                                     .format = vk::Format::eR8G8B8A8Unorm,
		                                                     .subresourceRange = {.aspectMask = vk::ImageAspectFlagBits::eColor, .levelCount = 1, .layerCount = 1},
		                                             });
		item.ds = (*device).allocateDescriptorSets(vk::DescriptorSetAllocateInfo{.descriptorPool = *ds_pool, .descriptorSetCount = 1, .pSetLayouts = &l})[0];
		vk::DescriptorImageInfo in{.imageView = *item.view, .imageLayout = vk::ImageLayout::eShaderReadOnlyOptimal};
		vk::DescriptorImageInfo out{.imageView = *item.rgba_view, .imageLayout = vk::ImageLayout::eGeneral};
		std::array writes{
		        vk::WriteDescriptorSet{.dstSet = item.ds, .dstBinding = 0, .descriptorCount = 1, .descriptorType = vk::DescriptorType::eCombinedImageSampler, .pImageInfo = &in},
		        vk::WriteDescriptorSet{.dstSet = item.ds, .dstBinding = 1, .descriptorCount = 1, .descriptorType = vk::DescriptorType::eStorageImage, .pImageInfo = &out},
		};
		device.updateDescriptorSets(writes, {});
	}
}
#endif

// A frame that won't be shown: its feedback says it never reached the decoder, which is what
// makes the stock server send a key frame (default_idr_handler::on_feedback)
void decoder::report_drop(const job & j)
{
	auto f = j.feedback;
	f.sent_to_decoder = 0;
	f.received_from_decoder = 0;
	if (auto scene = weak_scene.lock())
		scene->send_feedback(f);
}

decoder::image * decoder::get_free()
{
	for (auto & item: image_pool)
		if (item.free.exchange(false))
			return &item;
	return nullptr;
}

void decoder::supported_codecs(std::vector<wivrn::video_codec> & res)
{
	// Videodec2's 8-bit routes (the client reports 8-bit, so the stock server doesn't pick Main10)
	res.push_back(wivrn::video_codec::h265);
	res.push_back(wivrn::video_codec::h264);
}
} // namespace wivrn::ps5
