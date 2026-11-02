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

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.os.Build;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.PowerManager;
import android.util.Log;

/**
 * Keeps the game running for a while in the background during a network game, so the other players' games don't wait
 * for it (src/app_lifecycle.cpp). A foreground service of the short service type (at most about 3 minutes on Android
 * 14+), with a partial wake lock, so turning the screen off doesn't stop the game. Its notification counts down until
 * the game leaves the network game, and returns to the game when tapped.
 */
public final class WZ2100NetworkGameService extends Service {

	private static final String TAG = "WZ2100NetworkGame";
	private static final String CHANNEL_ID = "network_game";
	private static final int NOTIFICATION_ID = 1;

	private static final String EXTRA_DEADLINE = "deadline"; // (System.currentTimeMillis())
	private static final String EXTRA_CHANNEL_NAME = "channelName";
	private static final String EXTRA_TITLE = "title";
	private static final String EXTRA_TEXT = "text";

	// The game stops the service at the deadline: the wake lock's timeout only guards against that not happening
	private static final long WAKE_LOCK_EXTRA_MILLIS = 10_000;

	// From start() until stop(), a timeout, or a failure to start. Read on the game's thread.
	private static volatile boolean active = false;
	// The running service (main thread)
	private static WZ2100NetworkGameService instance = null;

	private PowerManager.WakeLock wakeLock = null;

	static boolean start(Context context, long durationMillis, String channelName, String title, String text) {
		Intent intent = new Intent(context, WZ2100NetworkGameService.class)
			.putExtra(EXTRA_DEADLINE, System.currentTimeMillis() + durationMillis)
			.putExtra(EXTRA_CHANNEL_NAME, channelName)
			.putExtra(EXTRA_TITLE, title)
			.putExtra(EXTRA_TEXT, text);
		active = true;
		try {
			context.startForegroundService(intent);
			return true;
		} catch (IllegalStateException | SecurityException e) {
			// (ex. ForegroundServiceStartNotAllowedException, an IllegalStateException)
			Log.w(TAG, "Can't start the service", e);
			active = false;
			return false;
		}
	}

	static boolean isActive() {
		return active;
	}

	static void stop() {
		active = false;
		// Through the service itself: stopping it before it called startForeground() would crash the app. A service
		// that hasn't started yet stops in onStartCommand().
		new Handler(Looper.getMainLooper()).post(() -> {
			if (instance != null && !active) {
				instance.stopNow();
			}
		});
	}

	@Override
	public int onStartCommand(Intent intent, int flags, int startId) {
		// Required after Context.startForegroundService(), even if the game no longer needs the service
		try {
			Notification notification = buildNotification(intent);
			if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
				startForeground(NOTIFICATION_ID, notification, ServiceInfo.FOREGROUND_SERVICE_TYPE_SHORT_SERVICE);
			} else {
				startForeground(NOTIFICATION_ID, notification);
			}
		} catch (RuntimeException e) {
			Log.w(TAG, "Can't run in the foreground", e);
			active = false;
			stopSelf();
			return START_NOT_STICKY;
		}
		instance = this;
		if (!active) {
			stopNow();
			return START_NOT_STICKY;
		}
		acquireWakeLock(intent.getLongExtra(EXTRA_DEADLINE, 0) - System.currentTimeMillis() + WAKE_LOCK_EXTRA_MILLIS);
		return START_NOT_STICKY;
	}

	// Android 14+: the time a short service may run is up
	@Override
	public void onTimeout(int startId) {
		Log.w(TAG, "Timed out");
		active = false;
		stopNow();
	}

	@Override
	public void onTimeout(int startId, int fgsType) {
		onTimeout(startId);
	}

	@Override
	public void onDestroy() {
		releaseWakeLock();
		if (instance == this) {
			instance = null;
		}
		super.onDestroy();
	}

	@Override
	public IBinder onBind(Intent intent) {
		return null;
	}

	private void stopNow() {
		releaseWakeLock();
		stopForeground(STOP_FOREGROUND_REMOVE);
		stopSelf();
	}

	private void acquireWakeLock(long timeoutMillis) {
		releaseWakeLock();
		PowerManager powerManager = getSystemService(PowerManager.class);
		if (powerManager == null) {
			return;
		}
		wakeLock = powerManager.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "warzone2100:networkgame");
		wakeLock.setReferenceCounted(false);
		wakeLock.acquire(Math.max(timeoutMillis, WAKE_LOCK_EXTRA_MILLIS));
	}

	private void releaseWakeLock() {
		if (wakeLock != null) {
			if (wakeLock.isHeld()) {
				wakeLock.release();
			}
			wakeLock = null;
		}
	}

	private Notification buildNotification(Intent intent) {
		String channelName = intent.getStringExtra(EXTRA_CHANNEL_NAME);
		String title = intent.getStringExtra(EXTRA_TITLE);
		String text = intent.getStringExtra(EXTRA_TEXT);
		long deadline = intent.getLongExtra(EXTRA_DEADLINE, System.currentTimeMillis());

		// High importance, so it pops up as the player leaves, but silent. (Creating the channel again updates its
		// name, ex. after a language change.)
		NotificationChannel channel = new NotificationChannel(CHANNEL_ID, channelName, NotificationManager.IMPORTANCE_HIGH);
		channel.setSound(null, null);
		getSystemService(NotificationManager.class).createNotificationChannel(channel);

		Intent returnToGame = new Intent(this, WarzoneActivity.class)
			.setAction(Intent.ACTION_MAIN)
			.addCategory(Intent.CATEGORY_LAUNCHER)
			.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
		PendingIntent contentIntent = PendingIntent.getActivity(this, 0, returnToGame, PendingIntent.FLAG_IMMUTABLE);

		Notification.Builder builder = new Notification.Builder(this, CHANNEL_ID)
			.setSmallIcon(android.R.drawable.stat_sys_warning)
			.setContentTitle(title)
			.setContentText(text)
			.setStyle(new Notification.BigTextStyle().bigText(text))
			.setContentIntent(contentIntent)
			.setOngoing(true)
			.setOnlyAlertOnce(true)
			.setShowWhen(true)
			.setWhen(deadline)
			.setUsesChronometer(true)
			.setChronometerCountDown(true);
		if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
			// (Otherwise Android may wait up to 10 seconds before showing it)
			builder.setForegroundServiceBehavior(Notification.FOREGROUND_SERVICE_IMMEDIATE);
		}
		return builder.build();
	}
}
