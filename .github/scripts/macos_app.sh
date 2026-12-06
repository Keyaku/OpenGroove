#!/usr/bin/env bash
# Assembles OpenGroove.app from a built engine (engine/build): the program in Contents/MacOS, the scripts and the open
# fonts in Contents/Resources (where the engine looks from a bundle), SDL3.framework in Contents/Frameworks (the binary's
# rpath @executable_path/../Frameworks), the icon and Info.plist; then signs it ad hoc. Run from the repo root.
# Usage: macos_app.sh VERSION OUTDIR SDL3_FRAMEWORK
set -eu
ver=${1:?usage: macos_app.sh VERSION OUTDIR SDL3_FRAMEWORK}
out=${2:?usage: macos_app.sh VERSION OUTDIR SDL3_FRAMEWORK}
fw=${3:?usage: macos_app.sh VERSION OUTDIR SDL3_FRAMEWORK}
app="$out/OpenGroove.app"

rm -rf "$app"
mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources/scripts" "$app/Contents/Frameworks"
cp engine/build/bust_a_groove "$app/Contents/MacOS/"
cp -R engine/scripts/. "$app/Contents/Resources/scripts/"
if ls engine/build/fonts/*.ttf > /dev/null 2>&1; then
	mkdir -p "$app/Contents/Resources/fonts"
	cp engine/build/fonts/*.ttf engine/build/fonts/*-OFL.txt "$app/Contents/Resources/fonts/"
fi
cp -R "$fw" "$app/Contents/Frameworks/"
sed "s/@VERSION@/${ver#v}/g" packaging/macos/Info.plist > "$app/Contents/Info.plist"
python3 - packaging/macos/OpenGroove.png "$app/Contents/Resources/OpenGroove.icns" <<'EOF'
# an .icns holding the 512 px PNG as its 'ic09' entry (macOS scales it for the smaller sizes)
import struct, sys
png = open(sys.argv[1], 'rb').read()
entry = b'ic09' + struct.pack('>I', 8 + len(png)) + png
open(sys.argv[2], 'wb').write(b'icns' + struct.pack('>I', 8 + len(entry)) + entry)
EOF
if command -v codesign > /dev/null 2>&1; then
	codesign --force --deep --sign - "$app"
fi
echo "$app"
