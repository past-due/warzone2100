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

#if defined(__ANDROID__)

#include "wzandroid.h"

#include "lib/framework/frame.h"
#include "lib/framework/physfs_ext.h"

#include <SDL3/SDL.h>
#include <jni.h>
#include <android/log.h>

#include <android/api-level.h>
#include <sodium.h>

#include <dlfcn.h>
#include <elf.h>
#include <link.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdarg>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

// MARK: - PhysFS init

int wzAndroidPHYSFSInit()
{
	JNIEnv *env = static_cast<JNIEnv *>(SDL_GetAndroidJNIEnv());
	jobject activity = static_cast<jobject>(SDL_GetAndroidActivity());
	if (env == nullptr || activity == nullptr)
	{
		wzAndroidLog(ANDROID_LOG_ERROR, "wzAndroidPHYSFSInit: no JNIEnv / activity available");
		return PHYSFS_init(nullptr); // PhysFS falls back to "/" for the base dir
	}
	PHYSFS_AndroidInit ainit;
	ainit.jnienv = env;
	ainit.context = activity;
	// PhysFS only uses the context during PHYSFS_init (it caches the package and files paths)
	int result = PHYSFS_init(reinterpret_cast<const char *>(&ainit));
	env->DeleteLocalRef(activity);
	return result;
}

// MARK: - Mounting archives stored in the APK

namespace
{

struct AssetIoState
{
	std::string assetPath;
	SDL_IOStream *stream = nullptr;
	Sint64 length = -1;
};

PHYSFS_Io *createAssetIo(const std::string &assetPath);

PHYSFS_sint64 assetIoRead(PHYSFS_Io *io, void *buf, PHYSFS_uint64 len)
{
	auto *state = static_cast<AssetIoState *>(io->opaque);
	PHYSFS_uint64 total = 0;
	auto *out = static_cast<uint8_t *>(buf);
	while (total < len)
	{
		size_t got = SDL_ReadIO(state->stream, out + total, static_cast<size_t>(len - total));
		if (got == 0)
		{
			if (SDL_GetIOStatus(state->stream) == SDL_IO_STATUS_EOF)
			{
				break;
			}
			PHYSFS_setErrorCode(PHYSFS_ERR_IO);
			return (total > 0) ? static_cast<PHYSFS_sint64>(total) : -1;
		}
		total += got;
	}
	return static_cast<PHYSFS_sint64>(total);
}

PHYSFS_sint64 assetIoWrite(PHYSFS_Io *, const void *, PHYSFS_uint64)
{
	PHYSFS_setErrorCode(PHYSFS_ERR_READ_ONLY);
	return -1;
}

int assetIoSeek(PHYSFS_Io *io, PHYSFS_uint64 offset)
{
	auto *state = static_cast<AssetIoState *>(io->opaque);
	if (SDL_SeekIO(state->stream, static_cast<Sint64>(offset), SDL_IO_SEEK_SET) < 0)
	{
		PHYSFS_setErrorCode(PHYSFS_ERR_IO);
		return 0;
	}
	return 1;
}

PHYSFS_sint64 assetIoTell(PHYSFS_Io *io)
{
	auto *state = static_cast<AssetIoState *>(io->opaque);
	return SDL_TellIO(state->stream);
}

PHYSFS_sint64 assetIoLength(PHYSFS_Io *io)
{
	auto *state = static_cast<AssetIoState *>(io->opaque);
	return state->length;
}

PHYSFS_Io *assetIoDuplicate(PHYSFS_Io *io)
{
	auto *state = static_cast<AssetIoState *>(io->opaque);
	PHYSFS_Io *dup = createAssetIo(state->assetPath);
	if (dup == nullptr)
	{
		return nullptr;
	}
	Sint64 pos = SDL_TellIO(state->stream);
	if (pos > 0 && !assetIoSeek(dup, static_cast<PHYSFS_uint64>(pos)))
	{
		dup->destroy(dup);
		return nullptr;
	}
	return dup;
}

int assetIoFlush(PHYSFS_Io *)
{
	return 1;
}

void assetIoDestroy(PHYSFS_Io *io)
{
	auto *state = static_cast<AssetIoState *>(io->opaque);
	if (state->stream)
	{
		SDL_CloseIO(state->stream);
	}
	delete state;
	delete io;
}

// Asset streams come from SDL, which reads relative paths from the APK's assets via AAssetManager.
// Archives are stored uncompressed, so seeking within them is cheap.
PHYSFS_Io *createAssetIo(const std::string &assetPath)
{
	SDL_IOStream *stream = SDL_IOFromFile(assetPath.c_str(), "rb");
	if (stream == nullptr)
	{
		return nullptr;
	}
	Sint64 length = SDL_GetIOSize(stream);
	if (length < 0)
	{
		SDL_CloseIO(stream);
		return nullptr;
	}
	auto *state = new AssetIoState();
	state->assetPath = assetPath;
	state->stream = stream;
	state->length = length;

	auto *io = new PHYSFS_Io();
	io->version = 0;
	io->opaque = state;
	io->read = assetIoRead;
	io->write = assetIoWrite;
	io->seek = assetIoSeek;
	io->tell = assetIoTell;
	io->length = assetIoLength;
	io->duplicate = assetIoDuplicate;
	io->flush = assetIoFlush;
	io->destroy = assetIoDestroy;
	return io;
}

bool strEndsWithLiteral(const std::string &str, const char *suffix)
{
	size_t suffixLen = strlen(suffix);
	return str.size() >= suffixLen && str.compare(str.size() - suffixLen, suffixLen, suffix) == 0;
}

// Maps "apk-assets:/data/<rel>" to the APK asset that should be mounted for it, or nullopt.
nonstd::optional<std::string> assetForSearchPath(const char *path)
{
	std::string rel(path + strlen(WZ_ANDROID_APK_ASSETS_PREFIX));
	// Callers build paths by concatenation, so collapse any doubled separators
	for (size_t pos = rel.find("//"); pos != std::string::npos; pos = rel.find("//", pos))
	{
		rel.erase(pos, 1);
	}
	while (!rel.empty() && rel.back() == '/')
	{
		rel.pop_back();
	}
	if (rel.empty())
	{
		return nonstd::nullopt;
	}
	if (strEndsWithLiteral(rel, ".wz"))
	{
		return rel;
	}
	// A search path root itself (ex. "apk-assets:/data/") is mounted as its loose-files archive.
	// Other directories (ex. "<root>/base", "<root>/mods/...") don't exist in the APK.
	if (rel.find('/') == std::string::npos)
	{
		return rel + "/loose.wz";
	}
	return nonstd::nullopt;
}

} // anonymous namespace

bool wzAndroidIsApkAssetPath(const char *path)
{
	return path != nullptr && strncmp(path, WZ_ANDROID_APK_ASSETS_PREFIX, strlen(WZ_ANDROID_APK_ASSETS_PREFIX)) == 0;
}

nonstd::optional<std::string> wzAndroidApkAssetForMountPath(const char *path)
{
	if (!wzAndroidIsApkAssetPath(path))
	{
		return nonstd::nullopt;
	}
	return assetForSearchPath(path);
}

nonstd::optional<std::string> wzAndroidReadAsset(const char *assetPath, size_t maxSize)
{
	SDL_IOStream *stream = SDL_IOFromFile(assetPath, "rb");
	if (stream == nullptr)
	{
		return nonstd::nullopt;
	}
	nonstd::optional<std::string> result;
	Sint64 size = SDL_GetIOSize(stream);
	if (size >= 0 && static_cast<uint64_t>(size) <= maxSize)
	{
		std::string contents(static_cast<size_t>(size), '\0');
		if (contents.empty() || SDL_ReadIO(stream, &contents[0], contents.size()) == contents.size())
		{
			result = std::move(contents);
		}
	}
	SDL_CloseIO(stream);
	return result;
}

const char *wzAndroidAbi()
{
#if defined(__aarch64__)
	return "arm64-v8a";
#elif defined(__x86_64__)
	return "x86_64";
#elif defined(__arm__)
	return "armeabi-v7a";
#elif defined(__i386__)
	return "x86";
#else
# error "Unknown Android ABI"
#endif
}

int wzAndroidMountApkAssetPath(const char *path, const char *mountPoint, int appendToPath)
{
	ASSERT_OR_RETURN(0, wzAndroidIsApkAssetPath(path), "Not an APK asset path: %s", path ? path : "<null>");
	auto assetPath = assetForSearchPath(path);
	if (!assetPath.has_value())
	{
		PHYSFS_setErrorCode(PHYSFS_ERR_NOT_FOUND);
		return 0;
	}
	PHYSFS_Io *io = createAssetIo(assetPath.value());
	if (io == nullptr)
	{
		PHYSFS_setErrorCode(PHYSFS_ERR_NOT_FOUND);
		return 0;
	}
	// The full search-path string names the mount, so WZ_PHYSFS_unmount(path) and
	// PHYSFS_getMountPoint(path) work exactly as they do for archives on disk.
	int result = PHYSFS_mountIo(io, path, mountPoint, appendToPath);
	if (result == 0)
	{
		io->destroy(io); // on failure, the caller still owns the PHYSFS_Io
	}
	return result;
}

// MARK: - Locale catalogs

namespace
{

constexpr const char LOCALE_INDEX_ASSET[] = "locale/files.txt";

std::string loadAssetText(const char *assetPath)
{
	size_t size = 0;
	void *data = SDL_LoadFile(assetPath, &size);
	if (data == nullptr)
	{
		return std::string();
	}
	std::string result(static_cast<const char *>(data), size);
	SDL_free(data);
	return result;
}

bool copyAssetToFile(const std::string &assetPath, const std::string &destPath)
{
	size_t size = 0;
	void *data = SDL_LoadFile(assetPath.c_str(), &size);
	if (data == nullptr)
	{
		return false;
	}
	size_t lastSep = destPath.find_last_of('/');
	if (lastSep != std::string::npos)
	{
		SDL_CreateDirectory(destPath.substr(0, lastSep).c_str());
	}
	bool ok = SDL_SaveFile(destPath.c_str(), data, size);
	SDL_free(data);
	return ok;
}

} // anonymous namespace

// Context.getNoBackupFilesDir(): app-private, kept across runs, but not in backups
static std::string noBackupFilesDir()
{
	JNIEnv *env = static_cast<JNIEnv *>(SDL_GetAndroidJNIEnv());
	jobject activity = static_cast<jobject>(SDL_GetAndroidActivity());
	if (env == nullptr || activity == nullptr)
	{
		return std::string();
	}
	std::string result;
	jclass cls = env->GetObjectClass(activity);
	jmethodID getDir = env->GetMethodID(cls, "getNoBackupFilesDir", "()Ljava/io/File;");
	jobject dir = (getDir != nullptr) ? env->CallObjectMethod(activity, getDir) : nullptr;
	if (!env->ExceptionCheck() && dir != nullptr)
	{
		jclass fileCls = env->GetObjectClass(dir);
		jmethodID getPath = env->GetMethodID(fileCls, "getAbsolutePath", "()Ljava/lang/String;");
		jstring path = (getPath != nullptr) ? static_cast<jstring>(env->CallObjectMethod(dir, getPath)) : nullptr;
		if (!env->ExceptionCheck() && path != nullptr)
		{
			const char *chars = env->GetStringUTFChars(path, nullptr);
			if (chars != nullptr)
			{
				result = chars;
				env->ReleaseStringUTFChars(path, chars);
			}
		}
		if (path != nullptr) { env->DeleteLocalRef(path); }
		env->DeleteLocalRef(fileCls);
	}
	if (env->ExceptionCheck())
	{
		env->ExceptionClear();
	}
	if (dir != nullptr) { env->DeleteLocalRef(dir); }
	env->DeleteLocalRef(cls);
	env->DeleteLocalRef(activity);
	return result;
}

std::string wzAndroidPrepareLocaleDir()
{
	// The catalogs are a cache of what's in the APK: kept out of the game's folder (the write dir,
	// which the Files app shows, see WZ2100DocumentsProvider.java) and out of backups.
	const std::string cacheBase = noBackupFilesDir();
	if (cacheBase.empty())
	{
		return std::string();
	}
	const std::string localeDir = cacheBase + "/locale";
	const std::string localIndexPath = localeDir + "/files.txt";

	// The index's first line is a build stamp, and the rest are paths relative to locale/
	const std::string apkIndex = loadAssetText(LOCALE_INDEX_ASSET);
	if (apkIndex.empty())
	{
		return std::string();
	}
	size_t existingSize = 0;
	void *existing = SDL_LoadFile(localIndexPath.c_str(), &existingSize);
	bool upToDate = existing != nullptr && apkIndex.size() == existingSize && memcmp(apkIndex.data(), existing, existingSize) == 0;
	SDL_free(existing);
	if (upToDate)
	{
		return localeDir;
	}

	SDL_RemovePath(localIndexPath.c_str());
	size_t lineStart = apkIndex.find('\n');
	bool allCopied = true;
	while (lineStart != std::string::npos && lineStart + 1 < apkIndex.size())
	{
		size_t lineEnd = apkIndex.find('\n', lineStart + 1);
		std::string rel = apkIndex.substr(lineStart + 1, (lineEnd == std::string::npos) ? std::string::npos : lineEnd - lineStart - 1);
		lineStart = lineEnd;
		if (rel.empty() || rel.find("..") != std::string::npos)
		{
			continue;
		}
		if (!copyAssetToFile("locale/" + rel, localeDir + "/" + rel))
		{
			allCopied = false;
		}
	}
	// Only record the index once everything is in place, so an interrupted copy is retried
	if (allCopied)
	{
		SDL_SaveFile(localIndexPath.c_str(), apkIndex.data(), apkIndex.size());
	}
	return localeDir;
}

bool wzAndroidOpenGameDataInFilesApp()
{
	JNIEnv *env = static_cast<JNIEnv *>(SDL_GetAndroidJNIEnv());
	jobject activity = static_cast<jobject>(SDL_GetAndroidActivity());
	if (env == nullptr || activity == nullptr)
	{
		return false;
	}
	// An instance method of the activity: FindClass() on this (native) thread wouldn't find the app's classes
	bool opened = false;
	jclass cls = env->GetObjectClass(activity);
	jmethodID method = env->GetMethodID(cls, "openGameDataInFilesApp", "()Z");
	if (method != nullptr && !env->ExceptionCheck())
	{
		opened = env->CallBooleanMethod(activity, method) == JNI_TRUE;
	}
	if (env->ExceptionCheck())
	{
		env->ExceptionClear();
		opened = false;
	}
	env->DeleteLocalRef(cls);
	env->DeleteLocalRef(activity);
	return opened;
}

bool wzAndroidActivityStopped()
{
	JNIEnv *env = static_cast<JNIEnv *>(SDL_GetAndroidJNIEnv());
	jobject activity = static_cast<jobject>(SDL_GetAndroidActivity());
	if (env == nullptr || activity == nullptr)
	{
		return false;
	}
	bool stopped = false;
	jclass cls = env->GetObjectClass(activity);
	jmethodID method = env->GetMethodID(cls, "stoppedForNow", "()Z");
	if (method != nullptr && !env->ExceptionCheck())
	{
		stopped = env->CallBooleanMethod(activity, method) == JNI_TRUE;
	}
	if (env->ExceptionCheck())
	{
		env->ExceptionClear();
		stopped = false;
	}
	env->DeleteLocalRef(cls);
	env->DeleteLocalRef(activity);
	return stopped;
}

// MARK: - Calls into WarzoneActivity

// Calls `fn(env, activity, cls)` with the activity and its class (and cleans up), or returns `fallback`
template <typename R, typename Fn>
static R withActivity(R fallback, Fn fn)
{
	JNIEnv *env = static_cast<JNIEnv *>(SDL_GetAndroidJNIEnv());
	jobject activity = static_cast<jobject>(SDL_GetAndroidActivity());
	if (env == nullptr || activity == nullptr)
	{
		return fallback;
	}
	jclass cls = env->GetObjectClass(activity);
	R result = fn(env, activity, cls);
	if (env->ExceptionCheck())
	{
		env->ExceptionClear();
		result = fallback;
	}
	env->DeleteLocalRef(cls);
	env->DeleteLocalRef(activity);
	return result;
}

// MARK: - Network game service (WarzoneActivity.networkGameService*, WZ2100NetworkGameService.java)

bool wzAndroidNetworkGameServiceStart(uint32_t durationMs, const char *channelName, const char *title, const char *text)
{
	return withActivity<bool>(false, [&](JNIEnv *env, jobject activity, jclass cls) -> bool {
		jmethodID method = env->GetMethodID(cls, "networkGameServiceStart", "(JLjava/lang/String;Ljava/lang/String;Ljava/lang/String;)Z");
		if (method == nullptr || env->ExceptionCheck())
		{
			return false;
		}
		jstring jChannelName = env->NewStringUTF(channelName);
		jstring jTitle = env->NewStringUTF(title);
		jstring jText = env->NewStringUTF(text);
		bool started = env->CallBooleanMethod(activity, method, static_cast<jlong>(durationMs), jChannelName, jTitle, jText) == JNI_TRUE;
		env->DeleteLocalRef(jChannelName);
		env->DeleteLocalRef(jTitle);
		env->DeleteLocalRef(jText);
		return started;
	});
}

bool wzAndroidNetworkGameServiceActive()
{
	return withActivity<bool>(false, [](JNIEnv *env, jobject activity, jclass cls) -> bool {
		jmethodID method = env->GetMethodID(cls, "networkGameServiceActive", "()Z");
		return method != nullptr && !env->ExceptionCheck() && env->CallBooleanMethod(activity, method) == JNI_TRUE;
	});
}

void wzAndroidNetworkGameServiceStop()
{
	withActivity<bool>(false, [](JNIEnv *env, jobject activity, jclass cls) -> bool {
		jmethodID method = env->GetMethodID(cls, "networkGameServiceStop", "()V");
		if (method != nullptr && !env->ExceptionCheck())
		{
			env->CallVoidMethod(activity, method);
		}
		return true;
	});
}

// MARK: - Network cost (WarzoneActivity.networkCost)

int wzAndroidNetworkCost()
{
	return withActivity<int>(-1, [](JNIEnv *env, jobject activity, jclass cls) -> int {
		jmethodID method = env->GetMethodID(cls, "networkCost", "()I");
		if (method == nullptr || env->ExceptionCheck())
		{
			return -1;
		}
		return static_cast<int>(env->CallIntMethod(activity, method));
	});
}

// MARK: - Network link (WarzoneActivity.networkLink)

int wzAndroidNetworkLink(uint32_t &weakChangedMs)
{
	weakChangedMs = 0;
	return withActivity<int>(-1, [&weakChangedMs](JNIEnv *env, jobject activity, jclass cls) -> int {
		jmethodID linkMethod = env->GetMethodID(cls, "networkLink", "()I");
		jmethodID changedMethod = env->GetMethodID(cls, "networkLinkWeakChangedMs", "()J");
		if (linkMethod == nullptr || changedMethod == nullptr || env->ExceptionCheck())
		{
			return -1;
		}
		const jlong changed = env->CallLongMethod(activity, changedMethod);
		weakChangedMs = static_cast<uint32_t>(std::min<jlong>(std::max<jlong>(changed, 0), UINT32_MAX));
		return static_cast<int>(env->CallIntMethod(activity, linkMethod));
	});
}

// MARK: - Device key (WarzoneActivity.deviceKey*, WZ2100DeviceKey.java)

// (These run on worker threads, where local references aren't freed until the thread ends: each is deleted.)

static jbyteArray newByteArray(JNIEnv *env, const std::vector<uint8_t> &bytes)
{
	jbyteArray array = env->NewByteArray(static_cast<jsize>(bytes.size()));
	if (array != nullptr && !bytes.empty())
	{
		env->SetByteArrayRegion(array, 0, static_cast<jsize>(bytes.size()), reinterpret_cast<const jbyte *>(bytes.data()));
	}
	return array;
}

static std::vector<uint8_t> byteArrayBytes(JNIEnv *env, jbyteArray array)
{
	std::vector<uint8_t> bytes(static_cast<size_t>(env->GetArrayLength(array)));
	if (!bytes.empty())
	{
		env->GetByteArrayRegion(array, 0, static_cast<jsize>(bytes.size()), reinterpret_cast<jbyte *>(bytes.data()));
	}
	return bytes;
}

nonstd::optional<std::vector<std::vector<uint8_t>>> wzAndroidDeviceKeyGenerate(const std::string &alias, const std::vector<uint8_t> &attestationChallenge)
{
	typedef nonstd::optional<std::vector<std::vector<uint8_t>>> Result;
	return withActivity<Result>(nonstd::nullopt, [&](JNIEnv *env, jobject activity, jclass cls) -> Result {
		jmethodID method = env->GetMethodID(cls, "deviceKeyGenerate", "(Ljava/lang/String;[B)[[B");
		if (method == nullptr || env->ExceptionCheck())
		{
			return nonstd::nullopt;
		}
		jstring jAlias = env->NewStringUTF(alias.c_str());
		jbyteArray jChallenge = newByteArray(env, attestationChallenge);
		auto chain = static_cast<jobjectArray>(env->CallObjectMethod(activity, method, jAlias, jChallenge));
		env->DeleteLocalRef(jAlias);
		env->DeleteLocalRef(jChallenge);
		if (chain == nullptr || env->ExceptionCheck())
		{
			return nonstd::nullopt;
		}
		std::vector<std::vector<uint8_t>> certificates;
		const jsize count = env->GetArrayLength(chain);
		for (jsize i = 0; i < count; ++i)
		{
			auto certificate = static_cast<jbyteArray>(env->GetObjectArrayElement(chain, i));
			if (certificate != nullptr)
			{
				certificates.push_back(byteArrayBytes(env, certificate));
				env->DeleteLocalRef(certificate);
			}
		}
		env->DeleteLocalRef(chain);
		return certificates;
	});
}

nonstd::optional<std::vector<uint8_t>> wzAndroidDeviceKeySign(const std::string &alias, const std::vector<uint8_t> &message)
{
	typedef nonstd::optional<std::vector<uint8_t>> Result;
	return withActivity<Result>(nonstd::nullopt, [&](JNIEnv *env, jobject activity, jclass cls) -> Result {
		jmethodID method = env->GetMethodID(cls, "deviceKeySign", "(Ljava/lang/String;[B)[B");
		if (method == nullptr || env->ExceptionCheck())
		{
			return nonstd::nullopt;
		}
		jstring jAlias = env->NewStringUTF(alias.c_str());
		jbyteArray jMessage = newByteArray(env, message);
		auto signature = static_cast<jbyteArray>(env->CallObjectMethod(activity, method, jAlias, jMessage));
		env->DeleteLocalRef(jAlias);
		env->DeleteLocalRef(jMessage);
		if (signature == nullptr || env->ExceptionCheck())
		{
			return nonstd::nullopt;
		}
		std::vector<uint8_t> bytes = byteArrayBytes(env, signature);
		env->DeleteLocalRef(signature);
		return bytes;
	});
}

bool wzAndroidDeviceKeyExists(const std::string &alias)
{
	return withActivity<bool>(false, [&](JNIEnv *env, jobject activity, jclass cls) -> bool {
		jmethodID method = env->GetMethodID(cls, "deviceKeyExists", "(Ljava/lang/String;)Z");
		if (method == nullptr || env->ExceptionCheck())
		{
			return false;
		}
		jstring jAlias = env->NewStringUTF(alias.c_str());
		bool exists = env->CallBooleanMethod(activity, method, jAlias) == JNI_TRUE;
		env->DeleteLocalRef(jAlias);
		return exists;
	});
}

void wzAndroidDeviceKeyDelete(const std::string &alias)
{
	withActivity<bool>(false, [&](JNIEnv *env, jobject activity, jclass cls) -> bool {
		jmethodID method = env->GetMethodID(cls, "deviceKeyDelete", "(Ljava/lang/String;)V");
		if (method != nullptr && !env->ExceptionCheck())
		{
			jstring jAlias = env->NewStringUTF(alias.c_str());
			env->CallVoidMethod(activity, method, jAlias);
			env->DeleteLocalRef(jAlias);
		}
		return true;
	});
}

int64_t wzAndroidAppVersionCode()
{
	return withActivity<int64_t>(-1, [](JNIEnv *env, jobject activity, jclass cls) -> int64_t {
		jmethodID method = env->GetMethodID(cls, "appVersionCode", "()J");
		if (method == nullptr || env->ExceptionCheck())
		{
			return -1;
		}
		return static_cast<int64_t>(env->CallLongMethod(activity, method));
	});
}

std::string wzAndroidBuildFingerprint()
{
	return withActivity<std::string>(std::string(), [](JNIEnv *env, jobject activity, jclass cls) -> std::string {
		jmethodID method = env->GetMethodID(cls, "buildFingerprint", "()Ljava/lang/String;");
		if (method == nullptr || env->ExceptionCheck())
		{
			return std::string();
		}
		auto fingerprint = static_cast<jstring>(env->CallObjectMethod(activity, method));
		std::string result;
		if (fingerprint != nullptr && !env->ExceptionCheck())
		{
			const char *chars = env->GetStringUTFChars(fingerprint, nullptr);
			if (chars != nullptr)
			{
				result = chars;
				env->ReleaseStringUTFChars(fingerprint, chars);
			}
		}
		if (fingerprint != nullptr)
		{
			env->DeleteLocalRef(fingerprint);
		}
		return result;
	});
}

// MARK: - Wi-Fi

void wzAndroidSetWifiLowLatency(bool enabled)
{
	withActivity<bool>(false, [enabled](JNIEnv *env, jobject activity, jclass cls) -> bool {
		jmethodID method = env->GetMethodID(cls, "setWifiLowLatency", "(Z)V");
		if (method != nullptr && !env->ExceptionCheck())
		{
			env->CallVoidMethod(activity, method, static_cast<jboolean>(enabled));
		}
		return true;
	});
}

// MARK: - Back gesture

void wzAndroidSetBackGestureExcluded(bool excluded)
{
	withActivity<bool>(false, [excluded](JNIEnv *env, jobject activity, jclass cls) -> bool {
		jmethodID method = env->GetMethodID(cls, "setBackGestureExcluded", "(Z)V");
		if (method != nullptr && !env->ExceptionCheck())
		{
			env->CallVoidMethod(activity, method, static_cast<jboolean>(excluded));
		}
		return true;
	});
}

void wzAndroidHapticFeedback(WzAndroidHaptic kind)
{
	withActivity<bool>(false, [kind](JNIEnv *env, jobject activity, jclass cls) -> bool {
		jmethodID method = env->GetMethodID(cls, "hapticFeedback", "(I)V");
		if (method != nullptr && !env->ExceptionCheck())
		{
			env->CallVoidMethod(activity, method, static_cast<jint>((kind == WzAndroidHaptic::DragStart) ? 1 : 0));
		}
		return true;
	});
}

void wzAndroidSetBackLeavesApp(bool leaves)
{
	withActivity<bool>(false, [leaves](JNIEnv *env, jobject activity, jclass cls) -> bool {
		jmethodID method = env->GetMethodID(cls, "setBackLeavesApp", "(Z)V");
		if (method != nullptr && !env->ExceptionCheck())
		{
			env->CallVoidMethod(activity, method, static_cast<jboolean>(leaves));
		}
		return true;
	});
}

// MARK: - On-screen keyboard (WarzoneActivity.imeInsetBottom, WZ2100Surface.java)

int wzAndroidImeInsetBottom()
{
	return withActivity<int>(-1, [](JNIEnv *env, jobject activity, jclass cls) -> int {
		jmethodID method = env->GetMethodID(cls, "imeInsetBottom", "()I");
		if (method == nullptr || env->ExceptionCheck())
		{
			return -1;
		}
		return static_cast<int>(env->CallIntMethod(activity, method));
	});
}

// MARK: - Updater (WarzoneActivity.updater*, WZ2100Updater.java)

static std::string stringFromJava(JNIEnv *env, jstring string)
{
	std::string result;
	if (string == nullptr)
	{
		return result;
	}
	const char *chars = env->GetStringUTFChars(string, nullptr);
	if (chars != nullptr)
	{
		result = chars;
		env->ReleaseStringUTFChars(string, chars);
	}
	return result;
}

bool wzAndroidUpdaterCanInstall()
{
	return withActivity<bool>(false, [](JNIEnv *env, jobject activity, jclass cls) -> bool {
		jmethodID method = env->GetMethodID(cls, "updaterCanInstall", "()Z");
		return method != nullptr && !env->ExceptionCheck() && env->CallBooleanMethod(activity, method) == JNI_TRUE;
	});
}

bool wzAndroidUpdaterOpenPermissionSettings()
{
	return withActivity<bool>(false, [](JNIEnv *env, jobject activity, jclass cls) -> bool {
		jmethodID method = env->GetMethodID(cls, "updaterOpenPermissionSettings", "()Z");
		return method != nullptr && !env->ExceptionCheck() && env->CallBooleanMethod(activity, method) == JNI_TRUE;
	});
}

int wzAndroidUpdaterPermissionResult()
{
	return withActivity<int>(-1, [](JNIEnv *env, jobject activity, jclass cls) -> int {
		jmethodID method = env->GetMethodID(cls, "updaterPermissionResult", "()I");
		if (method == nullptr || env->ExceptionCheck())
		{
			return -1;
		}
		return static_cast<int>(env->CallIntMethod(activity, method));
	});
}

nonstd::optional<WzAndroidApkArchiveInfo> wzAndroidUpdaterArchiveInfo(const std::string &path)
{
	typedef nonstd::optional<WzAndroidApkArchiveInfo> Result;
	return withActivity<Result>(nonstd::nullopt, [&](JNIEnv *env, jobject activity, jclass cls) -> Result {
		jmethodID method = env->GetMethodID(cls, "updaterArchiveInfo", "(Ljava/lang/String;)[Ljava/lang/String;");
		if (method == nullptr || env->ExceptionCheck())
		{
			return nonstd::nullopt;
		}
		jstring jPath = env->NewStringUTF(path.c_str());
		auto fields = static_cast<jobjectArray>(env->CallObjectMethod(activity, method, jPath));
		env->DeleteLocalRef(jPath);
		if (fields == nullptr || env->ExceptionCheck() || env->GetArrayLength(fields) != 3)
		{
			if (fields != nullptr)
			{
				env->DeleteLocalRef(fields);
			}
			return nonstd::nullopt;
		}
		std::string values[3];
		for (jsize i = 0; i < 3; ++i)
		{
			auto field = static_cast<jstring>(env->GetObjectArrayElement(fields, i));
			values[i] = stringFromJava(env, field);
			if (field != nullptr)
			{
				env->DeleteLocalRef(field);
			}
		}
		env->DeleteLocalRef(fields);
		WzAndroidApkArchiveInfo info;
		info.packageName = values[0];
		info.versionCode = std::strtoll(values[1].c_str(), nullptr, 10);
		info.versionName = values[2];
		return info;
	});
}

bool wzAndroidUpdaterInstall(const std::string &path, uint64_t size)
{
	return withActivity<bool>(false, [&](JNIEnv *env, jobject activity, jclass cls) -> bool {
		jmethodID method = env->GetMethodID(cls, "updaterInstall", "(Ljava/lang/String;J)Z");
		if (method == nullptr || env->ExceptionCheck())
		{
			return false;
		}
		jstring jPath = env->NewStringUTF(path.c_str());
		bool started = env->CallBooleanMethod(activity, method, jPath, static_cast<jlong>(size)) == JNI_TRUE;
		env->DeleteLocalRef(jPath);
		return started;
	});
}

WzAndroidInstallState wzAndroidUpdaterInstallState()
{
	return withActivity<WzAndroidInstallState>(WzAndroidInstallState::Idle, [](JNIEnv *env, jobject activity, jclass cls) -> WzAndroidInstallState {
		jmethodID method = env->GetMethodID(cls, "updaterInstallState", "()I");
		if (method == nullptr || env->ExceptionCheck())
		{
			return WzAndroidInstallState::Idle;
		}
		// (WZ2100Updater.STATE_*)
		switch (env->CallIntMethod(activity, method))
		{
			case 1: return WzAndroidInstallState::Running;
			case 2: return WzAndroidInstallState::WaitingForUser;
			case 3: return WzAndroidInstallState::Done;
			default: return WzAndroidInstallState::Idle;
		}
	});
}

int wzAndroidUpdaterTakeInstallStatus(std::string &message)
{
	return withActivity<int>(1, [&](JNIEnv *env, jobject activity, jclass cls) -> int {
		jmethodID messageMethod = env->GetMethodID(cls, "updaterInstallStatusMessage", "()Ljava/lang/String;");
		jmethodID statusMethod = (messageMethod != nullptr && !env->ExceptionCheck()) ? env->GetMethodID(cls, "updaterTakeInstallStatus", "()I") : nullptr;
		if (statusMethod == nullptr || env->ExceptionCheck())
		{
			return 1; // (PackageInstaller.STATUS_FAILURE)
		}
		auto jMessage = static_cast<jstring>(env->CallObjectMethod(activity, messageMethod));
		if (env->ExceptionCheck())
		{
			env->ExceptionClear();
			jMessage = nullptr;
		}
		message = stringFromJava(env, jMessage);
		if (jMessage != nullptr)
		{
			env->DeleteLocalRef(jMessage);
		}
		return static_cast<int>(env->CallIntMethod(activity, statusMethod));
	});
}

// MARK: - Notifications

static void SDLCALL notificationPermissionResult(void * /*userdata*/, const char * /*permission*/, bool granted)
{
	debug(LOG_WZ, "Permission to show notifications: %s", (granted) ? "granted" : "denied");
}

void wzAndroidRequestNotificationPermission()
{
	if (android_get_device_api_level() < 33)
	{
		return; // (granted at install)
	}
	if (!SDL_RequestAndroidPermission("android.permission.POST_NOTIFICATIONS", notificationPermissionResult, nullptr))
	{
		debug(LOG_WZ, "Failed to request the permission to show notifications: %s", SDL_GetError());
	}
}

// MARK: - Incoming replay (WarzoneActivity.*IncomingReplay, WZ2100IncomingReplay.java)

nonstd::optional<std::string> wzAndroidTakeIncomingReplay()
{
	using Result = nonstd::optional<std::string>;
	return withActivity<Result>(nonstd::nullopt, [](JNIEnv *env, jobject activity, jclass cls) -> Result {
		jmethodID method = env->GetMethodID(cls, "takeIncomingReplay", "()Ljava/lang/String;");
		if (method == nullptr || env->ExceptionCheck())
		{
			return nonstd::nullopt;
		}
		auto value = static_cast<jstring>(env->CallObjectMethod(activity, method));
		if (value == nullptr || env->ExceptionCheck())
		{
			return nonstd::nullopt;
		}
		std::string result = stringFromJava(env, value);
		env->DeleteLocalRef(value);
		return result;
	});
}

std::string wzAndroidIncomingReplayDir()
{
	return withActivity<std::string>(std::string(), [](JNIEnv *env, jobject activity, jclass cls) -> std::string {
		jmethodID method = env->GetMethodID(cls, "incomingReplayDir", "()Ljava/lang/String;");
		if (method == nullptr || env->ExceptionCheck())
		{
			return std::string();
		}
		auto value = static_cast<jstring>(env->CallObjectMethod(activity, method));
		if (value == nullptr || env->ExceptionCheck())
		{
			return std::string();
		}
		std::string result = stringFromJava(env, value);
		env->DeleteLocalRef(value);
		return result;
	});
}

void wzAndroidFinishIncomingReplay()
{
	withActivity<bool>(false, [](JNIEnv *env, jobject activity, jclass cls) -> bool {
		jmethodID method = env->GetMethodID(cls, "finishIncomingReplay", "()V");
		if (method != nullptr && !env->ExceptionCheck())
		{
			env->CallVoidMethod(activity, method);
		}
		return true;
	});
}

// MARK: - Last run's end (WarzoneActivity.takeLastExitInfo, WZ2100ExitInfo.java)

nonstd::optional<WzAndroidExitInfo> wzAndroidTakeLastExitInfo()
{
	using Result = nonstd::optional<WzAndroidExitInfo>;
	return withActivity<Result>(nonstd::nullopt, [](JNIEnv *env, jobject activity, jclass cls) -> Result {
		jmethodID method = env->GetMethodID(cls, "takeLastExitInfo", "()[Ljava/lang/String;");
		if (method == nullptr || env->ExceptionCheck())
		{
			return nonstd::nullopt;
		}
		auto fields = static_cast<jobjectArray>(env->CallObjectMethod(activity, method));
		if (fields == nullptr || env->ExceptionCheck())
		{
			return nonstd::nullopt;
		}
		std::vector<std::string> values;
		const jsize count = env->GetArrayLength(fields);
		for (jsize i = 0; i < count; ++i)
		{
			auto value = static_cast<jstring>(env->GetObjectArrayElement(fields, i));
			values.push_back(stringFromJava(env, value));
			if (value != nullptr)
			{
				env->DeleteLocalRef(value);
			}
		}
		env->DeleteLocalRef(fields);
		if (values.size() < 7)
		{
			return nonstd::nullopt;
		}
		WzAndroidExitInfo info;
		info.reason = atoi(values[0].c_str());
		info.status = atoi(values[1].c_str());
		info.importance = atoi(values[2].c_str());
		info.timestampMs = strtoll(values[3].c_str(), nullptr, 10);
		info.pssKb = strtoll(values[4].c_str(), nullptr, 10);
		info.rssKb = strtoll(values[5].c_str(), nullptr, 10);
		info.description = values[6];
		return info;
	});
}

const char *wzAndroidExitReasonName(int reason)
{
	switch (reason)
	{
		case 1: return "exited";
		case 2: return "killed by a signal";
		case 3: return "low memory";
		case 4: return "Java crash";
		case 5: return "native crash";
		case 6: return "not responding (ANR)";
		case 7: return "failed to start";
		case 8: return "a permission changed";
		case 9: return "excessive resource use";
		case 10: return "closed by the user";
		case 11: return "stopped by the user";
		case 12: return "a dependency died";
		case 13: return "other";
		case 14: return "frozen";
		case 15: return "package state changed";
		case 16: return "package updated";
		default: return "unknown";
	}
}

// MARK: - Own native library

namespace
{

template <typename Ehdr>
nonstd::optional<uint64_t> elfImageLengthFromHeader(const Ehdr &hdr)
{
	// Section headers are written last by the linker, so they end the file
	uint64_t shEnd = static_cast<uint64_t>(hdr.e_shoff) + static_cast<uint64_t>(hdr.e_shnum) * hdr.e_shentsize;
	if (hdr.e_shoff == 0 || hdr.e_shnum == 0)
	{
		return nonstd::nullopt;
	}
	return shEnd;
}

nonstd::optional<uint64_t> elfImageLength(int fd, uint64_t offset)
{
	unsigned char ident[EI_NIDENT];
	if (pread(fd, ident, sizeof(ident), static_cast<off_t>(offset)) != static_cast<ssize_t>(sizeof(ident)))
	{
		return nonstd::nullopt;
	}
	if (memcmp(ident, ELFMAG, SELFMAG) != 0)
	{
		return nonstd::nullopt;
	}
	if (ident[EI_CLASS] == ELFCLASS64)
	{
		Elf64_Ehdr hdr;
		if (pread(fd, &hdr, sizeof(hdr), static_cast<off_t>(offset)) != static_cast<ssize_t>(sizeof(hdr)))
		{
			return nonstd::nullopt;
		}
		return elfImageLengthFromHeader(hdr);
	}
	if (ident[EI_CLASS] == ELFCLASS32)
	{
		Elf32_Ehdr hdr;
		if (pread(fd, &hdr, sizeof(hdr), static_cast<off_t>(offset)) != static_cast<ssize_t>(sizeof(hdr)))
		{
			return nonstd::nullopt;
		}
		return elfImageLengthFromHeader(hdr);
	}
	return nonstd::nullopt;
}

} // anonymous namespace

nonstd::optional<WzAndroidNativeLibLocation> wzAndroidLocateOwnNativeLibrary(std::string &errorDetails)
{
	Dl_info info;
	memset(&info, 0, sizeof(info));
	if (dladdr(reinterpret_cast<const void *>(&wzAndroidLocateOwnNativeLibrary), &info) == 0 || info.dli_fname == nullptr || info.dli_fbase == nullptr)
	{
		errorDetails = "dladdr failed";
		return nonstd::nullopt;
	}
	const uintptr_t loadBase = reinterpret_cast<uintptr_t>(info.dli_fbase);

	// The kernel's view of the mapping at the load base gives the backing file and offset,
	// which also covers libraries mapped directly from inside base.apk
	FILE *maps = fopen("/proc/self/maps", "re");
	if (maps == nullptr)
	{
		errorDetails = "cannot open /proc/self/maps";
		return nonstd::nullopt;
	}
	nonstd::optional<WzAndroidNativeLibLocation> result;
	char line[4096];
	while (fgets(line, sizeof(line), maps) != nullptr)
	{
		uintptr_t start = 0, end = 0;
		unsigned long long fileOffset = 0;
		int pathPos = 0;
		char perms[8] = {};
		if (sscanf(line, "%" SCNxPTR "-%" SCNxPTR " %7s %llx %*s %*s %n", &start, &end, perms, &fileOffset, &pathPos) < 4)
		{
			continue;
		}
		if (start != loadBase || pathPos <= 0)
		{
			continue;
		}
		std::string path(line + pathPos);
		while (!path.empty() && (path.back() == '\n' || path.back() == ' '))
		{
			path.pop_back();
		}
		if (path.empty() || path.front() != '/')
		{
			continue;
		}
		WzAndroidNativeLibLocation loc;
		loc.filePath = path;
		loc.libPath = info.dli_fname;
		loc.offset = fileOffset;
		result = loc;
		break;
	}
	fclose(maps);
	if (!result.has_value())
	{
		errorDetails = "no mapping found at the library load base";
		return nonstd::nullopt;
	}

	int fd = -1;
	do
	{
		fd = ::open(result->filePath.c_str(), O_RDONLY | O_CLOEXEC);
	} while (fd == -1 && errno == EINTR);
	if (fd == -1)
	{
		errorDetails = "cannot open " + result->filePath;
		return nonstd::nullopt;
	}
	auto length = elfImageLength(fd, result->offset);
	struct stat st;
	bool haveStat = (fstat(fd, &st) == 0);
	::close(fd);
	if (!length.has_value() || !haveStat || result->offset + length.value() > static_cast<uint64_t>(st.st_size))
	{
		errorDetails = "no valid ELF image at the mapped offset";
		return nonstd::nullopt;
	}
	result->length = length.value();
	return result;
}

// MARK: - Package info

namespace
{

std::string jstringToStd(JNIEnv *env, jstring str)
{
	if (str == nullptr)
	{
		return std::string();
	}
	const char *chars = env->GetStringUTFChars(str, nullptr);
	std::string result = (chars) ? chars : "";
	if (chars)
	{
		env->ReleaseStringUTFChars(str, chars);
	}
	return result;
}

// Returns true (and clears it) if a Java exception is pending
bool checkAndClearException(JNIEnv *env)
{
	if (env->ExceptionCheck())
	{
		env->ExceptionClear();
		return true;
	}
	return false;
}

jobject callObjectMethod(JNIEnv *env, jobject obj, const char *name, const char *sig, ...)
{
	if (obj == nullptr)
	{
		return nullptr;
	}
	jclass cls = env->GetObjectClass(obj);
	jmethodID method = env->GetMethodID(cls, name, sig);
	if (method == nullptr || checkAndClearException(env))
	{
		return nullptr;
	}
	va_list args;
	va_start(args, sig);
	jobject result = env->CallObjectMethodV(obj, method, args);
	va_end(args);
	if (checkAndClearException(env))
	{
		return nullptr;
	}
	return result;
}

std::string callStringMethod(JNIEnv *env, jobject obj, const char *name)
{
	return jstringToStd(env, static_cast<jstring>(callObjectMethod(env, obj, name, "()Ljava/lang/String;")));
}

std::vector<std::string> signatureArrayDigests(JNIEnv *env, jobjectArray signatures)
{
	std::vector<std::string> result;
	if (signatures == nullptr)
	{
		return result;
	}
	jsize count = env->GetArrayLength(signatures);
	for (jsize i = 0; i < count; ++i)
	{
		jobject signature = env->GetObjectArrayElement(signatures, i);
		jbyteArray bytes = static_cast<jbyteArray>(callObjectMethod(env, signature, "toByteArray", "()[B"));
		if (bytes != nullptr)
		{
			jsize len = env->GetArrayLength(bytes);
			std::vector<unsigned char> der(static_cast<size_t>(len));
			env->GetByteArrayRegion(bytes, 0, len, reinterpret_cast<jbyte *>(der.data()));
			unsigned char hash[crypto_hash_sha256_BYTES];
			crypto_hash_sha256(hash, der.data(), der.size());
			static const char hexChars[] = "0123456789abcdef";
			std::string hex;
			for (unsigned char byte : hash)
			{
				hex.push_back(hexChars[byte >> 4]);
				hex.push_back(hexChars[byte & 0x0F]);
			}
			result.push_back(hex);
		}
		env->DeleteLocalRef(signature);
	}
	return result;
}

WzAndroidPackageInfo queryPackageInfo()
{
	WzAndroidPackageInfo info;
	info.deviceApiLevel = android_get_device_api_level();
	JNIEnv *env = static_cast<JNIEnv *>(SDL_GetAndroidJNIEnv());
	jobject activity = static_cast<jobject>(SDL_GetAndroidActivity());
	if (env == nullptr || activity == nullptr)
	{
		info.errorDetails = "no JNIEnv / activity";
		return info;
	}
	if (env->PushLocalFrame(64) < 0)
	{
		checkAndClearException(env);
		env->DeleteLocalRef(activity);
		info.errorDetails = "PushLocalFrame failed";
		return info;
	}

	info.packageName = callStringMethod(env, activity, "getPackageName");
	jstring jPackageName = env->NewStringUTF(info.packageName.c_str());

	// ApplicationInfo: sourceDir, splitSourceDirs
	jobject appInfo = callObjectMethod(env, activity, "getApplicationInfo", "()Landroid/content/pm/ApplicationInfo;");
	if (appInfo != nullptr)
	{
		jclass appInfoClass = env->GetObjectClass(appInfo);
		jfieldID sourceDirField = env->GetFieldID(appInfoClass, "sourceDir", "Ljava/lang/String;");
		if (sourceDirField != nullptr && !checkAndClearException(env))
		{
			info.sourceDir = jstringToStd(env, static_cast<jstring>(env->GetObjectField(appInfo, sourceDirField)));
		}
		jfieldID splitsField = env->GetFieldID(appInfoClass, "splitSourceDirs", "[Ljava/lang/String;");
		if (splitsField != nullptr && !checkAndClearException(env))
		{
			jobjectArray splits = static_cast<jobjectArray>(env->GetObjectField(appInfo, splitsField));
			jsize count = (splits) ? env->GetArrayLength(splits) : 0;
			for (jsize i = 0; i < count; ++i)
			{
				std::string path = jstringToStd(env, static_cast<jstring>(env->GetObjectArrayElement(splits, i)));
				size_t sep = path.find_last_of('/');
				info.splitNames.push_back((sep == std::string::npos) ? path : path.substr(sep + 1));
			}
		}
	}
	else
	{
		info.errorDetails += "getApplicationInfo failed; ";
	}

	jobject packageManager = callObjectMethod(env, activity, "getPackageManager", "()Landroid/content/pm/PackageManager;");
	if (packageManager != nullptr)
	{
		// Installer of record
		if (info.deviceApiLevel >= 30)
		{
			jobject sourceInfo = callObjectMethod(env, packageManager, "getInstallSourceInfo", "(Ljava/lang/String;)Landroid/content/pm/InstallSourceInfo;", jPackageName);
			if (sourceInfo != nullptr)
			{
				info.installingPackage = callStringMethod(env, sourceInfo, "getInstallingPackageName");
				info.initiatingPackage = callStringMethod(env, sourceInfo, "getInitiatingPackageName");
				info.originatingPackage = callStringMethod(env, sourceInfo, "getOriginatingPackageName");
				if (info.deviceApiLevel >= 34)
				{
					info.updateOwnerPackage = callStringMethod(env, sourceInfo, "getUpdateOwnerPackageName");
				}
			}
			else
			{
				info.errorDetails += "getInstallSourceInfo failed; ";
			}
		}
		else
		{
			info.installingPackage = jstringToStd(env, static_cast<jstring>(callObjectMethod(env, packageManager, "getInstallerPackageName", "(Ljava/lang/String;)Ljava/lang/String;", jPackageName)));
		}

		// Signing certificates (GET_SIGNING_CERTIFICATES = 0x08000000, API 28+)
		jclass pmClass = env->GetObjectClass(packageManager);
		jmethodID getPackageInfo = env->GetMethodID(pmClass, "getPackageInfo", "(Ljava/lang/String;I)Landroid/content/pm/PackageInfo;");
		jobject packageInfo = nullptr;
		if (getPackageInfo != nullptr && !checkAndClearException(env))
		{
			packageInfo = env->CallObjectMethod(packageManager, getPackageInfo, jPackageName, static_cast<jint>(0x08000000));
			if (checkAndClearException(env))
			{
				packageInfo = nullptr;
			}
		}
		if (packageInfo != nullptr)
		{
			jclass packageInfoClass = env->GetObjectClass(packageInfo);
			jfieldID lastUpdateTimeField = env->GetFieldID(packageInfoClass, "lastUpdateTime", "J");
			if (lastUpdateTimeField != nullptr && !checkAndClearException(env))
			{
				info.lastUpdateTime = static_cast<int64_t>(env->GetLongField(packageInfo, lastUpdateTimeField));
			}
			jfieldID signingInfoField = env->GetFieldID(packageInfoClass, "signingInfo", "Landroid/content/pm/SigningInfo;");
			jobject signingInfo = (signingInfoField && !checkAndClearException(env)) ? env->GetObjectField(packageInfo, signingInfoField) : nullptr;
			if (signingInfo != nullptr)
			{
				jclass signingInfoClass = env->GetObjectClass(signingInfo);
				jmethodID hasMultipleSigners = env->GetMethodID(signingInfoClass, "hasMultipleSigners", "()Z");
				bool multiple = hasMultipleSigners && !checkAndClearException(env) && env->CallBooleanMethod(signingInfo, hasMultipleSigners);
				checkAndClearException(env);
				if (multiple)
				{
					info.signerCertSha256 = signatureArrayDigests(env, static_cast<jobjectArray>(callObjectMethod(env, signingInfo, "getApkContentsSigners", "()[Landroid/content/pm/Signature;")));
				}
				else
				{
					// Single signer: the history ends with the current certificate
					auto history = signatureArrayDigests(env, static_cast<jobjectArray>(callObjectMethod(env, signingInfo, "getSigningCertificateHistory", "()[Landroid/content/pm/Signature;")));
					if (!history.empty())
					{
						info.signerCertSha256.push_back(history.back());
					}
				}
			}
		}
		if (info.signerCertSha256.empty())
		{
			info.errorDetails += "signing certificates unavailable; ";
		}
	}
	else
	{
		info.errorDetails += "getPackageManager failed; ";
	}

	env->PopLocalFrame(nullptr);
	env->DeleteLocalRef(activity);
	return info;
}

} // anonymous namespace

const WzAndroidPackageInfo& wzAndroidGetPackageInfo()
{
	static const WzAndroidPackageInfo cached = queryPackageInfo(); // thread-safe initialization
	return cached;
}

std::vector<std::string> wzAndroidLoadedOwnNativeLibraries()
{
	const auto& pkg = wzAndroidGetPackageInfo();
	std::string installDir = pkg.sourceDir;
	size_t sep = installDir.find_last_of('/');
	if (sep == std::string::npos)
	{
		return {};
	}
	installDir.resize(sep + 1); // /data/app/<...>/<package>-<...>/

	struct Collector
	{
		std::string installDir;
		std::vector<std::string> names;
	} collector{installDir, {}};
	dl_iterate_phdr([](struct dl_phdr_info *phdrInfo, size_t, void *data) -> int {
		auto *c = static_cast<Collector *>(data);
		if (phdrInfo->dlpi_name == nullptr)
		{
			return 0;
		}
		std::string name(phdrInfo->dlpi_name);
		if (name.compare(0, c->installDir.size(), c->installDir) != 0)
		{
			return 0;
		}
		size_t lastSep = name.find_last_of('/');
		c->names.push_back((lastSep == std::string::npos) ? name : name.substr(lastSep + 1));
		return 0;
	}, &collector);
	std::sort(collector.names.begin(), collector.names.end());
	collector.names.erase(std::unique(collector.names.begin(), collector.names.end()), collector.names.end());
	return collector.names;
}

// MARK: - Graphics

bool wzAndroidHasSystemFeature(const char *name, int version)
{
	JNIEnv *env = static_cast<JNIEnv *>(SDL_GetAndroidJNIEnv());
	jobject activity = static_cast<jobject>(SDL_GetAndroidActivity());
	if (env == nullptr || activity == nullptr)
	{
		return false;
	}
	bool result = false;
	if (env->PushLocalFrame(8) >= 0)
	{
		jobject packageManager = callObjectMethod(env, activity, "getPackageManager", "()Landroid/content/pm/PackageManager;");
		if (packageManager != nullptr)
		{
			jclass pmClass = env->GetObjectClass(packageManager);
			jmethodID hasSystemFeature = env->GetMethodID(pmClass, "hasSystemFeature", "(Ljava/lang/String;I)Z");
			if (hasSystemFeature != nullptr && !checkAndClearException(env))
			{
				jstring jName = env->NewStringUTF(name);
				result = env->CallBooleanMethod(packageManager, hasSystemFeature, jName, static_cast<jint>(version));
				if (checkAndClearException(env))
				{
					result = false;
				}
			}
		}
		env->PopLocalFrame(nullptr);
	}
	else
	{
		checkAndClearException(env);
	}
	env->DeleteLocalRef(activity);
	return result;
}

namespace
{

// Feature versions, as Android encodes them
constexpr int kVulkanVersion_1_1 = 0x00401000; // VK_MAKE_API_VERSION(0, 1, 1, 0)
constexpr int dEqpLevelDate(int year, int month, int day) { return (year << 16) | (month << 8) | day; }
// Drivers declaring this level passed the 2022-03-01 Vulkan dEQP suite (devices launching with Android 13
// declare it, while earlier devices usually keep the level they launched with)
constexpr int kMinimumVulkanDeqpLevel = dEqpLevelDate(2022, 3, 1);

bool decidePreferVulkan()
{
	const int apiLevel = android_get_device_api_level();
	const char *reason = nullptr;
	if (apiLevel < 29)
	{
		reason = "Android < 10";
	}
	else if (!wzAndroidHasSystemFeature("android.hardware.vulkan.version", kVulkanVersion_1_1))
	{
		reason = "no Vulkan 1.1";
	}
	else if (!wzAndroidHasSystemFeature("android.software.vulkan.deqp.level", kMinimumVulkanDeqpLevel))
	{
		reason = "Vulkan driver's conformance (dEQP) level is older than 2022-03-01";
	}
	std::string message = (reason) ? std::string("Default renderer: OpenGL ES (") + reason + ")" : std::string("Default renderer: Vulkan");
	wzAndroidLog(ANDROID_LOG_INFO, message.c_str());
	return reason == nullptr;
}

} // anonymous namespace

bool wzAndroidPreferVulkanByDefault()
{
	static const bool preferVulkan = decidePreferVulkan(); // thread-safe initialization
	return preferVulkan;
}

// MARK: - Misc

// Appends the PEM certificates in `text` to `bundle` (the platform's files also carry a text dump of each)
static void appendPemCertificates(const std::string &text, std::string &bundle, size_t &count)
{
	static const char beginMarker[] = "-----BEGIN CERTIFICATE-----";
	static const char endMarker[] = "-----END CERTIFICATE-----";
	size_t pos = 0;
	while ((pos = text.find(beginMarker, pos)) != std::string::npos)
	{
		const size_t endPos = text.find(endMarker, pos);
		if (endPos == std::string::npos)
		{
			break;
		}
		const size_t blockEnd = endPos + sizeof(endMarker) - 1;
		bundle.append(text, pos, blockEnd - pos);
		bundle += '\n';
		++count;
		pos = blockEnd;
	}
}

static bool readSmallFile(const std::string &path, size_t maxSize, std::string &contents)
{
	FILE *f = fopen(path.c_str(), "rbe");
	if (f == nullptr)
	{
		return false;
	}
	contents.clear();
	char buffer[4096];
	size_t got = 0;
	while ((got = fread(buffer, 1, sizeof(buffer), f)) > 0 && contents.size() <= maxSize)
	{
		contents.append(buffer, got);
	}
	const bool ok = !ferror(f) && contents.size() <= maxSize;
	fclose(f);
	return ok;
}

// The CA certificates in the platform's store `dir` as one PEM bundle, without those turned off in Settings >
// Security > Trusted credentials (a file of the same name in `removedDir`, as Conscrypt checks)
static std::string systemCACertificates(const std::string &dir, const std::string &removedDir, size_t &count)
{
	std::string bundle;
	std::error_code ec;
	for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
	{
		std::error_code entryEc;
		if (!it->is_regular_file(entryEc))
		{
			continue;
		}
		struct stat st;
		if (stat((removedDir + "/" + it->path().filename().string()).c_str(), &st) == 0)
		{
			continue;
		}
		std::string contents;
		if (readSmallFile(it->path().string(), 64 * 1024, contents))
		{
			appendPemCertificates(contents, bundle, count);
		}
	}
	return bundle;
}

// Writes `contents` to `path` through a temporary file, so a reader never sees part of it
static bool writeFileReplacing(const std::string &path, const std::string &contents)
{
	const std::string tmpPath = path + ".tmp";
	FILE *f = fopen(tmpPath.c_str(), "wbe");
	if (f == nullptr)
	{
		return false;
	}
	const bool written = fwrite(contents.data(), 1, contents.size(), f) == contents.size();
	if (fclose(f) != 0 || !written || rename(tmpPath.c_str(), path.c_str()) != 0)
	{
		remove(tmpPath.c_str());
		return false;
	}
	return true;
}

static nonstd::optional<std::string> writeSystemCABundle()
{
	// Android 14+ ships the CA store in an updatable APEX, earlier versions in /system. Its files are named for
	// OpenSSL's old subject hash, which OpenSSL 1.0+ doesn't look up in a CA directory (CURLOPT_CAPATH), so the
	// certificates go into one bundle file instead.
	static const char *candidates[] = {"/apex/com.android.conscrypt/cacerts", "/system/etc/security/cacerts"};
	// (the Android user ID is the UID / 100000)
	const std::string removedDir = "/data/misc/user/" + std::to_string(getuid() / 100000) + "/cacerts-removed";
	for (const char *dir : candidates)
	{
		struct stat st;
		if (stat(dir, &st) != 0 || !S_ISDIR(st.st_mode))
		{
			continue;
		}
		size_t count = 0;
		const std::string bundle = systemCACertificates(dir, removedDir, count);
		const char *cacheDir = SDL_GetAndroidCachePath();
		if (count == 0 || cacheDir == nullptr)
		{
			debug(LOG_ERROR, "No CA certificates for TLS (%zu in %s)", count, dir);
			return nonstd::nullopt;
		}
		const std::string path = std::string(cacheDir) + "/ca-bundle.pem";
		if (!writeFileReplacing(path, bundle))
		{
			debug(LOG_ERROR, "Can't write the CA bundle: %s", path.c_str());
			return nonstd::nullopt;
		}
		debug(LOG_INFO, "CA bundle: %zu certificates from %s", count, dir);
		return path;
	}
	debug(LOG_ERROR, "No CA certificate store found");
	return nonstd::nullopt;
}

const char *wzAndroidSystemCABundleFile()
{
	static const nonstd::optional<std::string> path = writeSystemCABundle(); // thread-safe initialization
	return (path.has_value()) ? path->c_str() : nullptr;
}

void wzAndroidLog(int androidLogPriority, const char *text)
{
	__android_log_write(androidLogPriority, "warzone2100", text);
}

void debug_callback_android_log(WZ_DECL_UNUSED void **data, const char *outputBuffer, code_part part)
{
	int priority = ANDROID_LOG_INFO;
	switch (part)
	{
		case LOG_ERROR:
		case LOG_FATAL:
			priority = ANDROID_LOG_ERROR;
			break;
		case LOG_WARNING:
		case LOG_POPUP:
			priority = ANDROID_LOG_WARN;
			break;
		default:
			break;
	}
	wzAndroidLog(priority, outputBuffer);
}

#endif // defined(__ANDROID__)
