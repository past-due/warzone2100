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
 *  Device attestation (see deviceattestation.h).
 */

#include "deviceattestation.h"

#include "lib/netplay/netlobby.h"

#if defined(__ANDROID__)

#include "lib/framework/frame.h"
#include "lib/framework/file.h"
#include "lib/framework/wzandroid.h"

#include <nlohmann/json.hpp>
#include <physfs.h>

// The lobby's tokens, in the game folder (left out of backups and device transfers: the keys stay on the device)
#define DEVICE_ATTESTATION_FILE "deviceattestation.json"
#define DEVICE_ATTESTATION_FILE_MAX_BYTES (256 * 1024)

class AndroidDeviceAttestationPlatform : public netlobby::DeviceAttestationPlatform
{
public:
	AndroidDeviceAttestationPlatform()
	: state(std::to_string(wzAndroidAppVersionCode()) + " " + wzAndroidBuildFingerprint())
	{ }

	std::string deviceState() override
	{
		return state;
	}

	optional<std::vector<std::vector<uint8_t>>> generateKey(const std::string& alias, const std::vector<uint8_t>& attestationChallenge) override
	{
		return wzAndroidDeviceKeyGenerate(alias, attestationChallenge);
	}

	bool hasKey(const std::string& alias) override
	{
		return wzAndroidDeviceKeyExists(alias);
	}

	void deleteKey(const std::string& alias) override
	{
		wzAndroidDeviceKeyDelete(alias);
	}

	optional<std::vector<uint8_t>> sign(const std::string& alias, const std::vector<uint8_t>& message) override
	{
		return wzAndroidDeviceKeySign(alias, message);
	}

	optional<nlohmann::json> loadEnrollments() override
	{
		if (!PHYSFS_exists(DEVICE_ATTESTATION_FILE))
		{
			return nullopt;
		}
		std::vector<char> data;
		if (!loadFileToBufferVector(DEVICE_ATTESTATION_FILE, data, false, false) || data.size() > DEVICE_ATTESTATION_FILE_MAX_BYTES)
		{
			return nullopt;
		}
		try {
			return nlohmann::json::parse(data.begin(), data.end());
		}
		catch (const std::exception& e) {
			debug(LOG_WARNING, "Couldn't read %s: %s", DEVICE_ATTESTATION_FILE, e.what());
			return nullopt;
		}
	}

	void saveEnrollments(const nlohmann::json& enrollments) override
	{
		const std::string data = enrollments.dump();
		saveFile(DEVICE_ATTESTATION_FILE, data.data(), static_cast<UDWORD>(data.size()));
	}

private:
	const std::string state;	// the installed versionCode and Build.FINGERPRINT
};

void deviceAttestationInit()
{
	netlobby::setDeviceAttestationPlatform(std::make_shared<AndroidDeviceAttestationPlatform>());
}

#else

void deviceAttestationInit()
{
	// (No device key on this platform)
}

#endif
