# android.sh — the APK (engine/ports/android/) on an emulator or on a device adb lists.
#
#   android emulator [AVD]     the AVD is started when it is not running, and left running
#   android device [SERIAL]    asks which when no serial is given
#
# ANDROID_AVD: the emulator's AVD when none is named (default: the only one there is)
# ANDROID_SERIAL: the device when none is named
# ANDROID_PACK: a pack to copy to an emulator that has no game data (a device is never given one: use ports/android/push-obb.sh)
# ANDROID_EMULATOR_ARGS: more options for the emulator, e.g. "-no-window"

ANDROID_PORT=$ENGINE/ports/android
ANDROID_PKG=io.opengroove.engine

# a tool from the PATH, where a wrapper of the developer's may stand, else from the SDK
android_tool() { command -v "$1" || echo "${ANDROID_HOME:?set it to the Android SDK}/$2/$1"; }

android_target() {
	platform_split "$@"
	ADB=$(android_tool adb platform-tools)
	KIND=${TARGET%% *}
	NAME=${TARGET#"$KIND"}
	NAME=${NAME# }
	case $KIND in
	emulator | device) ;;
	*) die "android needs a target: android emulator [AVD] | android device [SERIAL]" ;;
	esac
}

# the serials adb has ready: the emulators' ("emulator-PORT") or the devices'
android_serials() {
	"$ADB" devices | awk -v kind="$1" 'NR > 1 && $2 == "device" && (($1 ~ /^emulator-/) == (kind == "emulator")) { print $1 }'
}

android_pick_device() {
	SERIAL=${NAME:-${ANDROID_SERIAL:-}}
	[ -z "$SERIAL" ] || return 0
	serials=$(android_serials device)
	[ -n "$serials" ] || die "no device attached (adb devices)"
	[ -t 0 ] || die "name the device: android device SERIAL ($(echo $serials))"
	echo "Devices:"
	"$ADB" devices -l | grep -F "$serials" | sed 's/^/  /'
	printf 'Serial (empty: cancel): '
	read -r SERIAL
	[ -n "$SERIAL" ] || die "cancelled"
}

# the running emulator of that AVD, if any
android_find_emulator() {
	SERIAL=
	for s in $(android_serials emulator); do
		[ "$("$ADB" -s "$s" emu avd name </dev/null 2>/dev/null | head -n 1 | tr -d '\r')" != "$1" ] || SERIAL=$s
	done
}

android_start_emulator() {
	emulator=$(android_tool emulator emulator)
	avds=$("$emulator" -list-avds | grep -v '^INFO')
	avd=${NAME:-${ANDROID_AVD:-}}
	if [ -z "$avd" ]; then
		[ "$(echo "$avds" | grep -c .)" = 1 ] || die "name the AVD, or set ANDROID_AVD ($(echo $avds))"
		avd=$avds
	fi
	echo "$avds" | grep -qxF "$avd" || die "no AVD named '$avd' ($(echo $avds))"
	android_find_emulator "$avd"
	if [ -z "$SERIAL" ]; then
		port=5554
		while "$ADB" devices | grep -q "^emulator-$port[[:space:]]"; do port=$((port + 2)); done
		SERIAL=emulator-$port
		log=$ENGINE/build/android/emulator.log
		mkdir -p "$(dirname "$log")"
		echo "starting $avd as $SERIAL (log: $log)"
		# a session of its own, so that Ctrl-C on the game's log leaves the emulator running
		$(has setsid && echo setsid) "$emulator" -avd "$avd" -port "$port" ${ANDROID_EMULATOR_ARGS:-} >"$log" 2>&1 </dev/null &
		pid=$!
	fi
	waited=0
	until [ "$("$ADB" -s "$SERIAL" shell getprop sys.boot_completed </dev/null 2>/dev/null | tr -d '\r')" = 1 ]; do
		[ -z "${pid:-}" ] || kill -0 "$pid" 2>/dev/null || { tail -n 5 "$log" >&2; die "$avd did not start"; }
		[ "$waited" -lt 300 ] || die "$avd is not ready after 5 minutes"
		sleep 2
		waited=$((waited + 2))
	done
}

# copies the pack into the app's internal storage, as push-data.sh does, unless it has one. Not as an OBB: the storage
# service of an API 34 image (MediaProvider's FUSE daemon) crashes while the game reads a pack through it, and Android then
# closes the game
android_give_pack() {
	[ -n "${ANDROID_PACK:-}" ] || return 0
	! "$ADB" -s "$SERIAL" shell run-as $ANDROID_PKG test -f files/game.pack </dev/null || return 0
	[ -f "$ANDROID_PACK" ] || die "no such file: ANDROID_PACK=$ANDROID_PACK"
	tmp=/data/local/tmp/opengroove.pack
	"$ADB" -s "$SERIAL" push "$ANDROID_PACK" $tmp
	"$ADB" -s "$SERIAL" shell "chmod 644 $tmp && run-as $ANDROID_PKG sh -c 'mkdir -p files && cp $tmp files/game.pack.part && mv files/game.pack.part files/game.pack'; s=\$?; rm -f $tmp; exit \$s" \
		|| die "the pack was not copied"
}

platform_build() {
	android_target "$@"
	# an emulator runs its host's kind of processor; the phones' library stays in the package, which is the one a device gets
	abis=arm64-v8a
	[ "$KIND" = device ] || [ "$(uname -m)" != x86_64 ] || abis="arm64-v8a x86_64"
	ABIS=${ABIS:-$abis} "$ANDROID_PORT/build.sh"
}

platform_run() {
	android_target "$@"
	if [ "$KIND" = device ]; then
		android_pick_device
	else
		android_start_emulator
	fi
	export ANDROID_SERIAL="$SERIAL"
	"$ANDROID_PORT/install.sh"
	[ "$KIND" = device ] || android_give_pack
	# follows the game's log until Ctrl-C
	"$ANDROID_PORT/run.sh" ${ENGINE_ARGS:+"$ENGINE_ARGS"}
}
