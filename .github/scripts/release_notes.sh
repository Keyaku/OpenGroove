#!/usr/bin/env bash
# Writes a release's notes to stdout: the tag's annotation (the description), the commit titles since the previous tag
# (the changelog), and the standing notice. Usage: release_notes.sh TAG
set -eu
tag=${1:?usage: release_notes.sh TAG}
prev=$(git describe --tags --abbrev=0 "$tag^" 2>/dev/null || true)

if [ "$(git cat-file -t "$tag")" = tag ]; then
	git tag -l --format='%(contents)' "$tag" | sed '/^-----BEGIN/,$d'
	echo
fi

echo "## Changelog"
echo
if [ -n "$prev" ]; then
	echo "Changes since \`$prev\`:"
	range="$prev..$tag"
else
	echo "First release."
	range="$tag"
fi
echo
git log --no-merges --format='- %s (`%h`)' "$range"
echo
cat <<'N'
## Notes

- These builds contain **no game data**. You need your own copy of the game's disc (PAL, NTSC-U or Japanese), dumped as `.cue` / `.bin`: see the README's "Getting started".
- On the first start, drop the disc's `.cue` on the window or press BROWSE; the game is imported once and plays from then on.
- Linux: unpack the archive and keep its layout (`bin/` next to `scripts/`), then run `bin/bust_a_groove`; it carries SDL3. The Flatpak bundle installs with `flatpak install --user <file>`.
- Android: the APK installs directly, or through Obtainium, which follows these releases. iOS: the `.ipa` is unsigned; a sideloading tool (AltStore, SideStore) signs it with your Apple ID, or TrollStore installs it. Both are experimental.
- Windows and macOS are experimental and **unsigned**: Windows SmartScreen and macOS Gatekeeper warn on the first start (the README says how to open them). Both archives carry SDL3.
N
