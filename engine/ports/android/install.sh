#!/bin/sh
# install.sh — installs build/android/bust_a_groove.apk on $ANDROID_SERIAL (ports/android/device.sh), for the current user only
# (without --user, adb installs for every user on the device: work and clone profiles too).
#
#   ANDROID_SERIAL=<serial> ports/android/install.sh [--run]
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
. "$HERE/device.sh"
adb_dev install --no-incremental -r --user current "$HERE/../../build/android/bust_a_groove.apk"
[ "${1:-}" = "--run" ] && adb_dev shell am start -n $PKG/.BustActivity
exit 0
