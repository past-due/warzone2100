// SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-WZ2100-GPL-3.0-Section-7-1.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 2026  Warzone 2100 Project (https://github.com/Warzone2100)

	Warzone 2100 is free software: you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation, either version 3 of the License, or
	(at your option) any later version.

	Additional terms under Section 7 of the GNU General Public License
	version 3 apply to this file: version 1.0 of the Warzone 2100
	additional terms, or (at your option) any later version, as published
	by the Warzone 2100 Project. They are provided in COPYING.SECTION7 in
	the top-level directory of the source distribution. This notice must
	be kept intact.

	Warzone 2100 is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with Warzone 2100. If not, see <https://www.gnu.org/licenses/>.
*/

#if defined(WZ_VULKAN_ENABLED)

#include "prerotation_presenter.h"

#if defined(__clang__)
# pragma clang diagnostic push
#  if defined(__has_warning)
#    if __has_warning("-Wnullability-extension")
#      pragma clang diagnostic ignored "-Wnullability-extension"
#    endif
#    if __has_warning("-Wnullability-completeness")
#      pragma clang diagnostic ignored "-Wnullability-completeness"
#    endif
#  endif
#endif
#include "3rdparty/vk_mem_alloc.h"
#if defined(__clang__)
# pragma clang diagnostic pop
#endif

#include <array>
#include <stdexcept>
#include <string>

namespace gfx_api::vk
{

namespace
{

constexpr uint32_t kRotationPushConstantSize = sizeof(int32_t);

} // anonymous namespace

PreRotationPresenter::~PreRotationPresenter()
{
	destroy();
}

uint32_t PreRotationPresenter::rotationForTransform(::vk::SurfaceTransformFlagBitsKHR transform)
{
	switch (transform)
	{
	case ::vk::SurfaceTransformFlagBitsKHR::eRotate90:
		return 90;
	case ::vk::SurfaceTransformFlagBitsKHR::eRotate180:
		return 180;
	case ::vk::SurfaceTransformFlagBitsKHR::eRotate270:
		return 270;
	default:
		// Identity, inherit, or a mirrored transform (not expected for a phone or tablet display)
		return 0;
	}
}

::vk::Extent2D PreRotationPresenter::presentExtentFor(::vk::Extent2D renderExtent, uint32_t rotation)
{
	if (rotation == 90 || rotation == 270)
	{
		return ::vk::Extent2D(renderExtent.height, renderExtent.width);
	}
	return renderExtent;
}

bool PreRotationPresenter::formatSupported(::vk::PhysicalDevice physicalDevice, ::vk::Format format,
	const WZ_vk::DispatchLoaderDynamic& loader)
{
	const ::vk::FormatProperties props = physicalDevice.getFormatProperties(format, loader);
	const ::vk::FormatFeatureFlags required = ::vk::FormatFeatureFlagBits::eColorAttachment
		| ::vk::FormatFeatureFlagBits::eSampledImage
		| ::vk::FormatFeatureFlagBits::eTransferSrc;
	return (props.optimalTilingFeatures & required) == required;
}

bool PreRotationPresenter::create(const CreateInfo& info, std::string& error)
{
	destroy();
	try
	{
		createOrThrow(info);
	}
	catch (const ::vk::SystemError& e)
	{
		error = e.what();
		destroy();
		return false;
	}
	catch (const std::exception& e)
	{
		error = e.what();
		destroy();
		return false;
	}
	_active = true;
	return true;
}

void PreRotationPresenter::createOrThrow(const CreateInfo& info)
{
	if (!info.dev || info.allocator == VK_NULL_HANDLE || info.loader == nullptr)
	{
		throw std::runtime_error("missing device, allocator or loader");
	}
	if (info.rotation != 90 && info.rotation != 180 && info.rotation != 270)
	{
		throw std::runtime_error("unsupported rotation: " + std::to_string(info.rotation));
	}
	if (info.presentImages.empty() || info.vertexSpirv.empty() || info.fragmentSpirv.empty())
	{
		throw std::runtime_error("missing swapchain images or shaders");
	}
	const ::vk::Extent2D expectedPresentExtent = presentExtentFor(info.renderExtent, info.rotation);
	if (info.presentExtent != expectedPresentExtent)
	{
		throw std::runtime_error("present extent does not match the rotated render extent");
	}

	_dev = info.dev;
	_allocator = info.allocator;
	_loader = info.loader;
	_rotation = info.rotation;
	_renderExtent = info.renderExtent;
	_presentExtent = info.presentExtent;
	const auto& loader = *_loader;
	const size_t imageCount = info.presentImages.size();
	const auto colorRange = ::vk::ImageSubresourceRange(::vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1);

	// Render targets (what the game sees as the swapchain images)
	const auto imageCreateInfo = ::vk::ImageCreateInfo()
		.setImageType(::vk::ImageType::e2D)
		.setFormat(info.format)
		.setExtent(::vk::Extent3D(_renderExtent.width, _renderExtent.height, 1))
		.setMipLevels(1)
		.setArrayLayers(1)
		.setSamples(::vk::SampleCountFlagBits::e1)
		.setTiling(::vk::ImageTiling::eOptimal)
		.setUsage(::vk::ImageUsageFlagBits::eColorAttachment | ::vk::ImageUsageFlagBits::eSampled
			| ::vk::ImageUsageFlagBits::eTransferSrc)
		.setSharingMode(::vk::SharingMode::eExclusive)
		.setInitialLayout(::vk::ImageLayout::eUndefined);
	VmaAllocationCreateInfo allocInfo = {};
	allocInfo.usage = VMA_MEMORY_USAGE_GPU_ONLY;
	_renderTargets.reserve(imageCount);
	_renderTargetAllocations.reserve(imageCount);
	for (size_t i = 0; i < imageCount; ++i)
	{
		VkImage image = VK_NULL_HANDLE;
		VmaAllocation allocation = VK_NULL_HANDLE;
		const auto result = static_cast<::vk::Result>(vmaCreateImage(_allocator,
			reinterpret_cast<const VkImageCreateInfo*>(&imageCreateInfo), &allocInfo, &image, &allocation, nullptr));
		if (result != ::vk::Result::eSuccess)
		{
			throw ::vk::SystemError(::vk::make_error_code(result), "vmaCreateImage (pre-rotation render target)");
		}
		_renderTargets.push_back(::vk::Image(image));
		_renderTargetAllocations.push_back(allocation);
	}

	auto makeView = [&](::vk::Image image) {
		return _dev.createImageView(::vk::ImageViewCreateInfo()
			.setImage(image)
			.setViewType(::vk::ImageViewType::e2D)
			.setFormat(info.format)
			.setComponents(::vk::ComponentMapping())
			.setSubresourceRange(colorRange), nullptr, loader);
	};
	for (const auto& image : _renderTargets)
	{
		_renderTargetViews.push_back(makeView(image));
	}
	for (const auto& image : info.presentImages)
	{
		_presentViews.push_back(makeView(image));
	}

	// Render pass: write the whole swapchain image, then hand it to the presentation engine
	const auto attachment = ::vk::AttachmentDescription()
		.setFormat(info.format)
		.setSamples(::vk::SampleCountFlagBits::e1)
		.setLoadOp(::vk::AttachmentLoadOp::eClear) // free on tilers, and also the "nothing rendered" path
		.setStoreOp(::vk::AttachmentStoreOp::eStore)
		.setStencilLoadOp(::vk::AttachmentLoadOp::eDontCare)
		.setStencilStoreOp(::vk::AttachmentStoreOp::eDontCare)
		.setInitialLayout(::vk::ImageLayout::eUndefined)
		.setFinalLayout(::vk::ImageLayout::ePresentSrcKHR);
	const auto colorRef = ::vk::AttachmentReference(0, ::vk::ImageLayout::eColorAttachmentOptimal);
	const auto subpass = ::vk::SubpassDescription()
		.setPipelineBindPoint(::vk::PipelineBindPoint::eGraphics)
		.setColorAttachmentCount(1)
		.setPColorAttachments(&colorRef);
	// The swapchain image may still be read by the presentation engine until the acquire semaphore
	// (waited on at COLOR_ATTACHMENT_OUTPUT) signals, so the layout transition must happen after it.
	const auto dependency = ::vk::SubpassDependency()
		.setSrcSubpass(VK_SUBPASS_EXTERNAL)
		.setDstSubpass(0)
		.setSrcStageMask(::vk::PipelineStageFlagBits::eColorAttachmentOutput)
		.setDstStageMask(::vk::PipelineStageFlagBits::eColorAttachmentOutput)
		.setSrcAccessMask(::vk::AccessFlags())
		.setDstAccessMask(::vk::AccessFlagBits::eColorAttachmentWrite);
	_renderPass = _dev.createRenderPass(::vk::RenderPassCreateInfo()
		.setAttachmentCount(1)
		.setPAttachments(&attachment)
		.setSubpassCount(1)
		.setPSubpasses(&subpass)
		.setDependencyCount(1)
		.setPDependencies(&dependency), nullptr, loader);

	for (const auto& view : _presentViews)
	{
		_framebuffers.push_back(_dev.createFramebuffer(::vk::FramebufferCreateInfo()
			.setRenderPass(_renderPass)
			.setAttachmentCount(1)
			.setPAttachments(&view)
			.setWidth(_presentExtent.width)
			.setHeight(_presentExtent.height)
			.setLayers(1), nullptr, loader));
	}

	// Sampling: the mapping is 1:1 texel to texel, so nearest filtering copies texels exactly
	_sampler = _dev.createSampler(::vk::SamplerCreateInfo()
		.setMagFilter(::vk::Filter::eNearest)
		.setMinFilter(::vk::Filter::eNearest)
		.setMipmapMode(::vk::SamplerMipmapMode::eNearest)
		.setAddressModeU(::vk::SamplerAddressMode::eClampToEdge)
		.setAddressModeV(::vk::SamplerAddressMode::eClampToEdge)
		.setAddressModeW(::vk::SamplerAddressMode::eClampToEdge)
		.setMaxLod(0.f), nullptr, loader);

	const auto binding = ::vk::DescriptorSetLayoutBinding()
		.setBinding(0)
		.setDescriptorType(::vk::DescriptorType::eCombinedImageSampler)
		.setDescriptorCount(1)
		.setStageFlags(::vk::ShaderStageFlagBits::eFragment)
		.setPImmutableSamplers(&_sampler);
	_descriptorSetLayout = _dev.createDescriptorSetLayout(::vk::DescriptorSetLayoutCreateInfo()
		.setBindingCount(1)
		.setPBindings(&binding), nullptr, loader);

	const auto poolSize = ::vk::DescriptorPoolSize(::vk::DescriptorType::eCombinedImageSampler,
		static_cast<uint32_t>(imageCount));
	_descriptorPool = _dev.createDescriptorPool(::vk::DescriptorPoolCreateInfo()
		.setMaxSets(static_cast<uint32_t>(imageCount))
		.setPoolSizeCount(1)
		.setPPoolSizes(&poolSize), nullptr, loader);
	const std::vector<::vk::DescriptorSetLayout> setLayouts(imageCount, _descriptorSetLayout);
	_descriptorSets = _dev.allocateDescriptorSets(::vk::DescriptorSetAllocateInfo()
		.setDescriptorPool(_descriptorPool)
		.setDescriptorSetCount(static_cast<uint32_t>(imageCount))
		.setPSetLayouts(setLayouts.data()), loader);
	for (size_t i = 0; i < imageCount; ++i)
	{
		const auto imageInfo = ::vk::DescriptorImageInfo()
			.setImageView(_renderTargetViews[i])
			.setImageLayout(::vk::ImageLayout::eShaderReadOnlyOptimal);
		const auto write = ::vk::WriteDescriptorSet()
			.setDstSet(_descriptorSets[i])
			.setDstBinding(0)
			.setDescriptorCount(1)
			.setDescriptorType(::vk::DescriptorType::eCombinedImageSampler)
			.setPImageInfo(&imageInfo);
		_dev.updateDescriptorSets(write, nullptr, loader);
	}

	const auto pushConstantRange = ::vk::PushConstantRange(::vk::ShaderStageFlagBits::eVertex, 0,
		kRotationPushConstantSize);
	_pipelineLayout = _dev.createPipelineLayout(::vk::PipelineLayoutCreateInfo()
		.setSetLayoutCount(1)
		.setPSetLayouts(&_descriptorSetLayout)
		.setPushConstantRangeCount(1)
		.setPPushConstantRanges(&pushConstantRange), nullptr, loader);

	_vertexModule = _dev.createShaderModule(::vk::ShaderModuleCreateInfo()
		.setCodeSize(info.vertexSpirv.size() * sizeof(uint32_t))
		.setPCode(info.vertexSpirv.data()), nullptr, loader);
	_fragmentModule = _dev.createShaderModule(::vk::ShaderModuleCreateInfo()
		.setCodeSize(info.fragmentSpirv.size() * sizeof(uint32_t))
		.setPCode(info.fragmentSpirv.data()), nullptr, loader);
	const std::array<::vk::PipelineShaderStageCreateInfo, 2> stages = {
		::vk::PipelineShaderStageCreateInfo()
			.setStage(::vk::ShaderStageFlagBits::eVertex)
			.setModule(_vertexModule)
			.setPName("main"),
		::vk::PipelineShaderStageCreateInfo()
			.setStage(::vk::ShaderStageFlagBits::eFragment)
			.setModule(_fragmentModule)
			.setPName("main")
	};

	const auto vertexInput = ::vk::PipelineVertexInputStateCreateInfo();
	const auto inputAssembly = ::vk::PipelineInputAssemblyStateCreateInfo()
		.setTopology(::vk::PrimitiveTopology::eTriangleList);
	const auto viewport = ::vk::Viewport(0.f, 0.f,
		static_cast<float>(_presentExtent.width), static_cast<float>(_presentExtent.height), 0.f, 1.f);
	const auto scissor = ::vk::Rect2D(::vk::Offset2D(0, 0), _presentExtent);
	const auto viewportState = ::vk::PipelineViewportStateCreateInfo()
		.setViewportCount(1)
		.setPViewports(&viewport)
		.setScissorCount(1)
		.setPScissors(&scissor);
	const auto rasterization = ::vk::PipelineRasterizationStateCreateInfo()
		.setPolygonMode(::vk::PolygonMode::eFill)
		.setCullMode(::vk::CullModeFlagBits::eNone)
		.setFrontFace(::vk::FrontFace::eCounterClockwise)
		.setLineWidth(1.f);
	const auto multisample = ::vk::PipelineMultisampleStateCreateInfo()
		.setRasterizationSamples(::vk::SampleCountFlagBits::e1);
	const auto blendAttachment = ::vk::PipelineColorBlendAttachmentState()
		.setBlendEnable(false)
		.setColorWriteMask(::vk::ColorComponentFlagBits::eR | ::vk::ColorComponentFlagBits::eG
			| ::vk::ColorComponentFlagBits::eB | ::vk::ColorComponentFlagBits::eA);
	const auto colorBlend = ::vk::PipelineColorBlendStateCreateInfo()
		.setAttachmentCount(1)
		.setPAttachments(&blendAttachment);

	const auto pipelineResult = _dev.createGraphicsPipeline(::vk::PipelineCache(),
		::vk::GraphicsPipelineCreateInfo()
			.setStageCount(static_cast<uint32_t>(stages.size()))
			.setPStages(stages.data())
			.setPVertexInputState(&vertexInput)
			.setPInputAssemblyState(&inputAssembly)
			.setPViewportState(&viewportState)
			.setPRasterizationState(&rasterization)
			.setPMultisampleState(&multisample)
			.setPColorBlendState(&colorBlend)
			.setLayout(_pipelineLayout)
			.setRenderPass(_renderPass)
			.setSubpass(0), nullptr, loader);
	if (pipelineResult.result != ::vk::Result::eSuccess)
	{
		throw ::vk::SystemError(::vk::make_error_code(pipelineResult.result), "createGraphicsPipeline (pre-rotation)");
	}
	_pipeline = pipelineResult.value;
}

void PreRotationPresenter::recordPresentBlit(::vk::CommandBuffer cmd, uint32_t imageIndex, bool sourceWritten) const
{
	if (!_active || imageIndex >= _framebuffers.size())
	{
		return;
	}
	const auto& loader = *_loader;
	const ::vk::ClearValue clearValue(::vk::ClearColorValue(std::array<float, 4>{0.f, 0.f, 0.f, 1.f}));
	cmd.beginRenderPass(::vk::RenderPassBeginInfo()
		.setRenderPass(_renderPass)
		.setFramebuffer(_framebuffers[imageIndex])
		.setRenderArea(::vk::Rect2D(::vk::Offset2D(0, 0), _presentExtent))
		.setClearValueCount(1)
		.setPClearValues(&clearValue), ::vk::SubpassContents::eInline, loader);
	if (sourceWritten)
	{
		const int32_t rotation = static_cast<int32_t>(_rotation);
		cmd.bindPipeline(::vk::PipelineBindPoint::eGraphics, _pipeline, loader);
		cmd.bindDescriptorSets(::vk::PipelineBindPoint::eGraphics, _pipelineLayout, 0,
			_descriptorSets[imageIndex], nullptr, loader);
		cmd.pushConstants(_pipelineLayout, ::vk::ShaderStageFlagBits::eVertex, 0, kRotationPushConstantSize,
			&rotation, loader);
		cmd.draw(3, 1, 0, 0, loader);
	}
	cmd.endRenderPass(loader);
}

void PreRotationPresenter::recordInitialLayouts(::vk::CommandBuffer cmd) const
{
	std::vector<::vk::ImageMemoryBarrier> renderTargetBarriers;
	for (const ::vk::Image& renderTarget : _renderTargets)
	{
		renderTargetBarriers.push_back(::vk::ImageMemoryBarrier()
			.setOldLayout(::vk::ImageLayout::eUndefined)
			.setNewLayout(::vk::ImageLayout::eShaderReadOnlyOptimal)
			.setImage(renderTarget)
			.setSubresourceRange(::vk::ImageSubresourceRange(::vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1))
			.setDstAccessMask(::vk::AccessFlagBits::eShaderRead));
	}
	cmd.pipelineBarrier(::vk::PipelineStageFlagBits::eAllCommands, ::vk::PipelineStageFlagBits::eAllCommands,
		::vk::DependencyFlagBits(), nullptr, nullptr, renderTargetBarriers, *_loader);
}

void PreRotationPresenter::destroy()
{
	_active = false;
	if (!_dev || _loader == nullptr)
	{
		return;
	}
	const auto& loader = *_loader;

	if (_pipeline) { _dev.destroyPipeline(_pipeline, nullptr, loader); _pipeline = nullptr; }
	if (_vertexModule) { _dev.destroyShaderModule(_vertexModule, nullptr, loader); _vertexModule = nullptr; }
	if (_fragmentModule) { _dev.destroyShaderModule(_fragmentModule, nullptr, loader); _fragmentModule = nullptr; }
	if (_pipelineLayout) { _dev.destroyPipelineLayout(_pipelineLayout, nullptr, loader); _pipelineLayout = nullptr; }
	_descriptorSets.clear(); // freed with the pool
	if (_descriptorPool) { _dev.destroyDescriptorPool(_descriptorPool, nullptr, loader); _descriptorPool = nullptr; }
	if (_descriptorSetLayout) { _dev.destroyDescriptorSetLayout(_descriptorSetLayout, nullptr, loader); _descriptorSetLayout = nullptr; }
	if (_sampler) { _dev.destroySampler(_sampler, nullptr, loader); _sampler = nullptr; }
	for (auto& framebuffer : _framebuffers)
	{
		_dev.destroyFramebuffer(framebuffer, nullptr, loader);
	}
	_framebuffers.clear();
	if (_renderPass) { _dev.destroyRenderPass(_renderPass, nullptr, loader); _renderPass = nullptr; }
	for (auto& view : _presentViews)
	{
		_dev.destroyImageView(view, nullptr, loader);
	}
	_presentViews.clear();
	for (auto& view : _renderTargetViews)
	{
		_dev.destroyImageView(view, nullptr, loader);
	}
	_renderTargetViews.clear();
	for (size_t i = 0; i < _renderTargets.size(); ++i)
	{
		vmaDestroyImage(_allocator, static_cast<VkImage>(_renderTargets[i]), _renderTargetAllocations[i]);
	}
	_renderTargets.clear();
	_renderTargetAllocations.clear();

	_rotation = 0;
	_renderExtent = ::vk::Extent2D();
	_presentExtent = ::vk::Extent2D();
	_dev = nullptr;
	_allocator = VK_NULL_HANDLE;
	_loader = nullptr;
}

} // namespace gfx_api::vk

#endif // defined(WZ_VULKAN_ENABLED)
