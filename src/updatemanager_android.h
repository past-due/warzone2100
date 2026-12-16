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
 *  How a release matched in the update data is offered on Android (see platforms/android/src/androidupdate.h), and
 *  the updater: it downloads the release's APK, checks it, and has Android install it, from the main menu.
 */

#pragma once

#if defined(__ANDROID__)

#include <nlohmann/json_fwd.hpp>

#include <cstdint>
#include <string>

struct AndroidUpdateOffer
{
	enum class Kind
	{
		Normal,		///< the normal update notification (extraText adds to it)
		Store,		///< the app store that installed the game updates it (storeName)
		Updater,	///< the game updates itself (androidUpdaterStart)
	};
	Kind kind = Kind::Normal;
	std::string storeName;
	std::string extraText;
	uint64_t size = 0;			///< Updater: the APK's size
	bool downloaded = false;	///< Updater: the APK is downloaded already
};

/// For a matched release (main thread): whether its "android" block updates the installed app, and who does it.
/// validData: the update data's signature and expiry are valid (otherwise the block isn't used).
AndroidUpdateOffer androidUpdateOffer(const nlohmann::json &release, const std::string &version, const std::string &updateLink, bool validData);

/// Updates to the release androidUpdateOffer() last offered (Kind::Updater): asks, then downloads it, and offers to
/// install it at the main menu. Once it's downloaded, offers to install it. Main thread.
void androidUpdaterStart();

/// What the main menu shows of the updater
struct AndroidUpdaterStatus
{
	enum class Kind
	{
		None,
		Available,		///< a release to update to
		Downloading,	///< (bytesDone of bytesTotal, waiting: for a network, or to retry)
		Ready,			///< downloaded: it can be installed
	};
	Kind kind = Kind::None;
	std::string version;
	uint64_t bytesDone = 0;
	uint64_t bytesTotal = 0;
	bool waiting = false;
};
AndroidUpdaterStatus androidUpdaterStatus();

/// Main loop, once a frame (it offers a downloaded update once the main menu is on screen)
void androidUpdaterUpdate();

struct AndroidUpdaterConfig
{
	std::string installing;		///< "<versionCode> <versionName>" while Android installs an update
};
void androidUpdaterSetConfig(const AndroidUpdaterConfig &config);
AndroidUpdaterConfig androidUpdaterConfig();

#endif
