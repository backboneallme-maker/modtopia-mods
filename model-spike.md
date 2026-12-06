# Spike: can the game's Motor mesh format be read, and could an FBX be converted into it?

**Status:** open · **Game:** Pokopia 2.0.1 (host Recompia 0.23.1, Modtopia 0.8.0) · **API:** 0.7 ·
**Companion to:** `render-camera-spike.md`, `item-use-spike.md`

The question, asked the same way as the other two: before anyone promises custom
models, find out what the game's assets actually are and what it would cost to put a
mesh of our own in.

## Short answer

**The container is readable. The mesh is not yet.** I parsed the chunk structure out
of the files themselves in one pass - magic, sizes, offsets, a node table keyed by
64-bit hashes - so the wrapper is understood. What is inside a mesh chunk is
unlabelled: no name table, no published spec, and none of the standard containers
(BFRES, BNTX, DDS) to lean on. So a conversion is possible in principle and is the
expensive half, while a *new species* - the thing people mean by "add a Pokémon" - is
blocked somewhere else entirely and is not mod work.

## What is on disk

The dump's romfs (`romfs/` in the 655360 update) is 33 loose files plus two trees:

| part | size | what |
| --- | --- | --- |
| `LD_C0_R.BIN` + `LI_C0_R.IDX` | 236 MB + 388 KB | a container; the index is binary with **no readable name** in it |
| `motor_asset_re/KIDS_PLATFORM_OUNCE/` | 6.1 GB | the assets themselves, as `0x…​.fdata` (and four `.file`) |
| `mountPoint_1`, `data/` under the same folder | — | more of the same, by subtree |

The asset names are ids, not paths: `0x00011c54.fdata`, `0x38f972af.fdata`. And
`root.rdx` (360 bytes) is the directory: 8-byte entries whose last four bytes are the
**same ids as the filenames** (`00 00 ff ff 54 1c 01 00` ends in `0x00011c54`), so
the loose files are the top of a tree, not the whole game.

## The container format, as read off the bytes

Every asset is a `PDRK0000` chunk (16-byte header) holding `IDRK0000` children:

```
PDRK0000  10 00 00 00 00 00 00 00            header: 16 bytes
IDRK0000  9a 03 00 00 00 00 00 00            chunk: size 0x39a
          55 03 00 00 00 00 00 00            offset 0x355
          ac 08 00 00 00 00 00 00            offset 0x8ac
          01 00 00 00
          37 1d 4e 5d bb a0 a6 20            64-bit hash
          00 00 40 00                        flags
```

That is from the smallest asset (1,213 bytes). The 64,576-byte one has the same
shape with a 0x6c child, two counts (0x27, 0x1c), an 8-byte hash and flags. The
2.56 GB asset is one `PDRK` with **25,023 `IDRK` chunks** in it.

What is *not* in there, after one pass over all 247,317,504 bytes of the big
container:

- `IHDR` / `%PNG`: 0 - no PNG bytes anywhere, so textures are not trivially
  extractable either;
- `BNTX`, `BFRES`, `DDS `, `KTX `, `FMDL`: 0 - none of the usual Nintendo model or
  texture containers;
- `Origin`, `Spine`, `Bone`, `material`, `mesh`: 0 - **no readable names at all**,
  which matches the binary index;
- `pm0`: 20 hits in 247 MB, below what noise alone would give (`pm0` is three bytes,
  so ~15 per 247 MB is chance); the 2.56 GB asset has 55, also noise against 2.5 GB.

## What "readable" means here, split in two

**Structural parse** - the wrapper: magic, little-endian sizes, child offsets, a
64-bit hash per node, flags. This is a day's work and I have already done the first
step of it by hand; the layout repeats, so a parser is straightforward.

**Semantic parse** - the part that decides whether a mesh can be replaced: vertex
layout, index width, skinning weights, bone palette, material and texture
references. Every one of those is behind a hash, and with no name table each is
found by trial: pick a blob, dump it as floats, see whether the numbers look like
positions, then vary one thing at a time. That is days per field, not hours.

The consequence worth remembering: **you cannot look up "Nidoking"**. Replacing a
model starts with knowing which id is the species you want, and the only way to
learn that is to change one and look at the game - payload swap, start, observe.

## Could an FBX be converted in?

In principle yes, through four gates, in increasing order of pain:

1. **Decode one mesh.** Vertex stride and layout from a known blob, checked against
   what the model should look like.
2. **Write the converter.** FBX/DAE/SMD out of a 3D tool into that layout - positions,
   normals, UVs, weights. The rip you have is `pm0034_00` with bone names like
   `Origin`, from X/Y; Pokopia's rig is not that rig, so **weights have to be
   remapped to Pokopia's skeleton or nothing animates**. This is the gate that
   usually kills a swap.
3. **Textures.** No DDS/BNTX found, so the texture encoding is unknown too; the
   rip's PNGs are not it. Another format to decode, on top of the mesh.
4. **Put it back.** Either rebuild the chunk (same 64-bit key, new payload, new
   sizes and child offsets - no need to know the hash function, since the key is
   reused), or hook the loader. The loader is the good news: the runtime only
   *mounts* these files (its strings are literally
   `motor_asset_re/KIDS_PLATFORM_OUNCE/0x38f972af.fdata`), so the parse happens in
   guest code - which a mod's hook points can reach, unlike NVN.

## Even if all four pass

A swapped model is not a new Pokémon. The game names **402** villagers
(`text_villager_en.txt`), and Nidoking (034) and Rotom (479) are not among them, so
there is no slot to swap into: you would be replacing an existing villager with a
different-looking one. A genuinely new species needs a species table entry, stats
and typing, a name, a spawn/behaviour record, a menu icon, and consistency with the
save and Link Play - game data and game code, not a mod.

## Cost

| step | rough cost | certainty |
| --- | --- | --- |
| container parser (wrapper + tree) | 1 day | high - already started |
| one mesh decoded (layout, indices) | 3-7 days | medium |
| FBX/DAE → layout converter, one mesh | ~1 week | medium |
| skeleton remap and animations on the new rig | 1-3 weeks | low - the usual failure |
| payload replace and loader hook | 3-7 days | medium |
| textures decoded and converted | ~1 week | low |
| **one swapped model in game** | **4-8 weeks** | low |
| a new species | not mod work | — |

Those are estimates from the file evidence, not from a decoded mesh; the only way to
sharpen them is to decode one.

## The cheaper ask

A host call that takes a mesh from a mod's own `assets/` and puts it on an existing
villager or a placed item - `load_mesh` / `set_model`, with the engine doing the
decode, the skinning and the materials. Then the mod ships a mesh in a format the
host defines and never touches a hash. That is the difference between "the game's
models only" and "a model a mod ships", and it is the option now added to
`modtopia-api-request.md` (ask 4).

## Two limits that are not technical

- The rips are Nintendo's (X/Y, via The Models Resource). They cannot be shipped in
  a public mod, and the hub's rules say so directly. Any published model has to be
  your own work or licensed.
- A model swap changes what a player sees, which is `affects = "visual"`; a new
  species changes play and would need the gameplay rules (and Link Play agreement)
  that Modtopia has for gameplay mods.

## Honest limits of this spike

- Read-only: the dump, the model folder and the two binaries. No in-game test, and
  no mesh decoded yet - the layout claims stop at the wrapper.
- The 64-bit hash function is unknown. Replacing a payload reuses a key, so it is
  not needed for a swap; *adding* a new asset would need it.
- Sizes and counts above are from this 655360 update only; a base-game dump could be
  laid out differently, and the 1.0.5 version has not been looked at.
