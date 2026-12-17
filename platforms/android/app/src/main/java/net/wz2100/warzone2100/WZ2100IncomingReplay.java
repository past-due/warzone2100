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

import android.content.ContentResolver;
import android.content.Context;
import android.content.Intent;
import android.database.Cursor;
import android.net.Uri;
import android.provider.OpenableColumns;
import android.util.Log;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;

/**
 * A replay opened from another app ("Open with"): copied into the app's cache, where the game checks it and
 * adds it to its replays (src/incomingreplay.cpp). Only the copy is done here, on its own thread.
 */
final class WZ2100IncomingReplay {
	private static final String TAG = "WZ2100IncomingReplay";
	private static final long MAX_BYTES = 256L * 1024 * 1024;
	private static final byte[] MAGIC = {'W', 'Z', 'r', 'p'};
	static final String STAGING_DIR = "incoming-replay";
	static final String STAGED_FILE = "incoming.wzrp";

	// What take() hands over next: "<display name>", or "!<error>" (notReplay, tooLarge, unreadable)
	private static String pending = null;
	// From the start of a copy until the game is done with it (one at a time, since they share the file)
	private static boolean busy = false;

	private WZ2100IncomingReplay() {
	}

	/** Starts copying the replay an intent opens, if it opens one. */
	static void handle(Context context, Intent intent) {
		if (intent == null || !Intent.ACTION_VIEW.equals(intent.getAction())) {
			return;
		}
		final Uri uri = intent.getData();
		if (uri == null || !ContentResolver.SCHEME_CONTENT.equals(uri.getScheme())
				|| (intent.getFlags() & Intent.FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY) != 0) {
			return;
		}
		// (so a recreated activity doesn't add it again)
		intent.setAction(Intent.ACTION_MAIN);
		intent.setData(null);
		synchronized (WZ2100IncomingReplay.class) {
			if (busy) {
				Log.w(TAG, "Still adding another replay, so not this one");
				return;
			}
			busy = true;
		}
		final Context app = context.getApplicationContext();
		new Thread(() -> {
			final String result = copy(app, uri);
			synchronized (WZ2100IncomingReplay.class) {
				pending = result;
			}
		}, "WZ2100IncomingReplay").start();
	}

	private static String copy(Context context, Uri uri) {
		final File dir = new File(context.getCacheDir(), STAGING_DIR);
		final File staged = new File(dir, STAGED_FILE);
		if (!dir.isDirectory() && !dir.mkdirs()) {
			return "!unreadable";
		}
		String name = displayName(context, uri);
		final ContentResolver resolver = context.getContentResolver();
		try (InputStream in = resolver.openInputStream(uri); OutputStream out = new FileOutputStream(staged)) {
			if (in == null) {
				return "!unreadable";
			}
			final byte[] buffer = new byte[64 * 1024];
			long total = 0;
			int read;
			while ((read = in.read(buffer)) > 0) {
				if (total < MAGIC.length) {
					for (int i = 0; i < read && total + i < MAGIC.length; i++) {
						if (buffer[i] != MAGIC[(int) total + i]) {
							staged.delete();
							return "!notReplay";
						}
					}
				}
				total += read;
				if (total > MAX_BYTES) {
					staged.delete();
					return "!tooLarge";
				}
				out.write(buffer, 0, read);
			}
			if (total < MAGIC.length) {
				staged.delete();
				return "!notReplay";
			}
		} catch (IOException | SecurityException e) {
			Log.w(TAG, "Can't read the opened replay", e);
			staged.delete();
			return "!unreadable";
		}
		return name;
	}

	private static String displayName(Context context, Uri uri) {
		final String[] columns = {OpenableColumns.DISPLAY_NAME};
		try (Cursor cursor = context.getContentResolver().query(uri, columns, null, null, null)) {
			if (cursor != null && cursor.moveToFirst() && !cursor.isNull(0)) {
				return cursor.getString(0);
			}
		} catch (RuntimeException e) {
			Log.w(TAG, "Can't read the opened replay's name", e);
		}
		return "";
	}

	/**
	 * The copied replay's display name ("" if unknown), "!<error>", or null if there's none, handed over once.
	 * Called from the native side (wzAndroidTakeIncomingReplay), on the game's thread.
	 */
	static synchronized String take() {
		final String value = pending;
		pending = null;
		if (value != null && value.startsWith("!")) {
			busy = false;
		}
		return value;
	}

	/** Deletes the copy, once the game has added it (or not). */
	static synchronized void finish(Context context) {
		new File(new File(context.getCacheDir(), STAGING_DIR), STAGED_FILE).delete();
		busy = false;
	}
}
