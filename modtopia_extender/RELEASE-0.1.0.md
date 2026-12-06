# Modtopia Extender 0.1.0

A library mod for Modtopia in the SKSE sense: one mod owns the game-side work and
lends the result to the rest. A hook point is declared per mod, so this is the only
shape that works — a mod cannot register a hook on another mod's behalf.

**This release is the ABI and the handshake, and nothing else.** It has no entries in
its table, declares no hook points, and patches nothing. It starts, logs one line,
and answers other mods on three routes. That is deliberate: a capability bit is
supposed to mean "this works", so nothing goes in the table until it does.

## Install

1. Put `modtopia_extender-0.1.0.pkmod` in the game's `mods` folder (or unzip it to
   `mods/modtopia_extender/`). The launcher lists it; allow its code there.
2. Add `modtopia_extender` to `mods/modtopia.toml`'s `order` **before** the mods that
   use it.
3. Start the game. `pkp.log` shows:

   ```
   mods: [modtopia_extender] MTX 0.1.0 on Recompia 0.23.1, game 2.0.1: ABI 1.0, no entries, event modtopia_extender:ready (no provide on this host)
   mods: mods: on    modtopia_extender 0.1.0 [code] [gameplay]
   ```

No **Set up again** is needed: the manifest declares no hook points, so the launcher
has nothing to rebuild. That changes with the first real capability.

## Using it from another mod

```toml
[[dependencies]]
id = "modtopia_extender"
version = ">=0.1.0 <1.0.0"
required = true
```

Three routes to the same static table, in order of preference:

1. **`provide` / `find`** (SDK 0.11 hosts). The extender calls
   `provide(mod, "api", &table)` in its `mod_init`, which the core names
   `modtopia_extender:api`. A consumer asks for `MTX_PROVIDE_FULL` in its own
   `mod_init`: no frame, no timing.
2. **`modtopia_extender:ready`** (hosts whose `provide` field is NULL, or a consumer
   whose `mod_init` ran first). Posted on the extender's first frame — every mod's
   `mod_init` has run by then, so load order does not matter. There is no ping: the
   loader refuses a mod posting in another mod's namespace.
3. **`mtx_get_api(uint32_t)`**, exported from `mod.dll`, Windows only — Linux loads
   mods with `RTLD_LOCAL`, so symbols do not cross there.

Only one of 1 and 2 happens, so a consumer never sees the same table twice.
`include/mtx/mtx.h` carries the whole contract (ABI 1: size, `abi_version`,
`capabilities`, and `mtx_ready_of()` for the event payload).

## Compatibility

| | |
| --- | --- |
| Game | 2.0.1 |
| Modtopia loader | `>=0.8.0 <1.0.0` |
| Declared API | **0.7**, compiled against the SDK 0.11 header |
| Platform | Windows x64 only in this release |

The header is 0.11 but `modtopia_api_version` says `0.7`, and every 0.11 call sits
behind `MT_HOST_HAS`. One binary therefore loads on a 0.7 host (Recompia 0.23.1 as
shipped, Modtopia 0.8.0 — event route, verified in `pkp.log`) and on a 0.11 host
(`provide`/`find`, exercised by the harness). Fields are appended-only in the SDK, so
a short 0.7 table is safe to read through the checks in `mtx.h`.

## Checksum

```
4f2ed85474486c7bab87948aed3999a3e4599783c0f220616f12aec701ef01ef  modtopia_extender-0.1.0.pkmod
```

114,407 bytes. Packing the same `stage/` twice gives the same bytes: the zip carries
fixed timestamps and permissions. A DLL rebuilt in the same folder is byte-identical
too; a build from a different folder differs in 20 bytes of PE header/debug fields
(same size, same code, harness passes), so treat this hash as the identity of the
download rather than something a fresh checkout reproduces exactly.

## What was tested

- Built with the Zig that ships in the game folder, `-Wall -Wextra`, no warnings.
- **Harness, both host shapes**, loading the real built `mod.dll` with `LoadLibrary`
  and starting a second mod against it: `ok: 0 failure(s), 0 event(s) posted by the
  extender` (host with `provide`/`find`) and `ok: 0 failure(s), 1 event(s) posted by
  the extender` (host without). That covers: the table is provided under
  `modtopia_extender:api` and not also announced; a consumer has it before frame 1;
  the announce route posts once, on the first frame; `mtx_get_api` returns the same
  pointer and refuses a different ABI major; the table's size fields cover this
  header; capabilities are 0.
- **In the game** — Recompia 0.23.1, game 2.0.1, Modtopia core **0.8.0** (API 0.7),
  with `cctv_feed` installed as a consumer. The `mod.dll` in this package is
  byte-identical to the one that ran (sha256 `a309475a744b…`):

  ```
  [  1.843988 I t23832 -] mods: [modtopia_extender] MTX 0.1.0 on Recompia 0.23.1, game 2.0.1: ABI 1.0, no entries, event modtopia_extender:ready (no provide on this host)
  [  1.856438 I t23832 -] mods: mods: on    modtopia_extender 0.1.0 [code] [gameplay]
  [  4.046289 I t3436 guest-141] mods: [cctv_feed] extender: Modtopia Extender 0.1.0 attached via modtopia_extender:ready, ABI 1.0, capabilities 0x0 (none yet: no capability is implemented)
  ```

  The consumer attached about two seconds into the area load, over the event route —
  which is the route a 0.7 host has. The run was title screen, area load, then close.
- The `provide`/`find` route has **not** been in a real 0.11 host; it is harness-only
  (a 0.11 host needs Recompia 0.11.1+, which this install is not).

## What was not tested, and the known limits

- **No entry has ever been called**, in the game or anywhere else: there are none.
  Everything this release does is start-up, and that is what the checks cover.
- **No Linux binary is shipped.** `TARGET=linux-x64 sh build.sh` is in the tree, but
  the machine used to cut this release has no Linux libc headers. `mod.toml` lists
  `windows-x64` only, so the package does not promise one.
- **Nothing interactive.** The mod draws nothing, listens for no key, and changes no
  game state; there is no behaviour to press a key at.
- **`affects = "gameplay"` has a side effect**: on the 0.8.0 loader the Link Play
  notice named this mod as required for every player in a session —
  `Link Play: every player in a session needs these gameplay mods: modtopia_extender@0.1.0`
  — while the build does nothing. It is declared gameplay because the first entry
  (the item use event) will be gameplay, and the loader accepts only `gameplay` or
  `visual` (`affects must be "gameplay" or "visual"`). If a library value exists in a
  later loader, this manifest should move to it.

## For review

- The manifest declares no hook points and `affects` is the only gameplay claim, so
  nothing here makes the launcher rebuild the game.
- ABI 1 keeps fields append-only; `MtxApi` has `size`, `abi_version`, `capabilities`
  and stops there on purpose.
- Should the ABI stay one general extender with capability bits, or one small mod per
  feature? Capability bits are cheap; a second table is not.
- The event is the only route that works before SDK 0.11, and it is one-way by loader
  rule. `provide`/`find` removes the timing question on newer hosts; the event stays
  as the fallback rather than being dropped.

`../modtopia-extender-docs.md` has the loader findings behind these choices (the
namespace rule, `RTLD_LOCAL`, capabilities over versions) and a complete consumer in
one screen. `../reply-to-modtopia-maker.md` is the message that goes with this build.

## Licence

MIT. The Modtopia SDK header and its licence are in the package.
