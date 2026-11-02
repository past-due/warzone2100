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
 *  Device attestation statements (see deviceattestation.h).
 */

#include "deviceattestation.h"

#include "lib/framework/crc.h"

#include <cstring>

static void appendTag(std::vector<uint8_t> &out, char const *tag)
{
	out.insert(out.end(), tag, tag + strlen(tag));
	out.push_back(0);
}

static std::vector<uint8_t> sha256Bytes(std::vector<uint8_t> const &data)
{
	Sha256 hash = sha256Sum(data.data(), data.size());
	return std::vector<uint8_t>(hash.bytes, hash.bytes + Sha256::Bytes);
}

std::vector<uint8_t> deviceAttestationChallenge(std::vector<uint8_t> const &challenge, std::vector<uint8_t> const &id)
{
	std::vector<uint8_t> data;
	appendTag(data, DEVICE_ATTESTATION_TAG_ENROLL);
	data.insert(data.end(), challenge.begin(), challenge.end());
	data.push_back(0);
	data.insert(data.end(), id.begin(), id.end());
	return sha256Bytes(data);
}

std::vector<uint8_t> deviceEnrollStatement(std::vector<uint8_t> const &challenge, std::vector<uint8_t> const &subjectPublicKeyInfo)
{
	std::vector<uint8_t> statement;
	appendTag(statement, DEVICE_ATTESTATION_TAG_ENROLL);
	statement.insert(statement.end(), challenge.begin(), challenge.end());
	statement.push_back(0);
	std::vector<uint8_t> keyHash = sha256Bytes(subjectPublicKeyInfo);
	statement.insert(statement.end(), keyHash.begin(), keyHash.end());
	return statement;
}

std::vector<uint8_t> deviceRequestStatement(char const *tag, std::vector<uint8_t> const &message)
{
	std::vector<uint8_t> statement;
	appendTag(statement, tag);
	statement.insert(statement.end(), message.begin(), message.end());
	return statement;
}

// MARK: - DER

struct DerElement
{
	uint8_t tag = 0;
	size_t start = 0;	// where the element starts (its tag)
	size_t content = 0;	// where its content starts
	size_t end = 0;		// just past its content
};

// The element at \p pos, which must end by \p limit (single-byte tags, definite lengths of up to 4 bytes)
static nonstd::optional<DerElement> readDerElement(std::vector<uint8_t> const &data, size_t pos, size_t limit)
{
	if (limit > data.size() || pos >= limit || limit - pos < 2)
	{
		return nonstd::nullopt;
	}
	DerElement element;
	element.start = pos;
	element.tag = data[pos++];
	if ((element.tag & 0x1F) == 0x1F)
	{
		return nonstd::nullopt;
	}
	size_t length = data[pos++];
	if (length & 0x80)
	{
		const size_t lengthBytes = length & 0x7F;
		if (lengthBytes == 0 || lengthBytes > 4 || limit - pos < lengthBytes)
		{
			return nonstd::nullopt;
		}
		length = 0;
		for (size_t i = 0; i < lengthBytes; ++i)
		{
			length = (length << 8) | data[pos++];
		}
	}
	if (limit - pos < length)
	{
		return nonstd::nullopt;
	}
	element.content = pos;
	element.end = pos + length;
	return element;
}

nonstd::optional<std::vector<uint8_t>> certificateSubjectPublicKeyInfo(std::vector<uint8_t> const &certificate)
{
	// Certificate ::= SEQUENCE { tbsCertificate SEQUENCE { [0] version OPTIONAL, serialNumber, signature, issuer,
	// validity, subject, subjectPublicKeyInfo, ... }, ... }
	auto outer = readDerElement(certificate, 0, certificate.size());
	if (!outer.has_value() || outer->tag != 0x30)
	{
		return nonstd::nullopt;
	}
	auto tbs = readDerElement(certificate, outer->content, outer->end);
	if (!tbs.has_value() || tbs->tag != 0x30)
	{
		return nonstd::nullopt;
	}
	size_t pos = tbs->content;
	auto field = readDerElement(certificate, pos, tbs->end);
	if (field.has_value() && field->tag == 0xA0)
	{
		pos = field->end;
	}
	// serialNumber, signature, issuer, validity, subject
	for (int i = 0; i < 5; ++i)
	{
		field = readDerElement(certificate, pos, tbs->end);
		if (!field.has_value())
		{
			return nonstd::nullopt;
		}
		pos = field->end;
	}
	auto subjectPublicKeyInfo = readDerElement(certificate, pos, tbs->end);
	if (!subjectPublicKeyInfo.has_value() || subjectPublicKeyInfo->tag != 0x30)
	{
		return nonstd::nullopt;
	}
	return std::vector<uint8_t>(certificate.begin() + subjectPublicKeyInfo->start, certificate.begin() + subjectPublicKeyInfo->end);
}

std::string deviceKeyAlias(std::string const &lobbyAddress, std::vector<uint8_t> const &id)
{
	std::vector<uint8_t> data(lobbyAddress.begin(), lobbyAddress.end());
	data.push_back(0);
	data.insert(data.end(), id.begin(), id.end());
	Sha256 hash = sha256Sum(data.data(), data.size());
	return "wz2100-dak-" + hash.toString().substr(0, 32);
}
