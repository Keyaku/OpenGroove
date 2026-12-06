#!/bin/sh
# fetch_fonts.sh OUTDIR — the engine's open fonts (SIL OFL 1.1, .claude/docs/engine/FONTS.md), downloaded at build time from the
# Google Fonts repository at a pinned commit and checked by SHA-256; never stored in git. A file already there with the
# right hash is kept. Offline or on a mismatch the file is left out and the engine draws with its built-in font: the build
# goes on (exit 0). The list is the same as CMakeLists.txt's.
out=${1:-build/fonts}
commit=3e5667764ccfea32ce0c3d58a3a4756de890adc1
mkdir -p "$out" || exit 0
sha() { if command -v sha256sum >/dev/null 2>&1; then sha256sum "$1" | cut -c1-64; else shasum -a 256 "$1" | cut -c1-64; fi; }
get() {   # url path, local name, sha-256
	dst="$out/$2"
	[ -f "$dst" ] && [ "$(sha "$dst")" = "$3" ] && return 0
	tmp="$dst.part"
	if command -v curl >/dev/null 2>&1; then curl -sfL --max-time 60 -o "$tmp" "https://raw.githubusercontent.com/google/fonts/$commit/$1"
	else wget -q -T 60 -O "$tmp" "https://raw.githubusercontent.com/google/fonts/$commit/$1"; fi
	if [ -f "$tmp" ] && [ "$(sha "$tmp")" = "$3" ]; then mv "$tmp" "$dst"; else rm -f "$tmp"; echo "fonts: $2 not fetched (offline or changed): the built-in font draws instead"; fi
}
get ofl/chango/Chango-Regular.ttf Chango-Regular.ttf 3e566f4b881f24198fe1b6525aae970f9200078136e3416abc7ba0272d2f80d9
get ofl/chango/OFL.txt Chango-OFL.txt e98ce988fba1c138f4e7c0c5120809706ab1b24a3c29638ca83ab2ff082e08db
get ofl/rubikmonoone/RubikMonoOne-Regular.ttf RubikMonoOne-Regular.ttf b22624b6a36e543e942106edfccd198c50b57b65b924bfe02a6f0a5699429e6b
get ofl/rubikmonoone/OFL.txt RubikMonoOne-OFL.txt 43d530580461a574f6dfed9e15af6a74e95f7c04d9bfa1174a63ff036e8eee07
get ofl/pressstart2p/PressStart2P-Regular.ttf PressStart2P-Regular.ttf 034c77f1f05ec89421e4a63f0e3a4ca1ecf852cc6d2bf611f126f275728e017d
get ofl/pressstart2p/OFL.txt PressStart2P-OFL.txt 705960c3281a5765ecc0b59bd4ed7ca59eed165748076bc2fc3e8fdbfeb944b0
get ofl/dotgothic16/DotGothic16-Regular.ttf DotGothic16-Regular.ttf 3ad9af88726d42b40f7f365f0dcac785af73cf20ea6f1d5b44e57cc21150b8f1
get ofl/dotgothic16/OFL.txt DotGothic16-OFL.txt b6630c61ea078cacd7fabe37d14ffe557a0b45b06683374a9aa9e24262993e33
exit 0
