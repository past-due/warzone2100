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

# Reproducible builds: record the source tree, build tree and toolchain / dependency locations as
# fixed placeholder paths (in __FILE__, assertion messages and debug info), so the output
# doesn't depend on where they are on the build machine. Debug info matters too: the linker's build
# ID is a hash over the whole library, debug sections included.
# On by default for Android, so a rebuild of the official APK can match it.
#
# Included from the top-level CMakeLists.txt, to add the compile options for the whole build.

include_guard(GLOBAL)
include(CheckCCompilerFlag)
include(CheckCXXCompilerFlag)

if(CMAKE_SYSTEM_NAME MATCHES "Android")
	set(_wz_reproducible_paths_default ON)
else()
	set(_wz_reproducible_paths_default OFF)
endif()
OPTION(WZ_REPRODUCIBLE_SOURCE_PATHS "Record build paths as fixed placeholders (-ffile-prefix-map), for reproducible builds" ${_wz_reproducible_paths_default})
if(WZ_REPRODUCIBLE_SOURCE_PATHS)
	check_c_compiler_flag("-ffile-prefix-map=/a=/b" HAS_CFLAG_FFILE_PREFIX_MAP)
	check_cxx_compiler_flag("-ffile-prefix-map=/a=/b" HAS_CXXFLAG_FFILE_PREFIX_MAP)
	if(HAS_CFLAG_FFILE_PREFIX_MAP AND HAS_CXXFLAG_FFILE_PREFIX_MAP)
		# The longest matching prefix wins (Clang), so the build tree inside the source tree is fine.
		# The trailing "/" keeps a prefix from also matching a sibling directory (ex. "/src/wz" vs "/src/wz-deps").
		# Absolute placeholders, not relative paths: debuggers and symbolizers (ndk-stack) join a relative
		# source path onto the compilation directory, which gave "./build/./lib/...".
		set(_wz_prefix_maps
			"${CMAKE_SOURCE_DIR}/=/warzone2100/"
			"${CMAKE_BINARY_DIR}/=/warzone2100-build/"
			"${CMAKE_BINARY_DIR}=/warzone2100-build" # the compilation directory itself
		)
		if(DEFINED VCPKG_INSTALLED_DIR AND NOT VCPKG_INSTALLED_DIR STREQUAL "")
			list(APPEND _wz_prefix_maps "${VCPKG_INSTALLED_DIR}/=/vcpkg_installed/")
		endif()
		if(DEFINED ANDROID_NDK AND NOT ANDROID_NDK STREQUAL "")
			list(APPEND _wz_prefix_maps "${ANDROID_NDK}/=/android-ndk/")
		endif()
		foreach(_map IN LISTS _wz_prefix_maps)
			add_compile_options("-ffile-prefix-map=${_map}")
		endforeach()
		message(STATUS "Recording placeholder source paths (-ffile-prefix-map)")
	else()
		message(WARNING "WZ_REPRODUCIBLE_SOURCE_PATHS: the compiler doesn't support -ffile-prefix-map")
	endif()
endif()
