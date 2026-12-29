#!/bin/sh
# push-data.sh — copies the disc tree (the English locale's directories only) into the app's internal storage, where
# android.c finds it: /data/data/io.opengroove.engine/files/disc (a pack goes beside it as game.pack). The files go
# through /data/local/tmp and `run-as` (the APK is debuggable), so the app owns them: files adb pushes straight into
# Android/data belong to adb's user and the app cannot read them.
#
#   ANDROID_SERIAL=<serial> ports/android/push-data.sh DISC_TREE [PACK]
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
. "$HERE/device.sh"
DISC=${1:?usage: push-data.sh DISC_TREE [PACK]}
TMP=/data/local/tmp/bust-data
adb_dev shell rm -rf "$TMP"
adb_dev shell mkdir -p "$TMP/disc"
for d in BIN1 DFS1 PLAYER1E PLAYER2 PLAYER3E PLAYER4 STAGEE STR XA; do
	[ -d "$DISC/$d" ] && adb_dev push "$DISC/$d" "$TMP/disc/"
done
for f in SCES_013.13 SCUS_942.63 SYSTEM.CNF; do   # either edition's boot file
	[ -f "$DISC/$f" ] && adb_dev push "$DISC/$f" "$TMP/disc/"
done
[ $# -ge 2 ] && adb_dev push "$2" "$TMP/game.pack"
adb_dev shell chmod -R a+rX "$TMP"
adb_dev shell run-as $PKG sh -c "'mkdir -p files && rm -rf files/disc files/game.pack && cp -r $TMP/* files/'"
adb_dev shell rm -rf "$TMP"
echo "pushed to /data/data/$PKG/files"
