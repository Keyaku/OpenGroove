# device.sh — sourced by the device scripts: every adb call goes to one named device, never to "whatever is connected".
# The device is $ANDROID_SERIAL (adb devices -l lists the serials); it must be set and attached, or the script stops.
SDK=${ANDROID_HOME:-$HOME/.local/share/android/sdk}
# the PATH's adb first: a developer's wrapper may stand there
ADB=$(command -v adb || echo "$SDK/platform-tools/adb")
PKG=io.opengroove.engine
if [ -z "${ANDROID_SERIAL:-}" ]; then
	echo "set ANDROID_SERIAL to the target device's serial (adb devices -l); refusing to pick a device" >&2
	exit 2
fi
if ! "$ADB" devices | awk 'NR > 1 && $2 == "device" { print $1 }' | grep -qxF "$ANDROID_SERIAL"; then
	echo "device $ANDROID_SERIAL is not attached (or not authorised)" >&2
	exit 2
fi
adb_dev() { "$ADB" -s "$ANDROID_SERIAL" "$@"; }
