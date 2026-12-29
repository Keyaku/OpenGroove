# flatpak.sh — the game as a Flatpak (packaging/flatpak/), installed for this user in place of the build installed before.
#
# FLATPAK_BRANCH: the branch it is installed as (default: master, flatpak-builder's own)
# FLATPAK_DISC: the disc tree or image to open (default: the disc or pack the game remembers, or its own prompt)

FLATPAK_APP=io.github.Keyaku.OpenGroove

platform_build() {
	out=$ENGINE/build/flatpak
	mkdir -p "$out"
	(
		# the build has no .git to ask: the version goes in a file, as in a release's build (engine/Makefile BUST_VERSION)
		if [ ! -f "$ENGINE/VERSION" ]; then
			trap 'rm -f "$ENGINE/VERSION"' EXIT
			trap 'exit 130' INT TERM
			git -C "$ROOT" describe --tags --always --dirty > "$ENGINE/VERSION" 2>/dev/null || echo unknown > "$ENGINE/VERSION"
		fi
		cd "$ROOT"
		flatpak-builder --user --install --force-clean --ccache --default-branch="${FLATPAK_BRANCH:-master}" \
			--state-dir="$out/state" "$out/app" packaging/flatpak/$FLATPAK_APP.yml
	)
}

platform_run() {
	if [ $# -gt 0 ]; then
		[ "$1" = -- ] || die "flatpak takes no target ('$1'); the engine's arguments follow --"
		shift
	fi
	flatpak run --user --branch="${FLATPAK_BRANCH:-master}" ${FLATPAK_DISC:+--filesystem="$FLATPAK_DISC:ro"} $FLATPAK_APP \
		${FLATPAK_DISC:+--disc "$FLATPAK_DISC"} "$@"
}
