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

#include "incomingreplay.h"

#if defined(__ANDROID__)

#include "lib/framework/frame.h"
#include "lib/framework/physfs_ext.h"
#include "lib/framework/wzandroid.h"
#include "lib/framework/wzapp.h"
#include "lib/netplay/netreplay.h"

#include "frontend.h"
#include "main.h"
#include "notifications.h"
#include "titleui/library/librarybrowser.h"
#include "titleui/library/librarytitleui.h"
#include "titleui/mainmenu.h"
#include "titleui/titleui.h"

#include <nlohmann/json.hpp>

#define INCOMING_REPLAY_MOUNT_POINT "incoming-replay"
#define INCOMING_REPLAY_FILE INCOMING_REPLAY_MOUNT_POINT "/incoming.wzrp"

static bool atMainMenuOrLibrary()
{
	return GetGameMode() == GS_TITLE_SCREEN
		&& (std::dynamic_pointer_cast<WzMainMenuTitleUI>(wzTitleUICurrent) != nullptr
			|| std::dynamic_pointer_cast<WzLibraryTitleUI>(wzTitleUICurrent) != nullptr);
}

static void showFailure(const char *text)
{
	WZ_Notification notification;
	notification.duration = 0;
	notification.contentTitle = _("Couldn't add the replay");
	notification.contentText = text;
	notification.tag = "incomingReplay";
	addNotification(notification, WZ_Notification_Trigger::Immediate());
}

static void showAdded(const std::string &name, const std::string &physfsPath)
{
	WZ_Notification notification;
	notification.duration = 0;
	notification.contentTitle = _("Replay added");
	notification.contentText = astringf(_("\"%s\" is now in Replays."), name.c_str());
	notification.action = WZ_Notification_Action(_("Watch"), [physfsPath](const WZ_Notification &) {
		wzAsyncExecOnMainThread([physfsPath]() {
			if (atMainMenuOrLibrary() && PHYSFS_exists(physfsPath.c_str()))
			{
				frontendLoadReplay(physfsPath);
			}
		});
	});
	notification.tag = "incomingReplay";
	addNotification(notification, WZ_Notification_Trigger::Immediate());
}

// The file name to keep the replay under: `displayName` without ".wzrp", with only letters, digits, non-ASCII
// characters and a few punctuation marks
static std::string replayName(const std::string &displayName)
{
	std::string name = displayName;
	const std::string extension = ".wzrp";
	if (name.size() > extension.size()
		&& strcasecmp(name.c_str() + name.size() - extension.size(), extension.c_str()) == 0)
	{
		name.resize(name.size() - extension.size());
	}
	std::string result;
	for (unsigned char c : name)
	{
		if (c == ' ' && !result.empty() && result.back() == ' ')
		{
			continue;
		}
		if (c >= 0x80 || isalnum(c) || strchr(" -_.()[]+", c) != nullptr)
		{
			result += static_cast<char>(c);
		}
	}
	// (whole UTF-8 sequences only)
	const size_t maxLength = 80;
	if (result.size() > maxLength)
	{
		size_t end = maxLength;
		while (end > 0 && (static_cast<unsigned char>(result[end]) & 0xC0) == 0x80)
		{
			--end;
		}
		result.resize(end);
	}
	while (!result.empty() && (result.front() == '.' || result.front() == ' '))
	{
		result.erase(0, 1);
	}
	while (!result.empty() && result.back() == ' ')
	{
		result.pop_back();
	}
	return result.empty() ? std::string("replay") : result;
}

static bool copyFile(const char *from, const std::string &to)
{
	PHYSFS_file *in = PHYSFS_openRead(from);
	if (in == nullptr)
	{
		return false;
	}
	PHYSFS_file *out = PHYSFS_openWrite(to.c_str());
	bool ok = (out != nullptr);
	char buffer[64 * 1024];
	while (ok)
	{
		PHYSFS_sint64 read = WZ_PHYSFS_readBytes(in, buffer, sizeof(buffer));
		if (read <= 0)
		{
			ok = (read == 0);
			break;
		}
		ok = WZ_PHYSFS_writeBytes(out, buffer, static_cast<PHYSFS_uint32>(read)) == read;
	}
	PHYSFS_close(in);
	if (out != nullptr && PHYSFS_close(out) == 0)
	{
		ok = false;
	}
	if (!ok && out != nullptr)
	{
		PHYSFS_delete(to.c_str());
	}
	return ok;
}

// Adds the copy in the app's cache to the replays. Returns the replay's PhysFS path, or "" and `error`.
static std::string addReplay(const std::string &displayName, const char *&error)
{
	const std::string dir = wzAndroidIncomingReplayDir();
	if (dir.empty() || WZ_PHYSFS_mount(dir.c_str(), INCOMING_REPLAY_MOUNT_POINT, 0) == 0)
	{
		debug(LOG_ERROR, "Can't read the opened replay: %s", WZ_PHYSFS_getLastError());
		error = _("The file couldn't be read.");
		return std::string();
	}
	std::string path;
	nlohmann::json settings;
	if (!NETreplayLoadSettingsPreamble(INCOMING_REPLAY_FILE, settings))
	{
		error = _("This file isn't a Warzone 2100 replay.");
	}
	else
	{
		bool multiplayer = true;
		auto gameOptions = settings.find("gameOptions");
		if (gameOptions != settings.end() && gameOptions->is_object())
		{
			auto comms = gameOptions->find("netplay.bComms");
			if (comms != gameOptions->end() && comms->is_boolean())
			{
				multiplayer = comms->get<bool>();
			}
		}
		const std::string folder = astringf("%s%s/", ReplayPath, multiplayer ? "multiplay" : "skirmish");
		const std::string name = replayName(displayName);
		path = folder + name + ".wzrp";
		for (int i = 2; PHYSFS_exists(path.c_str()) && i < 100; ++i)
		{
			path = astringf("%s%s (%d).wzrp", folder.c_str(), name.c_str(), i);
		}
		if (PHYSFS_exists(path.c_str()) || !copyFile(INCOMING_REPLAY_FILE, path))
		{
			debug(LOG_ERROR, "Can't add the opened replay as %s: %s", path.c_str(), WZ_PHYSFS_getLastError());
			error = _("It couldn't be saved on this device.");
			path.clear();
		}
	}
	if (WZ_PHYSFS_unmount(dir.c_str()) == 0)
	{
		debug(LOG_WARNING, "Can't unmount %s: %s", dir.c_str(), WZ_PHYSFS_getLastError());
	}
	return path;
}

void incomingReplayCheck()
{
	if (!atMainMenuOrLibrary())
	{
		return;
	}
	auto incoming = wzAndroidTakeIncomingReplay();
	if (!incoming.has_value())
	{
		return;
	}
	const std::string &value = incoming.value();
	if (value == "!notReplay")
	{
		showFailure(_("This file isn't a Warzone 2100 replay."));
		return;
	}
	if (value == "!tooLarge")
	{
		showFailure(_("The file is too large."));
		return;
	}
	if (!value.empty() && value.front() == '!')
	{
		showFailure(_("The file couldn't be read."));
		return;
	}
	const char *error = nullptr;
	const std::string path = addReplay(value, error);
	wzAndroidFinishIncomingReplay();
	if (path.empty())
	{
		showFailure(error);
		return;
	}
	debug(LOG_INFO, "Added a replay opened from another app: %s", path.c_str());
	std::string name = path.substr(path.find_last_of('/') + 1);
	name.resize(name.size() - strlen(".wzrp"));
	showAdded(name, path);
	if (auto library = std::dynamic_pointer_cast<WzLibraryTitleUI>(wzTitleUICurrent))
	{
		if (auto browser = library->getBrowser())
		{
			browser->reload();
		}
	}
}

#else

void incomingReplayCheck()
{
}

#endif // defined(__ANDROID__)
