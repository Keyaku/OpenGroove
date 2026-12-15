#!/bin/sh
# run_test.sh NAME BINARY DISC [VAR=VALUE ...]: one test of `make test`, run from engine/ in its own scratch directories
# (build/test-run/NAME: its XDG config, data, cache and runtime, its log), so the tests can run side by side (make -j)
# without sharing a settings file, a save or a cache with each other or with the player's own. BUST_WEAK_GPU=0: a driver that
# draws on the CPU is tested with the scaled planes' filters too (gfx.h bust_gfx_gpu_weak). Writes NAME's result
# line to build/test-run/NAME/result: "ok|FAIL <seconds> NAME". Never fails itself: `make test` reads the results.
name=$1
bin=$2
disc=$3
shift 3
dir=build/test-run/$name
rm -rf "$dir"
mkdir -p "$dir/config" "$dir/data" "$dir/cache" "$dir/runtime"
chmod 700 "$dir/runtime"
start=$(date +%s.%N)
if env XDG_CONFIG_HOME="$PWD/$dir/config" XDG_DATA_HOME="$PWD/$dir/data" XDG_CACHE_HOME="$PWD/$dir/cache" \
	XDG_RUNTIME_DIR="$PWD/$dir/runtime" SDL_AUDIODRIVER=dummy BUST_WEAK_GPU=0 "$@" "./$bin" "$disc" > "$dir/log" 2>&1; then
	result=ok
else
	result=FAIL
fi
end=$(date +%s.%N)
awk -v r="$result" -v s="$start" -v e="$end" -v n="$name" 'BEGIN { printf "%s %.1f %s\n", r, e - s, n }' > "$dir/result"
