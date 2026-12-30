#!/bin/sh
# build.sh — builds the engine for the PSP with the pspdev toolchain (psp-gcc and the libraries it ships), fetched once
# into build/psp-deps, and SDL3 built there from its release without its video subsystem.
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
SDL_VERSION=3.4.14
SDL_SHA256=30d4aa2b3037718142b32dffd4e72f917ebb6cc5227150e7bb9c45efb2153aeb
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

# SDL3 without its video subsystem, built here once from the release the toolchain's own SDL3 is: the graphics chip's
# driver shows the frames (src/gu.c), and a PSP holds every byte of code it links in memory (.claude/docs/engine/PSP.md
# "Memory"). Each function in a section of its own, for the link to leave out what nothing calls.
SDL=$DEPS/sdl-$SDL_VERSION-no-video
if [ ! -f "$SDL/lib/libSDL3.a" ]; then
	mkdir -p "$DEPS/dl"
	tarball=$DEPS/dl/SDL3-$SDL_VERSION.tar.gz
	if [ ! -f "$tarball" ]; then   # whole or not at all: a cut download would fail the sum at every build after
		curl -fL -o "$tarball.part" "https://github.com/libsdl-org/SDL/releases/download/release-$SDL_VERSION/SDL3-$SDL_VERSION.tar.gz"
		mv "$tarball.part" "$tarball"
	fi
	echo "$SDL_SHA256  $tarball" | sha256sum -c - >/dev/null || { echo "build.sh: $tarball is not SDL $SDL_VERSION's release" >&2; exit 1; }
	rm -rf "$DEPS/sdl-src" "$DEPS/sdl-build"
	mkdir -p "$DEPS/sdl-src"
	tar -xzf "$tarball" -C "$DEPS/sdl-src" --strip-components=1
	{
		cmake -S "$DEPS/sdl-src" -B "$DEPS/sdl-build" -DCMAKE_TOOLCHAIN_FILE="$PSPDEV/psp/share/pspdev.cmake" -DCMAKE_BUILD_TYPE=Release \
			-DCMAKE_C_FLAGS="-ffunction-sections -fdata-sections" -DCMAKE_INSTALL_PREFIX="$SDL" \
			-DSDL_VIDEO=OFF -DSDL_RENDER=OFF -DSDL_GPU=OFF -DSDL_CAMERA=OFF -DSDL_HAPTIC=OFF -DSDL_SENSOR=OFF -DSDL_DIALOG=OFF -DSDL_TRAY=OFF \
			-DSDL_HIDAPI=OFF -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TEST_LIBRARY=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF &&
		cmake --build "$DEPS/sdl-build" -j "$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)" &&
		cmake --install "$DEPS/sdl-build"
	} >"$DEPS/sdl.log" 2>&1 || { tail -40 "$DEPS/sdl.log" >&2; exit 1; }
	rm -rf "$DEPS/sdl-src" "$DEPS/sdl-build"
fi

mkdir -p "$OUT"
cmake -S "$HERE" -B "$OUT/cmake" -DCMAKE_TOOLCHAIN_FILE="$PSPDEV/psp/share/pspdev.cmake" -DCMAKE_BUILD_TYPE=RelWithDebInfo \
	-DSDL3_DIR="$SDL/lib/cmake/SDL3" \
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
