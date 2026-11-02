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

import java.io.File;
import java.io.FileNotFoundException;
import java.io.IOException;
import java.util.Locale;

/**
 * The file rules of {@link WZ2100DocumentsProvider}, kept free of Android classes so they can be
 * unit-tested on the JVM: document IDs, which files are hidden, and which folders can't be
 * deleted or renamed.
 *
 * A document ID is {@link #ROOT_ID} + ":" + the path relative to the game's write dir, with "/"
 * separators ("" for the write dir itself). Every ID is checked to resolve inside the write dir.
 */
final class WZ2100DocumentPaths {

	static final String ROOT_ID = "wz2100";
	static final String ROOT_DOCUMENT_ID = ROOT_ID + ":";

	private final File base;
	private final String basePath; // canonical

	WZ2100DocumentPaths(File writeDir) throws IOException {
		this.base = writeDir.getCanonicalFile();
		this.basePath = base.getPath();
	}

	File baseDir() {
		return base;
	}

	/**
	 * Files the game keeps to itself:
	 * - player profiles (profiles/), which hold the private identity keys, and the old player
	 *   files they're made from (multiplay/players/)
	 * - the known players and activity stats databases, with SQLite's side files, and the caches
	 *   (cache/, with another database): the game keeps them open, so copying or replacing them
	 *   from outside could also corrupt them
	 */
	static boolean isHidden(String relPath) {
		if (relPath.isEmpty()) {
			return false;
		}
		for (String folder : new String[] {"profiles", "multiplay/players", "cache"}) {
			if (relPath.equals(folder) || relPath.startsWith(folder + "/")) {
				return true;
			}
		}
		return relPath.matches("(knownPlayers|knownplayers2|stats)\\.db(-journal|-wal|-shm)?");
	}

	/** The write dir itself, and folders that contain hidden files, can't be deleted or renamed. */
	static boolean isProtected(String relPath) {
		return relPath.isEmpty() || relPath.equals("multiplay");
	}

	static String relativePath(String documentId) throws FileNotFoundException {
		if (documentId == null || !documentId.startsWith(ROOT_DOCUMENT_ID)) {
			throw new FileNotFoundException("Unknown document: " + documentId);
		}
		return documentId.substring(ROOT_DOCUMENT_ID.length());
	}

	static String documentId(String relPath) {
		return ROOT_DOCUMENT_ID + relPath;
	}

	static String childPath(String parentRelPath, String name) {
		return parentRelPath.isEmpty() ? name : parentRelPath + "/" + name;
	}

	static String parentPath(String relPath) {
		int slash = relPath.lastIndexOf('/');
		return (slash < 0) ? "" : relPath.substring(0, slash);
	}

	/** A plain file name: not empty, not "." or "..", no separators or NULs. */
	static boolean isValidName(String name) {
		return name != null && !name.isEmpty() && !name.equals(".") && !name.equals("..")
			&& name.indexOf('/') < 0 && name.indexOf('\\') < 0 && name.indexOf('\0') < 0;
	}

	/** The file for a document ID. It must resolve inside the write dir and not be hidden. */
	File fileFor(String documentId) throws FileNotFoundException {
		String rel = relativePath(documentId);
		if (isHidden(rel)) {
			throw new FileNotFoundException("Not available: " + documentId);
		}
		File file = rel.isEmpty() ? base : new File(base, rel);
		String canonical;
		try {
			canonical = file.getCanonicalPath();
		} catch (IOException e) {
			throw new FileNotFoundException("Can't resolve " + documentId + ": " + e.getMessage());
		}
		if (!canonical.equals(basePath) && !canonical.startsWith(basePath + File.separator)) {
			throw new FileNotFoundException("Outside the game's folder: " + documentId);
		}
		// (canonical: a symlink can't lead outside, or into a hidden file)
		String canonicalRel = canonical.equals(basePath) ? "" : canonical.substring(basePath.length() + 1).replace(File.separatorChar, '/');
		if (isHidden(canonicalRel)) {
			throw new FileNotFoundException("Not available: " + documentId);
		}
		return file;
	}

	/** Whether child is parent itself or inside it. */
	static boolean isChild(String parentRelPath, String childRelPath) {
		return parentRelPath.isEmpty() || childRelPath.equals(parentRelPath) || childRelPath.startsWith(parentRelPath + "/");
	}

	/** A name not yet used in dir: name, else "base (1).ext", "base (2).ext", ... */
	static String uniqueName(File dir, String name) {
		if (!new File(dir, name).exists()) {
			return name;
		}
		int dot = name.lastIndexOf('.');
		String stem = (dot > 0) ? name.substring(0, dot) : name;
		String ext = (dot > 0) ? name.substring(dot) : "";
		for (int i = 1; ; ++i) {
			String candidate = stem + " (" + i + ")" + ext;
			if (!new File(dir, candidate).exists()) {
				return candidate;
			}
		}
	}

	/** The MIME type of a file, from its extension. */
	static String mimeTypeForName(String name) {
		int dot = name.lastIndexOf('.');
		String ext = (dot >= 0) ? name.substring(dot + 1).toLowerCase(Locale.ROOT) : "";
		switch (ext) {
			case "wz":
			case "zip":
				return "application/zip";
			case "json":
				return "application/json";
			case "js":
				return "text/javascript";
			case "txt":
			case "log":
			case "ini":
			case "cfg":
			case "md":
				return "text/plain";
			case "png":
				return "image/png";
			case "jpg":
			case "jpeg":
				return "image/jpeg";
			case "ogg":
			case "opus":
				return "audio/ogg";
			case "wav":
				return "audio/wav";
			case "webm":
				return "video/webm";
			case "ogv":
				return "video/ogg";
			default:
				return "application/octet-stream";
		}
	}

	/**
	 * Deletes a file, or a folder and everything in it. Only for unprotected documents: hidden files
	 * are only ever inside protected folders (see isProtected).
	 */
	static boolean deleteRecursively(File file) {
		File[] children = file.listFiles();
		if (children != null) {
			for (File child : children) {
				if (!deleteRecursively(child)) {
					return false;
				}
			}
		}
		return file.delete();
	}
}
