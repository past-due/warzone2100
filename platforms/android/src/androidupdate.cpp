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

#include "androidupdate.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>

static const char *variantForVersionCode(int64_t versionCode)
{
	switch (versionCode % 10)
	{
		case 1: return "arm64-v8a";
		case 2: return "x86_64";
		default: break;
	}
	return "universal";
}

static bool isSha256Hex(const std::string &text)
{
	return text.size() == 64 && std::all_of(text.begin(), text.end(), [](char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; });
}

// An APK entry with everything an update needs (only https URLs), or false
static bool readApk(const nlohmann::json &entry, const std::string &variant, AndroidUpdateApk &apk)
{
	if (!entry.is_object())
	{
		return false;
	}
	const auto versionCode = entry.find("versionCode");
	const auto size = entry.find("size");
	const auto sha256 = entry.find("sha256");
	const auto urls = entry.find("urls");
	if (versionCode == entry.end() || !versionCode->is_number_integer() || versionCode->get<int64_t>() <= 0
		|| size == entry.end() || !size->is_number_integer() || size->get<int64_t>() <= 0
		|| sha256 == entry.end() || !sha256->is_string() || !isSha256Hex(sha256->get<std::string>())
		|| urls == entry.end() || !urls->is_array())
	{
		return false;
	}
	apk.variant = variant;
	apk.versionCode = versionCode->get<int64_t>();
	apk.size = size->get<uint64_t>();
	apk.sha256 = sha256->get<std::string>();
	std::transform(apk.sha256.begin(), apk.sha256.end(), apk.sha256.begin(), [](char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); });
	apk.urls.clear();
	for (const auto &url : *urls)
	{
		if (url.is_string() && url.get<std::string>().rfind("https://", 0) == 0)
		{
			apk.urls.push_back(url.get<std::string>());
		}
	}
	return !apk.urls.empty();
}

AndroidUpdateChoice androidUpdateChoice(const nlohmann::json &release, const AndroidInstalledApp &app)
{
	AndroidUpdateChoice choice;
	const auto block = (release.is_object()) ? release.find("android") : release.end();
	if (!release.is_object() || block == release.end() || !block->is_object())
	{
		choice.outcome = AndroidUpdateChoice::Outcome::NoBlock;
		return choice;
	}
	const auto format = block->find("format");
	if (format == block->end() || !format->is_number_integer() || format->get<int64_t>() != ANDROID_UPDATE_FORMAT)
	{
		choice.outcome = AndroidUpdateChoice::Outcome::UnknownFormat;
		return choice;
	}
	const auto applicationId = block->find("applicationId");
	if (applicationId == block->end() || !applicationId->is_string() || applicationId->get<std::string>() != app.applicationId)
	{
		choice.outcome = AndroidUpdateChoice::Outcome::OtherApp;
		return choice;
	}
	const auto minSdk = block->find("minSdk");
	if (minSdk != block->end() && minSdk->is_number_integer())
	{
		choice.minSdk = static_cast<int>(minSdk->get<int64_t>());
		if (choice.minSdk > app.sdkLevel)
		{
			choice.outcome = AndroidUpdateChoice::Outcome::NeedsNewerAndroid;
			return choice;
		}
	}
	const auto apks = block->find("apks");
	if (apks == block->end() || !apks->is_object())
	{
		choice.outcome = AndroidUpdateChoice::Outcome::NoApk;
		return choice;
	}
	// The installed variant, or else the universal APK (any variant can update to it: a newer release's code is higher)
	AndroidUpdateApk apk;
	bool found = false;
	for (const char *variant : {variantForVersionCode(app.versionCode), "universal"})
	{
		const auto entry = apks->find(variant);
		if (entry != apks->end() && readApk(*entry, variant, apk))
		{
			found = true;
			break;
		}
	}
	if (!found)
	{
		choice.outcome = AndroidUpdateChoice::Outcome::NoApk;
		return choice;
	}
	if (apk.versionCode <= app.versionCode)
	{
		choice.outcome = AndroidUpdateChoice::Outcome::NotNewer;
		return choice;
	}
	choice.outcome = AndroidUpdateChoice::Outcome::Update;
	choice.apk = apk;
	const auto releaseNotes = block->find("releaseNotes");
	if (releaseNotes != block->end() && releaseNotes->is_string() && releaseNotes->get<std::string>().rfind("https://", 0) == 0)
	{
		choice.releaseNotes = releaseNotes->get<std::string>();
	}
	return choice;
}

AndroidUpdater androidUpdaterFor(const std::string &installingPackage)
{
	auto startsWith = [&installingPackage](const char *prefix) { return installingPackage.rfind(prefix, 0) == 0; };
	AndroidUpdater updater;
	if (startsWith("org.fdroid."))
	{
		updater.storeName = "F-Droid";
	}
	else if (installingPackage == "com.looker.droidify")
	{
		updater.storeName = "Droid-ify";
	}
	else if (installingPackage == "com.machiav3lli.fdroid")
	{
		updater.storeName = "Neo Store";
	}
	else if (installingPackage == "dev.imranr.obtainium" || startsWith("dev.imranr.obtainium."))
	{
		updater.storeName = "Obtainium";
	}
	updater.store = !updater.storeName.empty();
	return updater;
}

std::string androidVersionName(int sdkLevel)
{
	switch (sdkLevel)
	{
		case 29: return "Android 10";
		case 30: return "Android 11";
		case 31: return "Android 12";
		case 32: return "Android 12L";
		default: break;
	}
	if (sdkLevel >= 33 && sdkLevel <= 37)
	{
		return "Android " + std::to_string(sdkLevel - 20);
	}
	return "Android (API " + std::to_string(sdkLevel) + ")";
}
