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

#include "wzandroidpkg.h"

#include <algorithm>
#include <cstring>

/// The project's signing certificates (SHA-256 of the DER) for each of its packages: K0, then the hybrid key set's
/// ML-DSA certificate
static const struct
{
	const char *packageName;
	const char *certSha256[2];
} projectPackages[] = {
	{"net.wz2100.warzone2100", {
		"b1304ea3338ba26570d7e5f3cf1d898a8b7d33d06faec254591c2e18ef21cdf2",
		"819abd95f028e87715456c760503df975a91c41ebce40ee2a263a50b6d612d82"}},
	{"net.wz2100.warzone2100.dev", {
		"c31bee44abbe9e5c23c926a10927fd6e0b38bf12ec19a0974a533afd6677339e",
		"0a66bd5e4c18c1e50cabb56ef5666971b36fbec4628ae91b1e61b83e4692b12e"}},
};

bool wzAndroidPackageSignedByProject(const WzAndroidInstalledPackageFacts& facts)
{
	if (!facts.available || facts.pmSignerCertSha256.empty())
	{
		return false;
	}
	for (const auto& package : projectPackages)
	{
		if (facts.packageName != package.packageName)
		{
			continue;
		}
		return std::all_of(facts.pmSignerCertSha256.begin(), facts.pmSignerCertSha256.end(), [&package](const std::string& signer) {
			return std::any_of(std::begin(package.certSha256), std::end(package.certSha256), [&signer](const char *cert) {
				return signer == cert;
			});
		});
	}
	return false;
}

#if defined(__ANDROID__)

#include "wzapkinfo.h"

#include "lib/framework/wzandroid.h"

#include <android/api-level.h>
#include <sys/system_properties.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <algorithm>
#include <cerrno>
#include <cstring>

namespace
{

WzAndroidInstalledPackageFacts gatherFacts()
{
	WzAndroidInstalledPackageFacts facts;
	const WzAndroidPackageInfo& pkg = wzAndroidGetPackageInfo();
	facts.available = !pkg.packageName.empty();
	facts.packageName = pkg.packageName;
	facts.pmSignerCertSha256 = pkg.signerCertSha256;
	facts.installingPackage = pkg.installingPackage;
	facts.initiatingPackage = pkg.initiatingPackage;
	facts.originatingPackage = pkg.originatingPackage;
	facts.updateOwnerPackage = pkg.updateOwnerPackage;
	facts.splitNames = pkg.splitNames;
	facts.errorDetails = pkg.errorDetails;
	facts.nativeLibs = wzAndroidLoadedOwnNativeLibraries();

	// Read the installed APK itself (native file access - independent of the Java APIs above)
	if (!pkg.sourceDir.empty())
	{
		int fd = -1;
		do
		{
			fd = ::open(pkg.sourceDir.c_str(), O_RDONLY | O_CLOEXEC);
		} while (fd == -1 && errno == EINTR);
		struct stat st;
		if (fd != -1 && fstat(fd, &st) == 0)
		{
			auto readAt = [fd](uint64_t offset, void* buffer, size_t len) -> bool {
				size_t total = 0;
				while (total < len)
				{
					ssize_t got = ::pread(fd, static_cast<char*>(buffer) + total, len - total, static_cast<off_t>(offset + total));
					if (got == -1 && errno == EINTR) { continue; }
					if (got <= 0) { return false; }
					total += static_cast<size_t>(got);
				}
				return true;
			};
			std::string apkError;
			// A preview build's codename isn't "REL"
			char codename[PROP_VALUE_MAX] = {};
			bool devRelease = __system_property_get("ro.build.version.codename", codename) > 0 && strcmp(codename, "REL") != 0;
			auto apk = wzapkinfo::readApkInfo(static_cast<uint64_t>(st.st_size), readAt, apkError, static_cast<uint32_t>(std::max(android_get_device_api_level(), 0)), devRelease);
			if (apk.has_value())
			{
				facts.signatureScheme = wzapkinfo::to_string(apk->scheme);
				facts.apkSignerCertSha256 = apk->signerCertSha256;
				facts.dexDigest = wzapkinfo::dexEntriesDigest(apk.value(), &facts.dexCount);
			}
			else
			{
				facts.errorDetails += "apk: " + apkError + "; ";
			}
		}
		else
		{
			facts.errorDetails += "apk: cannot open; ";
		}
		if (fd != -1)
		{
			::close(fd);
		}
	}
	return facts;
}

nlohmann::ordered_json stringArray(const std::vector<std::string>& values)
{
	nlohmann::ordered_json arr = nlohmann::ordered_json::array();
	for (const auto& value : values)
	{
		arr.push_back(value);
	}
	return arr;
}

} // anonymous namespace

const WzAndroidInstalledPackageFacts& wzAndroidInstalledPackageFacts()
{
	static const WzAndroidInstalledPackageFacts cached = gatherFacts(); // thread-safe initialization
	return cached;
}

nlohmann::ordered_json wzAndroidBuildInfoBlock()
{
	const auto& facts = wzAndroidInstalledPackageFacts();
	nlohmann::ordered_json a = nlohmann::ordered_json::object();
	a["pkg"] = facts.packageName;
	nlohmann::ordered_json sig = nlohmann::ordered_json::object();
	sig["s"] = facts.signatureScheme;
	sig["c"] = stringArray(facts.apkSignerCertSha256);
	sig["pm"] = stringArray(facts.pmSignerCertSha256);
	a["sig"] = std::move(sig);
	nlohmann::ordered_json inst = nlohmann::ordered_json::object();
	inst["i"] = facts.installingPackage;
	inst["n"] = facts.initiatingPackage;
	inst["o"] = facts.originatingPackage;
	inst["u"] = facts.updateOwnerPackage;
	a["inst"] = std::move(inst);
	a["spl"] = stringArray(facts.splitNames);
	a["libs"] = stringArray(facts.nativeLibs);
	nlohmann::ordered_json dex = nlohmann::ordered_json::object();
	dex["n"] = facts.dexCount;
	dex["d"] = facts.dexDigest;
	a["dex"] = std::move(dex);
	if (!facts.errorDetails.empty())
	{
		a["err"] = facts.errorDetails;
	}
	return a;
}

std::string wzAndroidInstalledApkPath()
{
	return wzAndroidGetPackageInfo().sourceDir;
}

#else // !defined(__ANDROID__)

const WzAndroidInstalledPackageFacts& wzAndroidInstalledPackageFacts()
{
	static const WzAndroidInstalledPackageFacts empty;
	return empty;
}

nlohmann::ordered_json wzAndroidBuildInfoBlock()
{
	return nlohmann::ordered_json();
}

std::string wzAndroidInstalledApkPath()
{
	return std::string();
}

#endif // defined(__ANDROID__)
