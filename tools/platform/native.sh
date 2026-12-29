# native.sh — this computer's own build (engine/Makefile).
#
# NATIVE_DISC: the disc tree or image to open (default: the disc or pack the game remembers, or its own prompt)

platform_build() { make -C "$ENGINE"; }

platform_run() {
	if [ $# -gt 0 ]; then
		[ "$1" = -- ] || die "native takes no target ('$1'); the engine's arguments follow --"
		shift
	fi
	(cd "$ENGINE" && exec ./build/bust_a_groove ${NATIVE_DISC:+--disc "$NATIVE_DISC"} "$@")
}
