#!/usr/bin/env bash
# Fails when the tracked tree holds anything that looks like game data or a personal path (the repo commits structure,
# addresses and code, never extracted assets: CONTRIBUTING.md). Run from anywhere in the repo.
set -u
cd "$(git rev-parse --show-toplevel)"
bad=0

# Files by name: disc images, RAM dumps, executables, decoded payloads, anything under proprietary/.
hits=$(git ls-files | grep -iE '(^|/)proprietary/|\.(bin|iso|img|cue|exe|elf|sstate[0-9]?|vag|xa|str|tim|dfs|bpe|bustpak|obb|apk|keystore|jks)$|(^|/)decoded_[^/]*\.json$' || true)
if [ -n "$hits" ]; then
	echo "tracked files that look like game data or build products:"
	echo "$hits" | sed 's/^/  /'
	bad=1
fi

# Tracked files over 2 MiB (the largest legitimate one is a few hundred KiB).
big=$(git ls-files -z | xargs -0 -r stat -c '%s %n' | awk '$1 > 2097152' || true)
if [ -n "$big" ]; then
	echo "tracked files over 2 MiB:"
	echo "$big" | sed 's/^/  /'
	bad=1
fi

# Personal absolute paths in the text.
paths=$(git grep -nIE '/home/[a-z][a-z0-9_-]*/|/Users/[A-Za-z][A-Za-z0-9_-]*/|C:\\Users\\' -- . ':!LICENSE' ':!.github/scripts/check_redaction.sh' || true)
if [ -n "$paths" ]; then
	echo "personal absolute paths:"
	echo "$paths" | cut -c1-200 | sed 's/^/  /'
	bad=1
fi

[ "$bad" = 0 ] && echo "redaction check: clean"
exit "$bad"
