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

import android.content.ActivityNotFoundException;
import android.content.Context;
import android.content.Intent;
import android.database.Cursor;
import android.database.MatrixCursor;
import android.net.Uri;
import android.os.CancellationSignal;
import android.os.ParcelFileDescriptor;
import android.provider.DocumentsContract;
import android.provider.DocumentsContract.Document;
import android.provider.DocumentsContract.Root;
import android.provider.DocumentsProvider;
import android.util.Log;

import java.io.File;
import java.io.FileNotFoundException;
import java.io.IOException;

/**
 * Makes the game's folder (its write dir: saves, replays, logs, maps, mods, music, ...) browsable
 * as "Warzone 2100" in the system Files app and in every app's file picker. The folder is the
 * app's internal storage, which nothing else can reach otherwise.
 *
 * Only the system's document UI can bind to a documents provider (MANAGE_DOCUMENTS), so other apps
 * only get the files the player picks for them. Player profiles and the game's databases are hidden
 * (see {@link WZ2100DocumentPaths#isHidden}).
 *
 * The provider runs in the game's process, on binder threads, possibly without the game running:
 * it only uses java.io, never SDL or the native code. The game picks up what's copied in the next
 * time it lists the folder (startup mods: the next start).
 */
public class WZ2100DocumentsProvider extends DocumentsProvider {

	private static final String TAG = "warzone2100";

	private static final String[] DEFAULT_ROOT_PROJECTION = {
		Root.COLUMN_ROOT_ID, Root.COLUMN_DOCUMENT_ID, Root.COLUMN_TITLE, Root.COLUMN_FLAGS,
		Root.COLUMN_ICON, Root.COLUMN_AVAILABLE_BYTES, Root.COLUMN_MIME_TYPES
	};
	private static final String[] DEFAULT_DOCUMENT_PROJECTION = {
		Document.COLUMN_DOCUMENT_ID, Document.COLUMN_MIME_TYPE, Document.COLUMN_DISPLAY_NAME,
		Document.COLUMN_LAST_MODIFIED, Document.COLUMN_FLAGS, Document.COLUMN_SIZE
	};

	private WZ2100DocumentPaths paths;

	/** The provider's authority, as declared in the manifest: "${applicationId}.documents". */
	static String authority(Context context) {
		return context.getPackageName() + ".documents";
	}

	@Override
	public boolean onCreate() {
		return true;
	}

	private synchronized WZ2100DocumentPaths paths() throws FileNotFoundException {
		if (paths == null) {
			try {
				// PhysFS's Android pref dir, which is the game's write dir
				paths = new WZ2100DocumentPaths(getContext().getFilesDir());
			} catch (IOException e) {
				throw new FileNotFoundException("The game's folder isn't available: " + e.getMessage());
			}
		}
		return paths;
	}

	private void notifyChildrenChanged(String parentRelPath) {
		Uri uri = DocumentsContract.buildChildDocumentsUri(authority(getContext()), WZ2100DocumentPaths.documentId(parentRelPath));
		getContext().getContentResolver().notifyChange(uri, null);
	}

	// MARK: - Queries

	@Override
	public Cursor queryRoots(String[] projection) throws FileNotFoundException {
		MatrixCursor result = new MatrixCursor(projection != null ? projection : DEFAULT_ROOT_PROJECTION);
		MatrixCursor.RowBuilder row = result.newRow();
		row.add(Root.COLUMN_ROOT_ID, WZ2100DocumentPaths.ROOT_ID);
		row.add(Root.COLUMN_DOCUMENT_ID, WZ2100DocumentPaths.ROOT_DOCUMENT_ID);
		row.add(Root.COLUMN_TITLE, getContext().getString(R.string.app_name));
		row.add(Root.COLUMN_FLAGS, Root.FLAG_SUPPORTS_CREATE | Root.FLAG_SUPPORTS_IS_CHILD | Root.FLAG_LOCAL_ONLY);
		row.add(Root.COLUMN_ICON, R.mipmap.ic_launcher);
		row.add(Root.COLUMN_AVAILABLE_BYTES, paths().baseDir().getUsableSpace());
		row.add(Root.COLUMN_MIME_TYPES, "*/*");
		return result;
	}

	@Override
	public Cursor queryDocument(String documentId, String[] projection) throws FileNotFoundException {
		MatrixCursor result = new MatrixCursor(projection != null ? projection : DEFAULT_DOCUMENT_PROJECTION);
		String rel = WZ2100DocumentPaths.relativePath(documentId);
		addRow(result, rel, paths().fileFor(documentId));
		return result;
	}

	@Override
	public Cursor queryChildDocuments(String parentDocumentId, String[] projection, String sortOrder) throws FileNotFoundException {
		MatrixCursor result = new MatrixCursor(projection != null ? projection : DEFAULT_DOCUMENT_PROJECTION);
		String parentRel = WZ2100DocumentPaths.relativePath(parentDocumentId);
		File parent = paths().fileFor(parentDocumentId);
		File[] children = parent.listFiles();
		if (children != null) {
			for (File child : children) {
				String rel = WZ2100DocumentPaths.childPath(parentRel, child.getName());
				if (!WZ2100DocumentPaths.isHidden(rel)) {
					addRow(result, rel, child);
				}
			}
		}
		result.setNotificationUri(getContext().getContentResolver(),
			DocumentsContract.buildChildDocumentsUri(authority(getContext()), parentDocumentId));
		return result;
	}

	private void addRow(MatrixCursor result, String rel, File file) {
		final boolean isDir = file.isDirectory();
		int flags = 0;
		if (isDir) {
			flags |= Document.FLAG_DIR_SUPPORTS_CREATE;
		} else {
			flags |= Document.FLAG_SUPPORTS_WRITE;
		}
		if (!WZ2100DocumentPaths.isProtected(rel)) {
			flags |= Document.FLAG_SUPPORTS_DELETE | Document.FLAG_SUPPORTS_RENAME;
		}
		final String name = rel.isEmpty() ? getContext().getString(R.string.app_name) : file.getName();
		MatrixCursor.RowBuilder row = result.newRow();
		row.add(Document.COLUMN_DOCUMENT_ID, WZ2100DocumentPaths.documentId(rel));
		row.add(Document.COLUMN_MIME_TYPE, isDir ? Document.MIME_TYPE_DIR : WZ2100DocumentPaths.mimeTypeForName(name));
		row.add(Document.COLUMN_DISPLAY_NAME, name);
		row.add(Document.COLUMN_LAST_MODIFIED, file.lastModified());
		row.add(Document.COLUMN_FLAGS, flags);
		row.add(Document.COLUMN_SIZE, isDir ? null : file.length());
	}

	@Override
	public String getDocumentType(String documentId) throws FileNotFoundException {
		File file = paths().fileFor(documentId);
		return file.isDirectory() ? Document.MIME_TYPE_DIR : WZ2100DocumentPaths.mimeTypeForName(file.getName());
	}

	@Override
	public boolean isChildDocument(String parentDocumentId, String documentId) {
		try {
			paths().fileFor(parentDocumentId);
			paths().fileFor(documentId);
			return WZ2100DocumentPaths.isChild(WZ2100DocumentPaths.relativePath(parentDocumentId),
				WZ2100DocumentPaths.relativePath(documentId));
		} catch (FileNotFoundException e) {
			return false;
		}
	}

	// MARK: - Files

	@Override
	public ParcelFileDescriptor openDocument(String documentId, String mode, CancellationSignal signal) throws FileNotFoundException {
		File file = paths().fileFor(documentId);
		if (file.isDirectory()) {
			throw new FileNotFoundException("Is a folder: " + documentId);
		}
		return ParcelFileDescriptor.open(file, ParcelFileDescriptor.parseMode(mode));
	}

	@Override
	public String createDocument(String parentDocumentId, String mimeType, String displayName) throws FileNotFoundException {
		String parentRel = WZ2100DocumentPaths.relativePath(parentDocumentId);
		File parent = paths().fileFor(parentDocumentId);
		if (!parent.isDirectory() || !WZ2100DocumentPaths.isValidName(displayName)) {
			throw new FileNotFoundException("Can't create " + displayName + " in " + parentDocumentId);
		}
		String name = WZ2100DocumentPaths.uniqueName(parent, displayName);
		String rel = WZ2100DocumentPaths.childPath(parentRel, name);
		if (WZ2100DocumentPaths.isHidden(rel)) {
			throw new FileNotFoundException("Not available: " + rel);
		}
		File file = new File(parent, name);
		boolean created;
		try {
			created = Document.MIME_TYPE_DIR.equals(mimeType) ? file.mkdir() : file.createNewFile();
		} catch (IOException e) {
			throw new FileNotFoundException("Can't create " + rel + ": " + e.getMessage());
		}
		if (!created) {
			throw new FileNotFoundException("Can't create " + rel);
		}
		notifyChildrenChanged(parentRel);
		return WZ2100DocumentPaths.documentId(rel);
	}

	@Override
	public void deleteDocument(String documentId) throws FileNotFoundException {
		String rel = WZ2100DocumentPaths.relativePath(documentId);
		File file = paths().fileFor(documentId);
		if (WZ2100DocumentPaths.isProtected(rel)) {
			throw new FileNotFoundException("Can't delete " + documentId);
		}
		if (!WZ2100DocumentPaths.deleteRecursively(file)) {
			throw new FileNotFoundException("Failed to delete " + documentId);
		}
		notifyChildrenChanged(WZ2100DocumentPaths.parentPath(rel));
	}

	@Override
	public String renameDocument(String documentId, String displayName) throws FileNotFoundException {
		String rel = WZ2100DocumentPaths.relativePath(documentId);
		File file = paths().fileFor(documentId);
		if (WZ2100DocumentPaths.isProtected(rel) || !WZ2100DocumentPaths.isValidName(displayName)) {
			throw new FileNotFoundException("Can't rename " + documentId);
		}
		String parentRel = WZ2100DocumentPaths.parentPath(rel);
		String newRel = WZ2100DocumentPaths.childPath(parentRel, displayName);
		File target = new File(file.getParentFile(), displayName);
		if (WZ2100DocumentPaths.isHidden(newRel) || target.exists() || !file.renameTo(target)) {
			throw new FileNotFoundException("Can't rename " + documentId + " to " + displayName);
		}
		notifyChildrenChanged(parentRel);
		return WZ2100DocumentPaths.documentId(newRel);
	}

	// MARK: - Opening the folder in the Files app

	/**
	 * Opens the system's file manager at the game's folder (the provider's root). Returns false if
	 * nothing handles that (some devices' file managers don't), so the caller can explain instead.
	 */
	static boolean openInFilesApp(Context context) {
		final String authority = authority(context);
		final Intent[] candidates = {
			new Intent(Intent.ACTION_VIEW).setDataAndType(
				DocumentsContract.buildRootUri(authority, WZ2100DocumentPaths.ROOT_ID), Root.MIME_TYPE_ITEM),
			new Intent(Intent.ACTION_VIEW).setDataAndType(
				DocumentsContract.buildDocumentUri(authority, WZ2100DocumentPaths.ROOT_DOCUMENT_ID), Document.MIME_TYPE_DIR),
		};
		for (Intent intent : candidates) {
			intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_GRANT_READ_URI_PERMISSION);
			try {
				context.startActivity(intent);
				return true;
			} catch (ActivityNotFoundException | SecurityException e) {
				Log.i(TAG, "Opening the game's folder with " + intent + " failed: " + e);
			}
		}
		return false;
	}
}
