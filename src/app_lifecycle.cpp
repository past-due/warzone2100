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

#include "app_lifecycle.h"

#include "lib/framework/frame.h"
#include "lib/framework/file.h"
#include "lib/framework/resource_loading_controller.h"
#include "lib/framework/wzapp.h"
#include "lib/framework/wzapp_lifecycle.h"
#include "lib/netplay/netplay.h"
#include "lib/netplay/netreplay.h"
#include "lib/sequence/sequence.h"
#include "lib/sound/audio.h"

#if defined(__ANDROID__)
#include "lib/framework/wzandroid.h"
#endif

#include "configuration.h"
#include "ingameop.h"
#include "keybind.h"
#include "loadsave.h"
#include "loop.h"
#include "main.h"
#include "mobile_notices.h"
#include "multiplay.h"
#if defined(__ANDROID__)
#include "titleui/mainmenu.h"
#endif

#include <cinttypes>

#if defined(__linux__)
#include <time.h>
#endif

// In a network game, every player's game waits for every other player's messages. In the background, the game keeps
// a network game going for a while (if the platform lets it keep running), and otherwise leaves it at once, before
// the other players' games would have to wait for it.
// (Hosts stay: the game would end for everyone.)

// A frame in the background that comes this long after the previous one means the game didn't get to run in between
// (ex. the OS stopped it), so the other players' games waited for it
static constexpr uint32_t MAX_BACKGROUND_FRAME_INTERVAL_MS = 1000;

// Whether the player left a network game while the app was in the background (the game ends when the app returns)
static bool leftNetworkGame = false;
// Whether the game keeps a network game going in the background
static bool keepingNetworkGameGoing = false;
static uint64_t backgroundDeadline = 0;			// (backgroundTicks())
static uint64_t lastBackgroundFrameTicks = 0;
// Whether game sounds are paused while a network game keeps going in the background
static bool gameSoundsPausedInBackground = false;
// Written once the game is saved as the app goes to the background, and deleted when it returns: still there at launch,
// the app was closed in the background
static const char *SAVED_IN_BACKGROUND_MARKER = "savedinbackground";
static bool closedInBackgroundAfterSave = false;
static LastRunEnd lastRunEndReason = LastRunEnd::Unknown;

// Milliseconds on a clock that keeps counting while the device is suspended (SDL's doesn't on Android), so the checks
// in the background see a suspend
static uint64_t backgroundTicks()
{
#if defined(__linux__)
	struct timespec ts;
	if (clock_gettime(CLOCK_BOOTTIME, &ts) == 0)
	{
		return static_cast<uint64_t>(ts.tv_sec) * 1000 + static_cast<uint64_t>(ts.tv_nsec) / 1000000;
	}
#endif
	return wzGetTicks();
}

static bool shouldLeaveNetworkGame()
{
	return GetGameMode() == GS_NORMAL && NetPlay.bComms && !NETisReplay() && !NetPlay.isHost && !leftNetworkGame;
}

static void leaveNetworkGame(const char *reason)
{
	debug(LOG_INFO, "Leaving the network game in the background: %s", reason);
	sendLeavingMsg();
	leftNetworkGame = true;
}

// Keeps the app running in the background for a while: on Android, a foreground service, with a notification that
// counts down the time
static bool startKeepAlive(uint32_t durationMs)
{
#if defined(__ANDROID__)
	return wzAndroidNetworkGameServiceStart(durationMs, _("Network games"), _("Still in the network game"),
		_("Return to Warzone 2100 to keep playing. When the countdown ends, you leave the game."));
#else
	(void)durationMs;
	return false;
#endif
}

// False once the platform stopped keeping the app running, or failed to start
static bool keepAliveRunning()
{
#if defined(__ANDROID__)
	return wzAndroidNetworkGameServiceActive();
#else
	return false;
#endif
}

static void stopKeepAlive()
{
#if defined(__ANDROID__)
	wzAndroidNetworkGameServiceStop();
#endif
}

static bool startKeepingNetworkGameGoing()
{
	const uint32_t gracePeriodMs = NETWORK_GAME_BACKGROUND_GRACE_SECONDS * 1000;
	if (!startKeepAlive(gracePeriodMs))
	{
		return false;
	}
	debug(LOG_INFO, "Keeping the network game going in the background for up to %u seconds", NETWORK_GAME_BACKGROUND_GRACE_SECONDS);
	keepingNetworkGameGoing = true;
	lastBackgroundFrameTicks = backgroundTicks();
	backgroundDeadline = lastBackgroundFrameTicks + gracePeriodMs;
	wzSetKeepRunningInBackground(true);
	// The sounds of the ticks in the background would otherwise all play when the app returns
	audio_setPause(true);
	audio_StopAll();
	gameSoundsPausedInBackground = true;
	return true;
}

// Wi-Fi power saving delays packets, which adds latency for every player in a network game
static void setWifiLowLatency(bool enabled)
{
#if defined(__ANDROID__)
	static bool current = false;
	if (enabled != current)
	{
		current = enabled;
		wzAndroidSetWifiLowLatency(enabled);
	}
#else
	(void)enabled;
#endif
}

void updateWifiLowLatency()
{
	setWifiLowLatency(GetGameMode() == GS_NORMAL && NetPlay.bComms && !NETisReplay());
}

void updateBackGesture()
{
#if defined(__ANDROID__)
	// The back gesture acts like Escape, which opens the in-game menu, and it would take a pan or a selection box that
	// starts at a side edge. In the menus it still goes back.
	const bool excluded = GetGameMode() == GS_NORMAL;
	static optional<bool> current;
	if (current != excluded)
	{
		current = excluded;
		wzAndroidSetBackGestureExcluded(excluded);
	}
	// At the main menu's top Back leaves the app, as in other apps (Escape there highlights Quit)
	const bool leavesApp = mainMenuAtTop();
	static optional<bool> currentLeavesApp;
	if (currentLeavesApp != leavesApp)
	{
		currentLeavesApp = leavesApp;
		wzAndroidSetBackLeavesApp(leavesApp);
	}
#endif
}

static void stopKeepingNetworkGameGoing()
{
	keepingNetworkGameGoing = false;
	wzSetKeepRunningInBackground(false);
	stopKeepAlive();
	setWifiLowLatency(false); // (until the app returns)
}

void runFrameInBackground()
{
	if (!keepingNetworkGameGoing)
	{
		return;
	}
	const uint64_t now = backgroundTicks();
	const uint64_t sinceLastFrame = now - lastBackgroundFrameTicks;
	lastBackgroundFrameTicks = now;
	if (GetGameMode() != GS_NORMAL || !NetPlay.isHostAlive)
	{
		// The game ended or the host left: nothing to leave (renderLoop() handles the host leaving on return)
		stopKeepingNetworkGameGoing();
		return;
	}
	const char *leaveReason = nullptr;
	if (now >= backgroundDeadline)
	{
		leaveReason = "the time ran out";
	}
	else if (!keepAliveRunning())
	{
		leaveReason = "the OS stopped keeping the app running";
	}
	else if (sinceLastFrame >= MAX_BACKGROUND_FRAME_INTERVAL_MS)
	{
		leaveReason = "the game didn't get to run";
	}
	if (leaveReason != nullptr)
	{
		leaveNetworkGame(leaveReason);
		stopKeepingNetworkGameGoing();
		return;
	}
	gameLoopInBackground();
}

void updateDisplaySleep()
{
#if defined(__ANDROID__)
	// SDL keeps the screen on, but a phone left on the title screen would stay lit until its battery runs out. The
	// screen turning off sends the app to the background, so it stays on during a network session, a load and a video.
	const bool allowed = !NetPlay.bComms && !ResourceLoadingController::instance().active() && !seq_Playing()
		&& (GetGameMode() == GS_TITLE_SCREEN || (GetGameMode() == GS_NORMAL && gamePaused()));
	static optional<bool> current;
	if (current != allowed)
	{
		current = allowed;
		wzSetDisplaySleepAllowed(allowed);
	}
#endif
}

LastRunEnd lastRunEnd()
{
	return lastRunEndReason;
}

#if defined(__ANDROID__)
static void logLastRunEnd()
{
	auto exit = wzAndroidTakeLastExitInfo();
	if (!exit.has_value())
	{
		return;
	}
	const time_t when = static_cast<time_t>(exit->timestampMs / 1000);
	char whenText[32] = "?";
	if (const tm *local = localtime(&when))
	{
		strftime(whenText, sizeof(whenText), "%Y-%m-%d %H:%M:%S", local);
	}
	debug(LOG_INFO, "The last run ended: %s (%d%s%s), status %d, importance %d, at %s, PSS %" PRId64 " MB, "
		"RSS %" PRId64 " MB",
		wzAndroidExitReasonName(exit->reason), exit->reason, exit->description.empty() ? "" : ": ",
		exit->description.c_str(), exit->status, exit->importance, whenText,
		exit->pssKb / 1024, exit->rssKb / 1024);
	switch (exit->reason)
	{
		case 3: // REASON_LOW_MEMORY
			lastRunEndReason = LastRunEnd::LowMemory;
			break;
		case 10: // REASON_USER_REQUESTED
		case 11: // REASON_USER_STOPPED
			lastRunEndReason = LastRunEnd::ByPlayer;
			break;
		default:
			break;
	}
}
#endif

bool takeClosedInBackgroundAfterSave()
{
	const bool closed = closedInBackgroundAfterSave;
	closedInBackgroundAfterSave = false;
	return closed;
}

void initAppLifecycleHandling()
{
#if defined(__ANDROID__)
	logLastRunEnd();
#endif
	if (PHYSFS_exists(SAVED_IN_BACKGROUND_MARKER))
	{
		closedInBackgroundAfterSave = true;
		PHYSFS_delete(SAVED_IN_BACKGROUND_MARKER);
	}
	// (Called as soon as the OS reports the event, possibly from inside a blocking load: see wzSetAppLifecycleHandler.)
	wzSetAppLifecycleHandler([](WzAppLifecycleEvent lifecycleEvent) {
		switch (lifecycleEvent)
		{
			case WzAppLifecycleEvent::WillEnterBackground:
			{
				debug(LOG_INFO, "To the background");
				// OpenAL mixes on its own thread, so it would keep playing while the app is in the background
				audio_SetDevicePaused(true);
				const bool loading = ResourceLoadingController::instance().active();
				// (A load waits for the app to return)
				if (shouldLeaveNetworkGame() && (loading || !startKeepingNetworkGameGoing()))
				{
					leaveNetworkGame("the app went to the background");
				}
				if (!keepingNetworkGameGoing)
				{
					setWifiLowLatency(false); // (until the app returns)
				}
				if (GetGameMode() == GS_NORMAL && !loading)
				{
					// The OS may kill the app while it's in the background: keep single-player progress
					if (autoSaveNow())
					{
						debug(LOG_INFO, "Saved in the background");
						const char marker[] = "1";
						saveFile(SAVED_IN_BACKGROUND_MARKER, marker, sizeof(marker) - 1);
					}
					// Opening the in-game menu pauses single-player games (it does not pause network games)
					if (!InGameOpUp && !NetPlay.bComms)
					{
						kf_addInGameOptions();
					}
				}
				saveConfig();
				break;
			}
			case WzAppLifecycleEvent::DidEnterForeground:
				debug(LOG_INFO, "Back to the foreground");
				audio_SetDevicePaused(false);
				if (PHYSFS_exists(SAVED_IN_BACKGROUND_MARKER))
				{
					PHYSFS_delete(SAVED_IN_BACKGROUND_MARKER);
				}
				if (keepingNetworkGameGoing)
				{
					stopKeepingNetworkGameGoing();
				}
				if (gameSoundsPausedInBackground)
				{
					gameSoundsPausedInBackground = false;
					audio_setPause(false);
				}
				if (leftNetworkGame)
				{
					leftNetworkGame = false;
					if (GetGameMode() == GS_NORMAL)
					{
						requestGameQuit();
					}
					showLeftNetworkGameNotice();
				}
				break;
			case WzAppLifecycleEvent::Terminating:
				if (keepingNetworkGameGoing)
				{
					leaveNetworkGame("the app is being terminated");
					stopKeepingNetworkGameGoing();
				}
				saveConfig();
				break;
			case WzAppLifecycleEvent::LowMemory:
				// (Logged by the backend. The game has no caches worth dropping: its memory is the loaded game
				// data. On Android, SDL sends this for every onTrimMemory(), ex. as the app goes to the background.)
				break;
		}
	});
}
