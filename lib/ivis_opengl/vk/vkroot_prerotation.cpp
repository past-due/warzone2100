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

/** @file vkroot_prerotation.cpp
 * VkRoot's side of surface pre-rotation (see prerotation_presenter.h): deciding on it when the
 * swapchain is created, setting it up, and ending each frame with the rotating blit.
 */

#if defined(WZ_VULKAN_ENABLED)

#include "gfx_api_vk.h"

#include <cinttypes>

// Whether to pre-rotate when the surface reports a rotated currentTransform. Only Android:
// elsewhere, a rotated transform isn't expected, and the compositor's own handling is left alone.
static constexpr bool surfacePreRotationEnabled()
{
#if defined(__ANDROID__)
	return true;
#else
	return false;
#endif
}

gfx_api::vk::PreRotationPresenter::Plan VkRoot::planSurfacePreRotation(const SwapChainSupportDetails& swapChainSupport, vk::Format format)
{
	// swapchainSize stays the drawable size, in the window's current orientation, which is what the
	// game renders and lays out the UI at. Only the real swapchain images are in the display's
	// natural orientation.
	gfx_api::vk::PreRotationPresenter::Plan plan;
	plan.presentExtent = swapchainSize;
	if constexpr (!surfacePreRotationEnabled())
	{
		return plan;
	}

	const vk::SurfaceTransformFlagBitsKHR currentTransform = swapChainSupport.capabilities.currentTransform;
	uint32_t rotation = gfx_api::vk::PreRotationPresenter::rotationForTransform(currentTransform);
	if (rotation != 0 && !(swapChainSupport.capabilities.supportedTransforms & currentTransform))
	{
		debug(LOG_WARNING, "Surface currentTransform %s is not in supportedTransforms - not pre-rotating", to_string(currentTransform).c_str());
		rotation = 0;
	}
	if (rotation != 0 && !gfx_api::vk::PreRotationPresenter::formatSupported(physicalDevice, format, vkDynLoader))
	{
		debug(LOG_WARNING, "Surface format %s can't be sampled - not pre-rotating", to_string(format).c_str());
		rotation = 0;
	}
	if (rotation != 0)
	{
		plan.vertexSpirv = VkPSO::readShaderBuf("shaders/vk/prerotate_blit.vert.spv");
		plan.fragmentSpirv = VkPSO::readShaderBuf("shaders/vk/prerotate_blit.frag.spv");
		if (plan.vertexSpirv.empty() || plan.fragmentSpirv.empty())
		{
			debug(LOG_ERROR, "Pre-rotation shaders are missing - not pre-rotating");
			rotation = 0;
		}
	}
	if (rotation != 0)
	{
		plan.rotation = rotation;
		plan.preTransform = currentTransform;
		plan.presentExtent = gfx_api::vk::PreRotationPresenter::presentExtentFor(swapchainSize, rotation);
	}
	else
	{
		plan.vertexSpirv.clear();
		plan.fragmentSpirv.clear();
	}
	debug(LOG_3D, "Surface currentTransform: %s, pre-rotation: %" PRIu32, to_string(currentTransform).c_str(), plan.rotation);
	return plan;
}

void VkRoot::createSurfacePreRotation(gfx_api::vk::PreRotationPresenter::Plan&& plan, vk::Format format)
{
	gfx_api::vk::PreRotationPresenter::CreateInfo preRotationInfo;
	preRotationInfo.dev = dev;
	preRotationInfo.allocator = allocator;
	preRotationInfo.loader = &vkDynLoader;
	preRotationInfo.format = format;
	preRotationInfo.renderExtent = swapchainSize;
	preRotationInfo.presentExtent = plan.presentExtent;
	preRotationInfo.rotation = plan.rotation;
	preRotationInfo.presentImages = swapchainImages;
	preRotationInfo.vertexSpirv = std::move(plan.vertexSpirv);
	preRotationInfo.fragmentSpirv = std::move(plan.fragmentSpirv);
	std::string preRotationError;
	if (!_preRotation.create(preRotationInfo, preRotationError))
	{
		// Most likely out of memory. The swapchain already has a rotated preTransform, so don't continue without it.
		debug(LOG_ERROR, "Failed to set up surface pre-rotation: %s", preRotationError.c_str());
		throw vk::InitializationFailedError("pre-rotation setup failed");
	}
	// Everything else renders into the render targets
	swapchainImages = _preRotation.renderTargets();
	debug(LOG_3D, "Surface pre-rotation: %" PRIu32" degrees, rendering at %" PRIu32" x %" PRIu32", swapchain images %" PRIu32" x %" PRIu32,
		plan.rotation, swapchainSize.width, swapchainSize.height, plan.presentExtent.width, plan.presentExtent.height);
}

void VkRoot::sealPreRotatedFrame(vk::CommandBuffer drawCmdBuffer, gfx_api::abstract_texture* swapchainColor,
	bool swapchainImageAcquired)
{
	// "SwapchainColor" is the pre-rotation render target here. Make it the blit's source
	// (ShaderReadOnlyOptimal - also its between-frames layout), then rotate it into the swapchain image.
	const bool swapchainWritten = swapchainColor && _frameLayoutTracker.swapchainTouchedThisFrame();
	if (swapchainWritten)
	{
		if (_screenshotReadback.hasAwaitingRecord())
		{
			ASSERT(currentSwapchainIndex < swapchainImages.size(),
			       "Swapchain image index out of range for screenshot");
			_screenshotReadback.recordCopy(*this, drawCmdBuffer, swapchainColor, swapchainImages[currentSwapchainIndex],
				vk::ImageLayout::eShaderReadOnlyOptimal);
		}
		else
		{
			vk::ImageLayout oldLayout = getImageLayout(swapchainColor);
			if (oldLayout == vk::ImageLayout::eUndefined || oldLayout == vk::ImageLayout::ePresentSrcKHR)
			{
				// Written this frame, so it's in ColorAttachmentOptimal (as in transitionSwapchainToPresent)
				oldLayout = vk::ImageLayout::eColorAttachmentOptimal;
			}
			transitionImageLayout(drawCmdBuffer, swapchainColor, oldLayout, vk::ImageLayout::eShaderReadOnlyOptimal,
				vk::PipelineStageFlagBits::eColorAttachmentOutput, vk::PipelineStageFlagBits::eFragmentShader,
				vk::AccessFlagBits::eColorAttachmentWrite, vk::AccessFlagBits::eShaderRead);
		}
	}
	if (swapchainImageAcquired)
	{
		_preRotation.recordPresentBlit(drawCmdBuffer, currentSwapchainIndex, swapchainWritten);
	}
}

#endif // defined(WZ_VULKAN_ENABLED)
