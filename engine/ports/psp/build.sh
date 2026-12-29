#!/bin/sh
# build.sh — builds the engine for the PSP with the pspdev toolchain (psp-gcc and the libraries it ships: SDL3, pthread),
# fetched once into build/psp-deps.
#
#   ports/psp/build.sh
#
# Environment: PSPDEV (an installed toolchain to use in place of the fetched one), PSPDEV_VERSION (the release fetched;
# default below), RELEASE=1 (no debug tools, the log in log.txt beside the program).
# Output: build/psp/game/, the program's folder as the memory stick holds it (PSP/GAME/OpenGroove/): EBOOT.PBP, the
# engine's scripts and fonts. The game data is not in it: copy a pack (`bustpack`) into its packs/ folder.
set -eu

HERE=$(cd "$(dirname "$0")" && pwd)
ENGINE=$(cd "$HERE/../.." && pwd)
DEPS=$ENGINE/build/psp-deps
OUT=$ENGINE/build/psp
PSPDEV_VERSION=${PSPDEV_VERSION:-v20261203}
RELEASE=${RELEASE:-0}

if [ -z "${PSPDEV:-}" ]; then
	PSPDEV=$DEPS/pspdev
	if [ ! -x "$PSPDEV/bin/psp-gcc" ]; then
		case "$(uname -s)-$(uname -m)" in
			Linux-x86_64) asset=pspdev-ubuntu-latest-x86_64.tar.gz ;;
			Linux-aarch64) asset=pspdev-ubuntu-24.04-arm-arm64.tar.gz ;;
			Darwin-arm64) asset=pspdev-macos-latest-arm64.tar.gz ;;
			Darwin-x86_64) asset=pspdev-macos-15-intel-x86_64.tar.gz ;;
			*) echo "build.sh: no pspdev release for this system; set PSPDEV to an installed toolchain" >&2; exit 1 ;;
		esac
		mkdir -p "$DEPS/dl"
		curl -fL -o "$DEPS/dl/pspdev-$PSPDEV_VERSION.tar.gz" "https://github.com/pspdev/pspdev/releases/download/$PSPDEV_VERSION/$asset"
		tar -xzf "$DEPS/dl/pspdev-$PSPDEV_VERSION.tar.gz" -C "$DEPS"
	fi
fi
export PSPDEV
PATH=$PSPDEV/bin:$PATH

cmake -S "$HERE" -B "$OUT/cmake" -DCMAKE_TOOLCHAIN_FILE="$PSPDEV/psp/share/pspdev.cmake" -DCMAKE_BUILD_TYPE=RelWithDebInfo \
	-DBUST_RELEASE="$([ "$RELEASE" = 1 ] && echo ON || echo OFF)" >"$OUT.configure.log" 2>&1 || { cat "$OUT.configure.log" >&2; exit 1; }
cmake --build "$OUT/cmake" -j "$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)"

mkdir -p "$OUT/game/scripts" "$OUT/game/fonts" "$OUT/game/packs"
cp "$OUT/cmake/EBOOT.PBP" "$OUT/game/"
# the committed scripts and the open fonts with their OFL texts (.claude/docs/engine/FONTS.md), read in place
cp -r "$ENGINE/scripts/." "$OUT/game/scripts/"
[ -d "$ENGINE/build/fonts" ] || sh "$ENGINE/tools/fetch_fonts.sh" || true
[ ! -d "$ENGINE/build/fonts" ] || cp "$ENGINE/build/fonts/"* "$OUT/game/fonts/"
"$PSPDEV/bin/psp-size" "$OUT/cmake/bust_a_groove"
echo "build.sh: $OUT/game"
