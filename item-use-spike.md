# Spike: can a mod deliver `item_use` with position and yaw?

**Status:** open · **Game:** Pokopia 2.0.1 (host Recompia 0.23.1, Modtopia 0.8.0) · **API:** 0.7 ·
**Companion to:** `render-camera-spike.md`

The question, asked the same way as the render spike: before promising an extender
capability, find out what the game actually gives a mod, and what it would cost.

## Short answer

The hook mechanism can carry this event. The cost is not in the ABI and not in the
hook - it is in finding *what to hook* and in reading a transform we cannot address
yet. Three routes, cheapest first: **scan memory for the placement list** (a
discovery build plus one session, days at most, no reverse engineering), **reverse
the interaction function** (weeks, needs a disassembler), or **ask the host for
`ItemUsed`** (already option 1 in the API request). All three need the same thing
first: where the game keeps placed items and their transforms.

## What the mod has to end up with

- a trigger: the player interacted with a placed item (or something close enough),
- identity: the item's id (1634 is the television) and a uid or index,
- transform: position `[x, y, z]` and yaw,
- nothing else - the quad is drawn by the host call the other spike covers.

## What the mappings give (evidence)

`modtopia/mappings/2.0.1.toml`, 51 lines:

- The only item function is `"Item::MaxStack" = { at = "main+0x2a7f0c", word = 0xd503237f }`
  - a bag/slot helper ("the most of an item in one slot"), not interaction.
- Globals: `GameMgr` (`main+0x3561710`), `SaveRoot` (`main+0x3561930`, "a pointer to
  the loaded save's data"), `Tuning` (`main+0x36ca678`, nine int32 tables, "mostly
  percent").
- Area: `GameMgr.stage` at `+0x18`, 1 byte (12 = Palette Town, 1-10 the story towns).
- No interaction, placement, furniture or use symbol of any kind.

Hooks do not need a symbol: a target can be `main+0x…` with the expected `word` at
the entry. So a hook is usable on any address we can *find*; the loader is not the
obstacle.

## Where the placements are - and why the save file is not the answer

Save layout, `save/account/<id>/B00/`:

| file | size | what |
| --- | --- | --- |
| `STGDAT01..12.BIN` | 3.4-4.1 MB each | one per area; the stage data |
| `SCSHDAT.BIN` | 14.5 MB | the photo album |
| `CMNDAT.BIN` | 50 KB | the rest of the save |

`STGDAT12.BIN` (Palette Town) says the payload is encoded, not a struct array:

- 12 header bytes, then a u32 at `+16` = 4,097,592, which is 15,627 short of the
  4,113,219-byte file - a size field, not a record table.
- Zero bytes: 74,710 of 4,113,219 = 1.8%. Uniform random would be 0.39%; the excess
  is header and padding, so almost nothing looks like a zero-filled C struct.
- Item id 1634 as LE u16 (`62 06`) appears 17 times in 4 MB, which is *below* the
  ~63 hits chance alone would give; each hit sits in float-ish noise with no record
  stride (`62 06 4f bb 3b 92 0a ff`, `62 06 fe 5c 14 7e 1e f1`). Nothing to parse.
- `pkp_rt.dll` carries `"STGDAT read over t…"` and `"STGDAT … written to"`: the
  codec is host code. A mod cannot call it, and `save_dir` is copy-from-only, so it
  cannot be swapped either.

The *decoded* stage data is what `SaveRoot` points at, and that lives in guest
memory as ordinary structures. That is the door.

## Item identity is already solved (evidence)

- `pokohex_data/text/en/text_item_en.txt` line *n* is item *n*: 1633 `computer`,
  1634 `television`, 1795 `wall monitor`, 2087 `photo frame`, 2088 `wall photo
  frame`, 3151 `wall monitor`.
- `pokohex_data/manifest.json` lists `images/items/item_1634.png` for the same id.

So a u16 in a record is directly nameable, and the mod already has the icon and the
name for its picker. Only the record itself is missing.

## Route 1 - find the placement list by scanning memory (recommended first)

A discovery build, not shipped: walk outward from `SaveRoot` with `mem_read`, keep
runs of equally-strided records that contain a plausible item id and three floats of
plausible world magnitude, and log candidates and their offsets. The marker is the
user standing in front of a known TV: the record whose position matches that spot is
the one.

Cost: a day for the build (CCTV Feed already has `mem_read` plumbing, a logger and a
frame handler), one 15-minute session, a second short pass to check the offsets
survive a save and reload.

If it lands, the event may not be needed at all: `Camera::Update` already gives the
mod the eye and target every frame (the camera hold writes them at `camera+0x10`,
`+0x20`, `+0x30`), so "the screen I am looking at" is the nearest screen record in
front of the camera - the same interaction with one keypress, no interaction hook.

Risk: the placements may be a hash or spatial index rather than an array, spread over
chunks, or inside a structure we cannot identify from outside. Then Route 2.

## Route 2 - reverse the interaction function

Find the handler in `main` (no symbols, no mappings, tens of MB of code), work out
which register holds the item and where the transform comes from, then hook it with a
`word` guard - the same technique as any `main+0x…` hook.

Cost: a PPC64 disassembler and one to three weeks of tracing; this is the same class
of work as driving NVN, but *less* blocked, because the code is guest code and a hook
can land on it at all.

Payoff over Route 1: a real event (fires on the interaction, not on proximity) and no
scanning.

## Route 3 - the host's `ItemUsed` (what the request already asks for)

The host already decodes stage data and already walks item state (the log has
`j.item: solo bag … online 0 ids in 0 slots`), so it holds both halves. Cost to us:
nothing but waiting. Cost to the maker: one event, as the request's option 1. That is
why the request lists it first and why the reply now treats it as the fallback rather
than the plan.

## Cost summary

| route | who | rough cost | certainty |
| --- | --- | --- | --- |
| 1. memory scan for placements | us | ~1 day of build, 1-2 short sessions | likely; unverified until the scan runs |
| 2. reverse the interaction function | us | 1-3 weeks, disassembler needed | possible |
| 3. host `ItemUsed` | the maker | his side | his call |

## What would change the verdict

- A scan that produces a clean record array: Route 1, and `item_use` ships mod-side.
- A scan that finds nothing after a day: Route 2, or wait for Route 3.
- The maker saying `ItemUsed` is cheap on his side: skip both, this file becomes a
  note rather than a plan.

## Honest limits

- No in-game run for this spike. Everything above comes from files: the mappings, the
  save bytes, strings in `pkp_rt.dll` and `pkp.exe`, and the extracted text and assets.
- The placement struct's location and shape are unknown; the scan is the experiment
  that decides, and it may take more than one pass.
- The yaw convention (radians or degrees, which axis) is unknown until one record is
  identified against a known placement.
- The 1.8% zero bytes and the below-chance id hits say "encoded"; they do not prove
  the codec is compression rather than obfuscation, and it does not matter - either
  way the file is not readable to a mod.
