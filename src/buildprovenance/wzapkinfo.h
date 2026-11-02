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

// Facts read directly from an APK file: signer certificates (from the APK Signing Block) and a
// summary of its central directory. Pure parsing over a caller-supplied reader, with no Android
// APIs, so it also builds and is unit-tested on desktop platforms.
//
// Signatures are *not* verified here: the OS verified them at install time. This only reports
// which certificates the installed APK carries.

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include <nonstd/optional.hpp>

namespace wzapkinfo
{
using nonstd::optional;
using nonstd::nullopt;

// pread-style reader: fills buffer with exactly len bytes at offset, returns false on failure
typedef std::function<bool(uint64_t offset, void* buffer, size_t len)> ReadAtFunc;

enum class SignatureScheme
{
	None,	// no APK Signing Block (unsigned, or JAR-signed only)
	V2,
	V3,
	V31,
	V32
};

struct ZipEntrySummary
{
	std::string name;
	uint32_t crc32 = 0;
	uint64_t compressedSize = 0;
	uint64_t uncompressedSize = 0;
	uint64_t localHeaderOffset = 0;
	uint16_t method = 0;
};

struct ApkInfo
{
	// The scheme the platform uses (the newest one with a signer for its version), and the SHA-256
	// (lowercase hex) of the first certificate of each of that scheme's signers for the platform
	// version, in block order (a v3 lineage rotation shows up as the current certificate). For v3.2,
	// only the post-quantum signer's: the platform treats it as the current identity.
	SignatureScheme scheme = SignatureScheme::None;
	std::vector<std::string> signerCertSha256;

	std::vector<ZipEntrySummary> entries;	// central directory, in file order
};

// Parses the APK's central directory and signing block. Returns nullopt (with errorDetails) if the
// file is not a well-formed ZIP. A missing or unreadable signing block is not an error.
//
// platformSdk: the Android API level to choose signers for, as the platform does. A key rotation
// with v3.1 (apksigner's default) adds a signer for API 33+ only, while older versions keep using
// the v3 signer, and a v3.2 block applies from API 37, so the answer depends on the device. 0 ignores
// the signers' version ranges, and reports the newest scheme present and all of its signers.
// platformIsDevRelease: the platform is a preview of the next version. A signer marked as targeting a
// development release applies at its minSdk only then (apksigner marks a target it considers in
// development, ex. 37 as 36 plus the mark).
optional<ApkInfo> readApkInfo(uint64_t fileSize, const ReadAtFunc& readAt, std::string& errorDetails, uint32_t platformSdk = 0, bool platformIsDevRelease = false);

// Digest summarizing the APK's code entries (classes*.dex), from central-directory metadata only:
// SHA-256 over "name\tcrc32\tuncompressedSize\n" lines, sorted by name. Empty if there are none.
// Callers must have initialized libsodium.
std::string dexEntriesDigest(const ApkInfo& info, size_t* dexCount = nullptr);

// The central directory entry with this exact name, or nullptr.
const ZipEntrySummary* findEntry(const ApkInfo& info, const std::string& name);

// Where a stored (uncompressed) entry's bytes are in the file: after its local file header, whose
// name and extra field lengths can differ from the central directory's (zipalign pads the extra field).
struct StoredEntryData
{
	uint64_t offset = 0;
	uint64_t length = 0;
};
// Returns nullopt (with errorDetails) if the entry is compressed, or its local header is invalid or
// doesn't match the entry.
optional<StoredEntryData> locateStoredEntryData(const ZipEntrySummary& entry, uint64_t fileSize, const ReadAtFunc& readAt, std::string& errorDetails);

const char* to_string(SignatureScheme scheme);

} // namespace wzapkinfo
