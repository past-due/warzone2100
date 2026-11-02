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

/** @file prerotation_presenter.h
 * Surface pre-rotation by a final rotating blit ("rotate once at the end").
 *
 * When the display's current orientation differs from its natural orientation (a landscape game
 * on a phone whose natural orientation is portrait), the surface reports a rotated
 * currentTransform. Presenting with preTransform = IDENTITY then makes the compositor rotate every
 * frame (an extra pass outside our control, and on Android 10+ every present returns
 * VK_SUBOPTIMAL_KHR). Instead, the swapchain is created with preTransform = currentTransform and
 * an extent in the natural orientation, and the game keeps rendering at the window's (current
 * orientation) size into one of these render targets. At the end of the frame a single
 * fullscreen-triangle draw copies the render target, rotated, into the real swapchain image.
 *
 * Cost: one extra full-screen read and write per frame, plus one render target per swapchain image.
 *
 * The rest of the backend and the render graph are unaware of this: VkRoot substitutes
 * renderTargets() for the swapchain images, so "SwapchainColor" refers to the render target of
 * the current swapchain index.
 */

#pragma once

#if defined(WZ_VULKAN_ENABLED)

#include "vk/vulkan_hpp_include.h"
#include "vk/wz_vk.h"

#include <cstdint>
#include <string>
#include <vector>

// From vk_mem_alloc.h (repeating an identical typedef is allowed)
VK_DEFINE_HANDLE(VmaAllocator)
VK_DEFINE_HANDLE(VmaAllocation)

namespace gfx_api::vk
{

class PreRotationPresenter
{
public:
	/// What the swapchain is created with, decided from the surface before it exists
	/// (VkRoot::planSurfacePreRotation). rotation 0: no pre-rotation (identity preTransform).
	struct Plan
	{
		uint32_t rotation = 0;
		::vk::SurfaceTransformFlagBitsKHR preTransform = ::vk::SurfaceTransformFlagBitsKHR::eIdentity;
		::vk::Extent2D presentExtent;			// the swapchain image extent
		std::vector<uint32_t> vertexSpirv;		// prerotate_blit.vert.spv
		std::vector<uint32_t> fragmentSpirv;	// prerotate_blit.frag.spv
	};

	struct CreateInfo
	{
		::vk::Device dev;
		VmaAllocator allocator = VK_NULL_HANDLE;
		const WZ_vk::DispatchLoaderDynamic* loader = nullptr;
		::vk::Format format = ::vk::Format::eUndefined;
		::vk::Extent2D renderExtent;	// what the game renders at (the window's current orientation)
		::vk::Extent2D presentExtent;	// the swapchain image extent (the display's natural orientation)
		uint32_t rotation = 0;			// clockwise degrees: 90, 180 or 270
		std::vector<::vk::Image> presentImages;	// the real swapchain images
		std::vector<uint32_t> vertexSpirv;		// prerotate_blit.vert.spv
		std::vector<uint32_t> fragmentSpirv;	// prerotate_blit.frag.spv
	};

public:
	PreRotationPresenter() = default;
	~PreRotationPresenter();
	PreRotationPresenter(const PreRotationPresenter&) = delete;
	PreRotationPresenter& operator=(const PreRotationPresenter&) = delete;

	/// Clockwise degrees the content must be rotated by for a surface transform: 0 (identity, or a
	/// mirrored transform, which isn't handled), 90, 180 or 270.
	static uint32_t rotationForTransform(::vk::SurfaceTransformFlagBitsKHR transform);

	/// The swapchain extent for a render extent and rotation (width and height swap for 90 / 270).
	static ::vk::Extent2D presentExtentFor(::vk::Extent2D renderExtent, uint32_t rotation);

	/// Whether render targets of this format can be rendered to, sampled and copied from.
	static bool formatSupported(::vk::PhysicalDevice physicalDevice, ::vk::Format format,
		const WZ_vk::DispatchLoaderDynamic& loader);

	/// Create everything. On failure, cleans up, sets `error` and returns false.
	bool create(const CreateInfo& info, std::string& error);
	/// Destroy everything (the device must be idle). Safe to call when not active.
	void destroy();

	bool active() const { return _active; }
	uint32_t rotation() const { return _rotation; }
	::vk::Extent2D renderExtent() const { return _renderExtent; }
	::vk::Extent2D presentExtent() const { return _presentExtent; }
	/// One per swapchain image, usable as color attachment, sampled image and transfer source.
	const std::vector<::vk::Image>& renderTargets() const { return _renderTargets; }

	/// Record the rotating blit of render target `imageIndex` into swapchain image `imageIndex`,
	/// which ends in PRESENT_SRC_KHR. The render target must already be in SHADER_READ_ONLY_OPTIMAL,
	/// with its writes made visible to fragment shader reads. With `sourceWritten` false (nothing was
	/// rendered this frame), the swapchain image is only cleared to black.
	///
	/// Writing the swapchain image happens at COLOR_ATTACHMENT_OUTPUT, so the submission must wait for
	/// the image-acquired semaphore at (or before) that stage.
	void recordPresentBlit(::vk::CommandBuffer cmd, uint32_t imageIndex, bool sourceWritten) const;

	/// Record the transition of the (new) render targets to their between-frames layout,
	/// SHADER_READ_ONLY_OPTIMAL (where the rotating blit leaves them), including before their first use.
	void recordInitialLayouts(::vk::CommandBuffer cmd) const;

private:
	void createOrThrow(const CreateInfo& info);

private:
	bool _active = false;
	::vk::Device _dev;
	VmaAllocator _allocator = VK_NULL_HANDLE;
	const WZ_vk::DispatchLoaderDynamic* _loader = nullptr;
	uint32_t _rotation = 0;
	::vk::Extent2D _renderExtent;
	::vk::Extent2D _presentExtent;

	std::vector<::vk::Image> _renderTargets;
	std::vector<VmaAllocation> _renderTargetAllocations;
	std::vector<::vk::ImageView> _renderTargetViews;
	std::vector<::vk::ImageView> _presentViews;
	std::vector<::vk::Framebuffer> _framebuffers;
	std::vector<::vk::DescriptorSet> _descriptorSets;

	::vk::RenderPass _renderPass;
	::vk::Sampler _sampler;
	::vk::DescriptorSetLayout _descriptorSetLayout;
	::vk::DescriptorPool _descriptorPool;
	::vk::PipelineLayout _pipelineLayout;
	::vk::ShaderModule _vertexModule;
	::vk::ShaderModule _fragmentModule;
	::vk::Pipeline _pipeline;
};

} // namespace gfx_api::vk

#endif // defined(WZ_VULKAN_ENABLED)
