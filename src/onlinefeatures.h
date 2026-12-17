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
/** \file
 *  Android's Online features switch
 */

#pragma once

#if defined(__ANDROID__)

#include <functional>
#include <string>

enum class OnlineFeaturesSetting
{
	Default, ///< as the installing app decides (off for F-Droid), worked out again when the installed APK changes
	On,
	Off,
};

/// The setting and its bookkeeping, as kept in the config file
struct OnlineFeaturesConfig
{
	std::string setting;     ///< "default", "on" or "off"
	std::string defaultFor;  ///< the installed APK's PackageInfo.lastUpdateTime the default was worked out for
	bool defaultOn = true;
	bool noticeShown = false;
};
void onlineFeaturesSetConfig(const OnlineFeaturesConfig &config);
OnlineFeaturesConfig onlineFeaturesConfig();

/// Works out the default when the installed APK changed (after the config is loaded)
void onlineFeaturesInitialize();

bool onlineFeaturesEnabled();
OnlineFeaturesSetting onlineFeaturesSetting();
/// The player's choice (saves the config). Turning them off pauses the campaign videos download.
void setOnlineFeaturesSetting(OnlineFeaturesSetting setting);
/// Whether the default is on (what Default means now)
bool onlineFeaturesDefaultOn();

/// Runs `then` now if online features are on, or else once they're turned on
void onlineFeaturesWhenEnabled(const std::function<void ()> &then);
/// Runs `then` now if online features are on, or else asks to turn them on, and runs it if the player does
void onlineFeaturesRequireThen(const std::function<void ()> &then);
/// At the main menu, when they're off: after a crash, a notification offering to turn them on to send the crash
/// report. Otherwise, once, the prompt.
void showOnlineFeaturesNotice();

#endif
