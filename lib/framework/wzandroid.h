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

// Android platform helpers.
//
// Game data ships inside the APK as uncompressed assets:
//   assets/data/<name>.wz   - archives mounted directly from the APK (no extraction)
//   assets/data/loose.wz    - every non-archive file of the data dir (fonts, music, ...),
//                             mounted in place of the data dir itself
//   assets/locale/...       - gettext catalogs, copied to app storage on first run (libintl
//                             needs real files)
//
// Search paths that start with WZ_ANDROID_APK_ASSETS_PREFIX refer to that layout, and are
// mounted through wzAndroidMountApkAssetPath() instead of PHYSFS_mount().

#if defined(__ANDROID__)

#include <cstdint>
#include <string>
#include <vector>

#include <nonstd/optional.hpp>

#define WZ_ANDROID_APK_ASSETS_PREFIX "apk-assets:/"

// Calls PHYSFS_init() with the PHYSFS_AndroidInit structure PhysFS requires on Android
// (passing argv[0] there, as on other platforms, would be misread as that structure).
int wzAndroidPHYSFSInit();

// PHYSFS_mount() replacement for paths that start with WZ_ANDROID_APK_ASSETS_PREFIX.
// Same return convention as PHYSFS_mount (non-zero on success). A path that doesn't name an
// archive in the APK fails with PHYSFS_ERR_NOT_FOUND, like a missing directory would.
int wzAndroidMountApkAssetPath(const char *path, const char *mountPoint, int appendToPath);

bool wzAndroidIsApkAssetPath(const char *path);

// The APK asset (relative to assets/, ex. "data/base.wz") that wzAndroidMountApkAssetPath() mounts
// for a path, or nullopt if it doesn't name one.
nonstd::optional<std::string> wzAndroidApkAssetForMountPath(const char *path);

// Reads a whole APK asset (path relative to assets/). Returns nullopt if it doesn't exist, can't be
// read, or is larger than maxSize.
nonstd::optional<std::string> wzAndroidReadAsset(const char *assetPath, size_t maxSize);

// The Android ABI this code was compiled for (ex. "arm64-v8a")
const char *wzAndroidAbi();

// Copies assets/locale/ to app-private storage when the APK's catalogs changed, and returns the
// directory to pass to bindtextdomain() (empty on failure).
std::string wzAndroidPrepareLocaleDir();

// Location of this process's own native library (libmain.so).
// With extractNativeLibs=false (the default) the library is an uncompressed, page-aligned entry
// inside base.apk, so this describes a byte range of that file.
struct WzAndroidNativeLibLocation
{
	std::string filePath;	// the file containing the library (base.apk, or the .so itself)
	std::string libPath;	// the library path as reported by the dynamic linker
	uint64_t offset = 0;	// start of the ELF image within filePath
	uint64_t length = 0;	// size of the ELF image
};
nonstd::optional<WzAndroidNativeLibLocation> wzAndroidLocateOwnNativeLibrary(std::string &errorDetails);

// What the OS reports about this app's installed package (read once over JNI, then cached).
struct WzAndroidPackageInfo
{
	int deviceApiLevel = 0;
	std::string packageName;
	std::string sourceDir;						// path of base.apk
	std::vector<std::string> splitNames;		// file names of any split APKs (ex. "split_config.arm64_v8a.apk")
	// Installer of record (API 30+: getInstallSourceInfo, older: getInstallerPackageName)
	std::string installingPackage;
	std::string initiatingPackage;
	std::string originatingPackage;
	std::string updateOwnerPackage;				// API 34+
	// When the installed APK was last installed or updated (PackageInfo.lastUpdateTime, ms since the epoch), or 0 if unknown
	int64_t lastUpdateTime = 0;
	// SHA-256 (lowercase hex) of the signing certificates, as PackageManager reports them
	// (the current signers, or the newest in the lineage for a rotated key)
	std::vector<std::string> signerCertSha256;
	std::string errorDetails;					// non-empty if any query failed
};
// The first call must happen on a thread SDL has attached to the JVM (ex. the main thread).
// Later calls return the cached result from any thread.
const WzAndroidPackageInfo& wzAndroidGetPackageInfo();

// File names of the native libraries currently loaded from this app's own install location
std::vector<std::string> wzAndroidLoadedOwnNativeLibraries();

// PackageManager.hasSystemFeature(name, version). Must be called on a thread attached to the JVM.
bool wzAndroidHasSystemFeature(const char *name, int version);

// Whether Vulkan should be the default renderer on this device (OpenGL ES otherwise). Decided from
// what the OS declares, without loading the Vulkan driver: Android 10+, Vulkan 1.1+, and a driver
// that passed a recent Vulkan conformance test suite (dEQP level). The backend's own device checks
// still apply when it starts, and falling back to OpenGL ES still works if Vulkan fails.
// The first call must happen on the main thread. The result is cached.
bool wzAndroidPreferVulkanByDefault();

// The platform's trusted CA certificates as one PEM bundle file (made at first use, in the cache folder), or nullptr
const char *wzAndroidSystemCABundleFile();

// Opens the system's file manager at the game's folder (the write dir, which
// platforms/android/.../WZ2100DocumentsProvider.java publishes). False if nothing handles that.
bool wzAndroidOpenGameDataInFilesApp();

// Whether the activity is stopped (in the background) and not being destroyed: SDL then gets no lifecycle events to
// pass on. False if unknown.
bool wzAndroidActivityStopped();

// Writes a line to logcat.
void wzAndroidLog(int androidLogPriority, const char *text);

// A foreground service that keeps the game running in the background for a while, during a network game
// (WZ2100NetworkGameService.java). Its notification counts down durationMs, and returns to the game when tapped. Main thread.
bool wzAndroidNetworkGameServiceStart(uint32_t durationMs, const char *channelName, const char *title, const char *text);
// False once the service was stopped, timed out, or failed to start
bool wzAndroidNetworkGameServiceActive();
void wzAndroidNetworkGameServiceStop();

// Whether the active network is metered: 1 if it is, 0 if not, -1 if Android can't tell (or there's no connection).
// Main thread.
int wzAndroidNetworkCost();

// The default network (WarzoneActivity.networkLink): -1 if not known yet, else its kind * 2, plus 1 if it's Wi-Fi
// with a weak signal (0 or 1 bar). Kinds: 0 none, 1 Wi-Fi, 2 mobile, 3 Ethernet, 4 other. `weakChangedMs`: the
// milliseconds since it became or stopped being weak Wi-Fi.
int wzAndroidNetworkLink(uint32_t &weakChangedMs);

// The device key for device attestation: an ECDSA P-384 key in Android Keystore, in secure hardware
// (WZ2100DeviceKey.java). Any thread (each call may block, generation for up to seconds).
// Creates the key `alias` (replacing any), with the attestation challenge. Returns its attestation certificate chain,
// leaf first, or nullopt if it couldn't be made in secure hardware.
nonstd::optional<std::vector<std::vector<uint8_t>>> wzAndroidDeviceKeyGenerate(const std::string &alias, const std::vector<uint8_t> &attestationChallenge);
// ECDSA over the SHA-384 of `message`, ASN.1 DER encoded
nonstd::optional<std::vector<uint8_t>> wzAndroidDeviceKeySign(const std::string &alias, const std::vector<uint8_t> &message);
bool wzAndroidDeviceKeyExists(const std::string &alias);
void wzAndroidDeviceKeyDelete(const std::string &alias);
// The installed versionCode (-1 if unknown), and Build.FINGERPRINT. Any thread.
int64_t wzAndroidAppVersionCode();
std::string wzAndroidBuildFingerprint();

// Holds or releases a Wi-Fi lock that turns Wi-Fi power saving off (WarzoneActivity.setWifiLowLatency)
void wzAndroidSetWifiLowLatency(bool enabled);

// Keeps the back gesture (an inward swipe from a side edge) from the game's view, or gives it back
// (WarzoneActivity.setBackGestureExcluded)
void wzAndroidSetBackGestureExcluded(bool excluded);

// Makes Back leave the app (to the home screen, the app in the background), or go to the game as Escape
// (WarzoneActivity.setBackLeavesApp)
void wzAndroidSetBackLeavesApp(bool leaves);

// A light vibration for a touch gesture, as the system's touch feedback setting allows
// (WarzoneActivity.hapticFeedback)
enum class WzAndroidHaptic
{
	LongPress,
	DragStart, ///< a finger that rested, then moved: a drag that isn't a pan (ex. a selection box, laying out a wall)
};
void wzAndroidHapticFeedback(WzAndroidHaptic kind);

// Installing the game's own updates (WZ2100Updater.java). Main thread.
// Whether the user allows the game to install apps ("Install unknown apps")
bool wzAndroidUpdaterCanInstall();
// Opens that setting for the game. False if it couldn't be opened.
bool wzAndroidUpdaterOpenPermissionSettings();
// After wzAndroidUpdaterOpenPermissionSettings(): 1 allowed, 0 the user came back to the game without allowing it, -1 not yet
int wzAndroidUpdaterPermissionResult();
// What an APK file is (from its manifest), or nullopt if it can't be read
struct WzAndroidApkArchiveInfo
{
	std::string packageName;
	int64_t versionCode = 0;
	std::string versionName;
};
nonstd::optional<WzAndroidApkArchiveInfo> wzAndroidUpdaterArchiveInfo(const std::string &path);
// Starts installing the APK at `path` (on a thread of its own). On success Android ends the game's process.
bool wzAndroidUpdaterInstall(const std::string &path, uint64_t size);
enum class WzAndroidInstallState
{
	Idle,
	Running,        ///< copying the APK, or Android is installing it
	WaitingForUser, ///< Android's confirmation is shown
	Done,           ///< finished (wzAndroidUpdaterTakeInstallStatus)
};
WzAndroidInstallState wzAndroidUpdaterInstallState();
// Once Done: PackageInstaller's status (PackageInstaller.STATUS_*) and its message. The state goes back to Idle.
int wzAndroidUpdaterTakeInstallStatus(std::string &message);

// The on-screen keyboard's height in pixels (WarzoneActivity.imeInsetBottom): 0 while hidden,
// -1 if Android can't tell (Android 10)
int wzAndroidImeInsetBottom();

// Asks for the permission to show notifications (Android 13+), unless the app has it. (Android no longer shows the
// request once the user has denied it twice.)
void wzAndroidRequestNotificationPermission();

// A replay opened from another app (WZ2100IncomingReplay.java), handed over once: its display name ("" if
// unknown) once copied to wzAndroidIncomingReplayDir() as incoming.wzrp, or "!notReplay", "!tooLarge" or
// "!unreadable".
nonstd::optional<std::string> wzAndroidTakeIncomingReplay();
std::string wzAndroidIncomingReplayDir();
// Deletes the copy
void wzAndroidFinishIncomingReplay();

// Why the app's previous process ended (ApplicationExitInfo, Android 11+), handed over once
struct WzAndroidExitInfo
{
	int reason = 0;				// ApplicationExitInfo.REASON_*
	int status = 0;				// the exit status, or the signal
	int importance = 0;			// ActivityManager.RunningAppProcessInfo.IMPORTANCE_* when it ended
	int64_t timestampMs = 0;	// ms since the epoch
	int64_t pssKb = 0;
	int64_t rssKb = 0;
	std::string description;
};
nonstd::optional<WzAndroidExitInfo> wzAndroidTakeLastExitInfo();
// For the log
const char *wzAndroidExitReasonName(int reason);

#endif // defined(__ANDROID__)
