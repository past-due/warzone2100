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
 *  Device attestation statements
 */

#ifndef __INCLUDED_LIB_NETPLAY_DEVICEATTESTATION_H__
#define __INCLUDED_LIB_NETPLAY_DEVICEATTESTATION_H__

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <nonstd/optional.hpp>

#define DEVICE_ATTESTATION_TAG_ENROLL			"wz-dak-enroll-v1"
#define DEVICE_ATTESTATION_TAG_JOIN				"wz-dak-join-v1"
#define DEVICE_ATTESTATION_TAG_HOST				"wz-dak-host-v1"
#define DEVICE_ATTESTATION_TAG_CONNECT_CHECK	"wz-dak-lcr-v1"

#define DEVICE_ATTESTATION_CHALLENGE_BYTES		58
#define DEVICE_ATTESTATION_MAX_TOKEN_BYTES		4096	// the lobby's tokens are opaque
#define DEVICE_ATTESTATION_MAX_CHAIN_LENGTH		10
#define DEVICE_ATTESTATION_MAX_CERTIFICATE_BYTES	(16 * 1024)

/// The Keystore attestation challenge: SHA-256 of the enroll tag, a zero byte, the lobby's challenge, a zero byte and the ID
std::vector<uint8_t> deviceAttestationChallenge(std::vector<uint8_t> const &challenge, std::vector<uint8_t> const &id);

/// What the identity keys and the device key sign to enroll: the enroll tag, a zero byte, the lobby's challenge, a zero
/// byte, and the SHA-256 of the device key's SubjectPublicKeyInfo
std::vector<uint8_t> deviceEnrollStatement(std::vector<uint8_t> const &challenge, std::vector<uint8_t> const &subjectPublicKeyInfo);

/// What the device key signs for a request: \p tag, a zero byte, then \p message (the bytes the identity keys sign)
std::vector<uint8_t> deviceRequestStatement(char const *tag, std::vector<uint8_t> const &message);

/// The SubjectPublicKeyInfo of a DER certificate, as it's encoded there, or nullopt when the certificate is malformed
nonstd::optional<std::vector<uint8_t>> certificateSubjectPublicKeyInfo(std::vector<uint8_t> const &certificate);

/// The Keystore alias of the device key for an ID at a lobby (one key for each, so a lobby can't link one ID to another)
std::string deviceKeyAlias(std::string const &lobbyAddress, std::vector<uint8_t> const &id);

#endif // __INCLUDED_LIB_NETPLAY_DEVICEATTESTATION_H__
