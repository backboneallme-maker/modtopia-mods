#!/bin/sh
# Builds the extender, then proves the cross-mod link: the harness loads the
# built library the way the real loader does and a second mod attaches to it.
#
#   ./harness/run.sh
#
# Override the compiler with ZIG=/path/to/zig if the game folder does not have it.
set -eu
cd "$(dirname "$0")/.."

ZIG="${ZIG:-}"
if [ -z "$ZIG" ] && [ -n "${GAME_DIR:-}" ]; then
    for candidate in "$GAME_DIR/tools/build/zig/zig.exe" "$GAME_DIR/tools/build/zig/zig"; do
        if [ -x "$candidate" ]; then ZIG="$candidate"; break; fi
    done
fi
if [ -z "$ZIG" ]; then
    ZIG="$(command -v zig || true)"
fi
[ -n "$ZIG" ] || { echo "no zig found: set ZIG=/path/to/zig, or GAME_DIR=/path/to/the game folder" >&2; exit 1; }

TARGET="${TARGET:-windows-x64}"
ZIG="$ZIG" TARGET="$TARGET" sh build.sh

case "$TARGET" in
    windows-x64) ZTARGET="x86_64-windows-gnu"; MODFILE="mod.dll"; EXE="consumer.exe" ;;
    linux-x64)   ZTARGET="x86_64-linux-gnu";   MODFILE="mod.so";  EXE="consumer" ;;
    *) echo "TARGET must be windows-x64 or linux-x64" >&2; exit 1 ;;
esac

T="${TMPDIR:-/tmp}"
OUT="$T/mtx-harness"
mkdir -p "$OUT"

echo
echo "== building the harness =="
# shellcheck disable=SC2086
"$ZIG" cc -target "$ZTARGET" -std=c11 -O1 -Wall \
    -Isdk/include -Iinclude \
    harness/consumer.c \
    -o "$OUT/$EXE"

rc=0
echo "== running: host with provide/find =="
"$OUT/$EXE" "$(pwd)/bin/$TARGET/$MODFILE" || rc=1

echo
echo "== running: host without provide/find (event fallback) =="
MTX_LEGACY=1 "$OUT/$EXE" "$(pwd)/bin/$TARGET/$MODFILE" || rc=1
exit "$rc"
