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

package net.wz2100.warzone2100;

import android.annotation.TargetApi;
import android.app.ActivityManager;
import android.app.ApplicationExitInfo;
import android.content.Context;
import android.content.SharedPreferences;
import android.os.Build;
import android.util.Log;

import java.util.List;

/**
 * Why the app's previous process ended (Android 11+), for the game's log and notices (src/app_lifecycle.cpp).
 */
final class WZ2100ExitInfo {
	private static final String TAG = "WZ2100ExitInfo";
	private static final String PREFS = "exitInfo";
	private static final String LAST_HANDED_OVER = "lastTimestamp";

	private WZ2100ExitInfo() {
	}

	/**
	 * The newest exit record, once: {reason, status, importance, timestamp (ms since the epoch), PSS (kB),
	 * RSS (kB), description}, or null if there's none (or it was handed over before, or before Android 11).
	 */
	static String[] take(Context context) {
		if (Build.VERSION.SDK_INT < Build.VERSION_CODES.R) {
			return null;
		}
		return takeApi30(context);
	}

	@TargetApi(Build.VERSION_CODES.R)
	private static String[] takeApi30(Context context) {
		final ActivityManager activityManager = context.getSystemService(ActivityManager.class);
		if (activityManager == null) {
			return null;
		}
		final List<ApplicationExitInfo> exits;
		try {
			exits = activityManager.getHistoricalProcessExitReasons(null, 0, 1);
		} catch (RuntimeException e) {
			Log.w(TAG, "Can't read why the last run ended", e);
			return null;
		}
		if (exits == null || exits.isEmpty()) {
			return null;
		}
		final ApplicationExitInfo exit = exits.get(0);
		// (Android keeps the records across launches and restarts)
		final SharedPreferences prefs = context.getSharedPreferences(PREFS, Context.MODE_PRIVATE);
		if (exit.getTimestamp() <= prefs.getLong(LAST_HANDED_OVER, 0)) {
			return null;
		}
		prefs.edit().putLong(LAST_HANDED_OVER, exit.getTimestamp()).apply();
		final String description = exit.getDescription();
		return new String[] {
			Integer.toString(exit.getReason()),
			Integer.toString(exit.getStatus()),
			Integer.toString(exit.getImportance()),
			Long.toString(exit.getTimestamp()),
			Long.toString(exit.getPss()),
			Long.toString(exit.getRss()),
			(description != null) ? description : "",
		};
	}
}
