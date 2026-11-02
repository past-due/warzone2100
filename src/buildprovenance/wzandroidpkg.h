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

// Facts about the installed Android package, used for the ANDROID_* environment properties and the
// BuildInfo "a" block. Combines the OS's view (PackageManager, via JNI) with what the installed APK
// itself contains (its signing block and central directory, parsed natively).
//
// Android only. The functions exist elsewhere but return nothing.

#include <string>
#include <vector>

#include <nlohmann/json.hpp>

struct WzAndroidInstalledPackageFacts
{
	bool available = false;
	std::string packageName;
	std::string signatureScheme;					// from the APK: none / v2 / v3 / v3.1 / v3.2
	std::vector<std::string> apkSignerCertSha256;	// from the APK's signing block
	std::vector<std::string> pmSignerCertSha256;	// from PackageManager
	std::string installingPackage;
	std::string initiatingPackage;
	std::string originatingPackage;
	std::string updateOwnerPackage;
	std::vector<std::string> splitNames;
	std::vector<std::string> nativeLibs;
	size_t dexCount = 0;
	std::string dexDigest;
	std::string errorDetails;
};

// Must first be called on the main thread (JNI). Cached afterwards (thread-safe).
// Call once early at startup (see main.cpp), so later calls from any thread are cheap.
const WzAndroidInstalledPackageFacts& wzAndroidInstalledPackageFacts();

// The BuildInfo "a" block (schema documented in wzbuildinfo.h), or null on other platforms
nlohmann::ordered_json wzAndroidBuildInfoBlock();

// Path of the installed base.apk, or empty
std::string wzAndroidInstalledApkPath();

// Whether the package is the project's (the release or the dev package), signed with the project's key for it, as
// PackageManager reports its signers: K0 (Android 16 and earlier), or the hybrid key set's ML-DSA certificate (Android
// 17 and later report it for the v3.2 hybrid signature)
bool wzAndroidPackageSignedByProject(const WzAndroidInstalledPackageFacts& facts);
