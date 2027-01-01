#!/bin/sh
# Two PSPs side by side play each other ad hoc, in two PPSSPP emulators on one machine without root: each in a network
# namespace of its own (both take the same ports), with a group server between them (psp_pair.py). A host and a guest, each
# with --net-auto and --autoplay (the select chooses by itself, two rounds with a rematch between them); their rounds must end
# alike with no desync.
#
#   tools/dev/psp_pair.sh [ELF]      the program to run (engine/build/psp/cmake/bust_a_groove, as ports/psp/build.sh leaves it; the pack and the
#                                    fonts are those of engine/build/psp/game)
#   PSP_PAIR_TIMEOUT=S               seconds each emulator may run (600)
#   PSP_PAIR_HOST_ENV, PSP_PAIR_GUEST_ENV   lines for each console's env.txt (BUST_CLOCK=222, BUST_MEM_LOG=1 ...)
#   PSP_PAIR_HOST_LATE=S             the host starts S seconds after the guest, which is searching by then
#   PSP_PAIR_KEEP=DIR                each console's log goes there
#
# The emulator is the headless one of PPSSPP 1.20, unpacked in $XDG_DATA_HOME/ppsspp (.claude/docs/engine/PSP.md
# "Measuring"). It has one radio address and one server's name built in, of the same length as the ones written over them in
# the copies run here.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
ENGINE=$(realpath "$HERE/../../engine")
GAME=$ENGINE/build/psp/game
ELF=$(realpath "${1:-$ENGINE/build/psp/cmake/bust_a_groove}")
PP=${XDG_DATA_HOME:-$HOME/.local/share}/ppsspp
T=${PSP_PAIR_TIMEOUT:-600}
if [ -z "${PSP_PAIR_INSIDE:-}" ]; then
	WORK=$(mktemp -d /tmp/psp_pair.XXXXXX)
	trap 'rm -rf "$WORK"' EXIT
	PSP_PAIR_INSIDE=$WORK unshare -Urnm --kill-child --pid --fork --mount-proc "$0" "$ELF"
	exit $?
fi
WORK=$PSP_PAIR_INSIDE
mount -t tmpfs tmpfs /run
ip netns add air
ip -n air link set lo up
ip -n air link add br0 type bridge
ip -n air addr add 10.9.0.1/24 dev br0
ip -n air link set br0 up
for i in 2 3; do
	ip netns add c$i
	ip -n c$i link set lo up
	ip link add eth0 netns c$i type veth peer name p$i netns air
	ip -n air link set p$i master br0 up
	ip -n c$i addr add 10.9.0.$i/24 brd + dev eth0
	ip -n c$i link set eth0 up
done
ip netns exec air python3 "$HERE/psp_pair.py" 10.9.0.1 >"$WORK/server.out" 2>&1 &
sleep 0.5

console() {   # NAME NUMBER ENV ARGS...
	name=$1
	n=$2
	extra=$3
	shift 3
	g=$WORK/$name
	mkdir -p "$g"
	cp -r "$ENGINE/scripts" "$GAME/fonts" "$g/"
	ln -s "$GAME/packs" "$g/packs"
	cp "$ELF" "$g/bust_a_groove.elf"
	printf 'BUST_ARGS=%s\n%s\n' "$*" "$extra" >"$g/env.txt"
	sed "s/12:34:56:78:9A:BC/12:34:56:78:9A:0$n/g; s/socom\.cc/10.9.0.1/g" "$PP/usr/bin/PPSSPPHeadless" >"$WORK/$name.bin"
	chmod +x "$WORK/$name.bin"
	env HOME="$WORK/$name.home" LD_LIBRARY_PATH="$PP/usr/lib" SDL_AUDIODRIVER=dummy ip netns exec c$n timeout $((T + 30)) \
		"$WORK/$name.bin" "$g/bust_a_groove.elf" --root "$g" --graphics=software --timeout="$T" >"$WORK/$name.out" 2>&1
	if [ -n "${PSP_PAIR_KEEP:-}" ]; then
		cp "$g/state/bust_a_groove/last_run.log" "$PSP_PAIR_KEEP/$name.log"
		cp "$WORK/$name.out" "$WORK/server.out" "$PSP_PAIR_KEEP/"
	fi
}
{
	sleep "${PSP_PAIR_HOST_LATE:-0}"
	console host 2 "${PSP_PAIR_HOST_ENV:-}" --net-host 37373 --net-auto --autoplay good
} &
HOST=$!
console guest 3 "${PSP_PAIR_GUEST_ENV:-}" --net-join lan --net-auto --autoplay good &
wait $HOST $!

outcome() { sed -n 's/.*\(net round [0-9]*: \)side [01]: \(.*\)/\1\2/p' "$WORK/$1/state/bust_a_groove/last_run.log" | sed 's/, late .*//'; }
h=$(outcome host)
g=$(outcome guest)
echo "$h"
if [ "$(echo "$h" | grep -c '^net round')" -lt 2 ] || [ "$h" != "$g" ] || echo "$h" | grep -q 'desyncs [1-9]'; then
	echo "FAIL; the guest's rounds:"
	echo "$g"
	cat "$WORK/server.out"
	for n in host guest; do
		echo "--- $n"
		grep 'net' "$WORK/$n/state/bust_a_groove/last_run.log" | tail -20
	done
	exit 1
fi
echo OK
