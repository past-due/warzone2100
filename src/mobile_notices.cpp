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

#include "mobile_notices.h"

#include "lib/framework/frame.h"
#include "lib/framework/wzapp.h"
#if defined(__ANDROID__)
#include "lib/framework/wzandroid.h"
#endif
#include "lib/gamelib/gtime.h"
#include "lib/netplay/netplay.h"
#include "lib/netplay/netreplay.h"

#include "app_lifecycle.h"
#include "frontend.h"
#include "loadsave.h"
#include "main.h"
#include "notifications.h"

void showBackgroundingNetworkGameNotice()
{
#if defined(__ANDROID__)
	// In a network game the other players' games can't go on without this player's messages. Leaving the app
	// (switching to another one, or the home screen) suspends a host's game, so the others wait. A player's game keeps
	// going for a while, and the player leaves the game after that (see app_lifecycle.cpp). Android gives no chance to
	// warn at that moment, so say it when the game starts.
	if (!NetPlay.bComms || NETisReplay())
	{
		return;
	}
	WZ_Notification notification;
	notification.duration = 0;
	notification.contentTitle = _("Stay in the game");
	if (NetPlay.isHost)
	{
		notification.contentText = _("While Warzone 2100 is in the background, it can't keep up with this game: the other players' games wait for you, and you may be disconnected.");
	}
	else
	{
		notification.contentText = astringf(_("If you switch away from Warzone 2100, come back within %u seconds to stay in this game. After that, you leave it, so the other players' games don't wait for you."), NETWORK_GAME_BACKGROUND_GRACE_SECONDS);
		// For the notification that counts down the time
		wzAndroidRequestNotificationPermission();
	}
	notification.displayOptions = WZ_Notification_Display_Options::makeIgnorable("android_backgrounding_network_game", 1);
	addNotification(notification, WZ_Notification_Trigger(GAME_TICKS_PER_SEC * 1));
#endif
}

void showLeftNetworkGameNotice()
{
	WZ_Notification notification;
	notification.duration = 0;
	notification.contentTitle = _("You left the game");
	notification.contentText = _("You left the network game while Warzone 2100 was in the background, so the other players' games wouldn't wait for you.");
	notification.tag = "leftNetworkGameInBackground";
	addNotification(notification, WZ_Notification_Trigger::Immediate());
}

void showClosedInBackgroundNotice()
{
	if (!takeClosedInBackgroundAfterSave() || !findLastSave())
	{
		return;
	}
	WZ_Notification notification;
	notification.duration = 0;
	notification.contentTitle = _("Your game was saved");
	switch (lastRunEnd())
	{
		case LastRunEnd::LowMemory:
			notification.contentText = _("Android closed Warzone 2100 in the background to free up memory. Continue picks up where you left off.");
			break;
		case LastRunEnd::ByPlayer:
			notification.contentText = _("Continue picks up where you left off.");
			break;
		case LastRunEnd::Unknown:
			notification.contentText = _("Warzone 2100 closed while it was in the background. Continue picks up where you left off.");
			break;
	}
	notification.action = WZ_Notification_Action(_("Continue"), [](const WZ_Notification &) {
		wzAsyncExecOnMainThread([]() {
			if (GetGameMode() == GS_TITLE_SCREEN && findLastSave())
			{
				frontendContinueLastSave();
			}
		});
	});
	notification.tag = "closedInBackground";
	addNotification(notification, WZ_Notification_Trigger::Immediate());
}
