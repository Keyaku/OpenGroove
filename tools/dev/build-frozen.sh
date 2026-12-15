#!/usr/bin/env bash
# A frozen test build of the engine: a snapshot of the working tree (uncommitted edits included) built in its own copy under
# dist/frozen-src, so it never touches engine/build/ and later script edits in engine/scripts do not reach it.
#
#   dist/bust-a-groove-frozen   the game (a wrapper: the snapshot's binary, its committed scripts, its own generated content)
#   dist/bustpack-frozen        the asset packer
#
# It is the debuggable build (DEBUGD=1, src/platform/debugd.h): gdb -p attaches, a stalled main loop writes a report to
# $XDG_RUNTIME_DIR/bust_a_groove-<pid>.report, and dist/bustctl-frozen (tools/dev/bustctl.py) talks to its control
# socket (state, dump, lua <chunk>).
#
# The snapshot is updated in place (rsync keeps the times), so a rebuild is incremental. The generated content scripts (game
# data extracted from the disc on the first run) go to dist/frozen-src/build/content, apart from proprietary/scripts/pal.
set -euo pipefail

readonly SCRIPT="$(readlink -f "$0")"
readonly ROOT="$(git -C "$(dirname "$SCRIPT")" rev-parse --show-toplevel)"
readonly ENGINE="$ROOT/engine"
readonly DIST="$ROOT/dist"
readonly SRC="$DIST/frozen-src"

mkdir -p "$SRC"
rsync -a --delete --exclude build/ \
	"$ENGINE/Makefile" "$ENGINE/glslang.cmake" "$ENGINE/src" "$ENGINE/third_party" "$ENGINE/tools" "$ENGINE/scripts" "$SRC/"

# the Vulkan back end too where its headers are installed (.claude/docs/engine/VULKAN.md)
VULKAN=0
[[ -f /usr/include/vulkan/vulkan.h ]] && VULKAN=1
readonly VULKAN

make -C "$SRC" DEBUGD=1 VULKAN="$VULKAN" -j"$(nproc)" all pack

mkdir -p "$SRC/build/content"
cat > "$DIST/bust-a-groove-frozen" <<EOF
#!/usr/bin/env bash
# the frozen build (tools/dev/build-frozen.sh): its own committed scripts are compiled in; its generated content is its own
export BUST_SCRIPTS="\${BUST_SCRIPTS:-$SRC/build/content}"
exec "$SRC/build/bust_a_groove" "\$@"
EOF
chmod +x "$DIST/bust-a-groove-frozen"
ln -sf "$SRC/build/bustpack" "$DIST/bustpack-frozen"
ln -sf "$ROOT/tools/dev/bustctl.py" "$DIST/bustctl-frozen"
echo "frozen build: $DIST/bust-a-groove-frozen ($(git -C "$ENGINE" rev-parse --short HEAD)$(git -C "$ENGINE" diff --quiet HEAD -- . || echo ' + local edits'))"
