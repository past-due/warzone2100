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

import android.app.Activity;
import android.app.PendingIntent;
import android.content.ActivityNotFoundException;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageInfo;
import android.content.pm.PackageInstaller;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.Build;
import android.provider.Settings;
import android.util.Log;

import java.io.FileInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;

/**
 * Installs an update of the game itself (an APK the game downloaded and verified), with PackageInstaller.
 * Android installs it only if its signer continues the installed app's (the same certificate, or a rotation in its
 * lineage): otherwise the result is PackageInstaller.STATUS_FAILURE_INCOMPATIBLE.
 */
final class WZ2100Updater {
	private static final String TAG = "WZ2100";

	// The install's progress, read by the native side (wzAndroidUpdaterInstallState)
	static final int STATE_IDLE = 0;
	static final int STATE_RUNNING = 1;          // copying the APK into the session, or Android is installing it
	static final int STATE_WAITING_FOR_USER = 2; // Android's confirmation is shown
	static final int STATE_DONE = 3;             // finished, with a PackageInstaller status (the process ends on success)

	private static final Object lock = new Object();
	private static int state = STATE_IDLE;
	private static int status = PackageInstaller.STATUS_SUCCESS;
	private static String statusMessage = "";

	private WZ2100Updater() {
	}

	/** Whether the user allows the game to install apps ("Install unknown apps") */
	static boolean canInstallPackages(Context context) {
		return context.getPackageManager().canRequestPackageInstalls();
	}

	// Since the setting was opened: 1 it's shown, 2 the game went to the background, 3 the game is back (UI thread)
	private static volatile int permissionStep = 0;

	/** Opens Android's "Install unknown apps" setting for the game */
	static boolean openInstallPermissionSettings(Activity activity) {
		Intent intent = new Intent(Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES, Uri.parse("package:" + activity.getPackageName()));
		try {
			permissionStep = 1;
			activity.startActivity(intent);
			return true;
		} catch (ActivityNotFoundException | SecurityException e) {
			Log.w(TAG, "Can't open the setting to install unknown apps", e);
			permissionStep = 0;
			return false;
		}
	}

	static void onActivityStop() {
		if (permissionStep == 1) {
			permissionStep = 2;
		}
	}

	static void onActivityStart() {
		if (permissionStep == 2) {
			permissionStep = 3;
		}
	}

	/** After openInstallPermissionSettings: 1 allowed, 0 the user came back without allowing it, -1 not yet */
	static int permissionResult(Context context) {
		if (canInstallPackages(context)) {
			permissionStep = 0;
			return 1;
		}
		if (permissionStep == 3 || permissionStep == 0) {
			permissionStep = 0;
			return 0;
		}
		return -1;
	}

	/** The package name, versionCode and versionName of an APK file, or null if it can't be read */
	static String[] archiveInfo(Context context, String path) {
		PackageInfo info = context.getPackageManager().getPackageArchiveInfo(path, 0);
		if (info == null) {
			return null;
		}
		return new String[] {
			info.packageName,
			Long.toString(info.getLongVersionCode()),
			(info.versionName != null) ? info.versionName : ""
		};
	}

	/** Starts installing the APK at `path` (on a thread of its own: copying it takes a while) */
	static boolean install(final Context context, final String path, final long size) {
		synchronized (lock) {
			if (state == STATE_RUNNING || state == STATE_WAITING_FOR_USER) {
				return false;
			}
			state = STATE_RUNNING;
			statusMessage = "";
		}
		final Context appContext = context.getApplicationContext();
		new Thread(() -> runInstall(appContext, path, size), "wz2100-updater").start();
		return true;
	}

	private static void runInstall(Context context, String path, long size) {
		PackageInstaller installer = context.getPackageManager().getPackageInstaller();
		PackageInstaller.SessionParams params = new PackageInstaller.SessionParams(PackageInstaller.SessionParams.MODE_FULL_INSTALL);
		params.setAppPackageName(context.getPackageName());
		params.setSize(size);
		params.setInstallReason(PackageManager.INSTALL_REASON_USER);
		if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
			// (Android still asks when the game may not update itself without asking)
			params.setRequireUserAction(PackageInstaller.SessionParams.USER_ACTION_NOT_REQUIRED);
		}
		int sessionId = -1;
		try {
			sessionId = installer.createSession(params);
			try (PackageInstaller.Session session = installer.openSession(sessionId)) {
				try (InputStream in = new FileInputStream(path); OutputStream out = session.openWrite("base.apk", 0, size)) {
					byte[] buffer = new byte[1024 * 1024];
					int read;
					while ((read = in.read(buffer)) != -1) {
						out.write(buffer, 0, read);
					}
					session.fsync(out);
				}
				Intent intent = new Intent(context, StatusReceiver.class);
				int flags = PendingIntent.FLAG_UPDATE_CURRENT;
				if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
					flags |= PendingIntent.FLAG_MUTABLE; // (PackageInstaller adds the result)
				}
				PendingIntent pendingIntent = PendingIntent.getBroadcast(context, sessionId, intent, flags);
				session.commit(pendingIntent.getIntentSender());
			}
		} catch (IOException | RuntimeException e) {
			Log.w(TAG, "Can't install the update", e);
			if (sessionId != -1) {
				try {
					installer.abandonSession(sessionId);
				} catch (RuntimeException ignored) {
				}
			}
			int failure = (e instanceof IOException && e.getMessage() != null && e.getMessage().contains("ENOSPC"))
				? PackageInstaller.STATUS_FAILURE_STORAGE : PackageInstaller.STATUS_FAILURE;
			finish(failure, e.toString());
		}
	}

	private static void finish(int result, String message) {
		synchronized (lock) {
			state = STATE_DONE;
			status = result;
			statusMessage = (message != null) ? message : "";
		}
	}

	static int installState() {
		synchronized (lock) {
			return state;
		}
	}

	/** Once STATE_DONE: the PackageInstaller status, and its message. Then the state goes back to idle. */
	static int takeInstallStatus() {
		synchronized (lock) {
			state = STATE_IDLE;
			return status;
		}
	}

	static String installStatusMessage() {
		synchronized (lock) {
			return statusMessage;
		}
	}

	/** The result of a commit (not exported: the PendingIntent names it) */
	public static final class StatusReceiver extends BroadcastReceiver {
		@Override
		public void onReceive(Context context, Intent intent) {
			int result = intent.getIntExtra(PackageInstaller.EXTRA_STATUS, PackageInstaller.STATUS_FAILURE);
			String message = intent.getStringExtra(PackageInstaller.EXTRA_STATUS_MESSAGE);
			if (result == PackageInstaller.STATUS_PENDING_USER_ACTION) {
				Intent confirmation = confirmationIntent(intent);
				if (confirmation != null) {
					confirmation.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
					try {
						context.startActivity(confirmation);
						synchronized (lock) {
							state = STATE_WAITING_FOR_USER;
						}
						return;
					} catch (ActivityNotFoundException | SecurityException e) {
						Log.w(TAG, "Can't show Android's confirmation of the update", e);
					}
				}
				finish(PackageInstaller.STATUS_FAILURE, "No confirmation to show");
				return;
			}
			if (result != PackageInstaller.STATUS_SUCCESS) {
				Log.w(TAG, "The update wasn't installed: status " + result + ": " + message);
			}
			finish(result, message);
		}

		@SuppressWarnings("deprecation")
		private static Intent confirmationIntent(Intent intent) {
			if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
				return intent.getParcelableExtra(Intent.EXTRA_INTENT, Intent.class);
			}
			return intent.getParcelableExtra(Intent.EXTRA_INTENT);
		}
	}
}
