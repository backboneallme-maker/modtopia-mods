#!/bin/sh
# Builds the extender with the Zig that ships in the game folder - no CMake, no
# compiler install, nothing fetched.
#
#   ./build.sh              windows-x64 -> bin/windows-x64/mod.dll
#   TARGET=linux-x64 ./build.sh
#
# The Zig to use, in order: ZIG=/path/to/zig, the Zig that ships in the game
# folder (point GAME_DIR at it), or any zig on PATH.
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

OUT="bin/$TARGET"
mkdir -p "$OUT"

echo "== extender ($TARGET) =="
"$ZIG" cc -target "$ZTARGET" -shared -O2 -std=c99 -Wall -Wextra \
    -Iinclude -Isdk/include \
    src/extender.c \
    -o "$OUT/$MODFILE"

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
echo "install: copy $STAGE to <game>/mods/modtopia_extender/"
echo "then:    add \"modtopia_extender\" to mods/modtopia.toml order, before the mods that use it"
