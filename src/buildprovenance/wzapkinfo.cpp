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

#include "wzapkinfo.h"

#include <sodium.h>

#include <algorithm>
#include <cstring>

namespace wzapkinfo
{

namespace
{

constexpr uint32_t EOCD_SIGNATURE = 0x06054b50;
constexpr uint32_t ZIP64_EOCD_LOCATOR_SIGNATURE = 0x07064b50;
constexpr uint32_t ZIP64_EOCD_SIGNATURE = 0x06064b50;
constexpr uint32_t CD_ENTRY_SIGNATURE = 0x02014b50;
constexpr uint32_t LOCAL_HEADER_SIGNATURE = 0x04034b50;
constexpr size_t LOCAL_HEADER_SIZE = 30;
constexpr size_t EOCD_MIN_SIZE = 22;
constexpr size_t EOCD_MAX_COMMENT = 0xFFFF;

constexpr uint64_t MAX_CENTRAL_DIRECTORY_SIZE = 64ull * 1024 * 1024;
constexpr uint64_t MAX_ENTRIES = 1000000;
constexpr uint64_t MAX_SIGNING_BLOCK_SIZE = 16ull * 1024 * 1024;

constexpr char APK_SIG_BLOCK_MAGIC[16] = {'A', 'P', 'K', ' ', 'S', 'i', 'g', ' ', 'B', 'l', 'o', 'c', 'k', ' ', '4', '2'};
constexpr uint32_t APK_SIGNATURE_SCHEME_V2_ID = 0x7109871a;
constexpr uint32_t APK_SIGNATURE_SCHEME_V3_ID = 0xf05368c0;
constexpr uint32_t APK_SIGNATURE_SCHEME_V31_ID = 0x1b93ad61;
constexpr uint32_t APK_SIGNATURE_SCHEME_V32_ID = 0x70e1c89f;
// A v3.1 / v3.2 signer attribute: the signer's minSdk is a platform version still in development (ex. 36 for
// a signer that targets Android 17 while it's a preview). A released platform of that version skips the signer.
constexpr uint32_t SIGNER_TARGETS_DEV_RELEASE_ATTR_ID = 0xc2a6b3ba;
constexpr uint32_t SIGNATURE_ALGORITHM_ML_DSA = 0x501;

uint16_t le16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
uint32_t le32(const uint8_t* p) { return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24); }
uint64_t le64(const uint8_t* p) { return static_cast<uint64_t>(le32(p)) | (static_cast<uint64_t>(le32(p + 4)) << 32); }

// Bounds-checked cursor over a byte buffer
class Reader
{
public:
	Reader(const uint8_t* data, size_t size) : m_data(data), m_size(size) { }

	bool readU32(uint32_t& out)
	{
		if (remaining() < 4) { return false; }
		out = le32(m_data + m_pos);
		m_pos += 4;
		return true;
	}

	// A uint32 length-prefixed sub-buffer
	bool readLengthPrefixed(Reader& out)
	{
		uint32_t len = 0;
		if (!readU32(len) || len > remaining()) { return false; }
		out = Reader(m_data + m_pos, len);
		m_pos += len;
		return true;
	}

	size_t remaining() const { return m_size - m_pos; }
	const uint8_t* data() const { return m_data; }
	size_t size() const { return m_size; }

private:
	const uint8_t* m_data = nullptr;
	size_t m_size = 0;
	size_t m_pos = 0;
};

std::string sha256Hex(const uint8_t* data, size_t len)
{
	unsigned char hash[crypto_hash_sha256_BYTES];
	crypto_hash_sha256(hash, data, len);
	static const char hexChars[] = "0123456789abcdef";
	std::string result;
	result.reserve(sizeof(hash) * 2);
	for (unsigned char byte : hash)
	{
		result.push_back(hexChars[byte >> 4]);
		result.push_back(hexChars[byte & 0x0F]);
	}
	return result;
}

struct SignerCert
{
	std::string certSha256;
	// The platform versions this signer applies to (v3 / v3.1 / v3.2 only, as v2 signers apply to all)
	uint32_t minSdk = 0;
	uint32_t maxSdk = UINT32_MAX;
	bool targetsDevRelease = false;
	// Signs with ML-DSA: the post-quantum signer of a v3.2 block, which the platform treats as the current identity
	bool postQuantum = false;
};

// Whether the signed data's additional attributes include this ID
bool hasAttribute(Reader attributes, uint32_t wantedId)
{
	while (attributes.remaining() > 0)
	{
		Reader attribute(nullptr, 0);
		uint32_t id = 0;
		if (!attributes.readLengthPrefixed(attribute) || !attribute.readU32(id))
		{
			return false;
		}
		if (id == wantedId)
		{
			return true;
		}
	}
	return false;
}

// Whether any of the signer's signatures uses this algorithm
bool hasSignatureAlgorithm(Reader signatures, uint32_t wantedId)
{
	while (signatures.remaining() > 0)
	{
		Reader signature(nullptr, 0);
		uint32_t id = 0;
		if (!signatures.readLengthPrefixed(signature) || !signature.readU32(id))
		{
			return false;
		}
		if (id == wantedId)
		{
			return true;
		}
	}
	return false;
}

// v2 / v3 / v3.1 / v3.2 blocks: sequence of signers. Each signer starts with its signed data, which
// starts with the digests, then the certificates (the first being the signer's own). In v3 / v3.1 / v3.2,
// the signed data goes on with minSdk, maxSdk and additional attributes, and the signer follows it with
// the minSdk and maxSdk it applies to. Every signer then has its signatures and public key.
bool parseSignerCerts(const uint8_t* value, size_t len, bool hasSdkRange, std::vector<SignerCert>& signerCerts)
{
	Reader block(value, len);
	Reader signers(nullptr, 0);
	if (!block.readLengthPrefixed(signers))
	{
		return false;
	}
	bool foundAny = false;
	while (signers.remaining() > 0)
	{
		Reader signer(nullptr, 0), signedData(nullptr, 0), digests(nullptr, 0), certificates(nullptr, 0), cert(nullptr, 0);
		if (!signers.readLengthPrefixed(signer)
			|| !signer.readLengthPrefixed(signedData)
			|| !signedData.readLengthPrefixed(digests)
			|| !signedData.readLengthPrefixed(certificates)
			|| !certificates.readLengthPrefixed(cert)
			|| cert.size() == 0)
		{
			return false;
		}
		SignerCert result;
		result.certSha256 = sha256Hex(cert.data(), cert.size());
		if (hasSdkRange)
		{
			uint32_t signedMinSdk = 0, signedMaxSdk = 0;
			Reader attributes(nullptr, 0);
			if (signedData.readU32(signedMinSdk) && signedData.readU32(signedMaxSdk) && signedData.readLengthPrefixed(attributes))
			{
				result.targetsDevRelease = hasAttribute(attributes, SIGNER_TARGETS_DEV_RELEASE_ATTR_ID);
			}
			if (!signer.readU32(result.minSdk) || !signer.readU32(result.maxSdk))
			{
				return false;
			}
		}
		Reader signatures(nullptr, 0);
		if (signer.readLengthPrefixed(signatures))
		{
			result.postQuantum = hasSignatureAlgorithm(signatures, SIGNATURE_ALGORITHM_ML_DSA);
		}
		signerCerts.push_back(std::move(result));
		foundAny = true;
	}
	return foundAny;
}

// The signers that apply to platformSdk (all of them for platformSdk 0)
std::vector<const SignerCert*> signersForPlatform(const std::vector<SignerCert>& signerCerts, uint32_t platformSdk, bool platformIsDevRelease)
{
	std::vector<const SignerCert*> result;
	for (const auto& signer : signerCerts)
	{
		if (platformSdk == 0 || (signer.minSdk <= platformSdk && platformSdk <= signer.maxSdk
			&& !(signer.targetsDevRelease && signer.minSdk == platformSdk && !platformIsDevRelease)))
		{
			result.push_back(&signer);
		}
	}
	return result;
}

struct EocdInfo
{
	uint64_t cdOffset = 0;
	uint64_t cdSize = 0;
	uint64_t entryCount = 0;
};

optional<EocdInfo> findEocd(uint64_t fileSize, const ReadAtFunc& readAt, std::string& errorDetails)
{
	if (fileSize < EOCD_MIN_SIZE)
	{
		errorDetails = "file too small";
		return nullopt;
	}
	uint64_t tailLen = std::min<uint64_t>(fileSize, EOCD_MIN_SIZE + EOCD_MAX_COMMENT);
	std::vector<uint8_t> tail(static_cast<size_t>(tailLen));
	if (!readAt(fileSize - tailLen, tail.data(), tail.size()))
	{
		errorDetails = "read failed (EOCD)";
		return nullopt;
	}
	for (size_t pos = tail.size() - EOCD_MIN_SIZE + 1; pos-- > 0; )
	{
		const uint8_t* p = tail.data() + pos;
		if (le32(p) != EOCD_SIGNATURE)
		{
			continue;
		}
		uint16_t commentLen = le16(p + 20);
		if (pos + EOCD_MIN_SIZE + commentLen != tail.size())
		{
			continue; // a signature-like sequence inside the comment
		}
		EocdInfo info;
		info.entryCount = le16(p + 10);
		info.cdSize = le32(p + 12);
		info.cdOffset = le32(p + 16);
		uint64_t eocdOffset = fileSize - tailLen + pos;
		if ((info.cdOffset == 0xFFFFFFFFull || info.cdSize == 0xFFFFFFFFull || info.entryCount == 0xFFFF) && eocdOffset >= 20)
		{
			uint8_t locator[20];
			if (readAt(eocdOffset - 20, locator, sizeof(locator)) && le32(locator) == ZIP64_EOCD_LOCATOR_SIGNATURE)
			{
				uint64_t zip64EocdOffset = le64(locator + 8);
				uint8_t zip64Eocd[56];
				if (zip64EocdOffset + sizeof(zip64Eocd) <= fileSize && readAt(zip64EocdOffset, zip64Eocd, sizeof(zip64Eocd)) && le32(zip64Eocd) == ZIP64_EOCD_SIGNATURE)
				{
					info.entryCount = le64(zip64Eocd + 32);
					info.cdSize = le64(zip64Eocd + 40);
					info.cdOffset = le64(zip64Eocd + 48);
				}
			}
		}
		if (info.cdOffset > fileSize || info.cdSize > fileSize - info.cdOffset)
		{
			errorDetails = "central directory out of bounds";
			return nullopt;
		}
		return info;
	}
	errorDetails = "no end of central directory record";
	return nullopt;
}

bool readCentralDirectory(const EocdInfo& eocd, const ReadAtFunc& readAt, std::vector<ZipEntrySummary>& entries, std::string& errorDetails)
{
	if (eocd.cdSize > MAX_CENTRAL_DIRECTORY_SIZE || eocd.entryCount > MAX_ENTRIES)
	{
		errorDetails = "central directory too large";
		return false;
	}
	std::vector<uint8_t> cd(static_cast<size_t>(eocd.cdSize));
	if (!cd.empty() && !readAt(eocd.cdOffset, cd.data(), cd.size()))
	{
		errorDetails = "read failed (central directory)";
		return false;
	}
	size_t pos = 0;
	while (pos + 46 <= cd.size())
	{
		const uint8_t* p = cd.data() + pos;
		if (le32(p) != CD_ENTRY_SIGNATURE)
		{
			break;
		}
		ZipEntrySummary entry;
		entry.method = le16(p + 10);
		entry.crc32 = le32(p + 16);
		entry.compressedSize = le32(p + 20);
		entry.uncompressedSize = le32(p + 24);
		entry.localHeaderOffset = le32(p + 42);
		uint16_t nameLen = le16(p + 28);
		uint16_t extraLen = le16(p + 30);
		uint16_t commentLen = le16(p + 32);
		size_t recordLen = 46 + static_cast<size_t>(nameLen) + extraLen + commentLen;
		if (pos + recordLen > cd.size())
		{
			errorDetails = "truncated central directory entry";
			return false;
		}
		entry.name.assign(reinterpret_cast<const char*>(p + 46), nameLen);
		// ZIP64 extended fields (in order: uncompressed, compressed, local header offset - each only if its field is 0xFFFFFFFF)
		if (entry.uncompressedSize == 0xFFFFFFFFull || entry.compressedSize == 0xFFFFFFFFull || entry.localHeaderOffset == 0xFFFFFFFFull)
		{
			const uint8_t* extra = p + 46 + nameLen;
			size_t extraPos = 0;
			while (extraPos + 4 <= extraLen)
			{
				uint16_t headerId = le16(extra + extraPos);
				uint16_t dataLen = le16(extra + extraPos + 2);
				if (extraPos + 4 + dataLen > extraLen) { break; }
				if (headerId == 0x0001)
				{
					const uint8_t* field = extra + extraPos + 4;
					size_t fieldPos = 0;
					if (entry.uncompressedSize == 0xFFFFFFFFull && fieldPos + 8 <= dataLen) { entry.uncompressedSize = le64(field + fieldPos); fieldPos += 8; }
					if (entry.compressedSize == 0xFFFFFFFFull && fieldPos + 8 <= dataLen) { entry.compressedSize = le64(field + fieldPos); fieldPos += 8; }
					if (entry.localHeaderOffset == 0xFFFFFFFFull && fieldPos + 8 <= dataLen) { entry.localHeaderOffset = le64(field + fieldPos); fieldPos += 8; }
					break;
				}
				extraPos += 4 + static_cast<size_t>(dataLen);
			}
		}
		entries.push_back(std::move(entry));
		pos += recordLen;
	}
	return true;
}

void readSigningBlock(uint64_t cdOffset, const ReadAtFunc& readAt, uint32_t platformSdk, bool platformIsDevRelease, ApkInfo& info)
{
	// [uint64 size] [pairs...] [uint64 size (same)] ["APK Sig Block 42"] - immediately before the central directory
	if (cdOffset < 32)
	{
		return;
	}
	uint8_t footer[24];
	if (!readAt(cdOffset - sizeof(footer), footer, sizeof(footer)) || memcmp(footer + 8, APK_SIG_BLOCK_MAGIC, sizeof(APK_SIG_BLOCK_MAGIC)) != 0)
	{
		return;
	}
	uint64_t blockSize = le64(footer); // excludes the leading size field
	if (blockSize < sizeof(footer) || blockSize > MAX_SIGNING_BLOCK_SIZE || blockSize + 8 > cdOffset)
	{
		return;
	}
	uint64_t blockStart = cdOffset - blockSize - 8;
	std::vector<uint8_t> block(static_cast<size_t>(blockSize + 8));
	if (!readAt(blockStart, block.data(), block.size()) || le64(block.data()) != blockSize)
	{
		return;
	}
	const uint8_t* pairs = block.data() + 8;
	size_t pairsLen = block.size() - 8 - sizeof(footer);
	std::vector<SignerCert> v2Signers, v3Signers, v31Signers, v32Signers;
	size_t pos = 0;
	while (pos + 12 <= pairsLen)
	{
		uint64_t pairLen = le64(pairs + pos);
		if (pairLen < 4 || pairLen > pairsLen - pos - 8)
		{
			break;
		}
		uint32_t id = le32(pairs + pos + 8);
		const uint8_t* value = pairs + pos + 12;
		size_t valueLen = static_cast<size_t>(pairLen - 4);
		switch (id)
		{
			case APK_SIGNATURE_SCHEME_V2_ID: parseSignerCerts(value, valueLen, false, v2Signers); break;
			case APK_SIGNATURE_SCHEME_V3_ID: parseSignerCerts(value, valueLen, true, v3Signers); break;
			case APK_SIGNATURE_SCHEME_V31_ID: parseSignerCerts(value, valueLen, true, v31Signers); break;
			case APK_SIGNATURE_SCHEME_V32_ID: parseSignerCerts(value, valueLen, true, v32Signers); break;
			default: break;
		}
		pos += 8 + static_cast<size_t>(pairLen);
	}
	// Like the platform: the newest scheme with a signer for this platform version. (A v3.1 signer
	// typically applies only from the version a key rotation targets, ex. 33+, while older
	// versions still see the v3 signer with the original key.)
	const std::pair<SignatureScheme, const std::vector<SignerCert>*> schemes[] = {
		{SignatureScheme::V32, &v32Signers}, {SignatureScheme::V31, &v31Signers}, {SignatureScheme::V3, &v3Signers}, {SignatureScheme::V2, &v2Signers}
	};
	for (const auto& scheme : schemes)
	{
		auto signers = signersForPlatform(*scheme.second, platformSdk, platformIsDevRelease);
		if (signers.empty())
		{
			continue;
		}
		info.scheme = scheme.first;
		// A v3.2 block has a classical and a post-quantum signer, and the post-quantum one is the identity
		bool onlyPostQuantum = (scheme.first == SignatureScheme::V32)
			&& std::any_of(signers.begin(), signers.end(), [](const SignerCert* signer) { return signer->postQuantum; });
		for (const SignerCert* signer : signers)
		{
			if (!onlyPostQuantum || signer->postQuantum)
			{
				info.signerCertSha256.push_back(signer->certSha256);
			}
		}
		break;
	}
}

bool isDexEntry(const std::string& name)
{
	// classes.dex, classes2.dex, ... at the root
	if (name.size() < 11 || name.compare(0, 7, "classes") != 0 || name.compare(name.size() - 4, 4, ".dex") != 0)
	{
		return false;
	}
	for (size_t i = 7; i < name.size() - 4; ++i)
	{
		if (name[i] < '0' || name[i] > '9') { return false; }
	}
	return true;
}

} // anonymous namespace

optional<ApkInfo> readApkInfo(uint64_t fileSize, const ReadAtFunc& readAt, std::string& errorDetails, uint32_t platformSdk, bool platformIsDevRelease)
{
	auto eocd = findEocd(fileSize, readAt, errorDetails);
	if (!eocd.has_value())
	{
		return nullopt;
	}
	ApkInfo info;
	if (!readCentralDirectory(eocd.value(), readAt, info.entries, errorDetails))
	{
		return nullopt;
	}
	readSigningBlock(eocd->cdOffset, readAt, platformSdk, platformIsDevRelease, info);
	return info;
}

const ZipEntrySummary* findEntry(const ApkInfo& info, const std::string& name)
{
	for (const auto& entry : info.entries)
	{
		if (entry.name == name)
		{
			return &entry;
		}
	}
	return nullptr;
}

optional<StoredEntryData> locateStoredEntryData(const ZipEntrySummary& entry, uint64_t fileSize, const ReadAtFunc& readAt, std::string& errorDetails)
{
	if (entry.method != 0 || entry.compressedSize != entry.uncompressedSize)
	{
		errorDetails = "entry is not stored: " + entry.name;
		return nullopt;
	}
	if (entry.localHeaderOffset > fileSize || fileSize - entry.localHeaderOffset < LOCAL_HEADER_SIZE)
	{
		errorDetails = "local header out of bounds: " + entry.name;
		return nullopt;
	}
	uint8_t header[LOCAL_HEADER_SIZE];
	if (!readAt(entry.localHeaderOffset, header, sizeof(header)) || le32(header) != LOCAL_HEADER_SIGNATURE)
	{
		errorDetails = "no local header: " + entry.name;
		return nullopt;
	}
	const uint16_t nameLen = le16(header + 26);
	const uint16_t extraLen = le16(header + 28);
	if (nameLen != entry.name.size() || fileSize - entry.localHeaderOffset - LOCAL_HEADER_SIZE < nameLen)
	{
		errorDetails = "local header name mismatch: " + entry.name;
		return nullopt;
	}
	std::string localName(nameLen, '\0');
	if (nameLen > 0 && !readAt(entry.localHeaderOffset + LOCAL_HEADER_SIZE, &localName[0], nameLen))
	{
		errorDetails = "read failed (local header name): " + entry.name;
		return nullopt;
	}
	if (localName != entry.name)
	{
		errorDetails = "local header name mismatch: " + entry.name;
		return nullopt;
	}
	StoredEntryData result;
	result.offset = entry.localHeaderOffset + LOCAL_HEADER_SIZE + nameLen + extraLen;
	result.length = entry.uncompressedSize;
	if (result.offset > fileSize || fileSize - result.offset < result.length)
	{
		errorDetails = "entry data out of bounds: " + entry.name;
		return nullopt;
	}
	return result;
}

std::string dexEntriesDigest(const ApkInfo& info, size_t* dexCount)
{
	std::vector<std::string> lines;
	for (const auto& entry : info.entries)
	{
		if (isDexEntry(entry.name))
		{
			lines.push_back(entry.name + "\t" + std::to_string(entry.crc32) + "\t" + std::to_string(entry.uncompressedSize) + "\n");
		}
	}
	if (dexCount)
	{
		*dexCount = lines.size();
	}
	if (lines.empty())
	{
		return std::string();
	}
	std::sort(lines.begin(), lines.end());
	std::string joined;
	for (const auto& line : lines)
	{
		joined += line;
	}
	return sha256Hex(reinterpret_cast<const uint8_t*>(joined.data()), joined.size());
}

const char* to_string(SignatureScheme scheme)
{
	switch (scheme)
	{
		case SignatureScheme::None: return "none";
		case SignatureScheme::V2: return "v2";
		case SignatureScheme::V3: return "v3";
		case SignatureScheme::V31: return "v3.1";
		case SignatureScheme::V32: return "v3.2";
	}
	return "unknown";
}

} // namespace wzapkinfo
