# Modtopia mods for Pokopia

Two mods for Pokopia 2.0.1 running on [Modtopia](https://github.com/Dittobyte/modtopia),
the mod loader for the game. One is a mod you play with; the other is a library that
other mods attach to.

| Mod | What it is | Package |
| --- | --- | --- |
| **CCTV Feed** 0.1.0 | Live security cameras: save the shot you are standing in, watch it later with the world still living inside it | `cctv_feed-0.1.0.pkmod` |
| **Modtopia Extender** 0.1.0 | Script-extender style library mod: one mod owns the game-side work and lends other mods a versioned table of calls | `modtopia_extender-0.1.0.pkmod` |

## Install

1. Put the `.pkmod` in the game's `mods` folder; the launcher lists it, and asks you
   to allow its code on the **Mods** page.
2. CCTV Feed declares one hook point, so the launcher asks for **Set up again** once
   (a minute or two) before the next start. The extender declares none.
3. Start the game. `pkp.log` says which mods started and which route the extender
   took.

Both work side by side in either load order. CCTV Feed does not need the extender;
it only listens for it and logs whether it is there.

## CCTV Feed

Stand where a camera should be and press **F9** to save that shot as a camera, then
**F7** to watch it — the game's own camera is held on the shot, so weather, villagers
and the player keep moving inside the picture. **F8** cycles the cameras saved in the
area you are in, **F7** again gives you your own camera back, **F10** deletes the one
you are watching. Cameras are kept in a plain text file in the mod's data folder, with
the lens each was saved with.

Putting the picture **on** a placed television is not possible yet: a mod gets the
final picture and game memory, but nothing that draws into the world. That needs a
call in the Modtopia API and is requested upstream.

Details, settings and the log lines: [cctv-feed/README.md](cctv-feed/README.md).
What was tested and what was not: [cctv-feed/RELEASE-0.1.0.md](cctv-feed/RELEASE-0.1.0.md).

## Modtopia Extender

A hook point is declared per mod, so a mod cannot patch the game on another mod's
behalf. This is the mod that owns the hooks, and it hands the result to the rest
through a table that carries its own size, ABI version and capability bits.

**This release is the ABI and the handshake only** — no entries, no hook points, no
patches, so installing it changes nothing you can see. Other mods attach to it with
`provide`/`find` on an API 0.11 host, through a `modtopia_extender:ready` event on an
older one, or through a Windows symbol export.

Details and the ABI rules: [modtopia_extender/README.md](modtopia_extender/README.md).
What was tested and what was not: [modtopia_extender/RELEASE-0.1.0.md](modtopia_extender/RELEASE-0.1.0.md).

## Requirements

- Pokopia game version **2.0.1**.
- Modtopia **0.8.0 or newer** (`loader = ">=0.8.0 <1.0.0"` in both manifests).
- **Windows x64.** The build scripts also target `linux-x64`; no Linux binary is
  shipped here (the machine that cut these releases has no Linux libc headers).
- Both mods are compiled against the SDK 0.11 header but declare API **0.7**, with
  every newer call behind `MT_HOST_HAS`, so one binary runs on a 0.7 host and a 0.11
  host.

## What was verified, in the game

Recompia 0.23.1, game 2.0.1, Modtopia core **0.8.0** (API 0.7) — `pkp.log` from a real
session:

```
mods: on    cctv_feed 0.1.0 [code]
mods: on    modtopia_extender 0.1.0 [code] [gameplay]
mods: [modtopia_extender] MTX 0.1.0 on Recompia 0.23.1, game 2.0.1: ABI 1.0, no entries, event modtopia_extender:ready (no provide on this host)
mods: [cctv_feed] extender: Modtopia Extender 0.1.0 attached via modtopia_extender:ready, ABI 1.0, capabilities 0x0
```

With those builds installed, all four keys were pressed and every one did its job:
**F9** saved a camera (`camera 2 saved at 13436.6 3573.6 590.0 in area 12 from camera
0x78c2cfac10 with its lens`), **F7** opened and closed the feed (`live feed on camera
…, 1 of 2`, `feed closed after 00:00:05`), **F8** stepped to the next camera (`camera 2
of 2 at …`), and **F10** deleted the one on screen (`camera 2 deleted…`, `CAM 2
removed (1 left)`).

Not seen in the game: the cold-colour look while watching, and whether the toast
readout is readable on screen — the log proves the code paths, not how the picture
looks. On a 0.7 host the readout is a toast, because a 0.7 table has no draw calls.

## Build

No CMake, no compiler install: the Zig that ships in the game folder builds both mods.

```sh
cd cctv-feed          && GAME_DIR=/path/to/game sh build.sh && python tools/pack.py
cd modtopia_extender  && GAME_DIR=/path/to/game sh build.sh && python tools/pack.py
```

Each `build.sh` writes `bin/<platform>/mod.dll` and stages the package the game reads
(`mod.toml`, `bin/`, the SDK licence). `tools/pack.py` merges the staged platforms
into `dist/<id>-<version>.pkmod` with fixed timestamps, so packing the same stage twice
gives the same bytes.

The Zig is found in this order: `ZIG=/path/to/zig`, the Zig inside `GAME_DIR`, then any
`zig` on `PATH`. The SDK header is vendored in each mod's `sdk/`, so the build needs
nothing from the network.

Tests: `cctv-feed/harness/run.sh` drives the real Modtopia loader core against a fake
game, with and without the extender installed; `modtopia_extender/harness/run.sh` loads
the built library and attaches a second mod to it, on a host with `provide`/`find` and
on one without.

## Layout

```
cctv-feed/           the camera mod: src, tests, harness, SDK header, packer
modtopia_extender/   the library mod: src, harness, the mtx.h consumer header
modtopia-api-request.md, modtopia-extender-docs.md, *-spike.md
                     notes for the Modtopia author: what the API lacks, what was
                     found about the runtime, and the extender's design
```

Each release carries its `.pkmod` as an attachment, with its sha256 in the notes,
and the hub reads the file from there - so no built package is committed here.

## Licence

MIT for both mods and everything else in this repository: see [LICENSE](LICENSE). The
Modtopia SDK header is MIT by the Modtopia team; its licence is in each mod's
`sdk/LICENSE-Modtopia.txt` and in the packages. No game files are included anywhere
here.
