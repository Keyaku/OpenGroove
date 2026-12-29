#!/bin/sh
# run.sh — (re)starts the app with an engine command line and follows its log (log.txt in the app's external storage).
#
#   ANDROID_SERIAL=<serial> ports/android/run.sh [ENGINE ARGS...]      e.g. ports/android/run.sh --battle --gl
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
. "$HERE/device.sh"
adb_dev shell am force-stop $PKG
if [ $# -gt 0 ]; then
	adb_dev shell "am start -n $PKG/.BustActivity -e args '$*'" >/dev/null
else
	adb_dev shell am start -n $PKG/.BustActivity >/dev/null
fi
sleep 1
# -F: a first start has not made the file yet
adb_dev shell "tail -F /sdcard/Android/data/$PKG/files/log.txt"
