# CCTV Feed 0.1.0

Live security cameras for Pokopia: stand where a camera should be, save that shot,
and watch it later - with the world still living inside it.

This is the first release. It holds the game's own camera on a saved shot, so the
picture is not a screenshot: weather, villagers and the player keep moving while you
watch. What it cannot do yet is put that picture **on** a placed television - that
needs a call the Modtopia API does not have, and it is requested upstream.

## Install

1. Download `cctv_feed-0.1.0.pkmod` below.
2. Put it in your game's `mods` folder (next to `modtopia.toml`). The launcher's
   Mods page lists it; allow its code there.
3. Start the launcher once and accept **Set up again** if it asks (a minute or
   two): the mod declares one hook point, and that step builds it into the game.
   Because the code is new to your install, the launcher also asks to **allow** it
   on its Mods page once; until then the game leaves every code mod off.
4. Start the game. `pkp.log` shows `[modtopia] on cctv_feed 0.1.0 [code]` and
   `[cctv_feed] CCTV Feed 0.1.0 on ..., game 2.0.1: 0 camera(s) saved`.

## Keys

| Key | What it does |
| --- | --- |
| **F9** | Save the shot you are standing in as a camera |
| **F7** | Open the feed on the saved cameras (again to close, and you get your own camera back) |
| **F8** | Next camera, in the area you are in |
| **F10** | Delete the camera you are watching; with the feed off, the last one saved |

All four are settings (`feed_key`, `next_key`, `place_key`, `delete_key`), as are
`cctv_look` (the cold picture and hidden HUD while watching) and `camera_dump` (a
once-a-second camera list in the log; off once you do not need it).

## What you get

- Cameras are saved in `config/cctv_feed/cameras.txt`, one line each, numbered and
  labelled with where they were taken, so similar shots can be told apart. The file
  is plain text and survives mod updates.
- A camera keeps the **lens** it was saved with (field of view and aspect), so a
  tight shot stays tight and a wide one stays wide.
- `F8` stays inside the area you are in (`GameMgr.stage`), so one island's cameras do
  not turn up on another's list. Shots from older files play anywhere.
- A channel readout over the picture - `CAM 2/2 00:01:05` - refreshed once a second
  from a real-seconds clock, so it reads the same at 30 fps and at 144.
- Cameras you delete are gone from the file, one line at a time.

## Requirements

- Pokopia **2.0.1**, game version 2.0.1 with Modtopia **0.8.0 or newer** (loader
  `>=0.8.0 <1.0.0`). The build is compiled against the SDK 0.11 header but declares
  API **0.7**, with every newer call behind `MT_HOST_HAS`, so one binary runs on a
  0.7 host (Recompia 0.23.1 as shipped: toast readout, event handshake) and on a 0.11 host
  (drawn readout, `provide`/`find`).
- **Windows x64** only in this release; no Linux build yet.
- The mod is client-side and visual: it changes nothing other players would notice.

## Checksum

```
375679ce65f58dcc7ab638b1cf96a5e42ebb82f8c5f2d641b9a6ff8bd4ed6c58  cctv_feed-0.1.0.pkmod
```

`python tools/pack.py` in the repository reproduces this file byte for byte, so you
can check the download against the hash above yourself.

## What was tested, and what was not

- Built with the Zig that ships in the game folder, `-Wall -Wextra` clean; the mod's
  own tests pass, including the camera pick (a UI camera is skipped, the world
  camera is chosen, a frame with nothing plausible falls back).
- Run against the **real Modtopia loader core** in a harness, twice: once alone and
  once with the Modtopia Extender installed, including saving, opening, cycling,
  closing and deleting, with `cameras.txt` read back after each step.
- **In the game** (Recompia 0.23.1, game 2.0.1, Modtopia core **0.8.0** - API 0.7):
  the binary in this download loaded and every key did its job. `pkp.log` has
  `mods: on cctv_feed 0.1.0`, the area filter live from the GameMgr name, 16 cameras a
  frame, and a pick with no fallback on the world camera (`fov 0.785, aspect 1.778,
  near 0.10, far 20000`). The extender attached over the event route
  (`attached via modtopia_extender:ready`), which is what a 0.7 host has. On this host
  the readout is the toast, because a 0.7 table carries no draw calls.
- **The four keys, pressed in that session:**
  - **F9** saved a camera: `camera 2 saved at 13436.6 3573.6 590.0 in area 12 from
    camera 0x78c2cfac10 with its lens`, and asked for the toast itself:
    `CAM 2/2 saved`.
  - **F7** opened the feed (`live feed on camera 0x78c2cfac10, 1 of 2 at 14147.2
    3462.7 845.1 in area 12`) and closed it five seconds later (`feed closed after
    00:00:05`, `feed off`).
  - **F8** stepped to the next camera (`camera 2 of 2 at 12516.1 3556.0 -3784.1`, and
    again at `13436.6 3573.6 590.0` after the second save), and reported
    `camera 1 of 1 at ...` when only one was left.
  - **F10** deleted the camera on screen (`camera 2 deleted (was at 12516.1 3556.0
    -3784.1)`), moved the feed to the one left (`watching camera 1 of 1 at ...`) and
    said so (`CAM 2 removed (1 left)`). `cameras.txt` lost one line each time.
- **Not seen in the game:** the cold-colour look and the hidden HUD while watching,
  and whether the toast readout is readable on screen. The log proves the code paths
  ran and the file changed; how the picture looks is not something a log line shows.

## Known limits

- The readout is drawn with `draw_text` + `draw_rect` (API 0.10+) and asked for
  again every frame; on a 0.7 host, whose table is shorter, both are absent and the
  readout is a toast instead, which lasts a few seconds and is replaced by any other
  message.
- The feed replaces the whole picture. Putting it **on** a television (1634),
  computer (1633) or wall monitor (1795, 3151) needs a draw or render-target call in
  the Modtopia API - requested upstream, not in this release.
- If `pkp.log` says the hook point is not in this game build, the launcher's
  **Set up again** step has not run yet.

## Licence

MIT. The Modtopia SDK header and its licence are included in the package.
