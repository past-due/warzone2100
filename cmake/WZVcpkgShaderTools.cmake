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

# Android: glslc and spirv-opt are vcpkg host dependencies (vcpkg.json), so that every build of the same source
# compiles the shaders with the same versions (reproducible builds). Find them in the host triplet's tools first:
# data/CMakeLists.txt then keeps these (cached) GLSLC and SPIRV_OPT, and only looks elsewhere for what's missing.

if(ANDROID AND DEFINED VCPKG_INSTALLED_DIR AND DEFINED VCPKG_HOST_TRIPLET)
	set(_wz_vcpkg_shader_tools_dirs
		"${VCPKG_INSTALLED_DIR}/${VCPKG_HOST_TRIPLET}/tools/shaderc"
		"${VCPKG_INSTALLED_DIR}/${VCPKG_HOST_TRIPLET}/tools/spirv-tools")
	find_program( GLSLC "glslc" PATHS ${_wz_vcpkg_shader_tools_dirs} NO_DEFAULT_PATH )
	find_program( SPIRV_OPT "spirv-opt" PATHS ${_wz_vcpkg_shader_tools_dirs} NO_DEFAULT_PATH )
	unset(_wz_vcpkg_shader_tools_dirs)
endif()
