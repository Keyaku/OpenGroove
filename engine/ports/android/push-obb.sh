#!/bin/sh
# push-obb.sh — copies an OBB that `bustpack obb` wrote into the app's OBB directory on $ANDROID_SERIAL
# (ports/android/device.sh): /sdcard/Android/obb/io.opengroove.engine/, where android.c looks for main.<N>.<package>.obb.
#
#   ANDROID_SERIAL=<serial> ports/android/push-obb.sh main.1.io.opengroove.engine.obb
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
. "$HERE/device.sh"
OBB=${1:?usage: push-obb.sh OBB}
case $(basename "$OBB") in
main.*.$PKG.obb) ;;
*) echo "expected main.<version>.$PKG.obb (bustpack obb names it so)" >&2; exit 2 ;;
esac
adb_dev shell mkdir -p "/sdcard/Android/obb/$PKG"
adb_dev push "$OBB" "/sdcard/Android/obb/$PKG/"
# adb running as root (adb root, a rooted ROM) writes the file as root with the generic storage SELinux label, which the
# app cannot open ("cannot open .../main.1....obb"): relabel it and hand it to the directory's owner, the app
if [ "$(adb_dev shell id -u | tr -d '\r')" = 0 ]; then
	F=/data/media/0/Android/obb/$PKG/$(basename "$OBB")
	adb_dev shell "chown \$(stat -c %u:%g /data/media/0/Android/obb/$PKG) $F && restorecon $F" >/dev/null
fi
