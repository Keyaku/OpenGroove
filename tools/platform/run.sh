#!/bin/sh
# run.sh — builds the game for a platform and launches it there.
#
#   tools/platform/run.sh [-b | -n] [PLATFORM [TARGET...]] [-- ENGINE ARGS...]
#   tools/platform/run.sh -l
#
#   -b  build only    -n  launch only (the last build)    -l  list the platforms and whether each is set up
#
#   tools/platform/run.sh                             the default platform (native)
#   tools/platform/run.sh native -- --battle          this computer
#   tools/platform/run.sh flatpak                     the Flatpak, installed for this user
#   tools/platform/run.sh android emulator [AVD]      an Android emulator, started when it is not running
#   tools/platform/run.sh android device [SERIAL]     a device adb lists
#   tools/platform/run.sh psp                         the PSP emulator
#
# A platform is a file of shell functions, PLATFORM.sh beside this one, then local/PLATFORM.sh (this computer's own,
# git-ignored), which sets the first one's variables or defines its functions anew. Either file alone is enough:
#
#   platform_build [TARGET...]                    makes the build
#   platform_run [TARGET...] [-- ENGINE ARGS...]  launches it (platform_split parts the two)
#
# A platform without platform_run is not set up. tools/platform/README.md lists the variables.
#
# local/run.sh, if there is one, holds the launcher's own setting:
#
#   DEFAULT_PLATFORM: what runs when no platform is named, with its target if it takes one ("android emulator")
set -eu

HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
ENGINE=$ROOT/engine
KNOWN="native flatpak windows macos android ios psp"
DEFAULT_PLATFORM=native
[ ! -f "$HERE/local/run.sh" ] || . "$HERE/local/run.sh"

usage() { sed -n '4,14s/^# \{0,1\}//p' "$0"; }
die() { echo "run.sh: $*" >&2; exit 2; }

# TARGET: what stands before "--" (one word at most); ENGINE_ARGS: what follows it, as one line (no argument of the
# engine's holds a space on the platforms that take a line). native passes "$@" on instead.
platform_split() {
	TARGET=
	ENGINE_ARGS=
	while [ $# -gt 0 ]; do
		if [ "$1" = -- ]; then shift; ENGINE_ARGS=$*; return; fi
		TARGET="$TARGET${TARGET:+ }$1"
		shift
	done
}

# the platform's files, the shared one first; false when neither exists
platform_load() {
	loaded=1
	for f in "$HERE/$1.sh" "$HERE/local/$1.sh"; do
		[ ! -f "$f" ] || { . "$f"; loaded=0; }
	done
	return $loaded
}

has() { command -v "$1" >/dev/null 2>&1; }

list() {
	for p in $KNOWN $(cd "$HERE" && ls ./*.sh local/*.sh 2>/dev/null | sed 's|.*/||; s|\.sh$||; /^run$/d' | sort -u); do
		case " ${seen:-} " in *" $p "*) continue ;; esac
		seen="${seen:-} $p"
		if (platform_load "$p" && has platform_run); then echo "$p"; else echo "$p (not set up)"; fi
	done
}

BUILD=1
RUN=1
while getopts bnlh o; do
	case $o in
	b) RUN=0 ;;
	n) BUILD=0 ;;
	l) list; exit 0 ;;
	h) usage; exit 0 ;;
	*) usage >&2; exit 2 ;;
	esac
done
# getopts takes a "--" that ends the options with them: then what follows is the engine's, and no platform is named
named=1
i=1
for a in "$@"; do
	[ "$i" -lt "$OPTIND" ] || break
	[ "$a" != -- ] || named=0
	i=$((i + 1))
done
shift $((OPTIND - 1))
[ $((BUILD + RUN)) -gt 0 ] || die "-b and -n exclude each other"
# no platform named (the engine's arguments alone may be): the default, its words as arguments of their own
if [ $# -eq 0 ] || [ "$named" = 0 ]; then set -- $DEFAULT_PLATFORM -- "$@"; fi

PLATFORM=$1
shift
case $PLATFORM in run | *[!a-z0-9_-]*) die "no platform named '$PLATFORM'" ;; esac
if ! platform_load "$PLATFORM" || ! has platform_run; then
	case " $KNOWN " in
	*" $PLATFORM "*) die "platform not set up: $PLATFORM (tools/platform/README.md says how)" ;;
	*) die "no platform named '$PLATFORM' (-l lists them)" ;;
	esac
fi

if [ "$BUILD" = 1 ] && has platform_build; then platform_build "$@"; fi
if [ "$RUN" = 1 ]; then platform_run "$@"; fi
