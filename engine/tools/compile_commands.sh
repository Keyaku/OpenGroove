#!/bin/sh
# compile_commands.sh OUT GROUP FILE... [-- GROUP FILE...]: writes the compilation database (compile_commands.json, what
# clangd and other tools read) for the Makefile's build. A GROUP names the environment variable holding its files' flags
# (CFLAGS, LUA_CFLAGS, TEST_CFLAGS: the last is added to CFLAGS); the compiler is $CC and the directory the current one.
# The file is replaced only when its content changes.
set -eu
out=$1
shift
esc() { printf '%s' "$1" | sed -e 's/\\/\\\\/g' -e 's/"/\\"/g'; }
# a name with nothing to escape (every source's) costs no process
esc_name() {
	case $1 in
	*[\\\"]*) esc "$1" ;;
	*) printf '%s' "$1" ;;
	esac
}
dir=$(esc "$PWD")
cc=$(esc "${CC:-cc}")
tmp=$out.tmp
{
	printf '[\n'
	first=1
	group=
	for a in "$@"; do
		if [ -z "$group" ]; then
			group=$a
			case $group in
			CFLAGS) flags=$(esc "${CFLAGS:-}") ;;
			LUA_CFLAGS) flags=$(esc "${LUA_CFLAGS:-}") ;;
			TEST_CFLAGS) flags=$(esc "${CFLAGS:-} ${TEST_CFLAGS:-}") ;;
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
		printf '\t{ "directory": "%s", "file": "' "$dir"
		esc_name "$a"
		printf '", "command": "%s %s -c ' "$cc" "$flags"
		esc_name "$a"
		printf '" }'
	done
	printf '\n]\n'
} > "$tmp"
if cmp -s "$tmp" "$out"; then
	rm -f "$tmp"
else
	mv "$tmp" "$out"
fi
