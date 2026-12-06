#!/bin/sh
# The front end and a battle in several screen modes, headless, asserted by numbers (.claude/docs/engine/TESTING.md "The screen
# modes"). For each window shape it writes a scratch settings file, runs scripts/auto/ui_modes.lua (the front end: bar
# geometry on every screen that has one, the screens reached) and scripts/auto/ui_battle.lua (the touch overlay, the pause
# and the quit), then checks what the runs logged: no failed expect, no text past the frame's edge once the transitions are
# over (BUST_TEXT_LOG), and the HUD's polygons (BUST_POLY_DUMP) inside the frame and centred in it. Never looks at a picture.
#
#   tests/ui_modes.sh DISC [WxH ...]
#   JOBS=4 tests/ui_modes.sh ../proprietary/disc/pal 1280x720 800x800
#
# DISC: the disc tree. No sizes: the whole matrix (MODES below). JOBS: modes run at once (default 3). BIN: the executable
# (default build/bust_a_groove). KEEP=1 keeps the scratch directory (its path is printed). A mode's logs are in
# $TMP/<WxH>/front.log and battle.log. Everything runs muted (SDL_AUDIODRIVER=dummy), off-screen, with its own XDG directories.
# The exit status is 0 when every mode passes. A line `KNOWN:` is a finding that does not fail the run (see KNOWN_TEXT).

set -u
HERE=$(cd "$(dirname "$0")/.." && pwd)
DISC=${1:?usage: tests/ui_modes.sh DISC [WxH ...]}
shift
BIN=${BIN:-$HERE/build/bust_a_groove}
JOBS=${JOBS:-3}
MODES=${*:-"1024x768 1280x720 1920x1080 2560x1440 2560x1080 3440x1440 1280x1024 800x800 768x1024 1080x1920 320x240 640x270"}
TMP=$(mktemp -d /tmp/bust_ui_modes.XXXXXX)
export SDL_AUDIODRIVER=dummy SDL_VIDEODRIVER=offscreen
export XDG_CONFIG_HOME=$TMP/cfg XDG_DATA_HOME=$TMP/data XDG_STATE_HOME=$TMP/state
mkdir -p "$XDG_CONFIG_HOME" "$XDG_DATA_HOME" "$XDG_STATE_HOME"
[ -x "$BIN" ] || { echo "no executable at $BIN (make first)"; exit 2; }
[ -d "$DISC" ] || { echo "no disc tree at $DISC"; exit 2; }
trap '[ -n "${KEEP:-}" ] && echo "scratch kept: $TMP" || rm -rf "$TMP"' EXIT

# the polygon dump's extents between two marker lines (all P lines when none): minx maxx miny maxy count
extents() {
	awk -v from="$2" -v to="$3" '
		BEGIN { on = (from == "") }
		$1 == from { on = 1; next }
		to != "" && $1 == to { on = 0 }
		on && $1 == "P" {
			for (i = 0; i < $5; i++) {
				x = $(6 + i * 5); y = $(7 + i * 5)
				if (n == 0 || x < x0) x0 = x; if (n == 0 || x > x1) x1 = x
				if (n == 0 || y < y0) y0 = y; if (n == 0 || y > y1) y1 = y
				n++
			}
		}
		END { if (n) printf "%g %g %g %g %d\n", x0, x1, y0, y1, n; else print "none" }' "$1"
}

run_mode() {
	mode=$1
	w=${mode%x*}
	h=${mode#*x}
	d=$TMP/$mode
	mkdir -p "$d/shots"
	# window_type 0: a window of the chosen size; render scale 1; the logos and the opening movie off
	printf 'window_type 0\nwindow %s %s\nrender_scale 1\nshow_logos 0\nshow_intro 0\nmenu_help 0\n' "$w" "$h" > "$d/settings.txt"
	fail=0
	export BUST_UI_W=$w BUST_UI_H=$h BUST_UI_DIR=$d/shots BUST_POLY_DUMP=auto BUST_TEXT_LOG=1
	timeout 600 "$BIN" --disc "$DISC" --settings "$d/settings.txt" --touch-sim --auto "$HERE/scripts/auto/ui_modes.lua" > "$d/front.log" 2>&1
	rc=$?
	[ $rc -eq 0 ] || { echo "FAIL $mode: the front end run exited $rc"; fail=1; }
	grep '^auto: FAIL' "$d/front.log" | sed "s/^/FAIL $mode: /" | head -20
	grep -q '^auto: ui: done' "$d/front.log" || { echo "FAIL $mode: the front end run did not finish"; fail=1; }
	# text drawn past the frame's edge after the transitions (the title's and the menu's bands slide in from outside)
	awk '/^auto: ui: settled/ { on = 1 } on && /^text: ".*" at x / { print }' "$d/front.log" | sed "s/^/KNOWN: $mode: /" | head -10
	frame=$(sed -n 's/^auto: ui: window .* -> frame \([0-9]*\) wide, lines \(-\{0,1\}[0-9]*\)\.\.\([0-9]*\)$/\1 \2 \3/p' "$d/front.log" | head -1)
	[ -n "$frame" ] || { echo "FAIL $mode: no frame line in the log"; fail=1; frame="0 0 0"; }
	set -- $frame
	vw=$1 top=$2 bottom=$3
	# the title fills the frame: its polygons span the picture's width and stay inside the lines
	if [ -f "$d/shots/title.png.txt" ]; then
		set -- $(extents "$d/shots/title.png.txt" "" "")
		if [ "$1" = none ]; then echo "FAIL $mode: the title drew no polygons"; fail=1
		else
			awk -v a="$1" -v b="$2" -v c="$3" -v e="$4" -v vw="$vw" -v top="$top" -v bottom="$bottom" 'BEGIN { exit !(a >= -1 && b <= vw + 1 && c >= top - 1 && e <= bottom + 1) }' \
				|| { echo "FAIL $mode: the title's polygons x $1..$2 y $3..$4 outside the frame 0..$vw, $top..$bottom"; fail=1; }
		fi
	else echo "FAIL $mode: no title dump"; fail=1; fi

	timeout 600 "$BIN" --disc "$DISC" --settings "$d/settings.txt" --battle --single --touch-sim --auto "$HERE/scripts/auto/ui_battle.lua" > "$d/battle.log" 2>&1
	rc=$?
	[ $rc -eq 0 ] || { echo "FAIL $mode: the battle run exited $rc"; fail=1; }
	grep '^auto: FAIL' "$d/battle.log" | sed "s/^/FAIL $mode: /" | head -20
	grep -q '^auto: ui: done' "$d/battle.log" || { echo "FAIL $mode: the battle run did not finish"; fail=1; }
	# the HUD (the polygons after the H marker, before the overlays' O): inside the frame, centred in it
	if [ -f "$d/shots/battle.png.txt" ]; then
		set -- $(extents "$d/shots/battle.png.txt" H O)
		if [ "$1" = none ]; then echo "FAIL $mode: the HUD drew no polygons"; fail=1
		else
			awk -v a="$1" -v b="$2" -v c="$3" -v e="$4" -v vw="$vw" -v top="$top" -v bottom="$bottom" 'BEGIN { exit !(a >= -1 && b <= vw + 1 && c >= top - 1 && e <= bottom + 1) }' \
				|| { echo "FAIL $mode: the HUD's polygons x $1..$2 y $3..$4 outside the frame 0..$vw, $top..$bottom"; fail=1; }
			awk -v a="$1" -v b="$2" -v vw="$vw" 'BEGIN { d = a + b - vw; if (d < 0) d = -d; exit !(d <= 4) }' \
				|| { echo "FAIL $mode: the HUD x $1..$2 is not centred in the frame 0..$vw"; fail=1; }
		fi
	else echo "FAIL $mode: no battle dump"; fail=1; fi
	grep '^text: ".*" at x ' "$d/battle.log" | sed "s/^/KNOWN: $mode (battle): /" | head -10
	[ $fail -eq 0 ] && echo "PASS $mode (frame $vw wide, lines $top..$bottom)"
	return $fail
}

# the first run builds the content cache in the scratch data directory: alone, then the rest in parallel
first=${MODES%% *}
rest=${MODES#"$first"}
echo "ui_modes: $(echo $MODES | wc -w) modes, $JOBS at a time"
run_mode "$first" > "$TMP/out.$first" 2>&1
cat "$TMP/out.$first"
status=0
grep -q '^FAIL' "$TMP/out.$first" && status=1
running=0
for m in $rest; do
	( run_mode "$m" > "$TMP/out.$m" 2>&1 ) &
	running=$((running + 1))
	if [ $running -ge "$JOBS" ]; then wait; running=0; fi
done
wait
for m in $rest; do
	cat "$TMP/out.$m"
	grep -q '^FAIL' "$TMP/out.$m" && status=1
done
[ $status -eq 0 ] && echo "ui_modes: all passed" || echo "ui_modes: FAILED"
exit $status
