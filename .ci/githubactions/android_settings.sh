#!/bin/bash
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

# Settings shared by the jobs of .github/workflows/CI_android.yml. Source it from the repository root, in
# every job, so that all of them build with the same Gradle properties.
#
# Expects the GITHUB_* variables, and WZ_PR_NUMBER (github.event.pull_request.number) for pull requests.
# Sets, in this shell and in GITHUB_ENV for the following steps:
#   WZ_GRADLE_PROPS         -P options for every Gradle run (build channel, official build, distributor, manifest publisher)
#   WZ_ANDROID_SDK_PACKAGES the sdkmanager packages to install (platform, build-tools, NDK)
#   WZ_ANDROID_BUILD_TOOLS  build-tools version (zipalign, aapt2)
#   WZ_ANDROID_NDK_VERSION  NDK version (from platforms/android/app/build.gradle.kts)

WZ_GRADLE_FILE="platforms/android/app/build.gradle.kts"

# Build channel (see "Build channel" in platforms/android/app/build.gradle.kts)
WZ_CHANNEL="dev"
case "${GITHUB_EVENT_NAME}" in
  workflow_run)
    # Tag release builds (after "Draft Tag Release")
    WZ_CHANNEL="release"
    ;;
  pull_request)
    WZ_CHANNEL="pr"
    if ! echo "${WZ_PR_NUMBER}" | grep -qE '^[0-9]+$'; then
      echo "::error ::Pull request build without a pull request number (WZ_PR_NUMBER: '${WZ_PR_NUMBER}')"
      exit 1
    fi
    ;;
esac

# The official repository's own builds (not pull requests, whose code isn't reviewed yet): the distributor and the
# build manifest publisher (as on the other platforms)
WZ_DISTRIBUTOR="UNKNOWN"
WZ_BUILDMANIFEST_PUBLISHER=""
if [ "${GITHUB_REPOSITORY}" = "Warzone2100/warzone2100" ] && echo "${GITHUB_EVENT_NAME}" | grep -qE '^(push|workflow_run|release|workflow_dispatch)$'; then
  WZ_DISTRIBUTOR="wz2100.net"
  WZ_BUILDMANIFEST_PUBLISHER="wz2100-project"
fi

# The official applicationId (-Pwz.official=true): only tag release builds and builds of the master branch, in the
# official repository (not other branches, nor pull requests). Every other build gets an unofficial one and name.
WZ_OFFICIAL_BUILD="false"
if [ "${GITHUB_REPOSITORY}" = "Warzone2100/warzone2100" ]; then
  case "${GITHUB_EVENT_NAME}" in
    workflow_run|release)
      WZ_OFFICIAL_BUILD="true"
      ;;
    push|workflow_dispatch)
      if [ "${GITHUB_REF}" = "refs/heads/master" ]; then
        WZ_OFFICIAL_BUILD="true"
      fi
      ;;
  esac
fi

WZ_GRADLE_PROPS="-Pwz.channel=${WZ_CHANNEL} -Pwz.official=${WZ_OFFICIAL_BUILD} -Pwz.distributor=${WZ_DISTRIBUTOR}"
if [ "${WZ_CHANNEL}" = "pr" ]; then
  WZ_GRADLE_PROPS="${WZ_GRADLE_PROPS} -Pwz.prNumber=${WZ_PR_NUMBER}"
fi
if [ -n "${WZ_BUILDMANIFEST_PUBLISHER}" ]; then
  WZ_GRADLE_PROPS="${WZ_GRADLE_PROPS} -Pwz.buildManifestPublisher=${WZ_BUILDMANIFEST_PUBLISHER}"
fi

# Android SDK packages: the platform and NDK the Gradle project uses, and the build-tools for the checks
WZ_ANDROID_COMPILE_SDK="$(sed -n 's/^[[:space:]]*compileSdk = \([0-9][0-9]*\)[[:space:]]*$/\1/p' "${WZ_GRADLE_FILE}")"
WZ_ANDROID_NDK_VERSION="$(sed -n 's/^[[:space:]]*ndkVersion = "\([0-9.]*\)"[[:space:]]*$/\1/p' "${WZ_GRADLE_FILE}")"
WZ_ANDROID_BUILD_TOOLS="37.0.0"
if [ -z "${WZ_ANDROID_COMPILE_SDK}" ] || [ -z "${WZ_ANDROID_NDK_VERSION}" ]; then
  echo "::error ::Could not read compileSdk / ndkVersion from ${WZ_GRADLE_FILE}"
  exit 1
fi
# shellcheck disable=SC2034 # (exported below, through ${!var})
WZ_ANDROID_SDK_PACKAGES="platforms;android-${WZ_ANDROID_COMPILE_SDK} build-tools;${WZ_ANDROID_BUILD_TOOLS} ndk;${WZ_ANDROID_NDK_VERSION}"

for var in WZ_GRADLE_PROPS WZ_ANDROID_SDK_PACKAGES WZ_ANDROID_BUILD_TOOLS WZ_ANDROID_NDK_VERSION; do
  echo "${var}=${!var}"
  echo "${var}=${!var}" >> "${GITHUB_ENV}"
done
