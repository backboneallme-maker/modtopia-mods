# CCTV Feed — a Modtopia mod for Pokopia 2.0.1

Live security-camera views. Stand where a camera should be, press F9 to save that
shot as a camera, then press F7 to watch it: the game's own camera is held on the
shot, the HUD goes, a cold colour matrix goes over the picture, and the world goes
on living in it — weather, villagers, the player — because the game is still
drawing it. F8 cycles the cameras, F7 again gives you your own camera back. The
cameras are saved in a plain text file in the mod's data folder.

| Key | Setting | What it does |
| --- | --- | --- |
| F7 | `feed_key` | Open the feed (F9-addressed cameras), or close it again |
| F8 | `next_key` | While watching: next camera **in the area you are in** (cameras saved elsewhere are skipped) |
| F9 | `place_key` | Save the shot you are standing in as a camera |
| F10 | `delete_key` | Remove a camera: while watching, the one on screen (removing the last closes the feed); with the feed off, the last one saved |

Which channel you are on is **drawn** over the picture, not toasted: since SDK
0.10 a mod can draw text, filled rectangles and lines in a 1920×1080 space, so the
readout is a small panel with one line in it, `CAM 2/2   00:01:05`, in the lower
left. A drawn shape shows once, with the next picture, so the mod asks for it again
every frame; only the clock inside it changes, once a second, from the real-seconds
clock - so it reads the same at 30 fps and at 144, and it stays put while an event
toast (`CAM 3/8 saved`, `feed off`) comes and goes above it. The build is compiled
against the SDK 0.11 header but declares API **0.7** (`mod.toml`'s `loader` is
`>=0.8.0 <1.0.0`), with every newer call behind `MT_HOST_HAS`: on a host whose table
has the draw fields, the panel is drawn; on a 0.7 host, whose table stops before
them, the same readout is a toast once a second, because there is nothing to draw
with. Closing the feed reports the same clock: `feed closed after 00:01:05`.

Settings show up in **F1 → Mods** and in the launcher's Mods page. `camera_dump`
turns the once-a-second camera list on and off; `cctv_look` is the cold picture
and hidden HUD while the feed is open.

A shot keeps the **lens** it was taken with (field of view and aspect), and the
feed puts it back while you watch, so a camera saved while zoomed stays tight and
a wide one stays wide instead of always looking like your own view. Opening the
feed remembers your own lens and closing it puts that back. Shots saved before
lenses existed still load: they carry no lens (`0` in the file) and keep whatever
projection the game has, exactly as they did before.

`cameras.txt` in the mod's data folder (`<game>/config/cctv_feed/cameras.txt`)
keeps the saved cameras, one line each, numbered and labelled with where the
eye stands, so eight similar shots can be told apart:

```
view3 12.500 3.200 -48.100 13.900 2.800 -50.000 0.000 1.000 0.000 0.7850 1.7778 12  # 3: eye 12.5 3.2 -48.1  lens  area 12
```

The number after the lens is the area the shot was saved in (`GameMgr.stage`);
`area any` means a shot from an older file, which plays in every area. F8 steps
only through cameras saved here or anywhere, so an island's cameras do not turn up
on another island's feed list.

Where that area is read from is in the log, so the filter can be seen to be alive
rather than assumed. At startup: `area filter: GameMgr at 0x… from the GameMgr
name` - or `from the mapped main+0x3561710`, or `from main's base + 0x3561710`
when the name does not resolve, or `area filter: no GameMgr global …` when none of
the three answers. Each time the area changes - including the first time it is
known - it says `area filter live: area 12 from …`, and that is the line to check.
With no area
known nothing is filtered: F8 steps through every camera, as it did before.

The log says the same position whenever a camera is saved, opened, cycled to or
deleted, so a line in `pkp.log` always names the slot *and* the place.

## Build

No CMake, no compiler install: the Zig that ships with the game builds it.

```sh
GAME_DIR=/path/to/the/game/folder ./build.sh   # bin/windows-x64/mod.dll, the core's tests, stage/windows-x64/
GAME_DIR=/path/to/the/game/folder TARGET=linux-x64 ./build.sh
```

It builds on its own: the extender's consumer header is a vendored copy at
`include/mtx/mtx.h`, so nothing outside this folder is needed to build or to read
the `extender: …` line in the log. Keep that copy in step with
`../modtopia_extender/include/mtx/mtx.h` if that ABI grows — the `size` and
ABI-major checks make an older copy safe, not wrong.

The Zig is found in this order: `ZIG=/path/to/zig`, then the Zig that ships inside
`GAME_DIR`, then any `zig` on `PATH`. `sdk/include/modtopia/modtopia.h`
is the Modtopia SDK (MIT, `sdk/LICENSE-Modtopia.txt`), vendored so the build needs
nothing from the network.

```
mod.toml                 manifest: settings, and the one hook point
include/cctv_feed.h      the mod's own logic: cameras, cycling, REC clock, file
src/cctv_feed.c          ... implemented, no game or SDK dependency
src/mod.c                the game side: the 0.11 header's calls, each gated on the host's table, the camera hook, keys, look, the readout
tests/test_cctv_feed.c   tests for the logic (built and run by build.sh)
sdk/include/modtopia/    the SDK header the mod is built against
```

## Install

1. Copy the built package, `stage/windows-x64/`, to `<game>/mods/cctv_feed/`. It
   holds exactly what the game reads: `mod.toml` and `bin/windows-x64/mod.dll`.
2. Start the launcher. The mod declares a hook point, so the launcher asks for
   **Set up again** once (a minute or two): that is what builds `camera_update`
   into the game. Allow the mod's code on the **Mods** page.
3. Start the game. The log shows `[modtopia] on cctv_feed 0.1.0 [code]` and
   `[cctv_feed] CCTV Feed 0.1.0 on ..., game 2.0.1: 0 camera(s) saved; ...`.

If the log says the hook point is not in this game build, step 2 has not run yet.

## Publish (to be listed on the Modtopia hub)

```sh
GAME_DIR=/path/to/the/game/folder ./build.sh   # stage/windows-x64/
python tools/pack.py                           # dist/cctv_feed-0.1.0.pkmod + its sha256
```

A `.pkmod` is a zip: `mod.toml` at the top, `bin/<platform>/mod.dll|mod.so`, and
nothing else. The packer merges every `stage/<platform>` and warns about a platform
`mod.toml` declares that is not built - the hub reviews the file itself, so ship
every platform the manifest claims. Today that is Windows only: for Linux, build
`TARGET=linux-x64 ./build.sh` on Linux or WSL and add `linux-x64` back to
`platforms` before packing.

Then: a public repository with the source (or at least `mod.toml` and this README),
a release with the `.pkmod` attached and the sha256 in the notes, and the link sent
through the hub's **Submit a mod** form. Reviewers take the file from the release,
compare the hash, read what it does and test it in the game.

## Harness: the mod run for real, without the game

```sh
./harness/run.sh
```

The **real Modtopia loader core** (scan → manifest → hook plan → `mod_init` →
`mt_hook_dispatch` → `mt_loader_frame`, the same code `pkp_rt.dll` links) driving
the built `mod.dll` against a **fake game**: a small guest memory with three
cameras in it (a UI camera with no field of view, the world camera, a square
preview camera), a register file, a `main` module base, and a keyboard. The hook
plan is built from the game's own `modtopia/mappings/2.0.1.toml`, so the mapped
name has to resolve for real.

It scripts: three frames of picking, every camera implausible (fallback), the
world camera not updated at all (the frame's first, as the fallback), shapes back,
F9 twice to save two cameras, F7 to open the feed, two frames of write-back, F8 to
cycle, F7 to close, F10 to delete the camera being watched (and again to delete the last
one, which closes the feed), and reads `cameras.txt` off disk after each step.
Every check passes — including the camera's own `eye`/`target` bytes changing
while the feed is open, the file shrinking by one line per delete, and the
player's view coming back when the feed closes.

It runs twice, so the extender is a test and not an assumption: once with only
this mod (one code mod starts, and the `extender: not loaded` line is checked),
and once with `../modtopia_extender` installed ahead of it and `EXPECT_EXTENDER=1`
(two code mods start, and the `extender: Modtopia Extender … attached` line is
checked). The extender case is skipped with a note if that folder is not checked
out beside this one.

## The camera dump (for the first real run)

Once a second while cameras are being updated, the mod lists every camera it saw
that frame with the numbers the pick uses:

```
[cctv_feed] cameras seen this frame (3): 0x10001000 fov 0.000 aspect 1.000 near 0.10 far 1000.0 |
            0x10002000 fov 0.790 aspect 1.778 near 0.10 far 5000.0 | 0x10003000 fov 0.600 aspect 1.000 near 0.10 far 800.0
```

It dumps at once when the world comes up and then every 60 frames, so `pkp.log`
from one session says which cameras the game really has (and which one looks like
the world view) without needing a debugger. The `camera_dump` setting turns it
off once that is known — it is log volume only, nothing else depends on it.

Only the interesting lines matter, and `tools/show-log.sh` pulls them out:

```sh
sh tools/show-log.sh                     # finds pkp.log on its own
sh tools/show-log.sh ~/pkp.log           # or point it at one
```

It prints the startup line, the camera the feed holds (the first and the last pick,
and how many of them were the fallback), one line per camera address with how many
dumps it appeared in and whether its picture looks like a world view, then every
save, delete and open, and what the loader said about the mod.

## What was checked, and what was not

- Built with the game's Zig: `mod.dll` compiles clean with `-Wall -Wextra`, and the
  core tests pass (`all cctv-feed core checks passed`), including the camera pick:
  a UI camera first (fov 0) and the world camera second picks the world camera,
  nothing plausible reports -1, and between two plausible 16:9 cameras the one the
  frame updates first wins. The far plane is deliberately **not** a vote any more:
  scoring on it once latched the feed onto a far-plane camera (`near 64, far
  80000`) that draws nothing the player sees, which in game was the feed not
  holding and geometry clipping.
- Which camera the mod holds is in the log by address, with the numbers it was
  chosen by, e.g. `camera 0x1c4a5b30 picked (fov 0.790, aspect 1.778, near 0.10,
  far 5000.0), one of 3 updated this frame`. When no camera of the frame looks
  like a rendered world view the line says `fallback pick` instead and names the
  frame's first camera, so a wrong pick is one log line away from being diagnosed.
- `mod.toml` parses with the Modtopia core's own manifest parser (its
  `mt_manifest.c` + `mt_toml.c` + …, fetched once from the pinned commit into a temp
  folder, or taken from `MODTOPIA_CORE` when it is set) — not with a hand-written
  checker. Two cores are pinned in `harness/run.sh`, both by commit, so the test
  cannot change under you:
  - `MT_CORE=host` (the default) is **Recompia 0.23.1's bundled core, 0.8.0 / API
    0.7** — the host the game actually runs, and the one the in-game checks below
    were made on (`runtime/third_party/modtopia` in the Recompia tree, commit
    `9c643845`).
  - `MT_CORE=latest` is the **Modtopia repository, API 0.11**, as it stood on
    2026-12-06 (commit `b4b92c1c`).

  The harness is compiled against whichever core it was pointed at, so it asserts
  what that host really has: the drawn readout panel where the table has
  `draw_text`/`draw_rect`, and the toast fallback where it does not. Both pins pass;
  bump a commit deliberately and re-run.
- **In the game** (Recompia 0.23.1, game 2.0.1, Modtopia core 0.8.0 / API 0.7): this
  build loaded (`mods: on cctv_feed 0.1.0`), the hook resolved (`hooks built: 1`), the
  area filter came from the GameMgr name, and the camera dump shows 16 cameras a
  frame with a pick of `fov 0.785, aspect 1.778, near 0.10, far 20000` and no
  fallback. The extender attached over `modtopia_extender:ready` (a 0.7 host has no
  `provide`/`find`), and the readout is the toast, because a 0.7 table has no draw
  calls. The 0.11-only builds before this one were refused by the same loader
  (`built for Modtopia SDK 0.11; this loader has 0.7`).
- **The four keys, pressed in the game**, on the same install as the download. F9
  saved a camera (`camera 2 saved at 13436.6 3573.6 590.0 in area 12 from camera
  0x78c2cfac10 with its lens`, toast `CAM 2/2 saved`); F7 opened the feed (`live feed
  on camera 0x78c2cfac10, 1 of 2 at 14147.2 3462.7 845.1 in area 12`) and closed it
  (`feed closed after 00:00:05`); F8 stepped on (`camera 2 of 2 at ...`, and `camera
  1 of 1 at ...` when only one was left); F10 deleted the camera on screen (`camera 2
  deleted (was at ...)`, `CAM 2 removed (1 left)`, the feed moving to the one left).
  `cameras.txt` lost one line per delete.
- **Not seen in the game:** the cold-colour look and the hidden HUD while watching,
  and whether the toast readout is readable on screen - how the picture looks is not
  something a log line shows.
## On a television or a computer screen

The feed is the game's own camera held where a saved camera stands, so the closest
thing today is: stand at the television, press F7, and the whole picture becomes
that camera's view (F7 again gives you your own camera back). Putting the picture
**on** a television (1634), computer (1633) or wall monitor (1795, 3151) - so you
can walk around and still see it in the corner of the room - is not possible with
this SDK, and not for want of trying: a mod gets the final picture
(`color_matrix`, `ui_visible`, `screenshot`) and game memory, but nothing that
draws into the world or onto a model, and no call that says which furniture the
player is using.

That needs a host addition, either of:

- a way to draw an **image** - a `screenshot` of the feed camera, painted at a
  world position or on a screen-space quad (text and shapes can already be drawn
  in screen space, and that is what the readout uses);
- a render target - draw a camera into a texture, and a way to put that texture
  on a placed item's material.

Either one is a Modtopia SDK change rather than a mod change, so it is worth
raising on the loader's tracker; the mod's side of it is small once the call
exists.

The answer from the loader's author was a "script extender": a separate mod that
patches the game and lends other mods the missing calls, rather than the host
carrying them. That mod is being built next to this one in `../modtopia_extender`
(see its README). CCTV Feed does not need it, but it listens for it: if it is
installed, `pkp.log` says so on whichever route the host offers -
`modtopia_extender:api` on a host with `provide`/`find`, `modtopia_extender:ready`
on a 0.7 host, on the first frame after the area loads:

    extender: Modtopia Extender attached via modtopia_extender:ready, ABI 1.0, capabilities 0x0 (none yet: no capability is implemented)

and if it is not installed, one line about two seconds in says that instead. That
line is the whole integration for now; the feed keeps using the game's own
camera, which needs nothing from the extender.
