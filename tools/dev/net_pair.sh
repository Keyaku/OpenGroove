#!/bin/sh
# Two copies of the game play each other on the loopback (netplay, .claude/docs/engine/NETPLAY.md "The app"): a host and a
# guest, each muted, off screen, on its own scratch directories, at --speed 8 with --autoplay and --net-auto (the select
# chooses by itself, two rounds with a rematch between them, then back to the select and out). Each prints every round's
# outcome; the two devices' lines must agree and show no desync.
#
#   tools/dev/net_pair.sh DISC [ENGINE_BINARY]
#   NET_PAIR_WAY=room tools/dev/net_pair.sh DISC    the two meet in a room of an opengroove-lobby on the loopback (the
#                                                   host creates it, the guest joins by the code from the host's log)
#   NET_PAIR_GUEST_DISC=DISC2 tools/dev/net_pair.sh DISC   the guest plays another disc (PAL against NTSC-U)
#   NET_PAIR_WATCH=1 tools/dev/net_pair.sh DISC     a third copy watches (--net-watch, once the host's select is open); its
#                                                   rounds must end as the players' do
#   NET_PAIR_CUT=TICK:MS tools/dev/net_pair.sh DISC  a drop: from the first round's TICK both send nothing for MS
#                                                   (BUST_NET_CUT); under 10 s both stop, go on together and end as without it
#   NET_PAIR_GUEST_ARGS="--net-auto-quit select:20" tools/dev/net_pair.sh DISC   the guest's own arguments: here its pause's
#                                                   BACK TO THE SELECT at the first round's pulse 20; the host's prompt follows
#                                                   it and the two rounds after end alike
#
# Exit 0 when both rounds ended on both devices with the same scores and gauges and no desync.
set -u
DISC=${1:?usage: net_pair.sh DISC [ENGINE_BINARY]}
BIN=${2:-$(dirname "$0")/../../engine/build/bust_a_groove}
PORT=${NET_PAIR_PORT:-$((40000 + $$ % 20000))}
T=${NET_PAIR_TIMEOUT:-300}
WORK=$(mktemp -d /tmp/net_pair.XXXXXX)
trap 'rm -rf "$WORK"' EXIT

run() {
	name=$1
	shift
	disc=$DISC
	extra=
	if [ "$name" = guest ] && [ -n "${NET_PAIR_GUEST_DISC:-}" ]; then
		disc=$NET_PAIR_GUEST_DISC   # the other edition: PAL against NTSC-U
	fi
	if [ "$name" = guest ]; then
		extra=${NET_PAIR_GUEST_ARGS:-}   # e.g. --net-auto-quit select:20 (word-split on purpose)
	fi
	mkdir -p "$WORK/$name/config" "$WORK/$name/data" "$WORK/$name/cache" "$WORK/$name/state"
	env SDL_AUDIODRIVER=dummy SDL_VIDEODRIVER=offscreen BUST_STRICT_DATA=1 ${NET_PAIR_CUT:+BUST_NET_CUT=$NET_PAIR_CUT} \
		XDG_CONFIG_HOME="$WORK/$name/config" XDG_DATA_HOME="$WORK/$name/data" XDG_CACHE_HOME="$WORK/$name/cache" \
		XDG_STATE_HOME="$WORK/$name/state" \
		timeout "$T" "$BIN" --disc "$disc" --debug on --autoplay good --speed 8 --net-auto $extra "$@" \
		>"$WORK/$name.out" 2>"$WORK/$name.err"
	echo $? >"$WORK/$name.exit"
}

if [ "${NET_PAIR_WAY:-}" = room ]; then
	"$(dirname "$BIN")/opengroove-lobby" --port "$PORT" --quiet >"$WORK/lobby.out" 2>&1 &
	LOBBY=$!
	sleep 1
	run host --net-server "127.0.0.1:$PORT" --net-room &
	H=$!
	code=   # the host makes its room once its first start has imported the disc (nothing is pumped during the import)
	for _ in $(seq 1 $((T * 5))); do
		code=$(sed -n 's/.*rendezvous: room \([A-Z0-9]*\) made.*/\1/p' "$WORK/host.err" 2>/dev/null | head -1)
		[ -n "$code" ] && break
		[ -f "$WORK/host.exit" ] && break
		sleep 0.2
	done
	if [ -z "$code" ]; then
		echo "FAIL: no room code in the host's log"
		kill $H $LOBBY 2>/dev/null
		exit 1
	fi
	run guest --net-server "127.0.0.1:$PORT" --net-room "$code" &
	G=$!
	wait $H $G
	kill $LOBBY 2>/dev/null
	wait $LOBBY 2>/dev/null
else
	run host --net-host "$PORT" &
	sleep 1
	run guest --net-join "127.0.0.1:$PORT" &
	if [ "${NET_PAIR_WATCH:-}" = 1 ]; then
		for _ in $(seq 1 $((T * 5))); do
			grep -q "the select with" "$WORK/host.err" 2>/dev/null && break
			sleep 0.2
		done
		# the host's scratch directories, the disc imported, so the spectator joins in time (its own key: made afresh)
		mkdir -p "$WORK/watcher"
		cp -a "$WORK/host/." "$WORK/watcher/"
		find "$WORK/watcher" \( -name net_key -o -name net_recent.txt \) -delete
		run watcher --net-watch "127.0.0.1:$PORT" &
	fi
	wait
fi

fail=0
for s in host guest; do
	code=$(cat "$WORK/$s.exit")
	echo "$s: exit $code"
	grep '^net round' "$WORK/$s.out" || true
	[ "$code" = 0 ] || fail=1
done
# the outcome (scores, gauges, pulses, desyncs); how late the decisions came and the ticks held are each device's own
h=$(grep '^net round' "$WORK/host.out" | sed 's/side [01]: //; s/, late .*//')
g=$(grep '^net round' "$WORK/guest.out" | sed 's/side [01]: //; s/, late .*//')
rounds=$(echo "$h" | grep -c '^net round')
if [ "$rounds" -lt 2 ]; then
	echo "FAIL: $rounds rounds played"
	fail=1
fi
if [ "$h" != "$g" ]; then
	echo "FAIL: the devices disagree"
	fail=1
fi
if grep -h '^net round' "$WORK/host.out" "$WORK/guest.out" | grep -q 'desyncs [1-9]'; then
	echo "FAIL: a desync"
	fail=1
fi
if [ "${NET_PAIR_WATCH:-}" = 1 ]; then
	grep '^net watch round' "$WORK/watcher.out" || true
	w=$(grep '^net watch round' "$WORK/watcher.out" | sed 's/^net watch round [0-9]*: //; s/, desyncs .*//')
	p=$(grep '^net round' "$WORK/host.out" | sed 's/^net round [0-9]*: side 0: //; s/, desyncs .*//' | tail -n "$(echo "$w" | grep -c .)")
	if [ -z "$w" ] || [ "$w" != "$p" ]; then
		echo "FAIL: the spectator's rounds differ from the players' (or none was watched)"
		fail=1
	fi
	if grep -q '^net watch round.*desyncs [1-9]' "$WORK/watcher.out"; then
		echo "FAIL: the spectator desynced"
		fail=1
	fi
fi
if [ $fail != 0 ]; then
	echo "--- host's log"
	grep '^net' "$WORK/host.err" | tail -20
	echo "--- guest's log"
	grep '^net' "$WORK/guest.err" | tail -20
	if [ -f "$WORK/watcher.err" ]; then
		echo "--- the spectator's log"
		grep '^net' "$WORK/watcher.err" | tail -20
	fi
	exit 1
fi
echo OK
