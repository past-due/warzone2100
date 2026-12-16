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

#include <nlohmann/json.hpp> // (before WZ includes)

#include "updatemanager_android.h"

#if defined(__ANDROID__)

#include "lib/framework/frame.h"
#include "lib/framework/wzandroid.h"
#include "lib/framework/wzapp.h"
#include "lib/gamelib/gtime.h"
#include "platforms/android/src/androidupdate.h"

#include "campaignvideos.h"
#include "configuration.h"
#include "main.h"
#include "notifications.h"
#include "titleui/mainmenu.h"
#include "titleui/menu/menudialog.h"
#include "urlhelpers.h"
#include "downloads/downloadmanager.h"
#include "downloads/downloads.h"

#include <physfs.h>

#include <chrono>
#include <cinttypes>
#include <cstdlib>

#define ANDROID_UPDATE_DOWNLOAD_ID "android-update"
#define ANDROID_UPDATE_FILENAME "cache/android-update.apk"
#define ANDROID_UPDATER_NOTIFICATION_TAG "androidUpdater"

// Some room is left over beyond the APK (twice: downloaded, and its copy in Android's install session)
static constexpr uint64_t ANDROID_UPDATE_SPARE_SPACE = 64 * 1024 * 1024;

// PackageInstaller.STATUS_*
enum AndroidInstallStatus
{
	INSTALL_STATUS_SUCCESS = 0,
	INSTALL_STATUS_FAILURE = 1,
	INSTALL_STATUS_FAILURE_BLOCKED = 2,
	INSTALL_STATUS_FAILURE_ABORTED = 3,
	INSTALL_STATUS_FAILURE_INVALID = 4,
	INSTALL_STATUS_FAILURE_CONFLICT = 5,
	INSTALL_STATUS_FAILURE_STORAGE = 6,
	INSTALL_STATUS_FAILURE_INCOMPATIBLE = 7,
	INSTALL_STATUS_FAILURE_TIMEOUT = 8,
};

struct OfferedRelease
{
	std::string version;
	std::string updateLink;
	std::string releaseNotes;
	AndroidUpdateApk apk;
};

enum class UpdaterStep
{
	Idle,
	WaitingForPermission,
	Installing,
};

static AndroidUpdaterConfig updaterConfig;
static nonstd::optional<OfferedRelease> offeredRelease;
static UpdaterStep step = UpdaterStep::Idle;
static bool initialized = false;
static bool offerInstallAtMainMenu = false;
static std::chrono::steady_clock::time_point nextPoll;

void androidUpdaterSetConfig(const AndroidUpdaterConfig &config)
{
	updaterConfig = config;
}

AndroidUpdaterConfig androidUpdaterConfig()
{
	return updaterConfig;
}

// MARK: - Offering a release

AndroidUpdateOffer androidUpdateOffer(const nlohmann::json &release, const std::string &version, const std::string &updateLink, bool validData)
{
	AndroidUpdateOffer offer;
	if (!validData)
	{
		return offer;
	}
	const WzAndroidPackageInfo &package = wzAndroidGetPackageInfo();
	AndroidInstalledApp app;
	app.applicationId = package.packageName;
	app.versionCode = wzAndroidAppVersionCode();
	app.sdkLevel = package.deviceApiLevel;
	const AndroidUpdateChoice choice = androidUpdateChoice(release, app);
	switch (choice.outcome)
	{
		case AndroidUpdateChoice::Outcome::Update:
		{
			const AndroidUpdater updater = androidUpdaterFor(package.installingPackage);
			debug(LOG_INFO, "Android update: versionCode %" PRIi64 " (%s), installed by \"%s\"", choice.apk.versionCode, choice.apk.variant.c_str(), package.installingPackage.c_str());
			if (updater.store)
			{
				offer.kind = AndroidUpdateOffer::Kind::Store;
				offer.storeName = updater.storeName;
				break;
			}
			offer.kind = AndroidUpdateOffer::Kind::Updater;
			offer.size = choice.apk.size;
			const auto downloaded = WzDownloadManager::instance().installedFile(ANDROID_UPDATE_DOWNLOAD_ID);
			offer.downloaded = downloaded.has_value() && downloaded->sha256 == choice.apk.sha256;
			offeredRelease = OfferedRelease{version, updateLink, choice.releaseNotes, choice.apk};
			break;
		}
		case AndroidUpdateChoice::Outcome::NeedsNewerAndroid:
			offer.extraText = astringf(_("This version needs %s or later."), androidVersionName(choice.minSdk).c_str());
			break;
		case AndroidUpdateChoice::Outcome::NotNewer:
			debug(LOG_WARNING, "Android update: the release's APK isn't newer than the installed app (versionCode %" PRIi64 ")", app.versionCode);
			break;
		default:
			break;
	}
	return offer;
}

// MARK: - Notices

static void showNotice(const std::string &title, const std::string &text, bool stays, const WZ_Notification_Action &action = WZ_Notification_Action())
{
	cancelOrDismissNotificationsWithTag(ANDROID_UPDATER_NOTIFICATION_TAG);
	WZ_Notification notification;
	notification.duration = (stays) ? 0 : GAME_TICKS_PER_SEC * 8;
	notification.contentTitle = title;
	notification.contentText = text;
	notification.largeIcon = WZ_Notification_Image("images/warzone2100.png");
	notification.tag = ANDROID_UPDATER_NOTIFICATION_TAG;
	notification.action = action;
	addNotification(notification, WZ_Notification_Trigger::Immediate());
}

static WZ_Notification_Action tryAgainAction()
{
	return WZ_Notification_Action(_("Try Again"), [](const WZ_Notification&) {
		wzAsyncExecOnMainThread([] { androidUpdaterStart(); });
	});
}

static WZ_Notification_Action downloadPageAction()
{
	if (!offeredRelease.has_value() || offeredRelease->updateLink.empty())
	{
		return WZ_Notification_Action();
	}
	const std::string link = offeredRelease->updateLink;
	return WZ_Notification_Action(_("Download Page"), [link](const WZ_Notification&) {
		wzAsyncExecOnMainThread([link] { openURLInBrowser(link.c_str()); });
	});
}

// MARK: - The downloaded APK

static nonstd::optional<std::string> downloadedPath()
{
	const auto file = WzDownloadManager::instance().installedFile(ANDROID_UPDATE_DOWNLOAD_ID);
	if (!file.has_value())
	{
		return nonstd::nullopt;
	}
	return downloadsContentDir() + file->path;
}

// The downloaded APK, if it updates the installed app (the same package, a higher versionCode). (Read once per file:
// the main menu asks every second.)
static nonstd::optional<WzAndroidApkArchiveInfo> readyUpdate()
{
	static std::string readSha256;
	static nonstd::optional<WzAndroidApkArchiveInfo> readInfo;
	const auto file = WzDownloadManager::instance().installedFile(ANDROID_UPDATE_DOWNLOAD_ID);
	if (!file.has_value())
	{
		readSha256.clear();
		return nonstd::nullopt;
	}
	if (file->sha256 == readSha256)
	{
		return readInfo;
	}
	readSha256 = file->sha256;
	readInfo = wzAndroidUpdaterArchiveInfo(downloadsContentDir() + file->path);
	if (!readInfo.has_value())
	{
		debug(LOG_WARNING, "Android update: can't read the downloaded APK");
	}
	else if (readInfo->packageName != wzAndroidGetPackageInfo().packageName || readInfo->versionCode <= wzAndroidAppVersionCode())
	{
		debug(LOG_INFO, "Android update: the downloaded APK (%s, versionCode %" PRIi64 ") doesn't update this app", readInfo->packageName.c_str(), readInfo->versionCode);
		readInfo = nonstd::nullopt;
	}
	return readInfo;
}

// The installed app's versionName (from its APK), or empty
static const std::string &installedVersionName()
{
	static nonstd::optional<std::string> name;
	if (!name.has_value())
	{
		const auto info = wzAndroidUpdaterArchiveInfo(wzAndroidGetPackageInfo().sourceDir);
		name = (info.has_value()) ? info->versionName : std::string();
	}
	return name.value();
}

static void removeDownloadedUpdate()
{
	auto &manager = WzDownloadManager::instance();
	if (manager.installedFile(ANDROID_UPDATE_DOWNLOAD_ID).has_value())
	{
		manager.removeInstalledFile(ANDROID_UPDATE_DOWNLOAD_ID);
	}
	else if (manager.fileExists(ANDROID_UPDATE_FILENAME))
	{
		PHYSFS_delete(ANDROID_UPDATE_FILENAME);
	}
}

static uint64_t downloadedSize()
{
	const auto file = WzDownloadManager::instance().installedFile(ANDROID_UPDATE_DOWNLOAD_ID);
	return (file.has_value()) ? file->size : 0;
}

// MARK: - Installing

static void clearInstallingMarker()
{
	if (!updaterConfig.installing.empty())
	{
		updaterConfig.installing.clear();
		saveConfig();
	}
}

static void install(const WzAndroidApkArchiveInfo &info)
{
	const auto path = downloadedPath();
	if (!path.has_value() || step != UpdaterStep::Idle)
	{
		return;
	}
	updaterConfig.installing = std::to_string(info.versionCode) + " " + info.versionName;
	saveConfig();
	if (!wzAndroidUpdaterInstall(path.value(), downloadedSize()))
	{
		clearInstallingMarker();
		showNotice(_("The update wasn't installed"), _("Android couldn't start installing it."), true, tryAgainAction());
		return;
	}
	debug(LOG_INFO, "Android update: installing versionCode %" PRIi64, info.versionCode);
	step = UpdaterStep::Installing;
	showNotice(_("Installing the update"), _("The game closes when Android installs it."), true);
}

static void offerInstall(const WzAndroidApkArchiveInfo &info)
{
	offerInstallAtMainMenu = false;
	const auto freeSpace = WzDownloadManager::instance().freeSpace();
	const uint64_t needed = downloadedSize() + ANDROID_UPDATE_SPARE_SPACE;
	if (freeSpace.has_value() && freeSpace.value() < needed)
	{
		// TRANSLATORS: %s: a size (ex. "450 MB")
		showNotice(_("The update can't be installed yet"), astringf(_("Installing it needs %s of free storage space."), formatDownloadSize(needed).c_str()), true, tryAgainAction());
		return;
	}
	MenuConfirmDialog dialog;
	dialog.icon = MenuIcon::Refresh;
	dialog.title = WzString::fromUtf8(_("Ready to update"));
	// TRANSLATORS: %s: the version (ex. "4.7.0")
	dialog.subtitle = WzString::fromUtf8(astringf(_("Warzone 2100 %s · downloaded and checked"), info.versionName.c_str()));
	dialog.note = WzString::fromUtf8(_("The game closes while Android installs the update. Open it again afterward."));
	dialog.noteStyle = MenuConfirmDialog::NoteStyle::Callout;
	dialog.confirmLabel = WzString::fromUtf8(_("Close and update"));
	dialog.cancelLabel = WzString::fromUtf8(_("Later"));
	dialog.onConfirm = [info] { install(info); };
	menuShowConfirmDialog(dialog);
}

static void handleInstallDone()
{
	std::string message;
	const int status = wzAndroidUpdaterTakeInstallStatus(message);
	step = UpdaterStep::Idle;
	clearInstallingMarker();
	cancelOrDismissNotificationsWithTag(ANDROID_UPDATER_NOTIFICATION_TAG);
	debug((status == INSTALL_STATUS_SUCCESS || status == INSTALL_STATUS_FAILURE_ABORTED) ? LOG_INFO : LOG_ERROR, "Android update: install status %d: %s", status, message.c_str());
	const std::string title = _("The update wasn't installed");
	switch (status)
	{
		case INSTALL_STATUS_SUCCESS:
			// (Android normally ends the game's process first)
			showNotice(_("Update installed"), _("Open the game again to use the new version."), true);
			break;
		case INSTALL_STATUS_FAILURE_ABORTED:
			showNotice(title, _("The installation was canceled."), true, tryAgainAction());
			break;
		case INSTALL_STATUS_FAILURE_INCOMPATIBLE:
			removeDownloadedUpdate();
			showNotice(title, _("Android won't install it over this copy of the game, because they're signed differently (ex. this copy came from somewhere else). Get updates where you got the game."), true);
			break;
		case INSTALL_STATUS_FAILURE_STORAGE:
			showNotice(title, _("There isn't enough storage space to install it."), true, tryAgainAction());
			break;
		case INSTALL_STATUS_FAILURE_INVALID:
			removeDownloadedUpdate();
			showNotice(title, _("Android found the update file invalid, so it was deleted."), true, downloadPageAction());
			break;
		case INSTALL_STATUS_FAILURE_BLOCKED:
			showNotice(title, _("Android blocked the installation."), true, downloadPageAction());
			break;
		case INSTALL_STATUS_FAILURE_CONFLICT:
			showNotice(title, _("It conflicts with an app that's already installed."), true);
			break;
		case INSTALL_STATUS_FAILURE_TIMEOUT:
			showNotice(title, _("The installation timed out."), true, tryAgainAction());
			break;
		default:
			showNotice(title, _("Android couldn't install it."), true, tryAgainAction());
			break;
	}
}

// MARK: - Downloading

static void startDownload()
{
	if (!offeredRelease.has_value())
	{
		return;
	}
	const AndroidUpdateApk &apk = offeredRelease->apk;
	auto &manager = WzDownloadManager::instance();
	const auto freeSpace = manager.freeSpace();
	const uint64_t needed = apk.size * 2 + ANDROID_UPDATE_SPARE_SPACE;
	if (freeSpace.has_value() && freeSpace.value() < needed)
	{
		// TRANSLATORS: %1$s: the free space needed, %2$s: the update's size (ex. "900 MB", "432 MB")
		showNotice(_("Not enough storage space"), astringf(_("The update needs %1$s of free storage space: %2$s to download it, and as much again to install it."), formatDownloadSize(needed).c_str(), formatDownloadSize(apk.size).c_str()), true, tryAgainAction());
		return;
	}
	// A file from an earlier update
	removeDownloadedUpdate();
	PHYSFS_mkdir("cache");

	WzDownloadRequest request;
	request.id = ANDROID_UPDATE_DOWNLOAD_ID;
	request.urls = apk.urls;
	request.sha256 = apk.sha256;
	request.size = apk.size;
	request.destinationPath = ANDROID_UPDATE_FILENAME;
	request.title = _("Warzone 2100 update");
	request.networkPolicy = WzDownloadNetworkPolicy::Any;
	if (!manager.start(request))
	{
		showNotice(_("The update couldn't be downloaded"), _("The download couldn't start."), true, tryAgainAction());
		return;
	}
	debug(LOG_INFO, "Android update: downloading versionCode %" PRIi64 " (%" PRIu64 " bytes)", apk.versionCode, apk.size);
	// TRANSLATORS: %1$s: the version, %2$s: its size (ex. "432 MB")
	showNotice(_("Downloading the update"), astringf(_("Warzone 2100 %1$s (%2$s) downloads while the game is open. It's installed from the main menu when it's ready."), offeredRelease->version.c_str(), formatDownloadSize(apk.size).c_str()), false);
}

static void downloadFailed(const WzDownloadStatus &status)
{
	std::string text;
	switch (status.failure)
	{
		case WzDownloadFailure::Network: text = _("The connection was lost."); break;
		case WzDownloadFailure::Server: text = _("The server didn't send it."); break;
		case WzDownloadFailure::Verification: text = _("The download didn't match the update data, so it was deleted."); break;
		case WzDownloadFailure::Storage: text = _("It couldn't be saved (ex. there isn't enough storage space)."); break;
		default: text = _("The download couldn't start."); break;
	}
	showNotice(_("The update couldn't be downloaded"), text, true, tryAgainAction());
}

static void downloaded()
{
	const auto ready = readyUpdate();
	if (!ready.has_value())
	{
		removeDownloadedUpdate();
		showNotice(_("The update couldn't be used"), _("The downloaded file doesn't update this copy of the game, so it was deleted."), true, downloadPageAction());
		return;
	}
	if (mainMenuAtTop())
	{
		cancelOrDismissNotificationsWithTag(ANDROID_UPDATER_NOTIFICATION_TAG);
		offerInstall(ready.value());
		return;
	}
	offerInstallAtMainMenu = true;
	// TRANSLATORS: %s: the version (ex. "4.7.0")
	showNotice(_("The update is ready"), astringf(_("Warzone 2100 %s is downloaded. It's installed from the main menu."), ready->versionName.c_str()), false);
}

static void requestPermissionThenDownload()
{
	if (wzAndroidUpdaterCanInstall())
	{
		startDownload();
		return;
	}
	if (!wzAndroidUpdaterOpenPermissionSettings())
	{
		showNotice(_("The game can't update itself"), _("Android's setting to allow it to install apps couldn't be opened."), true, downloadPageAction());
		return;
	}
	step = UpdaterStep::WaitingForPermission;
}

// MARK: - The updater

static void initialize()
{
	initialized = true;
	auto &manager = WzDownloadManager::instance();
	manager.addObserver([](const std::string &id, const WzDownloadStatus &status) {
		if (id != ANDROID_UPDATE_DOWNLOAD_ID)
		{
			return;
		}
		if (status.state == WzDownloadState::Installed)
		{
			downloaded();
		}
		else if (status.state == WzDownloadState::Failed)
		{
			downloadFailed(status);
		}
	});

	// After an update Android installed (the process ended), or one that didn't happen
	if (!updaterConfig.installing.empty())
	{
		const size_t separator = updaterConfig.installing.find(' ');
		const int64_t versionCode = std::strtoll(updaterConfig.installing.c_str(), nullptr, 10);
		const std::string versionName = (separator != std::string::npos) ? updaterConfig.installing.substr(separator + 1) : std::string();
		if (versionCode > 0 && wzAndroidAppVersionCode() >= versionCode)
		{
			// TRANSLATORS: %s: the version (ex. "4.7.0")
			showNotice(_("Updated"), astringf(_("Warzone 2100 is now version %s."), versionName.c_str()), false);
		}
		clearInstallingMarker();
	}
	// A file that's no longer of use (ex. the update is installed)
	if ((manager.installedFile(ANDROID_UPDATE_DOWNLOAD_ID).has_value() && !readyUpdate().has_value())
		|| (!manager.installedFile(ANDROID_UPDATE_DOWNLOAD_ID).has_value() && manager.fileExists(ANDROID_UPDATE_FILENAME)))
	{
		removeDownloadedUpdate();
	}
}

void androidUpdaterStart()
{
	if (step != UpdaterStep::Idle || !WzDownloadManager::instance().initialized())
	{
		if (step == UpdaterStep::WaitingForPermission)
		{
			requestPermissionThenDownload();
		}
		return;
	}
	if (!initialized)
	{
		initialize();
	}
	const auto ready = readyUpdate();
	if (ready.has_value())
	{
		if (GetGameMode() == GS_TITLE_SCREEN)
		{
			offerInstall(ready.value());
		}
		else
		{
			offerInstallAtMainMenu = true;
			showNotice(_("The update is ready"), _("It's installed from the main menu."), false);
		}
		return;
	}
	if (!offeredRelease.has_value())
	{
		return;
	}
	const WzDownloadStatus status = WzDownloadManager::instance().status(ANDROID_UPDATE_DOWNLOAD_ID);
	if (status.heldOnMeteredNetwork)
	{
		WzDownloadManager::instance().startOnMeteredNetwork(ANDROID_UPDATE_DOWNLOAD_ID);
	}
	switch (status.state)
	{
		case WzDownloadState::Downloading:
		case WzDownloadState::WaitingForNetwork:
		case WzDownloadState::Retrying:
		case WzDownloadState::Verifying:
			showNotice(_("Downloading the update"), _("It's installed from the main menu when it's ready."), false);
			return;
		default:
			break;
	}
	MenuConfirmDialog dialog;
	dialog.icon = MenuIcon::Download;
	dialog.title = WzString::fromUtf8(_("Update available"));
	const std::string size = formatDownloadSize(offeredRelease->apk.size);
	const std::string &installed = installedVersionName();
	// TRANSLATORS: %1$s: the installed version, %2$s: the new version, %3$s: its size (ex. "4.6.1 → 4.7.0 · 432 MB")
	dialog.subtitle = WzString::fromUtf8((installed.empty()) ? astringf(_("Warzone 2100 %1$s · %2$s"), offeredRelease->version.c_str(), size.c_str())
		: astringf(_("%1$s → %2$s · %3$s"), installed.c_str(), offeredRelease->version.c_str(), size.c_str()));
	dialog.message = WzString::fromUtf8(_("Your saves, settings and profiles stay."));
	if (!wzAndroidUpdaterCanInstall())
	{
		dialog.note = WzString::fromUtf8(_("Android asks once to allow Warzone 2100 to install apps."));
	}
	if (!offeredRelease->releaseNotes.empty())
	{
		const std::string releaseNotes = offeredRelease->releaseNotes;
		dialog.linkLabel = WzString::fromUtf8(_("Release notes"));
		dialog.onLink = [releaseNotes] { openURLInBrowser(releaseNotes.c_str()); };
	}
	dialog.confirmLabel = WzString::fromUtf8(_("Download"));
	dialog.cancelLabel = WzString::fromUtf8(_("Not now"));
	dialog.onConfirm = [] { requestPermissionThenDownload(); };
	menuShowConfirmDialog(dialog);
}

AndroidUpdaterStatus androidUpdaterStatus()
{
	AndroidUpdaterStatus status;
	auto &manager = WzDownloadManager::instance();
	if (!initialized || step == UpdaterStep::Installing || !manager.initialized())
	{
		return status;
	}
	const auto ready = readyUpdate();
	if (ready.has_value())
	{
		status.kind = AndroidUpdaterStatus::Kind::Ready;
		status.version = ready->versionName;
		return status;
	}
	if (!offeredRelease.has_value())
	{
		return status;
	}
	status.version = offeredRelease->version;
	const WzDownloadStatus download = manager.status(ANDROID_UPDATE_DOWNLOAD_ID);
	switch (download.state)
	{
		case WzDownloadState::Downloading:
		case WzDownloadState::Verifying:
		case WzDownloadState::WaitingForNetwork:
		case WzDownloadState::Retrying:
			status.kind = AndroidUpdaterStatus::Kind::Downloading;
			status.bytesDone = download.bytesDone;
			status.bytesTotal = (download.bytesTotal > 0) ? download.bytesTotal : offeredRelease->apk.size;
			status.waiting = download.state == WzDownloadState::WaitingForNetwork || download.state == WzDownloadState::Retrying;
			break;
		default:
			status.kind = AndroidUpdaterStatus::Kind::Available;
			break;
	}
	return status;
}

void androidUpdaterUpdate()
{
	if (!initialized)
	{
		if (!WzDownloadManager::instance().initialized())
		{
			return;
		}
		initialize();
	}
	if (step == UpdaterStep::Idle)
	{
		if (offerInstallAtMainMenu && mainMenuAtTop())
		{
			offerInstallAtMainMenu = false;
			const auto ready = readyUpdate();
			if (ready.has_value())
			{
				cancelOrDismissNotificationsWithTag(ANDROID_UPDATER_NOTIFICATION_TAG);
				offerInstall(ready.value());
			}
		}
		return;
	}
	const auto now = std::chrono::steady_clock::now();
	if (now < nextPoll)
	{
		return;
	}
	nextPoll = now + std::chrono::milliseconds(250);
	switch (step)
	{
		case UpdaterStep::WaitingForPermission:
			switch (wzAndroidUpdaterPermissionResult())
			{
				case 1:
					step = UpdaterStep::Idle;
					startDownload();
					break;
				case 0:
					step = UpdaterStep::Idle;
					showNotice(_("The game can't update itself"), _("To update it here, allow Warzone 2100 to install apps in Android's settings. Or get the update from the download page."), true, downloadPageAction());
					break;
				default:
					break;
			}
			break;
		case UpdaterStep::Installing:
			if (wzAndroidUpdaterInstallState() == WzAndroidInstallState::Done)
			{
				handleInstallDone();
			}
			break;
		default:
			break;
	}
}

#endif
