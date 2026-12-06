#!/bin/sh
# Runs the mod against the real Modtopia loader with a fake game backend, twice:
# alone, and with the Modtopia Extender (../modtopia_extender) in the mod list, so
# the line the feed writes about it is tested in both cases instead of assumed.
#
#   ./harness/run.sh
#
# Needs the Modtopia core sources: fetched once into the temp folder at the pinned
# commit, or point MODTOPIA_CORE at a checkout that has core/src and sdk/include.
# Two cores are pinned, both by commit:
#   MT_CORE=host    (default) the core the game actually runs: Recompia 0.23.1
#                   bundles Modtopia core 0.8.0 (API 0.7).
#   MT_CORE=latest  the Modtopia repository as it stood on 2026-12-06 (API 0.11).
# The loader floor allows both, so run both before shipping.
# The game's mappings folder is used so the mapped name resolves for real. Point
# GAME_DIR at the game folder to get both that and its Zig; or set MAPPINGS and/or
# ZIG yourself.
#
#   GAME_DIR=/path/to/the/game/folder ./harness/run.sh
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

T="${TMPDIR:-/tmp}"
KEDIR="$T/modtopia-kit"
# Pinned on purpose: the test must not change under us. Bump a commit
# deliberately and re-run; the cache is keyed by it, so a stale copy is ignored.
MT_CORE="${MT_CORE:-host}"
case "$MT_CORE" in
    host)
        # Recompia 0.23.1 carries the core the game runs, under its third_party
        # tree: Modtopia 0.8.0, API 0.7.
        MT_CORE_REPO=Dittobyte/Recompia
        MT_CORE_REV=9c6438456c24d81db54910780498eb68a32e7637
        MT_CORE_SUBDIR=runtime/third_party/modtopia
        ;;
    latest)
        MT_CORE_REPO=Dittobyte/modtopia
        MT_CORE_REV=b4b92c1cfcb37940823c084880ee67a5bdc5abac
        MT_CORE_SUBDIR=.
        ;;
    *)
        echo "MT_CORE must be host or latest (got '$MT_CORE')" >&2
        exit 1
        ;;
esac
KIT="${MODTOPIA_CORE:-$KEDIR/$MT_CORE-$MT_CORE_REV}"
if [ ! -d "$KIT/core/src" ]; then
    echo "== fetching the Modtopia core ($MT_CORE: $MT_CORE_REV) =="
    # The core sits at a subfolder in Recompia's tree and at the root of the
    # Modtopia one, so unpack the archive and copy just that folder out.
    rm -rf "$KIT" "$KEDIR/$MT_CORE-$MT_CORE_REV.tar.gz" "$KEDIR/$MT_CORE-$MT_CORE_REV.unpack"
    mkdir -p "$KEDIR/$MT_CORE-$MT_CORE_REV.unpack"
    curl -fsSL -o "$KEDIR/$MT_CORE-$MT_CORE_REV.tar.gz" \
        "https://codeload.github.com/$MT_CORE_REPO/tar.gz/$MT_CORE_REV"
    tar xzf "$KEDIR/$MT_CORE-$MT_CORE_REV.tar.gz" -C "$KEDIR/$MT_CORE-$MT_CORE_REV.unpack"
    TOP=$(find "$KEDIR/$MT_CORE-$MT_CORE_REV.unpack" -mindepth 1 -maxdepth 1 -type d | head -n 1)
    SRC="$TOP/$MT_CORE_SUBDIR"
    [ -d "$SRC/core/src" ] || { echo "the archive has no core at $MT_CORE_SUBDIR" >&2; exit 1; }
    mkdir -p "$KIT"
    cp -R "$SRC"/. "$KIT"/
    rm -rf "$KEDIR/$MT_CORE-$MT_CORE_REV.unpack" "$KEDIR/$MT_CORE-$MT_CORE_REV.tar.gz"
fi

MAPPINGS="${MAPPINGS:-}"
if [ -z "$MAPPINGS" ] && [ -n "${GAME_DIR:-}" ]; then
    MAPPINGS="$GAME_DIR/modtopia/mappings"
fi
[ -n "$MAPPINGS" ] || { echo "no mappings: set MAPPINGS=/path/to/modtopia/mappings, or GAME_DIR=/path/to/the game folder" >&2; exit 1; }
[ -f "$MAPPINGS/2.0.1.toml" ] || { echo "no 2.0.1.toml in $MAPPINGS (set MAPPINGS=...)" >&2; exit 1; }

[ -f stage/windows-x64/bin/windows-x64/mod.dll ] || { echo "build first: ./build.sh" >&2; exit 1; }

# The extender is the second case. It is built here rather than assumed, and the
# run says so plainly if it is not checked out next to this mod.
EXT=""
if [ -d ../modtopia_extender ]; then
    echo "== building the Modtopia Extender =="
    (cd ../modtopia_extender && ZIG="$ZIG" sh build.sh >/dev/null)
    EXT="$(pwd)/../modtopia_extender/stage/windows-x64"
else
    echo "== no ../modtopia_extender: the installed-extender case will be skipped =="
fi

echo "== building the harness =="
BIN="$T/cctv-harness-bin"
mkdir -p "$BIN"
# shellcheck disable=SC2086
"$ZIG" cc -std=c11 -O1 -Wall \
    -I"$KIT/sdk/include" -I"$KIT/core/src" \
    harness/harness.c "$KIT"/core/src/*.c \
    -o "$BIN/harness.exe"

# run_case <name> <with-extender 0|1>
run_case() {
    name=$1
    with_ext=$2
    H="$T/cctv-harness-$name"
    rm -rf "$H"
    mkdir -p "$H/mods" "$H/config" "$H/cache" "$H/save"
    cp -r stage/windows-x64 "$H/mods/cctv_feed"
    if [ "$with_ext" = 1 ]; then
        cp -r "$EXT" "$H/mods/modtopia_extender"
        printf 'order = ["modtopia_extender", "cctv_feed"]\ndisabled = []\n' > "$H/mods/modtopia.toml"
    else
        printf 'order = ["cctv_feed"]\ndisabled = []\n' > "$H/mods/modtopia.toml"
    fi
    echo
    echo "======== $name ========"
    # The variable's presence is what the harness reads, so it must be absent -
    # not "0" - for the case without the extender.
    if [ "$with_ext" = 1 ]; then
        (cd "$H" && EXPECT_EXTENDER=1 "$BIN/harness.exe" "$H" "$MAPPINGS")
    else
        (cd "$H" && "$BIN/harness.exe" "$H" "$MAPPINGS")
    fi
}

rc=0
run_case alone 0 || rc=1
if [ -n "$EXT" ]; then
    run_case with-extender 1 || rc=1
fi
exit "$rc"
