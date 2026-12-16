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
// Checks platforms/android/src/androidupdate: what a matched release's "android" block offers the installed app, and who
// updates it.

#include "platforms/android/src/androidupdate.h"

#include <nlohmann/json.hpp>

#include <cstdio>
#include <string>

static int failed = 0;

static void expect(bool ok, std::string const &what)
{
	if (!ok)
	{
		printf("FAIL: %s\n", what.c_str());
		++failed;
	}
}

static const char *SHA = "0123456789abcdef0123456789abcdef0123456789ABCDEF0123456789abcdef";

static nlohmann::json apkEntry(int64_t versionCode)
{
	return {{"versionCode", versionCode}, {"size", 452984832}, {"sha256", SHA}, {"urls", {"https://github.com/Warzone2100/warzone2100/releases/download/4.7.0/a.apk", "http://insecure.example/a.apk"}}};
}

static nlohmann::json release()
{
	return {
		{"buildPropertyMatch", "VERSION_STRING =~ \"^4\\\\.6\\\\.\""},
		{"version", "4.7.0"},
		{"updateLink", "https://example.org/"},
		{"android", {
			{"format", 1},
			{"applicationId", "net.wz2100.warzone2100"},
			{"minSdk", 29},
			{"apks", {{"universal", apkEntry(40700990)}, {"arm64-v8a", apkEntry(40700991)}, {"x86_64", apkEntry(40700992)}}},
		}},
	};
}

static AndroidInstalledApp installed(int64_t versionCode, int sdk = 34)
{
	AndroidInstalledApp app;
	app.applicationId = "net.wz2100.warzone2100";
	app.versionCode = versionCode;
	app.sdkLevel = sdk;
	return app;
}

using Outcome = AndroidUpdateChoice::Outcome;

static void testChoice()
{
	// The installed variant (arm64-v8a: last digit 1)
	auto choice = androidUpdateChoice(release(), installed(40600991));
	expect(choice.outcome == Outcome::Update, "an update for the installed variant");
	expect(choice.apk.variant == "arm64-v8a" && choice.apk.versionCode == 40700991, "the installed variant's APK");
	expect(choice.apk.sha256 == "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef", "the SHA-256 in lowercase");
	expect(choice.apk.urls.size() == 1, "only https URLs");

	choice = androidUpdateChoice(release(), installed(40600990));
	expect(choice.outcome == Outcome::Update && choice.apk.variant == "universal", "universal stays universal");

	// No APK for the variant: the universal one
	auto r = release();
	r["android"]["apks"].erase("x86_64");
	choice = androidUpdateChoice(r, installed(40600992));
	expect(choice.outcome == Outcome::Update && choice.apk.variant == "universal", "the universal APK when the variant has none");
	r["android"]["apks"].erase("universal");
	expect(androidUpdateChoice(r, installed(40600992)).outcome == Outcome::NoApk, "no APK for the variant and no universal");

	// An invalid entry counts as missing
	r = release();
	r["android"]["apks"]["arm64-v8a"]["sha256"] = "abc";
	choice = androidUpdateChoice(r, installed(40600991));
	expect(choice.outcome == Outcome::Update && choice.apk.variant == "universal", "an invalid entry is skipped");
	r["android"]["apks"]["universal"]["urls"] = {"http://insecure.example/a.apk"};
	expect(androidUpdateChoice(r, installed(40600991)).outcome == Outcome::NoApk, "no https URL: no APK");

	// The fallbacks
	r = release();
	r.erase("android");
	expect(androidUpdateChoice(r, installed(40600991)).outcome == Outcome::NoBlock, "no block");
	r = release();
	r["android"]["format"] = 2;
	expect(androidUpdateChoice(r, installed(40600991)).outcome == Outcome::UnknownFormat, "an unknown format");
	r["android"].erase("format");
	expect(androidUpdateChoice(r, installed(40600991)).outcome == Outcome::UnknownFormat, "no format");
	auto fork = installed(40600991);
	fork.applicationId = "org.example.wzfork";
	expect(androidUpdateChoice(release(), fork).outcome == Outcome::OtherApp, "another applicationId");
	choice = androidUpdateChoice(release(), installed(40600991, 28));
	expect(choice.outcome == Outcome::NeedsNewerAndroid && choice.minSdk == 29, "below minSdk");
	expect(androidUpdateChoice(release(), installed(40700991)).outcome == Outcome::NotNewer, "the same versionCode");
	expect(androidUpdateChoice(release(), installed(50000001)).outcome == Outcome::NotNewer, "a newer installed app");
	expect(androidUpdateChoice(nlohmann::json::array(), installed(40600991)).outcome == Outcome::NoBlock, "not an object");

	// As parsed from the update data's text (positive numbers are unsigned there)
	const auto parsed = nlohmann::json::parse(R"({"version": "4.7.0", "android": {"format": 1, "applicationId": "net.wz2100.warzone2100", "minSdk": 29,
		"apks": {"x86_64": {"versionCode": 40700992, "size": 452984832, "sha256": "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef", "urls": ["https://example.org/x.apk"]}}}})");
	choice = androidUpdateChoice(parsed, installed(40600992));
	expect(choice.outcome == Outcome::Update && choice.apk.size == 452984832 && choice.apk.variant == "x86_64", "parsed from text");
	expect(choice.releaseNotes.empty(), "no release notes");

	// Release notes: an https link only
	auto withNotes = release();
	withNotes["android"]["releaseNotes"] = "https://wz2100.net/news/4.7.0/";
	expect(androidUpdateChoice(withNotes, installed(40600991)).releaseNotes == "https://wz2100.net/news/4.7.0/", "release notes");
	withNotes["android"]["releaseNotes"] = "http://wz2100.net/news/4.7.0/";
	expect(androidUpdateChoice(withNotes, installed(40600991)).releaseNotes.empty(), "release notes over http");
	withNotes["android"]["releaseNotes"] = 7;
	expect(androidUpdateChoice(withNotes, installed(40600991)).releaseNotes.empty(), "release notes not a string");
	// (at the release's level, it isn't the block's)
	auto atRelease = release();
	atRelease["releaseNotes"] = "https://wz2100.net/news/4.7.0/";
	expect(androidUpdateChoice(atRelease, installed(40600991)).releaseNotes.empty(), "release notes outside the block");
}

static void testUpdater()
{
	expect(androidUpdaterFor("org.fdroid.fdroid").store && androidUpdaterFor("org.fdroid.fdroid").storeName == "F-Droid", "F-Droid");
	expect(androidUpdaterFor("org.fdroid.basic").store, "F-Droid Basic");
	expect(androidUpdaterFor("com.looker.droidify").storeName == "Droid-ify", "Droid-ify");
	expect(androidUpdaterFor("com.machiav3lli.fdroid").storeName == "Neo Store", "Neo Store");
	expect(androidUpdaterFor("dev.imranr.obtainium").storeName == "Obtainium", "Obtainium");
	expect(androidUpdaterFor("dev.imranr.obtainium.fdroid").storeName == "Obtainium", "Obtainium (F-Droid build)");
	for (const char *installer : {"", "com.android.vending", "com.android.packageinstaller", "com.google.android.packageinstaller", "com.example.otherstore", "org.fdroidx", "dev.imranr.obtainiumx"})
	{
		expect(!androidUpdaterFor(installer).store, std::string("the updater for \"") + installer + "\"");
	}
	expect(androidVersionName(29) == "Android 10" && androidVersionName(32) == "Android 12L" && androidVersionName(36) == "Android 16", "version names");
	expect(androidVersionName(40) == "Android (API 40)", "an unknown version name");
}

int main()
{
	testChoice();
	testUpdater();
	if (failed)
	{
		printf("%d check(s) failed\n", failed);
		return 1;
	}
	printf("All Android update checks passed\n");
	return 0;
}
