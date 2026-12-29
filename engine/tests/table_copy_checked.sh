#!/bin/sh
# table_copy_checked.sh — from engine/: tests/test_table_copy.c against a Lua built with its internal assertions
# (LUAI_ASSERT: the collector's invariants, the liveness of every value stored) and the API's checks, under the address
# and undefined-behaviour sanitizers. The suite's own run of the test links the game's Lua, which has neither. Run it
# after a change to src/script/table_copy.c or to the vendored Lua. Objects in build/lua-checked/.
set -eu
O=build/lua-checked
F="-std=c11 -D_POSIX_C_SOURCE=200809L -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -DLUAI_ASSERT -DLUA_USE_APICHECK -Ithird_party/lua"
mkdir -p "$O"
objs=""
for f in third_party/lua/*.c; do
	b=$(basename "$f" .c)
	case $b in lua|luac|linit|loslib|liolib|ldblib) continue;; esac
	[ "$O/$b.o" -nt "$f" ] || ${CC:-cc} $F -w -c "$f" -o "$O/$b.o" &
	objs="$objs $O/$b.o"
done
wait
${CC:-cc} $F -Wall -Wextra -c src/script/table_copy.c -o "$O/table_copy.o"
${CC:-cc} $F -Wall -Wextra -c tests/test_table_copy.c -o "$O/test_table_copy.o"
${CC:-cc} $F -o "$O/test_table_copy" "$O/test_table_copy.o" "$O/table_copy.o" $objs -lm
ASAN_OPTIONS=detect_leaks=0 "$O/test_table_copy"
