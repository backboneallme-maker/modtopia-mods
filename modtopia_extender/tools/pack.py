#!/usr/bin/env python3
"""Packs the built stage folders into one .pkmod, the way the Modtopia kit does.

A .pkmod is a zip: `mod.toml` at the top, `bin/<platform>/mod.dll|mod.so`, and
whatever else the mod ships (assets), and nothing else. Build each platform first
(`sh build.sh` and, on Linux, `TARGET=linux-x64 sh build.sh`), then:

    python tools/pack.py

It writes `dist/<id>-<version>.pkmod`, prints its size and sha256 (the number to
put in the release notes), and warns about any platform `mod.toml` declares that
has no `stage/<platform>` built yet.
"""

import hashlib
import os
import re
import sys
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def read_manifest():
    with open(os.path.join(ROOT, "mod.toml"), encoding="utf-8") as f:
        text = f.read()
    def field(name):
        m = re.search(r'^%s\s*=\s*"([^"]*)"' % name, text, re.M)
        return m.group(1) if m else None
    platforms = re.findall(r'"([a-z0-9_-]+)"', re.search(r"^platforms\s*=\s*\[(.*?)\]", text, re.M | re.S).group(1)) \
        if re.search(r"^platforms\s*=", text, re.M) else []
    return text, field("id"), field("version"), platforms


def main():
    _, mod_id, version, platforms = read_manifest()
    if not mod_id or not version:
        sys.exit("mod.toml needs a top-level id and version")

    stages = sorted(d for d in os.listdir(os.path.join(ROOT, "stage"))
                    if os.path.isdir(os.path.join(ROOT, "stage", d))) \
        if os.path.isdir(os.path.join(ROOT, "stage")) else []
    if not stages:
        sys.exit("nothing staged: run build.sh first")

    for p in platforms:
        if p not in stages:
            print("warning: mod.toml declares %s but stage/%s is not built" % (p, p))

    out_dir = os.path.join(ROOT, "dist")
    os.makedirs(out_dir, exist_ok=True)
    out = os.path.join(out_dir, "%s-%s.pkmod" % (mod_id, version))

    # Fixed timestamps and permissions, so the same contents always pack to the
    # same bytes: the sha256 in the release notes stays true across a rebuild.
    stamp = (1980, 1, 1, 0, 0, 0)
    names = set()
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for stage in stages:
            base = os.path.join(ROOT, "stage", stage)
            for dirpath, _, files in os.walk(base):
                for f in sorted(files):
                    full = os.path.join(dirpath, f)
                    arc = os.path.relpath(full, base).replace("\\", "/")
                    if arc in names:
                        sys.exit("two stages both ship %s" % arc)
                    names.add(arc)
                    info = zipfile.ZipInfo(arc, date_time=stamp)
                    info.compress_type = zipfile.ZIP_DEFLATED
                    info.external_attr = 0o644 << 16
                    with open(full, "rb") as fh:
                        z.writestr(info, fh.read())

    if "mod.toml" not in names:
        sys.exit("the package has no mod.toml at the top")

    data = open(out, "rb").read()
    print("packed:  %s" % os.path.relpath(out, ROOT))
    print("size:    %d bytes" % len(data))
    print("sha256:  %s" % hashlib.sha256(data).hexdigest())
    print("stages:  %s" % ", ".join(stages))
    print("files:")
    for n in sorted(names):
        print("  %s" % n)


if __name__ == "__main__":
    main()
