#!/usr/bin/env bash
# Packs a built engine into dist/OpenGroove-<tag>-<platform>.(tar.gz|zip): bin/ (with the open fonts in bin/fonts) next to
# scripts/ (the engine looks for ../scripts from its own directory), the licences and the READMEs. Run from the repo root after `make` in engine/.
# Usage: package.sh TAG PLATFORM
set -eu
tag=${1:?usage: package.sh TAG PLATFORM}
plat=${2:?usage: package.sh TAG PLATFORM}
name="OpenGroove-$tag-$plat"
root="dist/$name"

rm -rf "$root"
mkdir -p "$root/bin" "$root/scripts" "$root/third_party/lua"
cp engine/build/bust_a_groove* "$root/bin/"
# the open fonts (SIL OFL 1.1, each with its licence; .claude/docs/engine/FONTS.md) beside the binary, where the engine looks for them
# (bin/fonts); a build that could not fetch them ships without, and the built-in font draws instead
if ls engine/build/fonts/*.ttf > /dev/null 2>&1; then
	mkdir -p "$root/bin/fonts"
	cp engine/build/fonts/*.ttf engine/build/fonts/*-OFL.txt "$root/bin/fonts/"
fi
cp -R engine/scripts/. "$root/scripts/"
cp LICENSE README.md "$root/"
mkdir -p "$root/docs" && cp docs/i18n/README.*.md "$root/docs/"
cp engine/third_party/lua/LICENSE "$root/third_party/lua/LICENSE"
# glslang, linked into a Vulkan build (engine/glslang.cmake): its licence (BSD-3-Clause and others)
glslang_license=engine/build/deps/glslang-$(sed -n 's/^set(BUST_GLSLANG_VERSION \(.*\))$/\1/p' engine/glslang.cmake)/LICENSE.txt
if [ -f "$glslang_license" ]; then
	mkdir -p "$root/third_party/glslang"
	cp "$glslang_license" "$root/third_party/glslang/LICENSE.txt"
fi
if [ "$plat" = windows-x86_64 ]; then
	cp "${SDL3_DLL:?package.sh: SDL3_DLL names the SDL3.dll to ship}" "$root/bin/"
	# every library the program and SDL3.dll name must be Windows' own or in bin/: the player has no MinGW
	for dll in $(objdump -p "$root"/bin/*.exe "$root"/bin/*.dll | sed -n 's/^[[:space:]]*DLL Name: //p' | tr -d '\r' | sort -fu); do
		case $(printf %s "$dll" | tr '[:upper:]' '[:lower:]') in
			advapi32.dll|bcrypt.dll|bthprops.cpl|gdi32.dll|imm32.dll|iphlpapi.dll|kernel32.dll|msvcrt.dll|ole32.dll|oleaut32.dll|setupapi.dll|shell32.dll|user32.dll|version.dll|winhttp.dll|winmm.dll|ws2_32.dll|api-ms-win-*) ;;
			*) [ -f "$root/bin/$dll" ] || { echo "package.sh: $dll is neither Windows' own nor in bin/" >&2; exit 1; } ;;
		esac
	done
elif [ "$plat" = linux-x86_64 ]; then
	cp -L /usr/local/lib/libSDL3.so.0 "$root/bin/"   # built from source in CI (install_sdl3.sh); the binary's rpath is $ORIGIN
fi

cd dist
if [ "$plat" = windows-x86_64 ]; then
	7z a -tzip "$name.zip" "$name" > /dev/null || zip -qr "$name.zip" "$name"
else
	tar czf "$name.tar.gz" "$name"
fi
ls -l "$name".*
