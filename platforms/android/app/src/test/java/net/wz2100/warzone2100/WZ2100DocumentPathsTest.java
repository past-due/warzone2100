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

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;

import java.io.File;
import java.io.FileNotFoundException;
import java.io.IOException;
import java.nio.file.Files;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;

/** JVM unit tests for the documents provider's file rules (./gradlew testDebugUnitTest). */
public class WZ2100DocumentPathsTest {

	@Rule
	public TemporaryFolder temp = new TemporaryFolder();

	private File writeDir;
	private WZ2100DocumentPaths paths;

	@Before
	public void setUp() throws IOException {
		writeDir = temp.newFolder("files");
		new File(writeDir, "savegames/skirmish").mkdirs();
		new File(writeDir, "multiplay/players").mkdirs();
		new File(writeDir, "multiplay/maps").mkdirs();
		new File(writeDir, "multiplay/players/Player.sta2").createNewFile();
		new File(writeDir, "knownPlayers.db").createNewFile();
		new File(writeDir, "config").createNewFile();
		paths = new WZ2100DocumentPaths(writeDir);
	}

	private static String id(String rel) {
		return WZ2100DocumentPaths.documentId(rel);
	}

	@Test
	public void documentIds() throws FileNotFoundException {
		assertEquals("wz2100:", WZ2100DocumentPaths.ROOT_DOCUMENT_ID);
		assertEquals("savegames/skirmish", WZ2100DocumentPaths.relativePath(id("savegames/skirmish")));
		assertEquals("", WZ2100DocumentPaths.relativePath(WZ2100DocumentPaths.ROOT_DOCUMENT_ID));
		assertThrows(FileNotFoundException.class, () -> WZ2100DocumentPaths.relativePath("other:config"));
		assertThrows(FileNotFoundException.class, () -> WZ2100DocumentPaths.relativePath(null));
		assertEquals("savegames", WZ2100DocumentPaths.parentPath("savegames/skirmish"));
		assertEquals("", WZ2100DocumentPaths.parentPath("config"));
		assertEquals("config", WZ2100DocumentPaths.childPath("", "config"));
		assertEquals("savegames/x", WZ2100DocumentPaths.childPath("savegames", "x"));
	}

	@Test
	public void hidden() {
		assertTrue(WZ2100DocumentPaths.isHidden("multiplay/players"));
		assertTrue(WZ2100DocumentPaths.isHidden("multiplay/players/Player.sta2"));
		assertTrue(WZ2100DocumentPaths.isHidden("profiles"));
		assertTrue(WZ2100DocumentPaths.isHidden("profiles/a1b2c3.wz2100profile"));
		assertTrue(WZ2100DocumentPaths.isHidden("knownplayers2.db"));
		assertTrue(WZ2100DocumentPaths.isHidden("knownplayers2.db-wal"));
		assertTrue(WZ2100DocumentPaths.isHidden("cache"));
		assertTrue(WZ2100DocumentPaths.isHidden("cache/mapgencache.db"));
		assertFalse(WZ2100DocumentPaths.isHidden("profilesx"));
		assertFalse(WZ2100DocumentPaths.isHidden("favoriteMaps.json"));
		assertTrue(WZ2100DocumentPaths.isHidden("knownPlayers.db"));
		assertTrue(WZ2100DocumentPaths.isHidden("knownPlayers.db-wal"));
		assertTrue(WZ2100DocumentPaths.isHidden("stats.db"));
		assertTrue(WZ2100DocumentPaths.isHidden("stats.db-journal"));
		assertTrue(WZ2100DocumentPaths.isHidden("stats.db-shm"));
		assertFalse(WZ2100DocumentPaths.isHidden(""));
		assertFalse(WZ2100DocumentPaths.isHidden("multiplay"));
		assertFalse(WZ2100DocumentPaths.isHidden("multiplay/maps"));
		assertFalse(WZ2100DocumentPaths.isHidden("multiplay/playersX"));
		assertFalse(WZ2100DocumentPaths.isHidden("logs/knownPlayers.db"));
		assertFalse(WZ2100DocumentPaths.isHidden("stats.dbx"));
		assertFalse(WZ2100DocumentPaths.isHidden("config"));
	}

	@Test
	public void protectedFolders() {
		assertTrue(WZ2100DocumentPaths.isProtected(""));
		assertTrue(WZ2100DocumentPaths.isProtected("multiplay"));
		assertFalse(WZ2100DocumentPaths.isProtected("multiplay/maps"));
		assertFalse(WZ2100DocumentPaths.isProtected("savegames"));
	}

	@Test
	public void fileFor() throws IOException {
		assertEquals(writeDir.getCanonicalFile(), paths.fileFor(WZ2100DocumentPaths.ROOT_DOCUMENT_ID).getCanonicalFile());
		assertEquals(new File(writeDir, "savegames/skirmish").getCanonicalFile(), paths.fileFor(id("savegames/skirmish")).getCanonicalFile());
		// Hidden
		assertThrows(FileNotFoundException.class, () -> paths.fileFor(id("multiplay/players/Player.sta2")));
		assertThrows(FileNotFoundException.class, () -> paths.fileFor(id("knownPlayers.db")));
		// Hidden, reached through ".."
		assertThrows(FileNotFoundException.class, () -> paths.fileFor(id("multiplay/maps/../players/Player.sta2")));
		// Outside the write dir
		assertThrows(FileNotFoundException.class, () -> paths.fileFor(id("..")));
		assertThrows(FileNotFoundException.class, () -> paths.fileFor(id("../files-other")));
		assertThrows(FileNotFoundException.class, () -> paths.fileFor(id("savegames/../../x")));
		assertThrows(FileNotFoundException.class, () -> paths.fileFor("other:config"));
	}

	@Test
	public void symlinks() throws IOException {
		File outside = temp.newFolder("outside");
		Files.createSymbolicLink(new File(writeDir, "out").toPath(), outside.toPath());
		Files.createSymbolicLink(new File(writeDir, "profiles").toPath(), new File(writeDir, "multiplay/players").toPath());
		assertThrows(FileNotFoundException.class, () -> paths.fileFor(id("out")));
		assertThrows(FileNotFoundException.class, () -> paths.fileFor(id("profiles")));
		assertThrows(FileNotFoundException.class, () -> paths.fileFor(id("profiles/Player.sta2")));
	}

	@Test
	public void children() {
		assertTrue(WZ2100DocumentPaths.isChild("", "savegames/skirmish"));
		assertTrue(WZ2100DocumentPaths.isChild("savegames", "savegames/skirmish"));
		assertTrue(WZ2100DocumentPaths.isChild("savegames", "savegames"));
		assertFalse(WZ2100DocumentPaths.isChild("savegames", "savegamesx"));
		assertFalse(WZ2100DocumentPaths.isChild("savegames/skirmish", "savegames"));
	}

	@Test
	public void names() throws IOException {
		assertTrue(WZ2100DocumentPaths.isValidName("map.wz"));
		assertFalse(WZ2100DocumentPaths.isValidName(""));
		assertFalse(WZ2100DocumentPaths.isValidName("."));
		assertFalse(WZ2100DocumentPaths.isValidName(".."));
		assertFalse(WZ2100DocumentPaths.isValidName("a/b"));
		assertFalse(WZ2100DocumentPaths.isValidName("a\\b"));
		assertFalse(WZ2100DocumentPaths.isValidName("a\0b"));
		assertFalse(WZ2100DocumentPaths.isValidName(null));

		assertEquals("new.wz", WZ2100DocumentPaths.uniqueName(writeDir, "new.wz"));
		new File(writeDir, "map.wz").createNewFile();
		assertEquals("map (1).wz", WZ2100DocumentPaths.uniqueName(writeDir, "map.wz"));
		new File(writeDir, "map (1).wz").createNewFile();
		assertEquals("map (2).wz", WZ2100DocumentPaths.uniqueName(writeDir, "map.wz"));
		assertEquals("config (1)", WZ2100DocumentPaths.uniqueName(writeDir, "config"));
	}

	@Test
	public void mimeTypes() {
		assertEquals("application/zip", WZ2100DocumentPaths.mimeTypeForName("Map.WZ"));
		assertEquals("application/json", WZ2100DocumentPaths.mimeTypeForName("save.json"));
		assertEquals("text/plain", WZ2100DocumentPaths.mimeTypeForName("WZlog-1.txt"));
		assertEquals("audio/ogg", WZ2100DocumentPaths.mimeTypeForName("track.opus"));
		assertEquals("application/octet-stream", WZ2100DocumentPaths.mimeTypeForName("config"));
		assertEquals("application/octet-stream", WZ2100DocumentPaths.mimeTypeForName("replay.wzrp"));
	}

	@Test
	public void deleteRecursively() throws IOException {
		File dir = new File(writeDir, "mods/autoload");
		dir.mkdirs();
		new File(dir, "a.wz").createNewFile();
		assertTrue(WZ2100DocumentPaths.deleteRecursively(new File(writeDir, "mods")));
		assertFalse(new File(writeDir, "mods").exists());
		assertTrue(new File(writeDir, "multiplay/players/Player.sta2").exists());
	}
}
