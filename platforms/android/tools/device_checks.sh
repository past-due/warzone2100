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

# Checks Warzone 2100 on an Android device or emulator through adb: an automatic one (smoke, which CI runs on an
# emulator), and guided ones that ask you to do and look at things. Results, screenshots and the log go to the output
# folder.
#
# Usage: device_checks.sh [-s serial] [-p package] [-o folder] check...
# Checks: smoke, network-away, doze, data-saver, kill-continue, keyboard, mouse, big-screen, crash

set -euo pipefail

usage() {
  sed -n 's/^# Usage: //p; s/^# Checks: /Checks: /p' "$0"
  exit 2
}

SERIAL=""
PKG=""
OUT="device-checks-$(date +%Y%m%d-%H%M%S)"
while getopts "s:p:o:h" opt; do
  case "${opt}" in
    s) SERIAL="${OPTARG}" ;;
    p) PKG="${OPTARG}" ;;
    o) OUT="${OPTARG}" ;;
    *) usage ;;
  esac
done
shift $((OPTIND - 1))
[ $# -gt 0 ] || usage

# (the first start copies the translations to app storage, and an emulator without a GPU draws slowly)
MENU_TIMEOUT="${WZ_MENU_TIMEOUT:-300}"
FAILURES=0
LOGCAT_PID=""
RESTORE=()

adb_() {
  if [ -n "${SERIAL}" ]; then
    adb -s "${SERIAL}" "$@"
  else
    adb "$@"
  fi
}

result() {
  echo "$1: $2" | tee -a "${OUT}/results.txt"
  if [ "$1" = "FAIL" ]; then
    FAILURES=$((FAILURES + 1))
  fi
}

# Device settings a check changed, put back on exit (even after Ctrl+C)
cleanup() {
  local cmd
  for cmd in "${RESTORE[@]+"${RESTORE[@]}"}"; do
    adb_ shell "${cmd}" >/dev/null 2>&1 || true
  done
  if [ -n "${LOGCAT_PID}" ]; then
    kill "${LOGCAT_PID}" 2>/dev/null || true
  fi
}
trap cleanup EXIT

find_package() {
  local found
  found="$(adb_ shell pm list packages | tr -d '\r' | sed -n 's/^package://p' | grep -E 'warzone2100' || true)"
  if [ "$(echo "${found}" | grep -c .)" -ne 1 ]; then
    echo "Pass -p with the package to check. Installed:" >&2
    echo "${found:-  (none)}" >&2
    exit 2
  fi
  PKG="${found}"
}

# As the launcher does: brings the running game to the front, or starts it
launch() {
  local activity
  activity="$(adb_ shell cmd package resolve-activity --brief "${PKG}" | tr -d '\r' | tail -n 1)"
  if ! adb_ shell am start -a android.intent.action.MAIN -c android.intent.category.LAUNCHER -f 0x10200000 \
    -n "${activity}" >/dev/null; then
    result FAIL "start ${activity}"
  fi
}

to_background() {
  adb_ shell input keyevent KEYCODE_HOME
}

pid_of() {
  adb_ shell pidof "${PKG}" 2>/dev/null | tr -d '\r' || true
}

screenshot() {
  adb_ exec-out screencap -p > "${OUT}/$1.png"
}

count_log() {
  grep -c -F -- "$1" "${OUT}/logcat.txt" 2>/dev/null || true
}

# Waits until the game has logged the line at least `count` times since the checks started
wait_for_log() {
  local line="$1" count="$2" timeout="$3" waited=0
  while [ "$(count_log "${line}")" -lt "${count}" ]; do
    if [ "${waited}" -ge "${timeout}" ]; then
      return 1
    fi
    sleep 1
    waited=$((waited + 1))
  done
}

crashed() {
  # (a native crash's tombstone, a Java exception, or an ANR)
  grep -q -E ">>> ${PKG} <<<|Process: ${PKG}, PID|ANR in ${PKG}" "${OUT}/logcat.txt" 2>/dev/null
}

step() {
  echo
  echo "== $1"
}

do_this() {
  echo "$1"
  read -r -p "Press Enter when done. " _
}

ask() {
  local answer
  read -r -p "$1 [y/n] " answer
  case "${answer}" in
    y | Y) result PASS "$1" ;;
    *) result FAIL "$1" ;;
  esac
}

expect_log() {
  local line="$1" count="$2" timeout="$3" what="$4"
  if wait_for_log "${line}" "${count}" "${timeout}"; then
    result PASS "${what}"
  else
    result FAIL "${what} (no \"${line}\" in the log within ${timeout} s)"
  fi
}

# MARK: - The checks

check_smoke() {
  step "smoke: start, the main menu, away and back, start again"
  adb_ shell am force-stop "${PKG}"
  local menus
  menus="$(count_log "At the main menu")"
  launch
  expect_log "At the main menu" $((menus + 1)) "${MENU_TIMEOUT}" "smoke: reaches the main menu"
  sleep 5
  screenshot smoke-1-main-menu
  local pid backgrounds foregrounds
  pid="$(pid_of)"
  backgrounds="$(count_log "To the background")"
  foregrounds="$(count_log "Back to the foreground")"
  to_background
  expect_log "To the background" $((backgrounds + 1)) 30 "smoke: goes to the background"
  sleep 5
  if [ -n "${pid}" ] && [ "$(pid_of)" = "${pid}" ]; then
    result PASS "smoke: stays running in the background"
  else
    result FAIL "smoke: stays running in the background (pid ${pid:-none}, now $(pid_of))"
  fi
  launch
  expect_log "Back to the foreground" $((foregrounds + 1)) 30 "smoke: comes back"
  sleep 5
  screenshot smoke-2-back
  adb_ shell am force-stop "${PKG}"
  launch
  expect_log "At the main menu" $((menus + 2)) "${MENU_TIMEOUT}" "smoke: starts again"
  sleep 5
  screenshot smoke-3-started-again
  if crashed; then
    result FAIL "smoke: no crash (see logcat.txt)"
  else
    result PASS "smoke: no crash"
  fi
}

# Switches away from a network game the tester is in, and checks that it keeps going
away_from_network_game() {
  local seconds="$1" kept
  kept="$(count_log "Keeping the network game going")"
  to_background
  expect_log "Keeping the network game going" $((kept + 1)) 15 "the network game keeps going in the background"
  if grep -q "Still in the network game" <<< "$(adb_ shell dumpsys notification --noredact)"; then
    result PASS "the countdown notification shows"
  else
    result FAIL "the countdown notification shows"
  fi
  echo "Away for ${seconds} s: on the other device, the game should keep running, with this player's units idle."
  sleep "${seconds}"
}

check_network_away() {
  step "network-away: switching away from a network game, returning in time, and leaving"
  do_this "Join a network game as a player (not the host). Another player, on another device or computer, watches."
  local foregrounds
  foregrounds="$(count_log "Back to the foreground")"
  away_from_network_game 20
  launch
  expect_log "Back to the foreground" $((foregrounds + 1)) 30 "returns to the game"
  ask "Are you still in the game, and does it go on normally?"
  ask "Did the other player's game keep running while you were away?"
  do_this "Stay in the game. This time, the countdown runs out."
  local left
  left="$(count_log "Leaving the network game in the background")"
  to_background
  echo "Away for 55 s..."
  expect_log "Leaving the network game in the background" $((left + 1)) 60 "leaves the game when the countdown ends"
  launch
  ask "Does the game say that you left it, back at the menus?"
  ask "Did the other player's game go on without you?"
}

check_doze() {
  step "doze: a network game in the background with the screen off and the device in Doze"
  do_this "Join a network game as a player (not the host), with another player watching."
  local left
  left="$(count_log "Leaving the network game in the background")"
  RESTORE+=("dumpsys deviceidle unforce" "dumpsys battery reset" "input keyevent KEYCODE_WAKEUP")
  adb_ shell dumpsys battery unplug
  to_background
  adb_ shell input keyevent KEYCODE_SLEEP
  adb_ shell dumpsys deviceidle force-idle >/dev/null
  echo "Screen off and in Doze for 30 s..."
  sleep 30
  if [ "$(count_log "Leaving the network game in the background")" -gt "${left}" ]; then
    result FAIL "the game keeps going in Doze ($(grep -F "Leaving the network game" "${OUT}/logcat.txt" | tail -n 1))"
  else
    result PASS "the game keeps going in Doze"
  fi
  adb_ shell dumpsys deviceidle unforce >/dev/null
  adb_ shell dumpsys battery reset
  adb_ shell input keyevent KEYCODE_WAKEUP
  adb_ shell wm dismiss-keyguard || true
  launch
  ask "Are you still in the game (or, if the check above failed, does the game say that you left it)?"
}

check_data_saver() {
  step "data-saver: a network game in the background with Data Saver on"
  do_this "Join a network game as a player (not the host), with another player watching."
  RESTORE+=("cmd netpolicy set restrict-background false")
  adb_ shell cmd netpolicy set restrict-background true
  away_from_network_game 30
  adb_ shell cmd netpolicy set restrict-background false
  launch
  ask "Are you still in the game, and did the other player's game keep running?"
}

check_kill_continue() {
  step "kill-continue: Android ends the game in the background, then Continue"
  do_this "Start a skirmish (with autosaves on, as they are by default) and play for a minute."
  local saves
  saves="$(count_log "Saved in the background")"
  to_background
  expect_log "Saved in the background" $((saves + 1)) 30 "saves in the background"
  sleep 2
  adb_ shell am kill "${PKG}"
  sleep 2
  if [ -z "$(pid_of)" ]; then
    result PASS "Android ended the game (am kill)"
  else
    result FAIL "Android ended the game (am kill): still running"
  fi
  local menus
  menus="$(count_log "At the main menu")"
  launch
  expect_log "At the main menu" $((menus + 1)) "${MENU_TIMEOUT}" "starts again"
  local ended
  ended="$(grep -F -- "The last run ended: " "${OUT}/logcat.txt" | tail -n 1 | sed 's/.*The last run ended: //')"
  result INFO "Android's reason (Android 11+): ${ended:-not logged}"
  sleep 3
  screenshot kill-continue-main-menu
  ask "Does the main menu say \"Your game was saved\", with Continue?"
  do_this "Press Continue."
  ask "Does the game go on where you left it?"
}

check_keyboard() {
  step "keyboard: Android's keyboard in the game's text fields"
  do_this "On the touch screen, open Multiplayer and tap a text field (ex. the game ID or address)."
  ask "Does Android's keyboard appear?"
  do_this "Type some text with an emoji in it."
  ask "Is the text typed, without the emoji?"
  do_this "Press Back once."
  ask "Does the keyboard close, with the field no longer edited and its text kept?"
  do_this "Tap the field again, hide the keyboard with its own hide key, then tap the field once more."
  ask "Does the keyboard come back?"
  do_this "In a lobby, tap the chat field at the bottom, where the keyboard covers it."
  ask "Is the text you type shown above the keyboard?"
  do_this "With a gamepad (if you have one), go to a text field and press A."
  ask "Does the built-in keyboard appear instead of Android's (or is there no gamepad to check)?"
}

check_mouse() {
  step "mouse: a mouse (ChromeOS, DeX, or a tablet or phone with one connected)"
  do_this "Connect a mouse. At the main menu, move the pointer over the items."
  ask "Is the game's pointer shown, with the item under it highlighted?"
  do_this "Open Options and scroll a list with the wheel."
  ask "Does the list scroll?"
  do_this "Start a skirmish, select a unit, and right-click on empty ground."
  ask "Is the unit deselected, with the in-game menu staying closed?"
  do_this "In a window (ChromeOS, DeX), push the pointer against each edge of the game."
  ask "Does the view scroll (or is there no window to try it in)?"
}

check_big_screen() {
  step "big-screen: split screen, resizing, folding"
  local scales
  scales="$(count_log "Display Scale for a")"
  do_this "At the main menu, open the game in split screen with another app (or make its window smaller)."
  ask "Does the game fit, with its text readable?"
  screenshot big-screen-split
  do_this "Leave split screen (or make the window as large as it goes)."
  ask "Is the game back to its earlier size, not smaller?"
  result INFO "Display scale changes: $(($(count_log "Display Scale for a") - scales))"
  do_this "Fold and unfold the device, if it folds. Then turn it to portrait."
  ask "Does the game fit each screen, and stay in landscape?"
}

check_crash() {
  step "crash: a crash, then the crash notice at the next start"
  echo "Needs a build with crash reporting (-Pwz.official or -Pwz.sentry), installed as a debuggable build or on a"
  echo "rooted (or userdebug) device, to crash it from outside."
  do_this "Turn online features off (Options), and go back to the main menu."
  local pid
  pid="$(pid_of)"
  if adb_ shell run-as "${PKG}" kill -SEGV "${pid}" 2>/dev/null || adb_ shell su 0 kill -SEGV "${pid}" 2>/dev/null; then
    sleep 5
    if crashed; then
      result PASS "the game crashed (SIGSEGV)"
    else
      result FAIL "the game crashed (SIGSEGV): no crash in the log"
    fi
  else
    result FAIL "crash the game: neither run-as (debuggable build) nor su (rooted device) works"
    return
  fi
  local menus
  menus="$(count_log "At the main menu")"
  launch
  expect_log "At the main menu" $((menus + 1)) "${MENU_TIMEOUT}" "starts again"
  sleep 3
  screenshot crash-notice
  ask "Does the main menu show \"The game closed unexpectedly\"?"
  do_this "Press Turn on."
  ask "Does the online features prompt open, with \"Needed to send the crash report\"?"
  do_this "Press Not now."
}

# MARK: - Main

mkdir -p "${OUT}"
: > "${OUT}/results.txt"
adb_ wait-for-device
[ -n "${PKG}" ] || find_package
echo "Checking ${PKG} on $(adb_ shell getprop ro.product.model | tr -d '\r') (Android $(adb_ shell getprop ro.build.version.release | tr -d '\r'))" | tee -a "${OUT}/results.txt"
adb_ logcat -c
adb_ logcat -v time > "${OUT}/logcat.txt" 2>&1 &
LOGCAT_PID=$!

for check in "$@"; do
  case "${check}" in
    smoke) check_smoke ;;
    network-away) check_network_away ;;
    doze) check_doze ;;
    data-saver) check_data_saver ;;
    kill-continue) check_kill_continue ;;
    keyboard) check_keyboard ;;
    mouse) check_mouse ;;
    big-screen) check_big_screen ;;
    crash) check_crash ;;
    *) echo "Unknown check: ${check}" >&2; usage ;;
  esac
done

echo
echo "${FAILURES} failed. Results, screenshots and logcat.txt are in ${OUT}"
[ "${FAILURES}" -eq 0 ]
