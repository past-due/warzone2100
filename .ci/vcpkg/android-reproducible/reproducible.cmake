# SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-WZ2100-GPL-3.0-Section-7-1.0-or-later
#
# This file is part of Warzone 2100.
# Copyright (C) 2026  Warzone 2100 Project (https://github.com/Warzone2100)
#
# Warzone 2100 is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# Additional terms under Section 7 of the GNU General Public License
# version 3 apply to this file: version 1.0 of the Warzone 2100
# additional terms, or (at your option) any later version, as published
# by the Warzone 2100 Project. They are provided in COPYING.SECTION7 in
# the top-level directory of the source distribution. This notice must
# be kept intact.
#
# Warzone 2100 is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with Warzone 2100. If not, see <https://www.gnu.org/licenses/>.

# Reproducible builds of the Android dependencies, included by the Android overlay
# triplets (arm64-android.cmake, x64-android.cmake), which also list this file and the patches next
# to it in VCPKG_HASH_ADDITIONAL_FILES, so changing them rebuilds the dependencies.
#
# The dependencies are linked into libmain.so, so anything that depends on the build machine ends up in
# the APK. Building them twice from scratch - in different locations, with a different NDK path, at
# different times, timezones and umasks - gives identical static libraries with these settings.

# Record the build, package and install locations and the NDK as fixed placeholder paths, in __FILE__
# strings and debug info (the linker's build ID hashes the debug info too). Only while building a port:
# the triplet is also read in other contexts, where these aren't defined.
if(PORT AND DEFINED CURRENT_BUILDTREES_DIR AND DEFINED CURRENT_PACKAGES_DIR AND DEFINED _VCPKG_INSTALLED_DIR)
	set(_wz_prefix_maps
		"-ffile-prefix-map=${CURRENT_BUILDTREES_DIR}/=/vcpkg/buildtrees/${PORT}/"
		"-ffile-prefix-map=${CURRENT_PACKAGES_DIR}/=/vcpkg/packages/${PORT}/"
		# the whole install root: ports also use files from the host triplet's (ex. fribidi's generated tables)
		"-ffile-prefix-map=${_VCPKG_INSTALLED_DIR}/=/vcpkg_installed/"
	)
	if(DEFINED ENV{ANDROID_NDK_HOME})
		list(APPEND _wz_prefix_maps "-ffile-prefix-map=$ENV{ANDROID_NDK_HOME}/=/android-ndk/")
	endif()
	list(JOIN _wz_prefix_maps " " _wz_prefix_maps)
	set(VCPKG_C_FLAGS "${VCPKG_C_FLAGS} ${_wz_prefix_maps}")
	set(VCPKG_CXX_FLAGS "${VCPKG_CXX_FLAGS} ${_wz_prefix_maps}")
endif()

if(PORT STREQUAL "gettext-libintl")
	# libintl compiles in its default message catalog directory (LOCALEDIR), which is in the install
	# root. The game always binds its own directory, so a fixed placeholder changes nothing.
	# (locale.alias, installed into that directory, is then left out. libintl doesn't need it.)
	list(APPEND VCPKG_MAKE_CONFIGURE_OPTIONS "--localedir=/vcpkg_installed/${TARGET_TRIPLET}/share/gettext-libintl/locale")
endif()

if(PORT STREQUAL "openssl")
	# OpenSSL compiles in its full compiler command line (OpenSSL_version(OPENSSL_CFLAGS): "compiler:
	# ..."), which contains the build machine's NDK and vcpkg paths, and default ENGINESDIR / MODULESDIR
	# in the vcpkg install root, which mean nothing on a device (the static build loads no engines or
	# modules). openssl.patch replaces them with fixed text.
	#
	# The patch is added to vcpkg's own openssl port - whatever version the vcpkg baseline has - by
	# wrapping vcpkg_from_github() for this port, rather than with an overlay copy of the port, which
	# would pin OpenSSL to the copied version until someone updates it. If an OpenSSL update changes
	# the patched lines, the patch fails to apply and the build stops, so it can't go unnoticed.
	# (Repeating PATCHES appends to the port's own list. A macro, so OUT_SOURCE_PATH is set in the
	# portfile's scope.)
	set(Z_WZ_OPENSSL_PATCH "${CMAKE_CURRENT_LIST_DIR}/openssl.patch")
	macro(vcpkg_from_github)
		_vcpkg_from_github(${ARGN} PATCHES "${Z_WZ_OPENSSL_PATCH}")
	endmacro()
endif()

# A fixed date for anything that records one (ex. OpenSSL's "built on"), so dependencies built at
# different times - or restored from a binary cache - match. (The game itself uses the commit date.)
set(ENV{SOURCE_DATE_EPOCH} 315532800) # 1980-01-01T00:00:00Z
