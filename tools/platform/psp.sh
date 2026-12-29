# psp.sh — the PSP build (engine/ports/psp/build.sh) in an emulator.
#
# PSP_PACK: the game's pack, made with `bustpack pack --quick`; linked or copied into the build's packs/ when that is empty
# psp_emulator FILE: runs the emulator on EBOOT.PBP; define it in tools/platform/local/psp.sh for one that is not on the PATH

PSP_GAME=$ENGINE/build/psp/game

psp_emulator() { PPSSPPSDL "$@"; }

platform_build() { "$ENGINE/ports/psp/build.sh"; }

platform_run() {
	platform_split "$@"
	[ -z "$TARGET" ] || die "psp takes no target ('$TARGET'); the engine's arguments follow --"
	[ -f "$PSP_GAME/EBOOT.PBP" ] || die "no PSP build in $PSP_GAME (run without -n)"
	mkdir -p "$PSP_GAME/packs"
	if ! ls "$PSP_GAME/packs/"*.bustpak >/dev/null 2>&1; then
		[ -f "${PSP_PACK:-}" ] || die "no pack in $PSP_GAME/packs; set PSP_PACK in tools/platform/local/psp.sh"
		# a hard link where the file system allows one: the emulated drive does not follow a symbolic link
		ln -L "$PSP_PACK" "$PSP_GAME/packs/" 2>/dev/null || cp "$PSP_PACK" "$PSP_GAME/packs/"
	fi
	# a PSP program is started without a command line: env.txt's BUST_ARGS is the engine's (ports/psp/src/main.c). The
	# file's other lines are kept
	{
		grep -v '^BUST_ARGS=' "$PSP_GAME/env.txt" 2>/dev/null || true
		[ -z "$ENGINE_ARGS" ] || echo "BUST_ARGS=$ENGINE_ARGS"
	} > "$PSP_GAME/env.txt.new"
	mv "$PSP_GAME/env.txt.new" "$PSP_GAME/env.txt"
	psp_emulator "$PSP_GAME/EBOOT.PBP"
}
