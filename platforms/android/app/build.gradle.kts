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

// Builds the Android app around the native game (libmain.so) and its data.
//
// The native code and data are built by the project's own CMake build (with vcpkg for
// dependencies), driven from the tasks below, not by AGP's externalNativeBuild: the build also
// produces the game data and translations, needs vcpkg's host tools, and must stay identical to
// the desktop build's configuration.

import com.android.build.api.artifact.SingleArtifact
import com.android.build.api.variant.BuiltArtifactsLoader
import com.android.build.api.variant.FilterConfiguration
import com.android.build.api.variant.VariantOutputConfiguration
import java.io.File
import java.net.HttpURLConnection
import java.net.URI
import java.nio.file.Files
import java.nio.file.StandardCopyOption
import java.security.MessageDigest
import java.nio.file.attribute.PosixFilePermission
import java.time.LocalDate
import java.time.ZoneOffset

plugins {
	id("com.android.application")
}

val repoRoot: File = rootDir.parentFile.parentFile

fun wzProp(name: String, default: String? = null): String? =
	(project.findProperty(name) as String?)?.takeIf { it.isNotBlank() } ?: default

// Android 10: Google's recommended baseline for Vulkan (1.1 is required on new 64-bit devices from Android 10).
// Must match VCPKG_CMAKE_SYSTEM_VERSION in .ci/vcpkg/overlay-triplets/*-android.cmake
val wzMinSdk = 29
val wzAbis: List<String> = wzProp("wz.abis", "arm64-v8a")!!.split(",").map { it.trim() }.filter { it.isNotEmpty() }
val wzCmakeBuildType: String = wzProp("wz.cmakeBuildType", "Release")!!
val wzCmake: String = wzProp("wz.cmake", "cmake")!!
// Package the APKs from native outputs staged by an earlier build (stageNative), without building anything
// native: CI builds each ABI in its own job, then packages all the APKs, including the universal one, in one
val wzPackageOnly: Boolean = wzProp("wz.packageOnly", "false")!!.toBoolean()
// Optional: reuse existing vcpkg_installed trees (dependencies built ahead of time). In manifest mode,
// vcpkg keeps one target triplet per install root (installing another one removes the first), so
// "{abi}" in the path is replaced by the ABI, for a tree per ABI.
val wzVcpkgInstalledDir: String? = wzProp("wz.vcpkgInstalledDir", System.getenv("WZ_VCPKG_INSTALLED_DIR"))
fun prebuiltVcpkgInstalledDir(abi: String): File? = wzVcpkgInstalledDir?.let { File(it.replace("{abi}", abi)) }

// vcpkg triplet of the build machine (for host tools such as basisu and protoc, without debug builds of them)
fun vcpkgHostTriplet(): String {
	val os = System.getProperty("os.name").lowercase()
	val arch = System.getProperty("os.arch").lowercase()
	val cpu = if (arch == "aarch64" || arch == "arm64") "arm64" else "x64"
	return when {
		os.contains("mac") -> "$cpu-osx-release"
		os.contains("windows") -> if (cpu == "x64") "x64-windows-release" else "$cpu-windows"
		else -> "$cpu-linux-release"
	}
}

// The SDK, and the NDK of ndkVersion (only read while tasks run)
fun sdkDir(): File = androidComponents.sdkComponents.sdkDirectory.get().asFile
fun ndkDir(): File = androidComponents.sdkComponents.ndkDirectory.get().asFile

// A tool from the NDK's LLVM toolchain. libmain.so is stripped here (llvm-strip) rather than by AGP,
// so the build manifest can hash exactly the library that goes into the APK. Its debug info is
// split off (llvm-objcopy) for the debug symbols archive.
fun ndkLlvmTool(ndkDir: File, name: String): File {
	val os = System.getProperty("os.name").lowercase()
	val (hostTag, exe) = when {
		os.contains("mac") -> "darwin-x86_64" to name
		os.contains("windows") -> "windows-x86_64" to "$name.exe"
		else -> "linux-x86_64" to name
	}
	return File(ndkDir, "toolchains/llvm/prebuilt/$hostTag/bin/$exe").takeIf { it.canExecute() }
		?: throw GradleException("$name not found in the NDK: $ndkDir")
}

// MARK: applicationId
//
// Only official builds use the official applicationId and the plain "Warzone 2100" name: builds of the
// official repository (from Git, or from its source tarball, whose build_tools/autorevision.cache records
// the origin) with -Pwz.official=true. The project's CI passes it for its own builds (not pull requests),
// and so does a rebuild that must match a release byte for byte.
//
// Any other build of the official repository's source (ex. a local build of a clone, modified or not) gets
// the unofficial placeholder. Builds from a fork get an applicationId derived from the fork, and builds with
// no origin information get the placeholder too.
//
// -Pwz.applicationId overrides the derived ID. An official build can only use the official one, and any other
// build using it is still named unofficial.
val wzOfficialApplicationId = "net.wz2100.warzone2100"
// The official repository's origin, normalized (see normalizeOrigin)
val wzOfficialOrigin = "github.com/warzone2100/warzone2100"
// No origin known: ".local" is reserved (mDNS) and can't be registered, so this is nobody's domain
val wzUnknownOriginApplicationId = "local.warzone2100.unofficial"

// The revision info the native build records (VCS_ORIGIN, VCS_MOST_RECENT_COMMIT_DATE, ...): from Git,
// or from build_tools/autorevision.cache in a source tarball. Empty if neither is available.
fun readVcsInfo(): Map<String, String> {
	val result = providers.exec {
		commandLine(wzCmake,
			"-DCACHEFILE=${File(repoRoot, "build_tools/autorevision.cache").absolutePath}",
			"-DSKIPUPDATECACHE=1", "-DVAROUT=1",
			"-P", File(repoRoot, "build_tools/autorevision.cmake").absolutePath)
		workingDir = repoRoot
		isIgnoreExitValue = true
	}
	if (result.result.get().exitValue != 0) {
		return emptyMap()
	}
	return result.standardOutput.asText.get().lineSequence()
		.map { it.trim().removePrefix("-- ") }
		.filter { it.startsWith("VCS_") && it.contains("=") }
		.associate { it.substringBefore("=") to it.substringAfter("=").trim() }
		.filterValues { it.isNotEmpty() }
}
val vcsInfo = readVcsInfo()
fun vcsOrigin(): String? = vcsInfo["VCS_ORIGIN"]

// "github.com/Owner/Repo", "github.com:Owner/Repo" (SSH) or "host:2222/owner/repo" -> "host/owner/repo", lowercase
fun normalizeOrigin(origin: String): String =
	origin.trim().lowercase()
		.replace(Regex("^([^/:]+):[0-9]+/"), "$1/")
		.replace(Regex("^([^/:]+):"), "$1/")
		.trimEnd('/')

// One applicationId segment: letters, digits and underscores, starting with a letter, and not a Java keyword
val javaKeywords = setOf("abstract", "assert", "boolean", "break", "byte", "case", "catch", "char", "class", "const",
	"continue", "default", "do", "double", "else", "enum", "extends", "false", "final", "finally", "float", "for",
	"goto", "if", "implements", "import", "instanceof", "int", "interface", "long", "native", "new", "null",
	"package", "private", "protected", "public", "return", "short", "static", "strictfp", "super", "switch",
	"synchronized", "this", "throw", "throws", "transient", "true", "try", "void", "volatile", "while")
fun applicationIdSegment(text: String): String? {
	var segment = text.lowercase().replace(Regex("[^a-z0-9_]"), "_")
	if (segment.isEmpty()) {
		return null
	}
	if (!segment[0].isLetter()) {
		segment = "x$segment"
	}
	return if (segment in javaKeywords) "${segment}_" else segment
}

// "github.com/alice/warzone2100" -> "io.github.alice.warzone2100" (the fork owner's own <owner>.github.io
// domain, reversed). Other hosts: reversed host, then the path ("codeberg.org/bob/wz" -> "org.codeberg.bob.wz")
fun forkApplicationId(normalizedOrigin: String): String? {
	val parts = normalizedOrigin.split("/").filter { it.isNotEmpty() }
	if (parts.size < 2) {
		return null
	}
	val hostSegments = if (parts[0] == "github.com") listOf("io", "github") else parts[0].split(".").reversed()
	val segments = (hostSegments + parts.drop(1)).map { applicationIdSegment(it) ?: return null }
	return segments.joinToString(".")
}

val wzOfficialBuild: Boolean = wzProp("wz.official", "false")!!.toBoolean()

fun resolveApplicationId(): String {
	val origin = vcsOrigin()
	val overrideId = wzProp("wz.applicationId")
	if (wzOfficialBuild) {
		if (origin == null || normalizeOrigin(origin) != wzOfficialOrigin) {
			throw GradleException("-Pwz.official=true is only for builds of the official repository (origin: ${origin ?: "unknown"})")
		}
		if (overrideId != null && overrideId != wzOfficialApplicationId) {
			throw GradleException("-Pwz.official=true builds use $wzOfficialApplicationId, not -Pwz.applicationId=$overrideId")
		}
		if (vcsInfo["VCS_WC_MODIFIED"] == "1") {
			logger.warn("applicationId: $wzOfficialApplicationId (-Pwz.official=true), but the working tree has uncommitted changes")
		}
		logger.lifecycle("applicationId: $wzOfficialApplicationId (official build, origin: $origin)")
		return wzOfficialApplicationId
	}
	overrideId?.let {
		logger.lifecycle("applicationId: $it (from wz.applicationId)")
		return it
	}
	if (origin == null) {
		logger.warn("applicationId: no Git origin or build_tools/autorevision.cache found - using $wzUnknownOriginApplicationId " +
			"(the official repository's builds use $wzOfficialApplicationId). Set -Pwz.applicationId to choose one.")
		return wzUnknownOriginApplicationId
	}
	val normalized = normalizeOrigin(origin)
	if (normalized == wzOfficialOrigin) {
		logger.lifecycle("applicationId: $wzOfficialApplicationId is only for the project's own builds (-Pwz.official=true): " +
			"this build of the official repository's source uses $wzUnknownOriginApplicationId")
		return wzUnknownOriginApplicationId
	}
	val forkId = forkApplicationId(normalized)
		?: throw GradleException("Cannot derive an applicationId from the origin \"$origin\": set -Pwz.applicationId")
	logger.lifecycle("applicationId: $forkId (fork build, origin: $origin). The official repository's builds use $wzOfficialApplicationId.")
	return forkId
}

val wzApplicationId = resolveApplicationId()

// Official builds default to the project's distributor and build manifest publisher, as its CI passes them.
// NOTE: A rebuild that must match a release byte for byte relies on these defaults.
val wzDistributor: String = wzProp("wz.distributor", if (wzOfficialBuild) "wz2100.net" else "UNKNOWN")!!
val wzBuildManifestPublisher: String? = wzProp("wz.buildManifestPublisher", if (wzOfficialBuild) "wz2100-project" else null)
// Crash reporting (Sentry), in official builds as on desktop. Only official builds have the project's DSN.
val wzSentry: Boolean = wzProp("wz.sentry", wzOfficialBuild.toString())!!.toBoolean()

// MARK: Build channel
//
// What kind of build this is (-Pwz.channel). It picks an applicationId suffix, so that each kind installs
// alongside the others, with its own data and its own signing key, and a name that tells them apart in
// the launcher, the system settings and the Files app:
//
// - release: tagged releases, and rebuilds from source (the default). No suffix.
// - dev:     CI builds of the main branch, signed with the dev key. ".dev"
// - pr:      CI builds of pull requests. ".pr", and -Pwz.prNumber puts the number in the name. CI
//            leaves them unsigned, and testers sign them with their own key: one PR build can replace
//            another, and none can replace a dev or release build.
//
// Builds without -Pwz.official=true are "unofficial". The debug build type adds
// ".debug" on top, so a local debug build doesn't collide with an installed (differently signed) CI
// build. -Pwz.appName replaces the whole name.
val wzChannel: String = wzProp("wz.channel", "release")!!
val wzChannelIdSuffix: String = when (wzChannel) {
	"release" -> ""
	"dev" -> ".dev"
	"pr" -> ".pr"
	else -> throw GradleException("Unknown wz.channel \"$wzChannel\" (expected release, dev or pr)")
}
val wzPrNumber: String? = wzProp("wz.prNumber")?.also {
	if (!it.matches(Regex("[0-9]+"))) {
		throw GradleException("wz.prNumber must be a number, not \"$it\"")
	}
}

fun wzAppName(debugBuild: Boolean): String {
	wzProp("wz.appName")?.let { return it }
	val tags = buildList {
		if (!wzOfficialBuild) add("unofficial")
		when (wzChannel) {
			"dev" -> add("dev")
			"pr" -> add(if (wzPrNumber != null) "PR #$wzPrNumber" else "PR")
		}
		if (debugBuild) add("debug")
	}
	return if (tags.isEmpty()) "Warzone 2100" else "Warzone 2100 (${tags.joinToString(" ")})"
}

// A value for a string resource: aapt2 treats quotes, backslashes and a leading @ or ? specially
fun androidStringResource(text: String): String =
	text.replace("\\", "\\\\").replace("'", "\\'").replace("\"", "\\\"")
		.let { if (it.startsWith("@") || it.startsWith("?")) "\\$it" else it }

logger.lifecycle("Build channel: $wzChannel (applicationId ${wzApplicationId + wzChannelIdSuffix}, name \"${wzAppName(false)}\")")

// MARK: Version
//
// versionCode: Android doesn't install an update with a lower versionCode than the installed app's, and
// app stores only offer an update with a higher one, so it must increase from build to build
// within each channel (each has its own applicationId). It never needs to match the version users see.
// Every APK's code is a "base" followed by an ABI digit: universal 0, arm64-v8a 1, x86_64 2. So the APKs of
// one build never share a code, and a device that runs both ABIs prefers its own (as Google recommends).
// The base:
//
// - Tagged releases (release channel, on a tag): worked out from the tag name alone, in version order:
//   ((major * 100 + minor) * 100 + patch) * 100 + stage, where the stage is N for betaN (1-49), 50 + N for
//   rcN (1-48), and 99 for the release itself. So 4.7.0-beta2 < 4.7.0-rc1 < 4.7.0 < 4.7.1, and a 4.6.x
//   hotfix tagged after 4.7.0 stays below it. Majors up to 209 keep every code below 2100000000 (Google
//   Play's limit, which other tools may assume too). Anyone can work out a release's code from its tag.
// - Everything else (dev and pull request builds, and untagged builds): the commit count. That needs the
//   full history: a shallow clone's count is too small.
//
// versionName: the tag for tagged releases, otherwise "<branch, or prN>-<commit count>-<short hash>".
// -Pwz.versionCode (the base: the ABI digit is still added) and -Pwz.versionName override them.
val wzAbiVersionDigits = mapOf("arm64-v8a" to 1, "x86_64" to 2) // (the universal APK: 0)

fun releaseVersionCodeBase(tag: String): Int {
	val match = Regex("""v?([0-9]+)\.([0-9]+)\.([0-9]+)(?:-(beta|rc)([0-9]+))?""").matchEntire(tag)
		?: throw GradleException("Cannot derive a versionCode from the tag \"$tag\" (expected X.Y.Z, X.Y.Z-betaN or " +
			"X.Y.Z-rcN): set -Pwz.versionCode")
	val (major, minor, patch) = (1..3).map { match.groupValues[it].toInt() }
	val n = match.groupValues[5].toIntOrNull()
	val stage = when (match.groupValues[4]) {
		"beta" -> n!!.takeIf { it in 1..49 }
		"rc" -> n!!.takeIf { it in 1..48 }?.let { 50 + it }
		else -> 99
	}
	if (stage == null || major > 209 || minor > 99 || patch > 99) {
		throw GradleException("The tag \"$tag\" is outside the versionCode scheme (major <= 209, minor and patch <= 99, " +
			"beta1-49, rc1-48): set -Pwz.versionCode")
	}
	return ((major * 100 + minor) * 100 + patch) * 100 + stage
}

data class WzVersion(val codeBase: Int, val name: String)

fun resolveVersion(): WzVersion {
	val tag = vcsInfo["VCS_TAG"]
	val commitCount = vcsInfo["VCS_COMMIT_COUNT"]?.toIntOrNull()
	val taggedRelease = wzChannel == "release" && tag != null
	if (!taggedRelease && commitCount != null && vcsInfo["VCS_REPO_IS_SHALLOW"] == "1") {
		logger.warn("Version: this is a shallow clone, so its commit count ($commitCount), and with it the versionCode, is too small")
	}
	val codeBase = wzProp("wz.versionCode")?.let {
		it.toIntOrNull()?.takeIf { base -> base in 1..209_999_999 }
			?: throw GradleException("wz.versionCode must be a number from 1 to 209999999 (the ABI digit is added to it), not \"$it\"")
	} ?: when {
		taggedRelease -> releaseVersionCodeBase(tag!!)
		commitCount != null -> commitCount
		else -> {
			logger.warn("Version: no Git history or build_tools/autorevision.cache, so the versionCode is 1 (set -Pwz.versionCode)")
			1
		}
	}
	val name = wzProp("wz.versionName") ?: when {
		taggedRelease -> tag!!
		commitCount != null -> {
			val label = if (wzChannel == "pr") "pr${wzPrNumber.orEmpty()}" else vcsInfo["VCS_BRANCH"] ?: tag ?: "unknown"
			listOfNotNull(label.replace(Regex("[^A-Za-z0-9._-]"), "_"), commitCount.toString(), vcsInfo["VCS_SHORT_HASH"])
				.joinToString("-")
		}
		else -> "0.0.0"
	}
	return WzVersion(codeBase, name)
}

val wzVersion = resolveVersion()
logger.lifecycle("Version: ${wzVersion.name} (versionCode ${wzVersion.codeBase}<ABI digit>)")

// MARK: Reproducible builds
//
// SOURCE_DATE_EPOCH for the native build (Clang's __DATE__ / __TIME__, CMake's string(TIMESTAMP)):
// midnight UTC of the most recent commit's date, so rebuilding the same commit - from Git or from the
// source tarball - gives the same value. It replaces any SOURCE_DATE_EPOCH from the environment, so
// that different build environments agree. -Pwz.sourceDateEpoch sets it explicitly.
val wzSourceDateEpoch: String? = wzProp("wz.sourceDateEpoch") ?: vcsInfo["VCS_MOST_RECENT_COMMIT_DATE"]?.let { date ->
	runCatching { LocalDate.parse(date).atStartOfDay(ZoneOffset.UTC).toEpochSecond().toString() }.getOrNull()
}
if (wzSourceDateEpoch != null) {
	logger.lifecycle("SOURCE_DATE_EPOCH: $wzSourceDateEpoch")
} else {
	logger.warn("No commit date (Git or build_tools/autorevision.cache) and no -Pwz.sourceDateEpoch: the native build embeds the current date and time, so it isn't reproducible")
}

val isWindowsHost = System.getProperty("os.name").lowercase().contains("windows")

// Runs a command with umask 022, so the files the build generates get the same permissions on every
// machine (the data archives record them)
fun reproducibleCommand(command: List<String>): List<String> =
	if (isWindowsHost) command else listOf("/bin/sh", "-c", "umask 022 && exec \"\$@\"", "sh") + command

// The archives also record the permissions of the source files, which come from the umask at checkout
runCatching {
	val perms = Files.getPosixFilePermissions(File(repoRoot, "CMakeLists.txt").toPath())
	if (PosixFilePermission.OTHERS_READ !in perms) {
		logger.warn("The source tree's files aren't world-readable (checked out with a restrictive umask?): the data archives record file permissions, so the APK won't match other builds")
	}
}

val vcpkgTriplets = mapOf(
	"arm64-v8a" to "arm64-android",
	"x86_64" to "x64-android",
)

android {
	namespace = "net.wz2100.warzone2100"
	compileSdk = 36
	// The exact NDK the native code is built with. Reproducing an APK needs this very version, so every
	// release publishes it in warzone2100_android_version.json (see below). CI reads it from here.
	ndkVersion = "29.0.14206865"

	defaultConfig {
		applicationId = wzApplicationId + wzChannelIdSuffix
		minSdk = wzMinSdk
		targetSdk = 36
		// (Each APK's own versionCode, with its ABI digit, is set below, in androidComponents)
		versionCode = wzVersion.codeBase * 10
		versionName = wzVersion.name
		resValue("string", "app_name", androidStringResource(wzAppName(debugBuild = false)))
	}

	// (Java only: no Kotlin compilation, and no Kotlin standard library in the APK)
	enableKotlin = false

	buildFeatures {
		resValues = true
	}

	buildTypes {
		getByName("release") {
			// No signingConfig: release builds are produced unsigned and signed separately (see CI)
			isMinifyEnabled = false
		}
		getByName("debug") {
			applicationIdSuffix = ".debug"
			versionNameSuffix = "-debug"
			resValue("string", "app_name", androidStringResource(wzAppName(debugBuild = true)))
		}
	}

	compileOptions {
		sourceCompatibility = JavaVersion.VERSION_17
		targetCompatibility = JavaVersion.VERSION_17
	}

	sourceSets {
		getByName("main") {
			jniLibs.srcDir(layout.buildDirectory.dir("wz/jniLibs").get().asFile)
			assets.srcDir(layout.buildDirectory.dir("wz/assets").get().asFile)
			res.srcDir(layout.buildDirectory.dir("wz/res").get().asFile)
		}
	}

	androidResources {
		// Archives are mounted straight from the APK, so they must be stored uncompressed
		noCompress += listOf("wz")
	}

	packaging {
		jniLibs {
			// Keep libmain.so uncompressed and page-aligned in the APK (it is mapped from there)
			useLegacyPackaging = false
			// Already stripped by installNative_<abi>. AGP must package it unchanged, because the build
			// manifest (assets/buildmanifest/) records its hash
			keepDebugSymbols += "**/libmain.so"
		}
	}

	splits {
		abi {
			isEnable = wzAbis.size > 1
			reset()
			include(*wzAbis.toTypedArray())
			isUniversalApk = true
		}
	}

	lint {
		// The native build tasks run outside of AGP, so lint has nothing useful to say about them
		checkReleaseBuilds = false
	}
}

dependencies {
	// SDL's Java classes, built by vcpkg's SDL3 port together with (and matching) the native library
	val sdlJava = fileTree(layout.buildDirectory.dir("wz/sdl-java")) { include("SDL3-*.jar") }
	implementation(if (wzPackageOnly) sdlJava else sdlJava.builtBy("stageSdlJava"))

	// JVM unit tests (./gradlew testDebugUnitTest), ex. for WZ2100DocumentPaths
	testImplementation("junit:junit:4.13.2")
}

// MARK: Proprietary SDKs
//
// Proprietary SDKs that an APK would bundle (Google Play services, Firebase, Play Core and Billing, ad SDKs).
// Resolving any of them (Maven modules, directly or as a transitive dependency) stops the build.
val wzProprietaryGroups = listOf(
	"com.google.android.gms", // Play services (ads, games and others)
	"com.google.firebase",
	"com.google.android.play", // Play Core, Integrity, In-App Review, In-App Updates
	"com.android.billingclient", // Play Billing
	"com.google.android.ump", // User Messaging Platform (ad consent)
	"com.google.mlkit",
	"com.google.android.libraries.places",
	"com.google.android.recaptcha",
	"com.google.android.libraries.identity.googleid", // Sign in with Google
	"com.applovin",
	"com.unity3d",
	"com.ironsource",
	"com.appsflyer",
	"com.chartboost",
	"com.vungle",
	"com.inmobi",
	"com.hyprmx.android",
	"com.startapp",
	"com.amazon.device", // Amazon Appstore SDK
	"com.facebook.android", // Facebook SDK and Audience Network
)

fun isWzProprietaryGroup(group: String): Boolean =
	wzProprietaryGroups.any { group == it || group.startsWith("$it.") }

configurations.matching { it.name.endsWith("RuntimeClasspath") || it.name.endsWith("CompileClasspath") }.configureEach {
	val configurationName = name
	resolutionStrategy.eachDependency {
		if (isWzProprietaryGroup(requested.group)) {
			throw GradleException(
				"${requested.group}:${requested.name} (in $configurationName) is a proprietary SDK, which Warzone 2100 can't bundle.\n" +
				"Warzone 2100 is under the GPL (GPL-3.0-or-later with additional terms under Section 7), so everything an " +
				"APK bundles must be under GPL-compatible terms."
			)
		}
	}
}

fun nativeBuildDir(abi: String) = layout.buildDirectory.dir("wz/native/$abi")

fun vcpkgInstalledDir(abi: String): File =
	prebuiltVcpkgInstalledDir(abi) ?: nativeBuildDir(abi).get().dir("vcpkg_installed").asFile

fun sdlJavaDir(): File =
	File(vcpkgInstalledDir(wzAbis.first()), "${vcpkgTriplets.getValue(wzAbis.first())}/share/java/SDL3")

fun runCommand(command: List<String>) {
	val builder = ProcessBuilder(reproducibleCommand(command)).inheritIO()
	wzSourceDateEpoch?.let { builder.environment()["SOURCE_DATE_EPOCH"] = it }
	val process = builder.start()
	val exitCode = process.waitFor()
	if (exitCode != 0) {
		throw GradleException("Command failed ($exitCode): ${command.joinToString(" ")}")
	}
}

fun requireVcpkgRoot(): String =
	wzProp("wz.vcpkgRoot", System.getenv("VCPKG_ROOT"))
		?: throw GradleException("Set VCPKG_ROOT (or -Pwz.vcpkgRoot) to a vcpkg checkout")

// Prebuilt data packages (ex. the high-res terrain, high.wz), pinned in data/WZPrebuiltPackages.cmake: downloaded
// and checked here once for all ABIs, then handed to each ABI's CMake configure through
// WZ_DOWNLOAD_PREBUILT_PACKAGES_ASSET_DIR, as the Flatpak build does. (Otherwise each ABI's configure downloads
// its own copy.) -Pwz.prebuiltPackagesDir points at a folder of pre-staged packages (ex. a CI cache): verified
// copies there are used as they are, and missing ones are downloaded into it, unless Gradle runs --offline.
data class WzPrebuiltPackage(val name: String, val url: String, val sha512: String) {
	// (data/CMakeLists.txt looks for the package under this name in the asset dir)
	val fileName: String get() = url.substringAfterLast('/')
}

val wzPrebuiltPackagesPins = File(repoRoot, "data/WZPrebuiltPackages.cmake")

fun readPrebuiltPackages(): List<WzPrebuiltPackage> {
	// set(WZ_PREBUILT_<NAME>_DL_URL "...") / set(WZ_PREBUILT_<NAME>_DL_SHA512 "...")
	val values = Regex("""^\s*set\(\s*WZ_PREBUILT_(\w+)_DL_(URL|SHA512)\s+"([^"]+)"\s*\)""", RegexOption.MULTILINE)
		.findAll(wzPrebuiltPackagesPins.readText())
		.associate { (it.groupValues[1] to it.groupValues[2]) to it.groupValues[3] }
	return values.keys.map { it.first }.distinct().sorted().map { name ->
		WzPrebuiltPackage(name,
			values[name to "URL"] ?: throw GradleException("$wzPrebuiltPackagesPins: no URL for $name"),
			(values[name to "SHA512"] ?: throw GradleException("$wzPrebuiltPackagesPins: no SHA512 for $name")).lowercase())
	}
}

val wzPrebuiltPackagesDir: File = wzProp("wz.prebuiltPackagesDir")?.let { File(it).absoluteFile }
	?: layout.buildDirectory.dir("wz/prebuilt-packages").get().asFile

fun sha512Hex(file: File): String {
	val digest = MessageDigest.getInstance("SHA-512")
	file.inputStream().use { input ->
		val buffer = ByteArray(1 shl 20)
		while (true) {
			val n = input.read(buffer)
			if (n < 0) break
			digest.update(buffer, 0, n)
		}
	}
	return digest.digest().joinToString("") { "%02x".format(it) }
}

fun downloadPrebuiltPackage(pkg: WzPrebuiltPackage, target: File) {
	val partial = File(target.parentFile, "${target.name}.part")
	var lastError: String? = null
	for (attempt in 1..3) {
		try {
			val connection = URI(pkg.url).toURL().openConnection() as HttpURLConnection
			connection.connectTimeout = 30_000
			connection.readTimeout = 60_000
			connection.instanceFollowRedirects = true // (GitHub release assets redirect to another https host)
			val status = connection.responseCode
			if (status != HttpURLConnection.HTTP_OK) {
				lastError = "HTTP $status"
				connection.disconnect()
				continue
			}
			connection.inputStream.use { input -> partial.outputStream().use { input.copyTo(it, 1 shl 20) } }
			val actual = sha512Hex(partial)
			if (actual != pkg.sha512) {
				partial.delete()
				throw GradleException("${pkg.url}: unexpected SHA-512 $actual (expected ${pkg.sha512}, from $wzPrebuiltPackagesPins)")
			}
			Files.move(partial.toPath(), target.toPath(), StandardCopyOption.REPLACE_EXISTING, StandardCopyOption.ATOMIC_MOVE)
			return
		} catch (e: java.io.IOException) {
			lastError = e.toString()
			logger.warn("Download of ${pkg.url} failed (attempt $attempt): $lastError")
		}
	}
	partial.delete()
	throw GradleException("Couldn't download ${pkg.url} ($lastError). Stage it as $target to build without the download.")
}

val fetchPrebuiltPackages = tasks.register("fetchPrebuiltPackages") {
	group = "warzone2100"
	description = "Downloads and checks the prebuilt data packages (data/WZPrebuiltPackages.cmake)"
	inputs.file(wzPrebuiltPackagesPins)
	outputs.upToDateWhen { false } // cheap to check, and the folder may be shared (-Pwz.prebuiltPackagesDir)
	val offline = gradle.startParameter.isOffline
	doLast {
		wzPrebuiltPackagesDir.mkdirs()
		for (pkg in readPrebuiltPackages()) {
			val target = File(wzPrebuiltPackagesDir, pkg.fileName)
			if (target.isFile) {
				if (sha512Hex(target) == pkg.sha512) {
					logger.info("Prebuilt package ${pkg.fileName}: already staged in $wzPrebuiltPackagesDir")
					continue
				}
				logger.warn("Prebuilt package $target doesn't match ${pkg.sha512.take(16)}…, replacing it")
				target.delete()
			}
			if (offline) {
				throw GradleException("Prebuilt package ${pkg.fileName} isn't staged in $wzPrebuiltPackagesDir, and Gradle " +
					"runs --offline. Download ${pkg.url} there (SHA-512 ${pkg.sha512}).")
			}
			logger.lifecycle("Downloading prebuilt package ${pkg.url}")
			downloadPrebuiltPackage(pkg, target)
		}
	}
}

val stageIcon = tasks.register<Copy>("stageIcon") {
	from(File(repoRoot, "icons/warzone2100.large.png"))
	into(layout.buildDirectory.dir("wz/res/mipmap-xxxhdpi"))
	rename { "ic_launcher.png" }
}

val nativeInstallTasks = wzAbis.map { abi ->
	val triplet = vcpkgTriplets[abi] ?: throw GradleException("Unsupported ABI: $abi")
	val buildDir = nativeBuildDir(abi)

	val configure = tasks.register<Exec>("configureNative_$abi") {
		group = "warzone2100"
		description = "Configures the native build for $abi"
		outputs.upToDateWhen { false } // CMake / Ninja handle incremental builds
		dependsOn(fetchPrebuiltPackages)
		doFirst {
			buildDir.get().asFile.mkdirs()
			val ndk = ndkDir()
			environment("ANDROID_NDK_HOME", ndk.absolutePath)
			environment("ANDROID_HOME", sdkDir().absolutePath)
			// (The overlay triplets pass ANDROID_HOME through to vcpkg's SDL3 port, which uses it to build SDL3.jar)
			val args = mutableListOf(
				wzCmake,
				"-S", repoRoot.absolutePath,
				"-B", buildDir.get().asFile.absolutePath,
				"-G", "Ninja",
				"-DCMAKE_BUILD_TYPE=$wzCmakeBuildType",
				"-DCMAKE_TOOLCHAIN_FILE=${requireVcpkgRoot()}/scripts/buildsystems/vcpkg.cmake",
				"-DVCPKG_CHAINLOAD_TOOLCHAIN_FILE=${ndk.absolutePath}/build/cmake/android.toolchain.cmake",
				"-DVCPKG_TARGET_TRIPLET=$triplet",
				"-DVCPKG_HOST_TRIPLET=${wzProp("wz.vcpkgHostTriplet", vcpkgHostTriplet())}",
				"-DANDROID_ABI=$abi",
				"-DANDROID_PLATFORM=android-$wzMinSdk",
				"-DANDROID_STL=c++_static",
				"-DWZ_DISTRIBUTOR=$wzDistributor",
				"-DWZ_PROJECT_BUILD=${if (wzOfficialBuild) "ON" else "OFF"}",
				"-DWZ_BUILD_SENTRY=${if (wzSentry) "ON" else "OFF"}",
				// No git clones at configure time: every dependency comes through vcpkg (ex. vulkan-headers)
				"-DWZ_DISABLE_FETCHCONTENT_GIT_CLONE=ON",
				// The prebuilt data packages, already downloaded and checked by fetchPrebuiltPackages
				"-DWZ_DOWNLOAD_PREBUILT_PACKAGES_ASSET_DIR=${wzPrebuiltPackagesDir.absolutePath}",
			)
			if (wzSentry) {
				// (sentry-native's default transport on Android is none)
				args += "-DSENTRY_TRANSPORT=curl"
				// The sentry-native source, already downloaded (ex. to build offline): checked against its pinned
				// SHA-512 (.sentrynative), as when CMake downloads it
				wzProp("wz.sentryArchive")?.let { args += "-DWZ_SENTRY_PREDOWNLOADED_SENTRY_ARCHIVE=${File(it).absolutePath}" }
			}
			// The Vulkan shaders are compiled with the glslc and spirv-opt that vcpkg builds for the host
			// (host dependencies in vcpkg.json), so every build compiles the same shaders. -Pwz.glslc uses
			// another glslc. Otherwise, any earlier choice cached by CMake is dropped, so it finds vcpkg's.
			args += wzProp("wz.glslc")?.let { "-DGLSLC=$it" } ?: "-UGLSLC"
			args += "-USPIRV_OPT"
			wzBuildManifestPublisher?.let { args += "-DWZ_BUILDMANIFEST_PUBLISHER=$it" }
			prebuiltVcpkgInstalledDir(abi)?.let { installed ->
				if (!File(installed, triplet).isDirectory) {
					throw GradleException("$installed has no $triplet packages. (In manifest mode, vcpkg keeps one target " +
						"triplet per install root, so with several ABIs, give each its own: " +
						"-Pwz.vcpkgInstalledDir=/path/to/{abi}/vcpkg_installed)")
				}
				args += "-DVCPKG_INSTALLED_DIR=${installed.absolutePath}"
				args += "-DVCPKG_MANIFEST_INSTALL=OFF"
			}
			// CMake caches what find_package() found, so after a switch to another vcpkg_installed tree
			// (ex. -Pwz.vcpkgInstalledDir added or changed), configure from scratch
			val cache = File(buildDir.get().asFile, "CMakeCache.txt")
			val cachedInstalledDir = if (cache.isFile) {
				cache.readLines().firstOrNull { it.startsWith("VCPKG_INSTALLED_DIR:") }?.substringAfter("=")
			} else null
			if (cachedInstalledDir != null && File(cachedInstalledDir).absoluteFile != vcpkgInstalledDir(abi).absoluteFile) {
				logger.lifecycle("$abi: vcpkg_installed changed ($cachedInstalledDir -> ${vcpkgInstalledDir(abi)}), configuring from scratch")
				cache.delete() // (like "cmake --fresh", which needs CMake 3.24)
			}
			wzSourceDateEpoch?.let { environment("SOURCE_DATE_EPOCH", it) }
			commandLine(reproducibleCommand(args))
		}
	}

	val build = tasks.register<Exec>("buildNative_$abi") {
		group = "warzone2100"
		description = "Builds the native game and data for $abi"
		dependsOn(configure)
		outputs.upToDateWhen { false }
		wzSourceDateEpoch?.let { environment("SOURCE_DATE_EPOCH", it) }
		commandLine(reproducibleCommand(listOf(wzCmake, "--build", buildDir.get().asFile.absolutePath)))
	}

	tasks.register("installNative_$abi") {
		group = "warzone2100"
		description = "Installs the native build for $abi into its staging prefix"
		dependsOn(build)
		doLast {
			val dir = buildDir.get().asFile
			val prefix = File(dir, "install")
			prefix.deleteRecursively()
			for (component in listOf("Core", "Data", "Languages")) {
				runCommand(listOf(wzCmake, "--install", dir.absolutePath, "--component", component, "--prefix", prefix.absolutePath))
			}
			val lib = prefix.walkTopDown().firstOrNull { it.isFile && it.name == "libmain.so" }
				?: throw GradleException("libmain.so was not installed for $abi")
			// Debug info only, for symbolicating native crashes (packageDebugSymbols). It has the same
			// GNU build ID as the stripped library, which is how tombstones, ndk-stack, llvm-symbolizer
			// and Sentry match the two up.
			val symbolsDir = layout.buildDirectory.dir("wz/symbols/$abi").get().asFile
			symbolsDir.deleteRecursively()
			symbolsDir.mkdirs()
			runCommand(listOf(ndkLlvmTool(ndkDir(), "llvm-objcopy").absolutePath, "--only-keep-debug",
				lib.absolutePath, File(symbolsDir, "libmain.so").absolutePath))
			// What goes into the APK (the same stripping AGP would do)
			val jniDir = layout.buildDirectory.dir("wz/jniLibs/$abi").get().asFile
			jniDir.deleteRecursively()
			jniDir.mkdirs()
			runCommand(listOf(ndkLlvmTool(ndkDir(), "llvm-strip").absolutePath, "--strip-unneeded",
				"-o", File(jniDir, "libmain.so").absolutePath, lib.absolutePath))
		}
	}
}

val stageAssets = tasks.register<Exec>("stageAssets") {
	group = "warzone2100"
	description = "Lays out the game data as APK assets"
	dependsOn(nativeInstallTasks)
	outputs.upToDateWhen { false }
	val firstAbi = wzAbis.first()
	wzSourceDateEpoch?.let { environment("SOURCE_DATE_EPOCH", it) }
	commandLine(reproducibleCommand(listOf(
		wzCmake,
		"-DWZ_INSTALL_PREFIX=${nativeBuildDir(firstAbi).get().asFile.absolutePath}/install",
		"-DOUTPUT_DIR=${layout.buildDirectory.dir("wz/assets").get().asFile.absolutePath}",
		// (Not the APK's versionCode, which differs by ABI: the staged data is the same for every ABI)
		"-DSTAMP=${wzVersion.name}-${wzVersion.codeBase}",
		"-P", File(rootDir, "cmake/StageAndroidAssets.cmake").absolutePath,
	)))
}

// One build manifest per ABI, covering its packaged libmain.so and the staged base.wz / mp.wz
// (assets/buildmanifest/<abi>.buildmanifest, see pkg/buildmanifest_android.cmake.in)
val generateBuildManifests = tasks.register("generateBuildManifests") {
	group = "warzone2100"
	description = "Generates the build manifests that go into the APK assets"
	dependsOn(stageAssets)
	outputs.upToDateWhen { false }
	doLast {
		val assetsDir = layout.buildDirectory.dir("wz/assets").get().asFile
		for (abi in wzAbis) {
			runCommand(listOf(
				wzCmake,
				"-DWZBM_EXE=${layout.buildDirectory.file("wz/jniLibs/$abi/libmain.so").get().asFile.absolutePath}",
				"-DWZBM_DATA_DIR=${File(assetsDir, "data").absolutePath}",
				"-DWZBM_OUTPUT=${File(assetsDir, "buildmanifest/$abi.buildmanifest").absolutePath}",
				"-P", File(nativeBuildDir(abi).get().asFile, "buildmanifest_android.cmake").absolutePath,
			))
		}
	}
}

// Debug symbols, packaged separately like the other platforms' (ex. warzone2100_win_x64.DEBUGSYMBOLS.7z):
// app/build/outputs/debug-symbols/warzone2100_android_<abi>.DEBUGSYMBOLS.7z, holding <abi>/libmain.so
// (debug info only), so "ndk-stack -sym <extracted>/<abi>" works directly. Not part of assemble*,
// since compressing takes a few minutes: run it alongside, ex. "./gradlew assembleRelease packageDebugSymbols".
val packageDebugSymbols = tasks.register("packageDebugSymbols") {
	group = "warzone2100"
	description = "Packages the native debug symbols of each ABI into a .7z archive"
	dependsOn(nativeInstallTasks)
	outputs.upToDateWhen { false }
	doLast {
		val outDir = layout.buildDirectory.dir("outputs/debug-symbols").get().asFile
		outDir.mkdirs()
		val symbolsRoot = layout.buildDirectory.dir("wz/symbols").get().asFile
		for (abi in wzAbis) {
			val archive = File(outDir, "warzone2100_android_$abi.DEBUGSYMBOLS.7z")
			archive.delete()
			// CMake's built-in libarchive writes 7z, so no extra tool is needed
			val process = ProcessBuilder(wzCmake, "-E", "tar", "cf", archive.absolutePath, "--format=7zip", abi)
				.directory(symbolsRoot).inheritIO().start()
			if (process.waitFor() != 0) {
				throw GradleException("Failed to create ${archive.name}")
			}
		}
	}
}

// The release APKs under the names they're published with (the CI artifacts, the release assets and the
// download links all use the same names): app/build/outputs/wz/warzone2100_android_<abi>.apk, plus
// warzone2100_android_universal.apk when building more than one ABI. No version in the name: the APK
// carries it, Obtainium takes it from the release tag, and a fixed name keeps "latest" download links
// stable. The exact ABI names matter, as Obtainium's default architecture filter looks for them in the
// file name. Whether an APK is signed isn't part of its name.
// Copies, rather than renaming AGP's own outputs: that is only possible through AGP's legacy variant API.
abstract class WzNameApks : DefaultTask() {
	@get:InputFiles
	abstract val apkFolder: DirectoryProperty

	@get:Internal
	abstract val builtArtifactsLoader: Property<BuiltArtifactsLoader>

	/// The ABI of a non-split build (just one ABI)
	@get:Input
	abstract val singleAbi: Property<String>

	@get:OutputDirectory
	abstract val outputDir: DirectoryProperty

	@TaskAction
	fun run() {
		val builtArtifacts = builtArtifactsLoader.get().load(apkFolder.get())
			?: throw GradleException("No APKs found in ${apkFolder.get()}")
		val outDir = outputDir.get().asFile
		// Don't leave behind APKs of an earlier build with other ABIs
		outDir.listFiles { f -> f.name.endsWith(".apk") }?.forEach { it.delete() }
		for (apk in builtArtifacts.elements) {
			val abi = apk.filters.find { it.filterType == FilterConfiguration.FilterType.ABI }?.identifier
			val variant = when {
				abi != null -> abi
				apk.outputType == VariantOutputConfiguration.OutputType.UNIVERSAL -> "universal"
				else -> singleAbi.get()
			}
			val target = File(outDir, "warzone2100_android_$variant.apk")
			File(apk.outputFile).copyTo(target, overwrite = true)
			logger.lifecycle("APK: ${target.absolutePath}")
		}
	}
}

androidComponents {
	// Each APK's versionCode: the base, then its ABI digit (see "MARK: Version")
	onVariants { variant ->
		for (output in variant.outputs) {
			val abi = output.filters.find { it.filterType == FilterConfiguration.FilterType.ABI }?.identifier
			val digit = when {
				abi != null -> wzAbiVersionDigits.getValue(abi)
				output.outputType == VariantOutputConfiguration.OutputType.UNIVERSAL -> 0
				else -> wzAbiVersionDigits.getValue(wzAbis.first()) // a build of one ABI (no splits)
			}
			output.versionCode.set(wzVersion.codeBase * 10 + digit)
		}
	}
	onVariants(selector().withBuildType("release")) { variant ->
		val capName = variant.name.replaceFirstChar { it.uppercase() }
		val nameApks = tasks.register<WzNameApks>("nameApks$capName") {
			group = "warzone2100"
			description = "Copies the ${variant.name} APKs to outputs/wz/ under their published names"
			apkFolder.set(variant.artifacts.get(SingleArtifact.APK))
			builtArtifactsLoader.set(variant.artifacts.getBuiltArtifactsLoader())
			singleAbi.set(wzAbis.first())
			outputDir.set(layout.buildDirectory.dir("outputs/wz"))
		}
		tasks.matching { it.name == "assemble$capName" }.configureEach { dependsOn(nameApks, writeVersionInfo) }
	}
}

// The version file, published with each release next to the APKs: app/build/outputs/wz/warzone2100_android_version.json.
// It says what a release is (versionName, the versionCode base and each APK's versionCode) and what it was
// built with (applicationId, SDK levels, the exact NDK, the commit), for anyone rebuilding or tracking it.
// The versionCode can't be read from the source, as it's worked out at build time (see "MARK: Version").
val writeVersionInfo = tasks.register("writeVersionInfo") {
	group = "warzone2100"
	description = "Writes the version file published with each release"
	val outFile = layout.buildDirectory.file("outputs/wz/warzone2100_android_version.json")
	outputs.file(outFile)
	outputs.upToDateWhen { false }
	doLast {
		fun json(text: String?): String =
			if (text == null) "null" else "\"" + text.replace("\\", "\\\\").replace("\"", "\\\"") + "\""
		val versionCodes = (listOf("universal" to 0) + wzAbiVersionDigits.toList())
			.joinToString(",\n") { (abi, digit) -> "\t\t${json(abi)}: ${wzVersion.codeBase * 10 + digit}" }
		val text = listOf(
			"{",
			"\t\"versionName\": ${json(wzVersion.name)},",
			"\t\"versionCodeBase\": ${wzVersion.codeBase},",
			"\t\"versionCodes\": {\n$versionCodes\n\t},",
			"\t\"applicationId\": ${json(wzApplicationId + wzChannelIdSuffix)},",
			"\t\"minSdk\": $wzMinSdk,",
			"\t\"targetSdk\": ${android.defaultConfig.targetSdk},",
			"\t\"ndkVersion\": ${json(android.ndkVersion)},",
			"\t\"commit\": ${json(vcsInfo["VCS_FULL_HASH"])}",
			"}",
		).joinToString("\n", postfix = "\n")
		outFile.get().asFile.apply { parentFile.mkdirs() }.writeText(text)
		logger.lifecycle("Version file: ${outFile.get().asFile.absolutePath}")
	}
}

// Native libraries and symbols of ABIs left from an earlier build with other ABIs (ex. both, then just
// arm64-v8a). With a single ABI, ABI splits are off and AGP packages every ABI it finds in wz/jniLibs.
val pruneStaleAbis = tasks.register("pruneStaleAbis") {
	val dirs = listOf("wz/jniLibs", "wz/symbols").map { layout.buildDirectory.dir(it).get().asFile }
	val abis = wzAbis.toSet()
	doLast {
		for (dir in dirs) {
			dir.listFiles()?.filter { it.isDirectory && it.name !in abis }?.forEach {
				logger.lifecycle("Removing $it (not in wz.abis)")
				it.deleteRecursively()
			}
		}
	}
}

// SDL's Java classes (installed by vcpkg's SDL3 port, at configure time), next to the other staged outputs
val stageSdlJava = tasks.register<Sync>("stageSdlJava") {
	group = "warzone2100"
	description = "Stages SDL's Java classes"
	dependsOn("configureNative_${wzAbis.first()}")
	from(sdlJavaDir()) {
		include("SDL3-*.jar")
		exclude("*-sources.jar")
	}
	into(layout.buildDirectory.dir("wz/sdl-java"))
}

// Everything the APKs are packaged from, besides the Gradle project itself: wz/jniLibs/<abi>, wz/assets
// (with assets/buildmanifest/<abi>.buildmanifest) and wz/sdl-java. A build with -Pwz.packageOnly=true
// packages these as they are, ex. merged from builds of each ABI.
val stageNative = tasks.register("stageNative") {
	group = "warzone2100"
	description = "Builds and stages the native outputs the APKs are packaged from"
	dependsOn(stageAssets, generateBuildManifests, stageSdlJava, pruneStaleAbis)
}

val checkStagedNative = tasks.register("checkStagedNative") {
	group = "warzone2100"
	description = "Checks that the staged native outputs are there for every ABI (-Pwz.packageOnly=true)"
	dependsOn(pruneStaleAbis)
	doLast {
		val wzDir = layout.buildDirectory.dir("wz").get().asFile
		val required = wzAbis.flatMap { abi ->
			listOf("jniLibs/$abi/libmain.so", "assets/buildmanifest/$abi.buildmanifest")
		} + listOf("assets/data")
		val missing = required.filterNot { File(wzDir, it).exists() }.toMutableList()
		if (File(wzDir, "sdl-java").listFiles { f -> f.name.matches(Regex("SDL3-.*\\.jar")) }.isNullOrEmpty()) {
			missing += "sdl-java/SDL3-*.jar"
		}
		if (missing.isNotEmpty()) {
			throw GradleException("-Pwz.packageOnly=true, but the staged native outputs are incomplete (run stageNative " +
				"first, for each ABI). Missing from $wzDir: ${missing.joinToString(", ")}")
		}
		val extra = File(wzDir, "assets/buildmanifest").listFiles()?.map { it.name }
			?.filter { it.removeSuffix(".buildmanifest") !in wzAbis }.orEmpty()
		if (extra.isNotEmpty()) {
			throw GradleException("Staged build manifests of ABIs not in wz.abis: ${extra.joinToString(", ")}")
		}
	}
}

tasks.named("preBuild") {
	if (wzPackageOnly) {
		dependsOn(checkStagedNative, stageIcon)
	} else {
		dependsOn(stageNative, stageIcon)
	}
}
