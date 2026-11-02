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

#include "wzhashablefile.h"

#include "lib/framework/frame.h"
#include "lib/framework/wzstring.h"
#include "lib/framework/physfs_ext.h"

#include <LaunchInfo.h>
#if defined(__ANDROID__)
#include "lib/framework/wzandroid.h"
#include "wzandroidpkg.h"
#include "wzapkinfo.h"
#include <cinttypes>
#include <functional>
#endif
#include <sodium.h>

#include <algorithm>
#include <cstring>
#include <vector>

#if defined(WZ_OS_WIN)
# define WIN32_LEAN_AND_MEAN
# include <windows.h>
#else
# include <fcntl.h>
# include <sys/stat.h>
# include <unistd.h>
# include <cerrno>
#endif

namespace
{

constexpr size_t HASH_CHUNK_SIZE = 1024 * 1024;

// Minimal read-only file handle, private to this translation unit.
class ReadOnlyFile
{
public:
	~ReadOnlyFile() { close(); }

	bool open(const std::string& utf8Path)
	{
#if defined(WZ_OS_WIN)
		std::vector<uint16_t> wPath = WzString::fromUtf8(utf8Path).toUtf16();
		wPath.push_back(0);
		handle = CreateFileW(reinterpret_cast<const wchar_t*>(wPath.data()), GENERIC_READ,
							 FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
							 nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		return handle != INVALID_HANDLE_VALUE;
#else
		do
		{
			fd = ::open(utf8Path.c_str(), O_RDONLY | O_CLOEXEC);
		} while (fd == -1 && errno == EINTR);
		return fd != -1;
#endif
	}

	// Restricts the file to [offset, offset + length): size(), read() and readAt() then behave
	// as if the window were the whole file. (Used for a native library stored inside an APK.)
	bool setWindow(uint64_t offset, uint64_t length)
	{
		optional<uint64_t> fullSize = rawSize();
		if (!fullSize.has_value() || offset > fullSize.value() || length > fullSize.value() - offset)
		{
			return false;
		}
		windowOffset = offset;
		windowLength = length;
		sequentialPos = 0;
		return true;
	}

	optional<uint64_t> size() const
	{
		if (windowLength.has_value())
		{
			return windowLength;
		}
		return rawSize();
	}

	// Returns bytes read (0 on EOF), or nullopt on error
	optional<size_t> read(void* buffer, size_t maxLen)
	{
		if (!windowLength.has_value())
		{
			return rawRead(buffer, maxLen);
		}
		uint64_t remaining = windowLength.value() - sequentialPos;
		size_t toRead = static_cast<size_t>(std::min<uint64_t>(remaining, maxLen));
		if (toRead == 0)
		{
			return static_cast<size_t>(0);
		}
		if (!rawReadAt(windowOffset + sequentialPos, buffer, toRead))
		{
			return nullopt;
		}
		sequentialPos += toRead;
		return toRead;
	}

	// Reads exactly len bytes at offset (without disturbing the sequential read position on POSIX)
	bool readAt(uint64_t offset, void* buffer, size_t len)
	{
		if (!windowLength.has_value())
		{
			return rawReadAt(offset, buffer, len);
		}
		if (offset > windowLength.value() || len > windowLength.value() - offset)
		{
			return false;
		}
		return rawReadAt(windowOffset + offset, buffer, len);
	}

private:
	optional<uint64_t> rawSize() const
	{
#if defined(WZ_OS_WIN)
		LARGE_INTEGER fileSize;
		if (!GetFileSizeEx(handle, &fileSize))
		{
			return nullopt;
		}
		return static_cast<uint64_t>(fileSize.QuadPart);
#else
		struct stat st;
		if (fstat(fd, &st) != 0)
		{
			return nullopt;
		}
		return static_cast<uint64_t>(st.st_size);
#endif
	}

	optional<size_t> rawRead(void* buffer, size_t maxLen)
	{
#if defined(WZ_OS_WIN)
		DWORD bytesRead = 0;
		if (!ReadFile(handle, buffer, static_cast<DWORD>(maxLen), &bytesRead, nullptr))
		{
			return nullopt;
		}
		return static_cast<size_t>(bytesRead);
#else
		ssize_t bytesRead;
		do
		{
			bytesRead = ::read(fd, buffer, maxLen);
		} while (bytesRead == -1 && errno == EINTR);
		if (bytesRead < 0)
		{
			return nullopt;
		}
		return static_cast<size_t>(bytesRead);
#endif
	}

	bool rawReadAt(uint64_t offset, void* buffer, size_t len)
	{
#if defined(WZ_OS_WIN)
		OVERLAPPED overlapped;
		memset(&overlapped, 0, sizeof(overlapped));
		size_t totalRead = 0;
		while (totalRead < len)
		{
			uint64_t currOffset = offset + totalRead;
			overlapped.Offset = static_cast<DWORD>(currOffset & 0xFFFFFFFFull);
			overlapped.OffsetHigh = static_cast<DWORD>(currOffset >> 32);
			DWORD bytesRead = 0;
			if (!ReadFile(handle, static_cast<char*>(buffer) + totalRead, static_cast<DWORD>(len - totalRead), &bytesRead, &overlapped) || bytesRead == 0)
			{
				return false;
			}
			totalRead += bytesRead;
		}
		return true;
#else
		size_t totalRead = 0;
		while (totalRead < len)
		{
			ssize_t bytesRead = ::pread(fd, static_cast<char*>(buffer) + totalRead, len - totalRead, static_cast<off_t>(offset + totalRead));
			if (bytesRead == -1 && errno == EINTR)
			{
				continue;
			}
			if (bytesRead <= 0)
			{
				return false;
			}
			totalRead += static_cast<size_t>(bytesRead);
		}
		return true;
#endif
	}

public:
	void close()
	{
#if defined(WZ_OS_WIN)
		if (handle != INVALID_HANDLE_VALUE)
		{
			CloseHandle(handle);
			handle = INVALID_HANDLE_VALUE;
		}
#else
		if (fd != -1)
		{
			::close(fd);
			fd = -1;
		}
#endif
	}

private:
#if defined(WZ_OS_WIN)
	HANDLE handle = INVALID_HANDLE_VALUE;
#else
	int fd = -1;
#endif
	uint64_t windowOffset = 0;
	optional<uint64_t> windowLength;
	uint64_t sequentialPos = 0;
};

#if !defined(__ANDROID__)
bool isUsableImagePath(const std::string& path)
{
	// launchinfo uses "<not initialized>"-style placeholders on failure
	return !path.empty() && path.front() != '<';
}
#endif

#if defined(__ANDROID__)
// The byte range of the first stored entry inside the APK that `match` accepts (and, with
// `requiredOffset`, whose data starts exactly there)
optional<wzapkinfo::StoredEntryData> findStoredApkEntry(const std::string& apkPath,
	const std::function<bool(const wzapkinfo::ZipEntrySummary&)>& match, optional<uint64_t> requiredOffset,
	std::string& errorDetails)
{
	ReadOnlyFile file;
	if (!file.open(apkPath))
	{
		errorDetails = "cannot open " + apkPath;
		return nullopt;
	}
	optional<uint64_t> fileSize = file.size();
	if (!fileSize.has_value())
	{
		errorDetails = "cannot stat " + apkPath;
		return nullopt;
	}
	auto readAt = [&file](uint64_t offset, void* buffer, size_t len) { return file.readAt(offset, buffer, len); };
	auto info = wzapkinfo::readApkInfo(fileSize.value(), readAt, errorDetails);
	if (!info.has_value())
	{
		return nullopt;
	}
	for (const auto& entry : info->entries)
	{
		if (!match(entry))
		{
			continue;
		}
		auto data = wzapkinfo::locateStoredEntryData(entry, fileSize.value(), readAt, errorDetails);
		if (data.has_value() && (!requiredOffset.has_value() || data->offset == requiredOffset.value()))
		{
			return data;
		}
	}
	if (errorDetails.empty())
	{
		errorDetails = "no matching stored entry";
	}
	return nullopt;
}

#endif

} // anonymous namespace

optional<HashableFile> HashableFile::ownExecutable()
{
#if defined(__ANDROID__)
	// The process image is the zygote's app_process, shared by every app. The game itself is
	// libmain.so, usually mapped directly from inside base.apk
	std::string errorDetails;
	auto lib = wzAndroidLocateOwnNativeLibrary(errorDetails);
	if (!lib.has_value())
	{
		debug(LOG_WZ, "Unable to locate own native library: %s", errorDetails.c_str());
		return nullopt;
	}
	HashableFile result(lib->filePath, false, PathConfidence::KernelAuthoritative);
	result.m_window = Window{lib->offset, lib->length};
	if (strEndsWith(lib->filePath, ".apk"))
	{
		// Inside an APK, the library is exactly its stored entry's bytes (which is what the build
		// manifest hashes). The ELF header only gives an estimate of where the image ends.
		auto entry = findStoredApkEntry(lib->filePath, [](const wzapkinfo::ZipEntrySummary& e) {
			return e.name.compare(0, 4, "lib/") == 0 && strEndsWith(e.name, "/libmain.so");
		}, lib->offset, errorDetails);
		if (entry.has_value())
		{
			result.m_window = Window{entry->offset, entry->length};
		}
		else
		{
			debug(LOG_WZ, "No APK entry for the native library at offset %" PRIu64 " (%s); using its ELF image length", lib->offset, errorDetails.c_str());
		}
	}
	return result;
#else
	std::string resolvedPath = LaunchInfo::getCurrentProcessDetails().imageFileName.fullPath();
	bool haveResolvedPath = isUsableImagePath(resolvedPath);
	bool useProcSelfExe = false;
#if defined(WZ_OS_LINUX)
	useProcSelfExe = (access("/proc/self/exe", R_OK) == 0);
#endif
	if (!haveResolvedPath && !useProcSelfExe)
	{
		return nullopt;
	}
	// launchinfo (whereami) only reports OS-provided paths, failing rather than guessing
	return HashableFile(haveResolvedPath ? std::move(resolvedPath) : std::string("/proc/self/exe"),
						useProcSelfExe, PathConfidence::KernelAuthoritative);
#endif
}

optional<HashableFile> HashableFile::ownInstalledApk()
{
#if defined(__ANDROID__)
	std::string apkPath = wzAndroidInstalledApkPath();
	if (apkPath.empty())
	{
		return nullopt;
	}
	return HashableFile(std::move(apkPath), false, PathConfidence::KernelAuthoritative);
#else
	return nullopt;
#endif
}

optional<HashableFile> HashableFile::mountedDataArchive(const std::string& realPath)
{
	bool isMounted = false;
	char** searchPath = PHYSFS_getSearchPath();
	for (char** i = searchPath; *i != nullptr; ++i)
	{
		if (realPath == *i)
		{
			isMounted = true;
			break;
		}
	}
	PHYSFS_freeList(searchPath);
	if (!isMounted)
	{
		return nullopt;
	}
#if defined(__ANDROID__)
	if (wzAndroidIsApkAssetPath(realPath.c_str()))
	{
		// Mounted straight from the APK (wzAndroidMountApkAssetPath): the archive is a stored entry,
		// so hash its bytes within base.apk
		auto asset = wzAndroidApkAssetForMountPath(realPath.c_str());
		std::string apkPath = wzAndroidInstalledApkPath();
		if (!asset.has_value() || apkPath.empty())
		{
			return nullopt;
		}
		const std::string entryName = "assets/" + asset.value();
		std::string errorDetails;
		auto entry = findStoredApkEntry(apkPath, [&entryName](const wzapkinfo::ZipEntrySummary& e) {
			return e.name == entryName;
		}, nullopt, errorDetails);
		if (!entry.has_value())
		{
			debug(LOG_WZ, "Unable to locate %s in the APK: %s", entryName.c_str(), errorDetails.c_str());
			return nullopt;
		}
		HashableFile result(std::move(apkPath), false, PathConfidence::KernelAuthoritative);
		result.m_window = Window{entry->offset, entry->length};
		return result;
	}
#endif
	return HashableFile(realPath, false, PathConfidence::KernelAuthoritative);
}

namespace
{

bool openWindowed(ReadOnlyFile& file, const std::string& path, uint64_t windowOffset, optional<uint64_t> windowLength)
{
	if (!file.open(path))
	{
		return false;
	}
	if (windowLength.has_value() && !file.setWindow(windowOffset, windowLength.value()))
	{
		return false;
	}
	return true;
}

} // anonymous namespace

optional<HashableFile::WholeFileHash> HashableFile::hashWholeFile(const std::atomic<bool>* stopFlag) const
{
	ReadOnlyFile file;
	if (!openWindowed(file, m_openViaProcSelfExe ? "/proc/self/exe" : m_displayPath, m_window.has_value() ? m_window->offset : 0, m_window.has_value() ? optional<uint64_t>(m_window->length) : nullopt))
	{
		return nullopt;
	}

	crypto_hash_sha256_state state;
	crypto_hash_sha256_init(&state);

	std::vector<unsigned char> buffer(HASH_CHUNK_SIZE);
	uint64_t totalBytes = 0;
	while (true)
	{
		if (stopFlag && stopFlag->load(std::memory_order_relaxed))
		{
			return nullopt;
		}
		optional<size_t> bytesRead = file.read(buffer.data(), buffer.size());
		if (!bytesRead.has_value())
		{
			return nullopt;
		}
		if (bytesRead.value() == 0)
		{
			break;
		}
		crypto_hash_sha256_update(&state, buffer.data(), bytesRead.value());
		totalBytes += bytesRead.value();
	}

	WholeFileHash result;
	static_assert(Sha256::Bytes == crypto_hash_sha256_BYTES, "Size mismatch");
	crypto_hash_sha256_final(&state, result.hash.bytes);
	result.fileSize = totalBytes;
	return result;
}

optional<std::array<uint8_t, wzkeyedhash::HASH_BYTES>> HashableFile::keyedHash(
	const std::vector<uint8_t>& nonce, const std::string& requestId, uint32_t targetIndex,
	const std::string& targetKind, const std::vector<wzkeyedhash::Range>& ranges,
	const std::atomic<bool>* stopFlag) const
{
	ReadOnlyFile file;
	if (!openWindowed(file, m_openViaProcSelfExe ? "/proc/self/exe" : m_displayPath, m_window.has_value() ? m_window->offset : 0, m_window.has_value() ? optional<uint64_t>(m_window->length) : nullopt))
	{
		return nullopt;
	}
	optional<uint64_t> fileSize = file.size();
	if (!fileSize.has_value())
	{
		return nullopt;
	}
	auto readAt = [&file, stopFlag](uint64_t offset, void* buffer, size_t len) -> bool {
		if (stopFlag && stopFlag->load(std::memory_order_relaxed))
		{
			return false;
		}
		return file.readAt(offset, buffer, len);
	};
	return wzkeyedhash::computeKeyedHash(nonce, requestId, targetIndex,
										 wzkeyedhash::targetDescriptor(targetKind, ranges),
										 ranges, fileSize.value(), readAt);
}

optional<std::vector<wzmachohash::SliceCanonicalHash>> HashableFile::machoCanonicalHashes(const std::atomic<bool>* stopFlag) const
{
	ReadOnlyFile file;
	if (!openWindowed(file, m_openViaProcSelfExe ? "/proc/self/exe" : m_displayPath, m_window.has_value() ? m_window->offset : 0, m_window.has_value() ? optional<uint64_t>(m_window->length) : nullopt))
	{
		return nullopt;
	}
	optional<uint64_t> fileSize = file.size();
	if (!fileSize.has_value())
	{
		return nullopt;
	}
	auto readAt = [&file, stopFlag](uint64_t offset, void* buffer, size_t len) -> bool {
		if (stopFlag && stopFlag->load(std::memory_order_relaxed))
		{
			return false;
		}
		return file.readAt(offset, buffer, len);
	};
	std::string errorDetails;
	auto result = wzmachohash::computeCanonicalHashes(readAt, fileSize.value(), errorDetails);
	if (!result.has_value())
	{
		return nullopt;
	}
	return result;
}
