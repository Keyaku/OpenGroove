#!/bin/sh
# run.sh — the PSP build in PPSSPP's headless runner (no window), the folder build.sh made as the emulated drive's root;
# the engine's log of the run (state/bust_a_groove/last_run.log there) is printed when it ends.
#
#   ports/psp/run.sh SECONDS [PPSSPPHeadless options, e.g. -l for the emulator's own log]
#
# Environment: PPSSPP_HEADLESS (the runner; default PPSSPPHeadless on the PATH), PPSSPP_LIBS (a folder of libraries for a
# runner unpacked rather than installed), GAME (the folder to run; default build/psp/game), PPSSPP_HOME (the runner's home
# directory; default $XDG_DATA_HOME/ppsspp): the runner keeps its memory stick in $HOME/.ppsspp whatever the XDG variables say
# (headless/Headless.cpp), so it is given a home of its own, outside the build tree.
# The folder's env.txt gives the engine its BUST_* variables (BUST_RENDERER, BUST_BATTLE, BUST_AUTO=umd0:/auto.lua ...) and
# its command line (BUST_ARGS);
# paths there are the emulated drive's (umd0:/). The emulator's clock follows the instructions the program runs, so the
# times the engine logs are a PSP's CPU's, roughly; the graphics chip's work costs nothing there.
set -eu

ENGINE=$(cd "$(dirname "$0")/../.." && pwd)
GAME=${GAME:-$ENGINE/build/psp/game}
RUNNER=${PPSSPP_HEADLESS:-PPSSPPHeadless}
PPSSPP_HOME=${PPSSPP_HOME:-${XDG_DATA_HOME:-$HOME/.local/share}/ppsspp}
seconds=$1; shift
mkdir -p "$PPSSPP_HOME"
# the runner loads an ELF, not EBOOT.PBP
cp "$ENGINE/build/psp/cmake/bust_a_groove" "$GAME/bust_a_groove.elf"
cd "${TMPDIR:-/tmp}"
HOME=$PPSSPP_HOME LD_LIBRARY_PATH=${PPSSPP_LIBS:+$PPSSPP_LIBS:}${LD_LIBRARY_PATH:-} SDL_AUDIODRIVER=dummy \
	timeout $((seconds + 60)) "$RUNNER" "$GAME/bust_a_groove.elf" --root "$GAME" --graphics=software --timeout="$seconds" "$@" || true
cat "$GAME/state/bust_a_groove/last_run.log"
