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

#include "onlinefeatures.h"

#if defined(__ANDROID__)

#include "lib/framework/frame.h"
#include "lib/framework/wzandroid.h"

#include "campaignvideos.h"
#include "configuration.h"
#include "titleui/menu/menudialog.h"
#include "urlhelpers.h"

#include <atomic>
#include <vector>

// The privacy policy the prompt links to
static const char *ONLINE_FEATURES_PRIVACY_POLICY_URL = "https://wz2100.net/privacypolicy/";

// (Read from other threads: changed only on the main thread)
static std::atomic<OnlineFeaturesSetting> setting{OnlineFeaturesSetting::Default};
static std::string defaultFor;
static std::atomic<bool> defaultOn{true};
static bool noticeShown = false;
static std::vector<std::function<void ()>> whenEnabled;

static const char *settingName(OnlineFeaturesSetting value)
{
	switch (value)
	{
		case OnlineFeaturesSetting::On: return "on";
		case OnlineFeaturesSetting::Off: return "off";
		case OnlineFeaturesSetting::Default: break;
	}
	return "default";
}

void onlineFeaturesSetConfig(const OnlineFeaturesConfig &config)
{
	setting = (config.setting == "on") ? OnlineFeaturesSetting::On : (config.setting == "off") ? OnlineFeaturesSetting::Off : OnlineFeaturesSetting::Default;
	defaultFor = config.defaultFor;
	defaultOn = config.defaultOn;
	noticeShown = config.noticeShown;
}

OnlineFeaturesConfig onlineFeaturesConfig()
{
	OnlineFeaturesConfig config;
	config.setting = settingName(setting.load());
	config.defaultFor = defaultFor;
	config.defaultOn = defaultOn;
	config.noticeShown = noticeShown;
	return config;
}

// F-Droid's apps (the F-Droid app, F-Droid Basic, its privileged extension) are in its package namespace
static bool installedByFDroid(const std::string &installingPackage)
{
	return installingPackage.rfind("org.fdroid.", 0) == 0;
}

void onlineFeaturesInitialize()
{
	const WzAndroidPackageInfo &info = wzAndroidGetPackageInfo();
	const std::string installTime = (info.lastUpdateTime != 0) ? std::to_string(info.lastUpdateTime) : std::string();
	if (defaultFor.empty() || (!installTime.empty() && installTime != defaultFor))
	{
		defaultOn = !installedByFDroid(info.installingPackage);
		defaultFor = installTime;
		debug(LOG_INFO, "Online features: on by default: %s (installed by \"%s\")", (defaultOn.load()) ? "yes" : "no", info.installingPackage.c_str());
	}
	debug(LOG_INFO, "Online features: %s (setting: %s)", (onlineFeaturesEnabled()) ? "on" : "off", settingName(setting.load()));
}

bool onlineFeaturesEnabled()
{
	switch (setting.load())
	{
		case OnlineFeaturesSetting::On: return true;
		case OnlineFeaturesSetting::Off: return false;
		case OnlineFeaturesSetting::Default: break;
	}
	return defaultOn;
}

OnlineFeaturesSetting onlineFeaturesSetting()
{
	return setting;
}

bool onlineFeaturesDefaultOn()
{
	return defaultOn;
}

static void runWhenEnabled()
{
	auto handlers = std::move(whenEnabled);
	whenEnabled.clear();
	for (const auto &handler : handlers)
	{
		handler();
	}
}

void setOnlineFeaturesSetting(OnlineFeaturesSetting value)
{
	const bool wasEnabled = onlineFeaturesEnabled();
	setting = value;
	saveConfig();
	const bool enabled = onlineFeaturesEnabled();
	if (enabled && !wasEnabled)
	{
		runWhenEnabled();
	}
	else if (!enabled && wasEnabled)
	{
		const WzDownloadState state = campaignVideosDownloadStatus().state;
		if (state == WzDownloadState::Downloading || state == WzDownloadState::Retrying)
		{
			pauseCampaignVideosDownload();
		}
	}
}

void onlineFeaturesWhenEnabled(const std::function<void ()> &then)
{
	if (onlineFeaturesEnabled())
	{
		then();
		return;
	}
	whenEnabled.push_back(then);
}

static void showPrompt(const char *subtitle, const std::function<void ()> &then)
{
	MenuConfirmDialog dialog;
	dialog.icon = MenuIcon::Globe;
	dialog.title = WzString::fromUtf8(_("Turn on online features?"));
	dialog.subtitle = WzString::fromUtf8(subtitle);
	dialog.message = WzString::fromUtf8(_("Game updates, multiplayer, and downloading videos and maps need them."));
	dialog.note = WzString::fromUtf8(_("This connects to services run by the Warzone 2100 Project."));
	dialog.linkLabel = _("Privacy policy");
	dialog.onLink = []() {
		openURLInBrowser(ONLINE_FEATURES_PRIVACY_POLICY_URL);
	};
	dialog.confirmLabel = _("Enable");
	dialog.cancelLabel = _("Not now");
	// (a consent question: neither button has the focus at first)
	dialog.focusNothing = true;
	dialog.onConfirm = [then]() {
		setOnlineFeaturesSetting(OnlineFeaturesSetting::On);
		if (then)
		{
			then();
		}
	};
	menuShowConfirmDialog(dialog);
}

void onlineFeaturesRequireThen(const std::function<void ()> &then)
{
	if (onlineFeaturesEnabled())
	{
		then();
		return;
	}
	showPrompt(_("Needed for what you chose"), then);
}

void showOnlineFeaturesNotice()
{
	if (onlineFeaturesEnabled() || noticeShown)
	{
		return;
	}
	// ("Not now" leaves the setting at Default)
	noticeShown = true;
	saveConfig();
	showPrompt(_("Off until you turn them on"), nullptr);
}

#endif
