#!/bin/sh
# deploy.sh — builds the APK, installs it and launches it on one device; with --obb it also packs and pushes the OBB.
#
#   ports/android/deploy.sh [--obb] [SERIAL]
#
# The device is SERIAL, else $ANDROID_SERIAL, else chosen from a prompt listing the attached devices (with a cancel option).
# --obb: `bustpack obb` from $DISC (default: the EU .cue under proprietary/), then push-obb.sh. Needed only when the game data changes.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
ENGINE=$HERE/../..
SDK=${ANDROID_HOME:-$HOME/.local/share/android/sdk}
ADB=$(command -v adb || echo "$SDK/platform-tools/adb")
# the EU .cue anywhere under proprietary/ (symlinks followed), the first by name
DISC=${DISC:-$(find -L "$ENGINE/../proprietary" -maxdepth 3 -path '*(EU)*' -name '*.cue' 2>/dev/null | sort | head -n 1)}

OBB=0
SERIAL=${ANDROID_SERIAL:-}
for a in "$@"; do
	case $a in
	--obb) OBB=1 ;;
	-*) echo "usage: deploy.sh [--obb] [SERIAL]" >&2; exit 2 ;;
	*) SERIAL=$a ;;
	esac
done

if [ -z "$SERIAL" ]; then
	LIST=$("$ADB" devices -l | awk 'NR > 1 && $2 == "device"')
	if [ -z "$LIST" ]; then
		echo "no attached devices" >&2
		exit 2
	fi
	echo "Devices:"
	echo "$LIST" | awk '{ n = $1; $1 = $2 = ""; printf "  %d) %s %s\n", NR, n, $0 }'
	echo "  0) cancel"
	printf "Choose a device: "
	read -r N
	case $N in
	'' | 0 | *[!0-9]*) echo "cancelled"; exit 1 ;;
	esac
	SERIAL=$(echo "$LIST" | awk -v n="$N" 'NR == n { print $1 }')
	[ -n "$SERIAL" ] || { echo "no such choice" >&2; exit 2; }
fi
export ANDROID_SERIAL=$SERIAL
echo "target: $ANDROID_SERIAL"

if [ "$OBB" = 1 ] && [ ! -f "$DISC" ]; then
	echo "no disc image for --obb (DISC='$DISC'); set DISC to a .cue / .bin / .iso or a disc tree" >&2
	exit 2
fi
"$HERE/build.sh"
if [ "$OBB" = 1 ]; then
	OUT=$(mktemp -d)
	trap 'rm -rf "$OUT"' EXIT
	"$ENGINE/build/bustpack" obb --disc "$DISC" --out "$OUT"
	"$HERE/push-obb.sh" "$OUT"/main.*.obb
fi
"$HERE/install.sh" --run
