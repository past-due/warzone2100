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

# Lays out the installed game data as APK assets (see lib/framework/wzandroid.h):
#
#   <OUTPUT_DIR>/data/**/*.wz     every archive of the data dir, copied as-is
#   <OUTPUT_DIR>/data/loose.wz    every other file of the data dir (fonts, music, ...), stored
#                                 uncompressed, plus empty placeholders named after each archive under
#                                 mods/, so enumerating the mods folders finds them
#   <OUTPUT_DIR>/locale/**        gettext catalogs, plus locale/files.txt (stamp + list of files)
#
# Usage:
#   cmake -DWZ_INSTALL_PREFIX=<prefix used for "cmake --install"> -DOUTPUT_DIR=<assets dir>
#         [-DWZ_DATADIR=share/warzone2100] [-DWZ_LOCALEDIR=share/locale] [-DSTAMP=<text>]
#         -P StageAndroidAssets.cmake

cmake_minimum_required(VERSION 3.16...3.31)

foreach(_required WZ_INSTALL_PREFIX OUTPUT_DIR)
	if(NOT DEFINED ${_required})
		message(FATAL_ERROR "${_required} must be defined")
	endif()
endforeach()
if(NOT DEFINED WZ_DATADIR)
	set(WZ_DATADIR "share/warzone2100")
endif()
if(NOT DEFINED WZ_LOCALEDIR)
	set(WZ_LOCALEDIR "share/locale")
endif()
if(NOT DEFINED STAMP)
	string(TIMESTAMP STAMP "%Y-%m-%dT%H:%M:%SZ" UTC)
endif()

set(_data_dir "${WZ_INSTALL_PREFIX}/${WZ_DATADIR}")
if(NOT EXISTS "${_data_dir}/base.wz" OR NOT EXISTS "${_data_dir}/mp.wz")
	message(FATAL_ERROR "No installed game data found in: ${_data_dir}")
endif()

# 7-Zip writes reproducible archives (entries sorted by name, no timestamps with -mtm=off), like the
# game's own data archives (cmake/FindZIP.cmake). Info-ZIP records file modification times and
# directory order, so an APK built with it can't be reproduced. It's only a fallback.
find_program(SEVENZIP_EXECUTABLE NAMES 7zz 7z 7za)
find_program(ZIP_EXECUTABLE NAMES zip)
if(NOT SEVENZIP_EXECUTABLE AND NOT ZIP_EXECUTABLE)
	message(FATAL_ERROR "7-Zip (7zz / 7z / 7za) or zip is required to build loose.wz")
endif()

file(REMOVE_RECURSE "${OUTPUT_DIR}")
file(MAKE_DIRECTORY "${OUTPUT_DIR}/data")

# Archives
file(GLOB_RECURSE _archives RELATIVE "${_data_dir}" "${_data_dir}/*.wz")
list(SORT _archives)
foreach(_archive IN LISTS _archives)
	get_filename_component(_archive_dir "${_archive}" DIRECTORY)
	file(COPY "${_data_dir}/${_archive}" DESTINATION "${OUTPUT_DIR}/data/${_archive_dir}")
endforeach()

# Loose files (+ placeholders for archives under mods/)
set(_loose_staging "${OUTPUT_DIR}.loose-staging")
file(REMOVE_RECURSE "${_loose_staging}")
file(MAKE_DIRECTORY "${_loose_staging}")
file(GLOB_RECURSE _all_files LIST_DIRECTORIES false RELATIVE "${_data_dir}" "${_data_dir}/*")
set(_loose_count 0)
foreach(_file IN LISTS _all_files)
	if(_file MATCHES "\\.wz$")
		if(_file MATCHES "^mods/")
			get_filename_component(_placeholder_dir "${_loose_staging}/${_file}" DIRECTORY)
			file(MAKE_DIRECTORY "${_placeholder_dir}")
			file(WRITE "${_loose_staging}/${_file}" "")
		endif()
		continue()
	endif()
	get_filename_component(_file_dir "${_file}" DIRECTORY)
	file(COPY "${_data_dir}/${_file}" DESTINATION "${_loose_staging}/${_file_dir}")
	math(EXPR _loose_count "${_loose_count} + 1")
endforeach()
if(_loose_count EQUAL 0)
	# zip refuses to create an empty archive
	file(WRITE "${_loose_staging}/.wz-android-loose" "")
endif()
# Stored, not compressed: music streams and fonts are read with random access
set(_zip_result 1)
if(SEVENZIP_EXECUTABLE)
	# -mtc=off / -mtm=off: no creation / modification times (older versions lack -mtm, so retry without it)
	foreach(_7z_time_options IN ITEMS "-mtc=off;-mtm=off" "-mtc=off")
		file(REMOVE "${OUTPUT_DIR}/data/loose.wz")
		execute_process(
			COMMAND "${SEVENZIP_EXECUTABLE}" a -tzip ${_7z_time_options} -mx=0 -bb0 "${OUTPUT_DIR}/data/loose.wz" .
			WORKING_DIRECTORY "${_loose_staging}"
			RESULT_VARIABLE _zip_result
			OUTPUT_QUIET
		)
		if(_zip_result EQUAL 0)
			break()
		endif()
	endforeach()
	if(_zip_result EQUAL 0 AND NOT _7z_time_options MATCHES "-mtm=off")
		message(WARNING "${SEVENZIP_EXECUTABLE} doesn't support -mtm=off: loose.wz records modification times, so the APK isn't reproducible (update 7-Zip)")
	endif()
else()
	message(WARNING "7-Zip not found: loose.wz is built with zip, which records modification times, so the APK isn't reproducible")
	# -X: no extra attributes, -D: no directory entries
	execute_process(
		COMMAND "${ZIP_EXECUTABLE}" -q -0 -X -D -r "${OUTPUT_DIR}/data/loose.wz" .
		WORKING_DIRECTORY "${_loose_staging}"
		RESULT_VARIABLE _zip_result
	)
endif()
if(NOT _zip_result EQUAL 0)
	message(FATAL_ERROR "Failed to create loose.wz (${_zip_result})")
endif()
file(REMOVE_RECURSE "${_loose_staging}")

# Locale catalogs
set(_locale_dir "${WZ_INSTALL_PREFIX}/${WZ_LOCALEDIR}")
set(_locale_index "${STAMP}\n")
if(EXISTS "${_locale_dir}")
	file(GLOB_RECURSE _catalogs RELATIVE "${_locale_dir}" "${_locale_dir}/*.mo")
	list(SORT _catalogs)
	foreach(_catalog IN LISTS _catalogs)
		get_filename_component(_catalog_dir "${_catalog}" DIRECTORY)
		file(COPY "${_locale_dir}/${_catalog}" DESTINATION "${OUTPUT_DIR}/locale/${_catalog_dir}")
		string(APPEND _locale_index "${_catalog}\n")
	endforeach()
endif()
file(WRITE "${OUTPUT_DIR}/locale/files.txt" "${_locale_index}")

list(LENGTH _archives _archive_count)
message(STATUS "Staged ${_archive_count} archive(s) and ${_loose_count} loose file(s) into: ${OUTPUT_DIR}")
