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

#pragma once

#include <functional>

// App lifecycle notifications from the OS (mobile platforms). Implemented by the backend
// (lib/sdl/wz_app_lifecycle.cpp).
// The handler is called on the main thread as soon as the OS reports the event, before the app may be suspended
// (after WillEnterBackground, the backend runs no frames until the app returns to the foreground, unless the game
// asks it to: see wzSetKeepRunningInBackground).
// That is usually at the start of a frame, from the event loop, but it can also be from inside a blocking load's
// event pump (wzPumpEventsWhileLoading()): check ResourceLoadingController::active() before touching game state.
enum class WzAppLifecycleEvent
{
	WillEnterBackground,	// the app may be suspended or killed at any time after this - save state now
	DidEnterForeground,
	LowMemory,
	Terminating
};
void wzSetAppLifecycleHandler(const std::function<void (WzAppLifecycleEvent)>& handler);

// Whether the app is in the background (from WillEnterBackground until DidEnterForeground)
bool wzAppIsInBackground();

// Keeps the backend running mainLoop() in the background, for a game that must keep going there. mainLoop() must not
// draw then, and nothing else that may draw runs (ex. work posted with wzAsyncExecOnMainThread waits for the foreground).
// On Android, frames come about every 10 ms then.
void wzSetKeepRunningInBackground(bool keepRunning);
