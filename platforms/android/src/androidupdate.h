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
 *  Android updates from the signed update data: a matched release's "android" block (format 1), and who updates
 *  the installed app. The release itself is still matched as on other platforms. The block only decides how it's
 *  offered.
 *
 *  "android": {
 *    "format": 1,
 *    "applicationId": "net.wz2100.warzone2100",
 *    "minSdk": 29,
 *    "releaseNotes": "https://...",		(optional: the update's dialog links it)
 *    "apks": {
 *      "universal": { "versionCode": 40700990, "size": 452984832, "sha256": "<hex>", "urls": ["https://..."] },
 *      "arm64-v8a": { ... },
 *      "x86_64": { ... }
 *    }
 *  }
 */

#pragma once

#include <nlohmann/json_fwd.hpp>

#include <cstdint>
#include <string>
#include <vector>

/// The format of the "android" block this client reads
constexpr int ANDROID_UPDATE_FORMAT = 1;

struct AndroidUpdateApk
{
	std::string variant;	///< "universal", "arm64-v8a" or "x86_64"
	int64_t versionCode = 0;
	uint64_t size = 0;
	std::string sha256;		///< lowercase hex
	std::vector<std::string> urls;
};

struct AndroidInstalledApp
{
	std::string applicationId;
	int64_t versionCode = 0;	///< its last digit is the variant: 0 universal, 1 arm64-v8a, 2 x86_64
	int sdkLevel = 0;
};

struct AndroidUpdateChoice
{
	enum class Outcome
	{
		Update,				///< apk updates the installed app
		NoBlock,			///< (the normal notification, from here on)
		UnknownFormat,
		OtherApp,			///< ex. a fork with its own applicationId
		NeedsNewerAndroid,	///< (the notification says which: minSdk)
		NoApk,				///< none for this variant, and no universal one
		NotNewer,
	};
	Outcome outcome = Outcome::NoBlock;
	AndroidUpdateApk apk;
	int minSdk = 0;
	std::string releaseNotes;	///< Update: the block's https link to the release notes, if any
};

/// What a matched release's "android" block offers the installed app. Only an Update uses the block: anything else
/// shows the normal update notification. Call only for a release from update data whose signature and expiry are
/// valid.
AndroidUpdateChoice androidUpdateChoice(const nlohmann::json &release, const AndroidInstalledApp &app);

/// Who updates the installed app: the updater, or an app store that updates its apps itself (F-Droid and its clients,
/// Obtainium). Any other installer (ex. a browser, adb, Play, an unknown store) gets the updater.
struct AndroidUpdater
{
	bool store = false;
	std::string storeName;	///< (for a store) ex. "F-Droid"
};
AndroidUpdater androidUpdaterFor(const std::string &installingPackage);

/// The Android version of an API level, ex. "Android 12L" for 32
std::string androidVersionName(int sdkLevel);
