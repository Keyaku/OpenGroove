# device.sh — sourced by the device scripts: every adb call goes to one named device, never to "whatever is connected".
# The device is $ANDROID_SERIAL (adb devices -l lists the serials); it must be set and attached, or the script stops.
SDK=${ANDROID_HOME:-$HOME/.local/share/android/sdk}
PKG=io.opengroove.engine
if [ -z "${ANDROID_SERIAL:-}" ]; then
	echo "set ANDROID_SERIAL to the target device's serial (adb devices -l); refusing to pick a device" >&2
	exit 2
fi
if ! "$SDK/platform-tools/adb" devices | awk 'NR > 1 && $2 == "device" { print $1 }' | grep -qxF "$ANDROID_SERIAL"; then
	echo "device $ANDROID_SERIAL is not attached (or not authorised)" >&2
	exit 2
fi
adb_dev() { "$SDK/platform-tools/adb" -s "$ANDROID_SERIAL" "$@"; }
