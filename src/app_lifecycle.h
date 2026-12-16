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

// Handles the OS's app lifecycle events (lib/framework/wzapp_lifecycle.h): mobile OSes may suspend or
// kill the app at any time once it is in the background.
void initAppLifecycleHandling();
// Whether the app was closed (ex. killed by the OS) while in the background, after the game was saved there. True once
// per launch.
bool takeClosedInBackgroundAfterSave();
// Why the previous run ended, where the OS says (Android 11+)
enum class LastRunEnd
{
	Unknown,
	LowMemory,	///< the OS freed its memory
	ByPlayer,	///< ex. closed from the recent apps
};
LastRunEnd lastRunEnd();

// How long a network game keeps going while the app is in the background, before the player leaves it
constexpr unsigned NETWORK_GAME_BACKGROUND_GRACE_SECONDS = 45;

// Runs a frame while the app is in the background, for a network game that keeps going there
void runFrameInBackground();

// Lets the screen turn off where the game can wait for the player (mobile only). Called every frame, and during loads.
void updateDisplaySleep();

// Turns Wi-Fi power saving off during network games (Android only). Called every frame.
void updateWifiLowLatency();

// Keeps the back gesture from the screen's sides while a game is on screen, and makes Back leave the app at the main
// menu's top (Android only). Called every frame.
void updateBackGesture();
