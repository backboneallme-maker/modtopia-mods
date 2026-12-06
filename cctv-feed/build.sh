#!/bin/sh
# Builds the mod and runs the core's tests, with the Zig that ships in the game
# folder - no CMake, no compiler install, nothing fetched.
#
#   ./build.sh              windows-x64 -> bin/windows-x64/mod.dll
#   TARGET=linux-x64 ./build.sh
#
# The Zig to use, in order: ZIG=/path/to/zig, the Zig that ships in the game
# folder (point GAME_DIR at it), or any zig on PATH.
#
#   GAME_DIR=/path/to/the/game/folder ./build.sh
set -eu
cd "$(dirname "$0")"

ZIG="${ZIG:-}"
if [ -z "$ZIG" ] && [ -n "${GAME_DIR:-}" ]; then
    for candidate in "$GAME_DIR/tools/build/zig/zig.exe" "$GAME_DIR/tools/build/zig/zig"; do
        if [ -x "$candidate" ]; then ZIG="$candidate"; break; fi
    done
fi
if [ -z "$ZIG" ]; then
    ZIG="$(command -v zig || true)"
fi
if [ -z "$ZIG" ]; then
    echo "no zig found: set ZIG=/path/to/zig, or GAME_DIR=/path/to/the game folder, or put zig on PATH" >&2
    exit 1
fi

TARGET="${TARGET:-windows-x64}"
case "$TARGET" in
    windows-x64) ZTARGET="x86_64-windows-gnu"; MODFILE="mod.dll" ;;
    linux-x64)   ZTARGET="x86_64-linux-gnu";   MODFILE="mod.so" ;;
    *) echo "TARGET must be windows-x64 or linux-x64" >&2; exit 1 ;;
esac

# The extender's consumer header is vendored here so this mod builds on its own;
# when that mod is checked out beside this one, the two copies are the same file.
# A warning, not a failure: the size and ABI-major checks make an older copy safe,
# so a drift is a reminder to port the change, not a reason to stop building.
MTX_VENDORED="include/mtx/mtx.h"
MTX_SOURCE="../modtopia_extender/include/mtx/mtx.h"
if [ -f "$MTX_SOURCE" ] && ! cmp -s "$MTX_VENDORED" "$MTX_SOURCE"; then
    echo "warning: $MTX_VENDORED has drifted from $MTX_SOURCE" >&2
    diff -u "$MTX_SOURCE" "$MTX_VENDORED" | head -20 >&2 || true
    echo "  (port the change across, or the consumer is reading an older contract)" >&2
fi

OUT="bin/$TARGET"
mkdir -p "$OUT"

echo "== mod ($TARGET) =="
"$ZIG" cc -target "$ZTARGET" -shared -O2 -std=c99 -Wall -Wextra \
    -Iinclude -Isdk/include \
    src/mod.c src/cctv_feed.c \
    -o "$OUT/$MODFILE"

echo "== core tests =="
T="${TMPDIR:-/tmp}"
"$ZIG" cc -std=c99 -Wall -Wextra -Iinclude src/cctv_feed.c tests/test_cctv_feed.c -lm -o "$T/cctv_feed_test.exe"
"$T/cctv_feed_test.exe"

echo
# The package the game reads: mod.toml at the top and bin/<platform>/mod.dll, and
# nothing else - the sources and the SDK stay out of it.
STAGE="stage/$TARGET"
rm -rf "$STAGE"
mkdir -p "$STAGE/bin/$TARGET"
cp mod.toml "$STAGE/"
cp "$OUT/$MODFILE" "$STAGE/bin/$TARGET/"
cp sdk/LICENSE-Modtopia.txt "$STAGE/"

echo
echo "built:   $OUT/$MODFILE"
echo "package: $STAGE/"
echo "install: copy $STAGE to <game>/mods/cctv_feed/"
