#!/bin/sh
# macos_cross.sh — compiles and links the engine for macOS on Linux, to find what breaks there without a Mac: clang and lld
# against a macOS SDK, as engine/ports/ios/build.sh does for iOS. The result is a check, not a release (release.yml builds
# those on Macs). Works on a copy of the sources, so the native build/ stays.
#
#   .github/scripts/macos_cross.sh [WORKDIR]     (default: a new directory under ${TMPDIR:-/tmp})
#
# Environment: ARCH (default arm64; x86_64), SDL_VERSION (default 3.4.18). Needs clang, ld.lld, llvm, 7z, git, rsync and curl.
# The SDK and SDL3's macOS release are downloaded into WORKDIR once and checked by SHA-256. The Vulkan back end is left out:
# the Linux build compiles the same file.
set -eu

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
WORK=${1:-$(mktemp -d)}
ARCH=${ARCH:-arm64}
SDL_VERSION=${SDL_VERSION:-3.4.18}
SDL_SHA256=${SDL_SHA256:-c1adf3da91108dbc3e4205da5dacebc203085d283fa89e86eb2c889abd03a853}
SDK=MacOSX14.5
SDK_URL=https://github.com/alexey-lysiuk/macos-sdk/releases/download/14.5/$SDK.tar.xz
SDK_SHA256=f6acc6209db9d56b67fcaf91ec1defe48722e9eb13dc21fb91cfeceb1489e57e

fetch() {   # URL FILE SHA256
	[ -f "$2" ] || curl -fsSL -o "$2" "$1"
	echo "$3  $2" | sha256sum -c - > /dev/null || { echo "macos_cross.sh: $2 is not the file expected (its SHA-256 differs)" >&2; exit 1; }
}

mkdir -p "$WORK/src-$ARCH" "$WORK/pc"
WORK=$(cd "$WORK" && pwd)
fetch "$SDK_URL" "$WORK/sdk.tar.xz" "$SDK_SHA256"
fetch "https://github.com/libsdl-org/SDL/releases/download/release-$SDL_VERSION/SDL3-$SDL_VERSION.dmg" "$WORK/sdl.dmg" "$SDL_SHA256"
[ -d "$WORK/$SDK.sdk" ] || tar -xJf "$WORK/sdk.tar.xz" -C "$WORK" 2> /dev/null
[ -d "$WORK/sdl" ] || 7z x -y -o"$WORK/sdl" "$WORK/sdl.dmg" > /dev/null
FW=$WORK/sdl/SDL3/SDL3.xcframework/macos-arm64_x86_64
printf 'Name: sdl3\nDescription: SDL3\nVersion: %s\nCflags: -F%s\nLibs: -F%s -framework SDL3\n' "$SDL_VERSION" "$FW" "$FW" > "$WORK/pc/sdl3.pc"
cat > "$WORK/cc-$ARCH" <<EOF
#!/bin/sh
exec clang -target $ARCH-apple-macos11.0 -isysroot $WORK/$SDK.sdk -fuse-ld=lld -Wno-unused-command-line-argument "\$@"
EOF
chmod +x "$WORK/cc-$ARCH"

git -C "$ROOT" ls-files -co --exclude-standard | rsync -a --files-from=- "$ROOT/" "$WORK/src-$ARCH/"
cd "$WORK/src-$ARCH/engine"
PKG_CONFIG_LIBDIR=$WORK/pc make -j"$(nproc)" VULKAN=0 CC="$WORK/cc-$ARCH" LDFLAGS='-Wl,-rpath,@executable_path/../Frameworks' build/bust_a_groove
llvm-objdump --macho --dylibs-used build/bust_a_groove | grep -q CoreBluetooth || { echo "macos_cross.sh: no CoreBluetooth in the program" >&2; exit 1; }
echo "macOS $ARCH: $WORK/src-$ARCH/engine/build/bust_a_groove"
