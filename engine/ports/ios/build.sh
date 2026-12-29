#!/bin/sh
# build.sh — builds the engine's iOS app on Linux without Xcode: clang + ld64.lld against an iPhoneOS SDK, SDL3 as a static
# library, the bundle by hand, the .ipa zipped. The executable is signed ad hoc; SideStore / AltStore sign it again with
#
#   ports/ios/build.sh
#
# Environment: IOS_SDK (an iPhoneOS*.sdk directory; default: theos's iPhoneOS16.5.sdk, fetched into build/ios-deps once),
# IOS_MIN (the deployment target, default 11.0: SDL3's oldest), SDL_VERSION (default 3.4.18; fetched into build/ios-deps once), ICONS (the
# icons tree `bustpack icons --disc DIR --out ICONS` writes, .claude/docs/engine/DISTRIBUTION.md; default build/ios/icons, the
# engine's own icon, made anew at each build), VERSION (default 0.1), RELEASE (default 0; 1: no debug tools, no log files), VULKAN (default 1: the Vulkan renderer, through MoltenVK, the Khronos
# Group's Vulkan on Metal, Apache 2.0; its release for iOS is fetched into build/ios-deps once, checked against its SHA-256,
# and its framework goes into the bundle with its licence; 0 leaves both out), MOLTENVK_VERSION (default 1.4.2: iOS 15 on).
# Output: build/ios/OpenGroove.ipa. The game data is not in it: copy it into the app's folder with the Files app.
set -eu

HERE=$(cd "$(dirname "$0")" && pwd)
ENGINE=$(cd "$HERE/../.." && pwd)
DEPS=$ENGINE/build/ios-deps
OUT=$ENGINE/build/ios
SDL_VERSION=${SDL_VERSION:-3.4.18}
SDL=$DEPS/SDL3-$SDL_VERSION
IOS_MIN=${IOS_MIN:-11.0}
VERSION=${VERSION:-0.1}
ICONS=${ICONS:-$OUT/icons}
VULKAN=${VULKAN:-1}
RELEASE=${RELEASE:-0}
MOLTENVK_VERSION=${MOLTENVK_VERSION:-1.4.2}
MOLTENVK_SHA256=${MOLTENVK_SHA256:-b5d947b1660e6e9fed40b9cd2387e160aaab9e80b775c0cef7e14059405178c1}
MVK=$DEPS/MoltenVK-$MOLTENVK_VERSION
SDK_RELEASE=https://github.com/theos/sdks/releases/download/master-146e41f
SDK_NAME=iPhoneOS16.5.sdk
IOS_SDK=${IOS_SDK:-$DEPS/sdk/$SDK_NAME}

for tool in clang clang++ ld64.lld llvm-ar llvm-ranlib cmake ninja zip; do
	command -v "$tool" >/dev/null || { echo "build.sh: $tool is needed" >&2; exit 1; }
done

mkdir -p "$DEPS"
if [ ! -d "$IOS_SDK" ]; then
	mkdir -p "$DEPS/sdk"
	curl -fL -o "$DEPS/sdk/$SDK_NAME.tar.xz" "$SDK_RELEASE/$SDK_NAME.tar.xz"
	tar -xJf "$DEPS/sdk/$SDK_NAME.tar.xz" -C "$DEPS/sdk"
fi
if [ ! -d "$SDL" ]; then
	curl -fL -o "$DEPS/SDL3-$SDL_VERSION.tar.gz" \
		"https://github.com/libsdl-org/SDL/releases/download/release-$SDL_VERSION/SDL3-$SDL_VERSION.tar.gz"
	tar -xzf "$DEPS/SDL3-$SDL_VERSION.tar.gz" -C "$DEPS"
fi
if [ "$VULKAN" = 1 ] && [ ! -d "$MVK" ]; then
	curl -fL -o "$DEPS/MoltenVK-$MOLTENVK_VERSION-ios.tar" \
		"https://github.com/KhronosGroup/MoltenVK/releases/download/v$MOLTENVK_VERSION/MoltenVK-ios.tar"
	echo "$MOLTENVK_SHA256  $DEPS/MoltenVK-$MOLTENVK_VERSION-ios.tar" | sha256sum -c - >/dev/null \
		|| { echo "build.sh: MoltenVK-ios.tar is not the release expected (its SHA-256 differs)" >&2; exit 1; }
	mkdir -p "$MVK"
	tar -xf "$DEPS/MoltenVK-$MOLTENVK_VERSION-ios.tar" -C "$MVK" --strip-components=1
fi
SDK_VERSION=$(sed -n 's/.*"Version" *: *"\([0-9.]*\)".*/\1/p' "$IOS_SDK/SDKSettings.json" | head -1)

# toolchain.cmake reads IOS_SDK and IOS_MIN; the host's pkg-config would offer the desktop's libraries to SDL's configure
export IOS_SDK IOS_MIN
PKG_CONFIG_LIBDIR=/nonexistent cmake -S "$HERE" -B "$OUT/native" -G Ninja -DCMAKE_TOOLCHAIN_FILE="$HERE/toolchain.cmake" -DCMAKE_BUILD_TYPE=Release \
	-DBUST_RELEASE="$([ "$RELEASE" = 1 ] && echo ON || echo OFF)" \
	-DSDL3_SRC="$SDL" -DGLSLANG_DEPS="$DEPS" -DBUST_IOS_VULKAN="$([ "$VULKAN" = 1 ] && echo ON || echo OFF)" -DMOLTENVK="$MVK" >/dev/null
cmake --build "$OUT/native" -j"$(nproc)"

APP=$OUT/Payload/OpenGroove.app
rm -rf "$OUT/Payload"
mkdir -p "$APP/scripts"
cp "$OUT/native/OpenGroove" "$APP/"
sed -e "s/@VERSION@/$VERSION/" -e "s/@BUILD@/$(git -C "$ENGINE" rev-list --count HEAD 2>/dev/null || echo 1)/" \
	-e "s/@IOS_MIN@/$IOS_MIN/" -e "s/@SDK_VERSION@/$SDK_VERSION/" "$HERE/Info.plist.in" > "$APP/Info.plist"
printf 'APPL????' > "$APP/PkgInfo"
# the committed scripts in the bundle, read in place (ios.c sets BUST_ENGINE_SCRIPTS)
cp -r "$ENGINE/scripts/." "$APP/scripts/"
# the open fonts beside the program (main.c: <its directory>/fonts) with their OFL texts, which a build carrying them must
# ship (.claude/docs/engine/FONTS.md "Licensing"); offline the bundle goes without them and the built-in font draws
sh "$ENGINE/tools/fetch_fonts.sh" "$ENGINE/build/fonts" || true
mkdir -p "$APP/fonts"
cp "$ENGINE/build/fonts/"*.ttf "$ENGINE/build/fonts/"*-OFL.txt "$APP/fonts/" 2>/dev/null || true
# the home screen icon: the icons tree's (game art when made from the disc: never committed)
if [ "$ICONS" = "$OUT/icons" ] || [ ! -d "$ICONS/ios" ]; then
	make -C "$ENGINE" -s build/bustpack
	"$ENGINE/build/bustpack" icons --out "$ICONS" >/dev/null
fi
cp "$ICONS/ios/"AppIcon60x60@*.png "$APP/"

# Vulkan's library: MoltenVK's framework, loaded by name at the start (platform/sdl.c), and its licence
if [ "$VULKAN" = 1 ]; then
	mkdir -p "$APP/Frameworks"
	cp -r "$MVK/MoltenVK/dynamic/MoltenVK.xcframework/ios-arm64/MoltenVK.framework" "$APP/Frameworks/"
	cp "$MVK/LICENSE" "$APP/Frameworks/MoltenVK.framework/LICENSE"
	# glslang, its shader compiler, is linked in: its licence (BSD-3-Clause and others) with it
	mkdir -p "$APP/licenses"
	cp "$DEPS/glslang-$(sed -n 's/^set(BUST_GLSLANG_VERSION \(.*\))$/\1/p' "$ENGINE/glslang.cmake")/LICENSE.txt" "$APP/licenses/glslang.txt"
fi

rm -f "$OUT/OpenGroove.ipa"
(cd "$OUT" && zip -q -r -X OpenGroove.ipa Payload)
echo "built $OUT/OpenGroove.ipa"
