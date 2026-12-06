#!/bin/sh
# compile_commands.sh OUT GROUP FILE... [-- GROUP FILE...]: writes the compilation database (compile_commands.json, what
# clangd and other tools read) for the Makefile's build. A GROUP names the environment variable holding its files' flags
# (CFLAGS, LUA_CFLAGS, TEST_CFLAGS: the last is added to CFLAGS); the compiler is $CC and the directory the current one.
# The file is replaced only when its content changes.
set -eu
out=$1
shift
esc() { printf '%s' "$1" | sed -e 's/\\/\\\\/g' -e 's/"/\\"/g'; }
dir=$(esc "$PWD")
tmp=$out.tmp
{
	printf '[\n'
	first=1
	group=
	for a in "$@"; do
		if [ -z "$group" ]; then
			group=$a
			case $group in
			CFLAGS) flags=${CFLAGS:-} ;;
			LUA_CFLAGS) flags=${LUA_CFLAGS:-} ;;
			TEST_CFLAGS) flags="${CFLAGS:-} ${TEST_CFLAGS:-}" ;;
			*) echo "compile_commands.sh: no group $group" >&2; exit 1 ;;
			esac
			continue
		fi
		if [ "$a" = "--" ]; then
			group=
			continue
		fi
		[ "$first" = 1 ] || printf ',\n'
		first=0
		printf '\t{ "directory": "%s", "file": "%s", "command": "%s" }' "$dir" "$(esc "$a")" "$(esc "${CC:-cc} $flags -c $a")"
	done
	printf '\n]\n'
} > "$tmp"
if cmp -s "$tmp" "$out"; then
	rm -f "$tmp"
else
	mv "$tmp" "$out"
fi
