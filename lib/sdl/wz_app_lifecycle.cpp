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

#include "wz_app_lifecycle.h"

#include "lib/framework/frame.h"
#include "lib/framework/wzapp.h"
#include "lib/framework/wzapp_lifecycle.h"

#include <SDL3/SDL_init.h>

#include <atomic>

#include <nonstd/optional.hpp>
using nonstd::optional;

static std::function<void (WzAppLifecycleEvent)> appLifecycleHandler;
static std::atomic<bool> appInBackground(false);
static bool keepRunningInBackground = false;

void wzSetAppLifecycleHandler(const std::function<void (WzAppLifecycleEvent)>& handler)
{
	appLifecycleHandler = handler;
}

bool wzAppIsInBackground()
{
	return appInBackground;
}

void wzSetKeepRunningInBackground(bool keepRunning)
{
	keepRunningInBackground = keepRunning;
}

bool wzSDLKeepRunningInBackground()
{
	return keepRunningInBackground;
}

static void wzDispatchAppLifecycleEvent(WzAppLifecycleEvent lifecycleEvent)
{
	if (appLifecycleHandler)
	{
		appLifecycleHandler(lifecycleEvent);
	}
}

static bool SDLCALL wzAppLifecycleEventWatch(void * /*userdata*/, SDL_Event *event)
{
	optional<WzAppLifecycleEvent> lifecycleEvent;
	switch (event->type)
	{
		case SDL_EVENT_WILL_ENTER_BACKGROUND:
			debug(LOG_WZ, "App will enter background");
			lifecycleEvent = WzAppLifecycleEvent::WillEnterBackground;
			break;
		case SDL_EVENT_DID_ENTER_FOREGROUND:
			debug(LOG_WZ, "App did enter foreground");
			lifecycleEvent = WzAppLifecycleEvent::DidEnterForeground;
			break;
		case SDL_EVENT_LOW_MEMORY:
			debug(LOG_WARNING, "Low memory warning from the OS");
			lifecycleEvent = WzAppLifecycleEvent::LowMemory;
			break;
		case SDL_EVENT_TERMINATING:
			debug(LOG_WZ, "App is being terminated by the OS");
			lifecycleEvent = WzAppLifecycleEvent::Terminating;
			break;
		default:
			break;
	}
	if (lifecycleEvent.has_value())
	{
		if (lifecycleEvent.value() == WzAppLifecycleEvent::WillEnterBackground)
		{
			appInBackground = true;
		}
		else if (lifecycleEvent.value() == WzAppLifecycleEvent::DidEnterForeground)
		{
			appInBackground = false;
		}
		if (SDL_IsMainThread())
		{
			wzDispatchAppLifecycleEvent(lifecycleEvent.value());
		}
		else
		{
			// (just in case: SDL sends these from the main thread on Android and iOS)
			WzAppLifecycleEvent deferredEvent = lifecycleEvent.value();
			wzAsyncExecOnMainThread([deferredEvent]() { wzDispatchAppLifecycleEvent(deferredEvent); });
		}
	}
	return true;
}

void wzSDLAddAppLifecycleEventWatch()
{
	SDL_AddEventWatch(wzAppLifecycleEventWatch, nullptr);
}
