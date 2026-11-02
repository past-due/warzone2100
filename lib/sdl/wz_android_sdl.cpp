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

/** @file
 *  Android specifics of the SDL backend
 */

#if defined(__ANDROID__)

#include "wz_android_sdl.h"

#include "lib/framework/wzandroid.h"

#include <SDL3/SDL_hints.h>

void wzSDLAndroidAddDefaultGfxBackends(std::vector<video_backend>& availableBackends)
{
	// Vulkan driver quality varies a lot between devices, so the order is decided at runtime from what the OS
	// declares (see wzAndroidPreferVulkanByDefault): Vulkan first on devices with a recent, conformant Vulkan
	// driver, and OpenGL ES first otherwise
#if defined(WZ_VULKAN_ENABLED) && defined(HAVE_SDL_VULKAN_H)
	if (wzAndroidPreferVulkanByDefault())
	{
		availableBackends.push_back(video_backend::vulkan);
		availableBackends.push_back(video_backend::opengles);
	}
	else
	{
		availableBackends.push_back(video_backend::opengles);
		availableBackends.push_back(video_backend::vulkan);
	}
#else
	availableBackends.push_back(video_backend::opengles);
#endif
}

void wzSDLAndroidSetInitHints()
{
	// Don't block the main thread in the background: the main loop waits there itself, or keeps running frames for the
	// game (wzSetKeepRunningInBackground)
	if (!SDL_SetHint(SDL_HINT_ANDROID_BLOCK_ON_PAUSE, "0"))
	{
		debug(LOG_WARNING, "Failed to set hint: SDL_HINT_ANDROID_BLOCK_ON_PAUSE");
	}
}

void wzSDLAndroidSetHints()
{
	// Deliver the Back button / gesture as a key press instead of letting SDL finish the activity
	if (!SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1"))
	{
		debug(LOG_WARNING, "Failed to set hint: SDL_HINT_ANDROID_TRAP_BACK_BUTTON");
	}
	// Landscape only (the UI is not laid out for portrait)
	if (!SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight"))
	{
		debug(LOG_WARNING, "Failed to set hint: SDL_HINT_ORIENTATIONS");
	}
}

bool wzSDLAndroidCanSkipEventsInBackground()
{
	return wzAndroidActivityStopped();
}

void wzSDLAndroidTranslateKeyEvent(SDL_KeyboardEvent& key)
{
	// The system Back button / gesture acts like Escape (close the topmost menu / open the in-game menu)
	if (key.scancode == SDL_SCANCODE_AC_BACK)
	{
		key.scancode = SDL_SCANCODE_ESCAPE;
		key.key = SDLK_ESCAPE;
	}
}

#endif // defined(__ANDROID__)
