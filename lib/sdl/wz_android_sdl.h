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
 *  Android specifics of the SDL backend (main_sdl.cpp): default graphics backends, SDL hints, keys
 */

#pragma once

#if defined(__ANDROID__)

#include "lib/framework/frame.h"

#include <SDL3/SDL_events.h>

#include <vector>

// Appends the graphics backends to try, in order
void wzSDLAndroidAddDefaultGfxBackends(std::vector<video_backend>& availableBackends);

// Sets the SDL hints Android needs before SDL is initialized
void wzSDLAndroidSetInitHints();

// Sets the SDL hints Android needs (before the window is created)
void wzSDLAndroidSetHints();

// Whether a frame that runs while the app is in the background may skip reading SDL's events: SDL's event pump waits
// 100 ms each time then, and the activity says when SDL has nothing to deliver (wzAndroidActivityStopped)
bool wzSDLAndroidCanSkipEventsInBackground();

// Translates Android-specific keys (the system Back button / gesture becomes Escape)
void wzSDLAndroidTranslateKeyEvent(SDL_KeyboardEvent& key);

#endif // defined(__ANDROID__)
