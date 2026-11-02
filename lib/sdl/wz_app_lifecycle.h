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

#include <SDL3/SDL_events.h>

// Passes SDL's app lifecycle events (SDL_EVENT_WILL_ENTER_BACKGROUND, SDL_EVENT_DID_ENTER_FOREGROUND,
// SDL_EVENT_LOW_MEMORY, SDL_EVENT_TERMINATING) to the handler set with wzSetAppLifecycleHandler()
// (lib/framework/wzapp_lifecycle.h), from an SDL event watch, as SDL's main callbacks do, so the handler
// runs as soon as SDL reports the event: when the app goes to the background inside a blocking load
// (wzPumpEventsWhileLoading()), the main loop's event poll would only see the event after the load.
// Call once SDL is initialized. The main loop's event poll then ignores these events.
void wzSDLAddAppLifecycleEventWatch();

// Whether the game asked to keep running in the background (wzSetKeepRunningInBackground)
bool wzSDLKeepRunningInBackground();
