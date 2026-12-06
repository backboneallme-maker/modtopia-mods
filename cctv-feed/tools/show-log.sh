#!/bin/sh
# The first real run at a glance: which cameras pkp.log shows, which one the feed
# holds, and what the loader said about the mod.
#
#   sh tools/show-log.sh              # finds pkp.log on its own
#   sh tools/show-log.sh ~/pkp.log    # or point it at one
#   PKP_LOG=... sh tools/show-log.sh
set -u

log=${1:-${PKP_LOG:-}}
if [ -z "$log" ]; then
    for f in ./pkp.log ../pkp.log; do
        if [ -f "$f" ]; then log=$f; break; fi
    done
fi
if [ -z "$log" ]; then
    # The game folder is usually beside the repository rather than inside it, and
    # it is named after the recomp build, so any sibling with a pkp.log will do.
    for f in "$(dirname "$0")"/../../../*/pkp.log; do
        if [ -f "$f" ]; then log=$f; break; fi
    done
fi
if [ -z "$log" ] || [ ! -f "$log" ]; then
    echo "no pkp.log found: pass one, or set PKP_LOG"
    exit 1
fi

# The loader's own lines about this mod, once: used by both endings below.
loader() {
    tr -d '\r' < "$log" | grep -i 'cctv_feed' | grep -vF '[cctv_feed]'
}

tmp=$(mktemp) || exit 1
trap 'rm -f "$tmp"' EXIT
tr -d '\r' < "$log" | grep -F '[cctv_feed]' | sed 's/.*\[cctv_feed\][[:space:]]*//' > "$tmp"

echo "log: $log"
if [ ! -s "$tmp" ]; then
    echo
    echo "no [cctv_feed] lines at all. What the loader said:"
    loader | tail -5 | sed 's/^/  /'
    echo "  (nothing above means the mod never loaded this session)"
    exit 0
fi

echo
echo "== the mod came up =="
grep -E '^CCTV Feed|not in this game build|no hooks or game memory' "$tmp" | head -3 | sed 's/^/  /'

echo
echo "== the camera the feed holds =="
picks=$(grep -c '^camera 0x.* picked' "$tmp")
if [ "$picks" -eq 0 ]; then
    echo "  none: the hook never saw a camera, so the world was not entered"
elif [ "$picks" -eq 1 ]; then
    grep '^camera 0x.* picked' "$tmp" | sed 's/^/  /'
else
    echo "  $picks pick(s), $(grep -c 'fallback pick' "$tmp") of them the fallback"
    grep '^camera 0x.* picked' "$tmp" | head -1 | sed 's/^/  first:  /'
    grep '^camera 0x.* picked' "$tmp" | tail -1 | sed 's/^/  last:   /'
    echo "  (a pick is only logged when it changes; all $picks are in the log)"
fi
held=$(grep '^camera 0x.* picked' "$tmp" | tail -1 | sed 's/^camera \(0x[0-9a-fA-F]*\).*/\1/')

echo
echo "== every camera address, and what its picture looks like =="
grep '^cameras seen this frame' "$tmp" | awk -v held="${held:-}" '
    {
        line = $0
        sub(/^cameras seen this frame \([0-9]+\):/, "", line)
        n = split(line, cam, /[ ]*\|[ ]*/)
        for (i = 1; i <= n; ++i) {
            s = cam[i]; sub(/^[ \t]+/, "", s)   # drop the space after the colon
            addr = s; sub(/ .*/, "", addr)
            shape = s; sub(/^[^ ]+ +/, "", shape)
            if (length(shape) > 52) shape = substr(shape, 1, 52)   # a near plane of -1e30 says it all
            ++seen[addr]
            last[addr] = shape
        }
        ++frames
    }
    END {
        if (frames == 0) {
            print "  none: camera_dump is off, or no frame had a camera in it"
            exit
        }
        printf "  %d dump(s); a camera that only appears in some of them is short-lived\n", frames
        m = 0
        for (a in seen) order[++m] = a
        for (i = 1; i <= m; ++i)                       # most-seen first
            for (j = i + 1; j <= m; ++j)
                if (seen[order[j]] > seen[order[i]]) { t = order[i]; order[i] = order[j]; order[j] = t }
        for (i = 1; i <= m; ++i) {
            a = order[i]
            note = ""
            if (a == held) note = "   <- the feed holds this one"
            else if (last[a] ~ /fov 0\.000|aspect 0\.000|near -/) note = "   (no world projection)"
            printf "  %-12s %-54s %4d of %d%s\n", a, last[a], seen[a], frames, note
        }
    }'

echo
echo "== saved, deleted, opened, closed, and the area =="
grep -E '^camera [0-9]+ (saved|deleted)|^watching camera|^no cameras left|^live feed on|^feed closed after|slots are taken|^no camera|^area filter|^extender' "$tmp" |
    head -20 | sed 's/^/  /'

echo
echo "== what the loader said about it =="
loader | tail -5 | sed 's/^/  /'
