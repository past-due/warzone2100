# Android (arm64-v8a) - same as vcpkg's arm64-android triplet, except:
# - API level 29 (Android 10): the game's minSdk (must match platforms/android/app/build.gradle.kts)
# - Release libraries only (by default, vcpkg also builds debug ones)
# - ANDROID_HOME / JAVA_HOME are passed through, so the SDL3 port can build SDL3.jar (the Java
#   classes matching the native SDL). Untracked: they don't affect the binaries, and tracking them
#   would make binary caches machine-specific.
# - Reproducible builds: fixed placeholder paths and a fixed date (../android-reproducible/reproducible.cmake)
set(VCPKG_TARGET_ARCHITECTURE arm64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE static)
set(VCPKG_BUILD_TYPE release)
set(VCPKG_CMAKE_SYSTEM_NAME Android)
set(VCPKG_CMAKE_SYSTEM_VERSION 29)
set(VCPKG_MAKE_BUILD_TRIPLET "--host=aarch64-linux-android")
set(VCPKG_CMAKE_CONFIGURE_OPTIONS -DANDROID_ABI=arm64-v8a)
set(VCPKG_ENV_PASSTHROUGH_UNTRACKED ANDROID_HOME JAVA_HOME)

# Reproducible builds: fixed placeholder paths and a fixed date (see the included file). Its contents
# and the patches it applies are part of the packages' ABI hash.
get_filename_component(_wz_repro_dir "${CMAKE_CURRENT_LIST_DIR}/../android-reproducible" ABSOLUTE)
set(VCPKG_HASH_ADDITIONAL_FILES "${_wz_repro_dir}/reproducible.cmake" "${_wz_repro_dir}/openssl.patch")
include("${_wz_repro_dir}/reproducible.cmake")
