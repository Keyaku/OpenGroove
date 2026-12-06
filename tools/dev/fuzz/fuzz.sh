#!/bin/sh
# fuzz.sh READER [SECONDS] [SEEDS_DIR]: builds fuzz_parsers.c for one reader (png jpeg flac deflate bdat gltf font zip) with
# clang's libFuzzer, AddressSanitizer and UBSan, and runs it for SECONDS (default 600) from the seed files in SEEDS_DIR
# (default: none; give a few valid files of the format). Work files go to $TMPDIR/fuzz-parsers-READER: the corpus it grows,
# and crash-*, oom-*, timeout-* inputs, each replayed by running the binary on it.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
engine=$(cd "$here/../../../engine" && pwd)
reader=${1:?usage: fuzz.sh READER [SECONDS] [SEEDS_DIR]}
seconds=${2:-600}
seeds=${3:-}
case $reader in
	png) t=1 ;; jpeg) t=2 ;; flac) t=3 ;; deflate) t=4 ;; bdat) t=5 ;; gltf) t=6 ;; font) t=7 ;; zip) t=8 ;;
	*) echo "fuzz.sh: no reader $reader" >&2; exit 2 ;;
esac
work=${TMPDIR:-/tmp}/fuzz-parsers-$reader
mkdir -p "$work/corpus"
[ -z "$seeds" ] || cp "$seeds"/* "$work/corpus/" 2>/dev/null || true
src="src/util/bust_a_groove.c src/util/math.c src/util/pool.c src/util/slow_io.c src/pack/png.c src/pack/jpeg.c src/pack/flac.c
	src/pack/inflate.c src/pack/deflate.c src/pack/crc32.c src/pack/zip.c src/script/bdat.c src/format/gltf.c src/format/font.c
	src/format/font_cff.c src/format/font_gpos.c"
cd "$engine"
# shellcheck disable=SC2086
clang -std=c11 -D_POSIX_C_SOURCE=200809L -g -O1 -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=undefined \
	-DFUZZ_TARGET=$t -I. $(pkg-config --cflags sdl3) -o "$work/fuzz" "$here/fuzz_parsers.c" $src -lm -pthread $(pkg-config --libs sdl3)
cd "$work"
exec ./fuzz -max_total_time="$seconds" -rss_limit_mb=4096 -max_len=200000 -timeout=20 -artifact_prefix="$work/" corpus
