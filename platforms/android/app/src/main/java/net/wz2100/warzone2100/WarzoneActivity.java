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
import android.content.Context;
import android.graphics.Rect;
import android.net.wifi.WifiManager;
import android.os.Build;
import android.os.Bundle;
import android.util.Log;
import android.view.HapticFeedbackConstants;
import android.view.KeyEvent;
import android.view.View;
import android.window.OnBackInvokedCallback;
import android.window.OnBackInvokedDispatcher;

import java.util.Collections;

import org.libsdl.app.SDLActivity;
import org.libsdl.app.SDLSurface;

/**
 * The game's activity. SDL does the work: it loads libmain.so and runs SDL_main (WZ's main).
 */
public class WarzoneActivity extends SDLActivity {

	/**
	 * SDL3 is linked statically into libmain.so, so there is no separate libSDL3.so to load.
	 */
	@Override
	protected String[] getLibraries() {
		return new String[] {
			"main"
		};
	}

	/**
	 * The game's view (WZ2100Surface, for the safe area), marked as sensitive for accessibility: only
	 * accessibility services that declare themselves accessibility tools (isAccessibilityTool, ex. TalkBack,
	 * Switch Access, Voice Access) can read it or interact with it.
	 * NOTE: Doesn't use setFilterTouchesWhenObscured, which drops touches under any overlay (ex. a screen
	 * dimmer).
	 */
	@Override
	protected SDLSurface createSDLSurface(Context context) {
		SDLSurface surface = new WZ2100Surface(context);
		if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
			surface.setAccessibilityDataSensitive(View.ACCESSIBILITY_DATA_SENSITIVE_YES);
		}
		return surface;
	}

	@Override
	protected void onCreate(Bundle savedInstanceState) {
		super.onCreate(savedInstanceState);
		updateGameBack();
	}

	/** See WZ2100ExitInfo.take(). Called from the native side, on the game's thread. */
	public String[] takeLastExitInfo() {
		return WZ2100ExitInfo.take(this);
	}

	// Where Back goes (UI thread): to the game, as a press of the Back key (which it takes as Escape), or out of the
	// app, to the home screen as the system does (see setBackLeavesApp)
	private boolean backLeavesApp = false;
	// From Android 13 (with enableOnBackInvokedCallback): Back for the game, registered while it goes there. Without
	// it, the system does Back itself, with its predictive back-to-home animation.
	private Object gameBack = null; // (a GameBack)

	@TargetApi(33)
	private static final class GameBack implements OnBackInvokedCallback {
		boolean registered = false;

		@Override
		public void onBackInvoked() {
			SDLActivity.onNativeKeyDown(KeyEvent.KEYCODE_BACK);
			SDLActivity.onNativeKeyUp(KeyEvent.KEYCODE_BACK);
		}
	}

	/**
	 * Makes Back leave the app (to the home screen: the task moves to the background), or go to the game. Called from
	 * the native side (wzAndroidSetBackLeavesApp), on the game's thread.
	 */
	public void setBackLeavesApp(final boolean leaves) {
		runOnUiThread(() -> {
			backLeavesApp = leaves;
			updateGameBack();
		});
	}

	private void updateGameBack() {
		if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
			updateGameBackCallback();
		}
	}

	@TargetApi(33)
	private void updateGameBackCallback() {
		if (gameBack == null) {
			gameBack = new GameBack();
		}
		GameBack callback = (GameBack) gameBack;
		OnBackInvokedDispatcher dispatcher = getOnBackInvokedDispatcher();
		if (!backLeavesApp && !callback.registered) {
			dispatcher.registerOnBackInvokedCallback(OnBackInvokedDispatcher.PRIORITY_DEFAULT, callback);
			callback.registered = true;
		} else if (backLeavesApp && callback.registered) {
			dispatcher.unregisterOnBackInvokedCallback(callback);
			callback.registered = false;
		}
	}

	/**
	 * Before Android 13, Back is a press of the Back key, which SDL passes to the game.
	 */
	@Override
	public boolean dispatchKeyEvent(KeyEvent event) {
		if (backLeavesApp && event.getKeyCode() == KeyEvent.KEYCODE_BACK) {
			if (event.getAction() == KeyEvent.ACTION_UP && !event.isCanceled()) {
				moveTaskToBack(true);
			}
			return true;
		}
		return super.dispatchKeyEvent(event);
	}

	// Between onStop() and onStart(), SDL gets no lifecycle events to pass on to the game, unless the activity is
	// being destroyed. (Read on the game's thread.)
	private static volatile boolean stopped = false;
	private static volatile boolean destroying = false;

	@Override
	protected void onStart() {
		stopped = false;
		super.onStart();
	}

	@Override
	protected void onStop() {
		super.onStop();
		stopped = true;
	}

	@Override
	protected void onDestroy() {
		destroying = true;
		super.onDestroy();
	}

	/**
	 * Whether the game may skip reading SDL's events while it keeps running in the background
	 * (wzAndroidActivityStopped). Called from the native side, on the game's thread.
	 */
	public boolean stoppedForNow() {
		return stopped && !destroying;
	}

	// Turns Wi-Fi power saving off while held, which otherwise delays packets (Android applies it only while the app is
	// on screen)
	private WifiManager.WifiLock wifiLowLatencyLock = null;

	/**
	 * Holds or releases the Wi-Fi low-latency lock, for network games. Called from the native side, on the game's
	 * thread.
	 */
	public synchronized void setWifiLowLatency(boolean enabled) {
		try {
			if (wifiLowLatencyLock == null) {
				WifiManager wifiManager = getApplicationContext().getSystemService(WifiManager.class);
				if (wifiManager == null) {
					return;
				}
				wifiLowLatencyLock = wifiManager.createWifiLock(WifiManager.WIFI_MODE_FULL_LOW_LATENCY, "warzone2100:networkgame");
				wifiLowLatencyLock.setReferenceCounted(false);
			}
			if (enabled) {
				wifiLowLatencyLock.acquire();
			} else {
				wifiLowLatencyLock.release();
			}
		} catch (RuntimeException e) {
			Log.w("WZ2100", "Can't " + (enabled ? "hold" : "release") + " the Wi-Fi low-latency lock", e);
		}
	}

	// Whether the back gesture is kept from the game's view (UI thread)
	private boolean backGestureExcluded = false;
	private View.OnLayoutChangeListener backGestureExclusionUpdater = null;

	/**
	 * Keeps the back gesture (an inward swipe from a side edge) from the game's view, or gives it back. Called from
	 * the native side (wzAndroidSetBackGestureExcluded), on the game's thread.
	 * NOTE: Android honors at most 200 dp of exclusions per edge while the system bars are shown, and lifts that
	 * limit while the window is in sticky immersive mode with the bars hidden.
	 */
	public void setBackGestureExcluded(final boolean excluded) {
		runOnUiThread(() -> {
			View view = mSurface;
			if (view == null) {
				return;
			}
			backGestureExcluded = excluded;
			if (backGestureExclusionUpdater == null) {
				// The exclusion is in the view's coordinates, so it follows the view's size
				backGestureExclusionUpdater = (v, left, top, right, bottom, oldLeft, oldTop, oldRight, oldBottom) -> updateBackGestureExclusion(v);
				view.addOnLayoutChangeListener(backGestureExclusionUpdater);
			}
			updateBackGestureExclusion(view);
		});
	}

	private void updateBackGestureExclusion(View view) {
		if (backGestureExcluded) {
			view.setSystemGestureExclusionRects(Collections.singletonList(new Rect(0, 0, view.getWidth(), view.getHeight())));
		} else {
			view.setSystemGestureExclusionRects(Collections.emptyList());
		}
	}

	/**
	 * Opens the system's file manager at the game's folder (see WZ2100DocumentsProvider). Called from
	 * the native side (wzAndroidOpenGameDataInFilesApp), on the game's thread.
	 */
	public boolean openGameDataInFilesApp() {
		return WZ2100DocumentsProvider.openInFilesApp(this);
	}

	// Keeps the game running in the background for a while during a network game (see WZ2100NetworkGameService).
	// Called from the native side (wzandroid.cpp), on the game's thread.

	public boolean networkGameServiceStart(long durationMillis, String channelName, String title, String text) {
		return WZ2100NetworkGameService.start(this, durationMillis, channelName, title, text);
	}

	public boolean networkGameServiceActive() {
		return WZ2100NetworkGameService.isActive();
	}

	public void networkGameServiceStop() {
		WZ2100NetworkGameService.stop();
	}

	// The device key for device attestation (see WZ2100DeviceKey). Called from the native side (wzandroid.cpp), on a
	// worker thread.

	public byte[][] deviceKeyGenerate(String alias, byte[] challenge) {
		return WZ2100DeviceKey.generate(alias, challenge);
	}

	public byte[] deviceKeySign(String alias, byte[] message) {
		return WZ2100DeviceKey.sign(alias, message);
	}

	public boolean deviceKeyExists(String alias) {
		return WZ2100DeviceKey.exists(alias);
	}

	public void deviceKeyDelete(String alias) {
		WZ2100DeviceKey.delete(alias);
	}

	// The installed versionCode (-1 if unknown), and the OS build's fingerprint: device attestation enrolls again when
	// either changes
	public long appVersionCode() {
		try {
			return getPackageManager().getPackageInfo(getPackageName(), 0).getLongVersionCode();
		} catch (Exception e) {
			return -1;
		}
	}

	public String buildFingerprint() {
		return Build.FINGERPRINT;
	}

	/**
	 * The on-screen keyboard's height in pixels: 0 while hidden, -1 if Android can't tell (Android 10).
	 * Called from the native side (wzAndroidImeInsetBottom), on the game's thread.
	 */
	public int imeInsetBottom() {
		return WZ2100Surface.imeInsetBottom;
	}

	/**
	 * A light vibration for a touch gesture in the game, as the system's touch feedback setting allows: 0 a
	 * long-press, 1 the start of a drag (a selection box, or laying out a line). Called from the native side
	 * (wzAndroidHapticFeedback), on the game's thread.
	 */
	public void hapticFeedback(final int kind) {
		runOnUiThread(() -> {
			int constant = HapticFeedbackConstants.LONG_PRESS;
			if (kind == 1) {
				constant = (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) ? HapticFeedbackConstants.GESTURE_START
						: HapticFeedbackConstants.CONTEXT_CLICK;
			}
			if (mSurface != null) {
				mSurface.performHapticFeedback(constant);
			}
		});
	}
}
