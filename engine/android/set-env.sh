#!/bin/sh
# set-env.sh — writes the engine's debug env.txt on the device (android.c reads KEY=VALUE lines at start), owned by the app so
# it can read it: a file `adb shell` writes there is root's. No arguments: removes it. Example: ./set-env.sh BUST_TOUCH_LOG=1
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
. "$HERE/device.sh"
F=/sdcard/Android/data/$PKG/files/env.txt
if [ $# -eq 0 ]; then adb_dev shell rm -f "$F"; exit 0; fi
UID_APP=$(adb_dev shell stat -c %u "/sdcard/Android/data/$PKG/files")
adb_dev shell "printf '%s\n' $* > $F && chown $UID_APP $F && chmod 660 $F"
adb_dev shell cat "$F"
