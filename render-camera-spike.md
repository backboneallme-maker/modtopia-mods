# render_camera spike: can a mod render one camera into a buffer?

**Status:** investigation only, no code written. **Verdict:** not reachable from a
guest-hook mod as things stand — the graphics API belongs to the runtime, not to the
game code a mod can hook. `render_camera` and `draw_image` both look like host
capabilities after all.

This is the spike for Proposal B in `modtopia-api-request.md` ("render a camera into
memory"), done against Pokopia 2.0.1 / SDK 0.7.

## The question

A "script extender" mod can hook guest code and call guest code. Can it make the game
render one more view — a saved camera — into a buffer the mod can read?

## What the mappings cover

`modtopia/mappings/2.0.1.toml` is 51 lines. Everything it names:

| Kind | Entries |
|---|---|
| Camera maths | `Camera::BuildProjection`, `Camera::LookAt`, `Camera::Update`; `Camera.eye/target/up/near/far/fov/aspect` |
| UI | `Ui::WorldToScreen` |
| Gameplay | `GameMgr::IsOnline`, `Story::Update`, `Player::MoveSpeed`, `Player::SpeedFactor`, `Item::MaxStack`, `Drops::Roll`, `Message::UpdateSpeed` |
| World | `Weather::Set`, `TimeMgr::Update`, `TimeMgr::Sync`, `Clock::SetNow` |

**No renderer, draw list, GPU submit, texture or framebuffer entry.** The one thing
named that a draw would want is `Ui::WorldToScreen` (a world point to 1920×1080
pixels), which is a placement helper, not a way to draw.

## Hooking code that has no name is allowed

From `mt_manifest.c` (`parse_hooks`):

- `target = "main+0x1f11e78"` is a legal hook point, and **requires `word`** — the
  instruction expected at that address, so a host refuses a wrong match.
- `offset` puts a stop *inside* a function, and also requires `word`; `replace` is
  entry-only, and the offset must be instruction-aligned.

So an extender does not need a mappings entry to hook the renderer. It needs the
address and the instruction word at it.

## That address cannot be found from what the game ships

- `pkp.exe` (235 MB) carries **no guest symbol names**: grepping for
  `Camera::Update`, `Camera::BuildProjection`, `Ui::WorldToScreen` returns 0. There
  is no symbol table to mine for a renderer's name.
- `tools/pokohex/pokohex-extract.exe` is an **asset** extractor (`pokohex_data/`
  holds `byte/`, `images/`, `text/`, `manifest.json`), not a code tool. No
  disassembler, no symbol map, no module dump ships with the install.

Locating the renderer therefore means reverse engineering a 235 MB native module with
external tools — a different project from this one.

## The finding that decides it: the runtime owns NVN

`pkp_rt.dll` contains the runtime's NVN implementation as C++ types:

```
nvn::nxrt::be::Obj / Device / Event / MemoryPool / Program / Queue / SamplerPool / CommandBuffer
nvnBootstrap
"Cannot acquire a swapchain texture during a pause"
"Invalid swapchain composition enum!"
NVN format strings, [nvn] pool/tuning keys
```

and `pkp.exe` carries `--no-nvn`, the runtime's own switch.

Hook points address **guest modules** (`main`, `sdk`, `subsdk0` — what
`module_base` answers, and what `mod.toml` targets name). `pkp_rt.dll` is a *host*
module.

So the guest's rendering code issues NVN calls, and the runtime services them: the
command buffer, the swapchain and the framebuffer are the host's. A mod hooking guest
code can watch the game decide what to draw, but it cannot intercept submission and
redirect it to its own target, and it cannot bind a framebuffer of its own. There is
no "render this camera offscreen" point to hook, because that point lives one layer
below where mods can reach.

## The two routes that remain

**A. Drive NVN from the mod.** Find the game's resolved NVN function table in guest
memory, create a framebuffer and texture through it, re-run the scene pass with the
saved camera. Technically conceivable — `call_guest` can call guest code — but it
needs the same RE as above plus program/sampler plumbing, and it would be fragile
against any update. Weeks of work, with a real chance of finding a dead end.

**B. Screenshot readback.** CCTV Feed already holds the game's camera on a saved
shot. While it does, the host's `screenshot` writes a PNG of the presented frame, and
the mod can read that file back and decode it. No RE at all — but the picture is the
whole screen including the UI, and it is a file, not a buffer, so it fits a slow
display, not a live one.

## Cost

Estimates, from file sizes and structure. **Nothing here is a measurement**: no game
session was run, and the GPU cost cannot be seen from outside one.

| Route | Cost per capture | Consequence |
|---|---|---|
| B, screenshot + decode | PNG at 1080p ≈ 1.5–4 MB; host encode + disk write, then inflate/unfilter on the game thread ≈ 15–40 ms, plus ~1–5 ms of I/O on an SSD | 20–45 ms stall per capture at 60 fps (a 16.6 ms frame), so a visible hitch; usable for a still every few seconds, not video. Also needs a PNG decoder inside the mod — the SDK brings no zlib |
| A, second NVN pass | Unknown. Model: one extra scene traversal per capture, dominated by draw calls and vertex work, so lowering resolution buys little | At 5 Hz on a 60 fps frame, ≤8% of frames do double work. That is the shape of the budget, not a number |

**The first real number available:** `rdtsc` around one `screenshot` + decode inside a
`FrameStart` handler, logged with p50/p99, plus frame time with the feature on and
off. One in-game session gives the answer for B; A cannot be measured until it exists.

## What this changes

- `render_camera` and `draw_image` are **host** capabilities: the runtime owns NVN,
  so "render into a mod buffer" and "draw a mod's quad" are things the host can do
  cheaply inside `pkp_rt` and a guest-hook mod cannot do at all without route A.
- `item_use` can stay mod-side: it reads guest gameplay data and needs no graphics,
  so it is the one ask that may not need the host at all - provided the interaction
  path is reachable from a hook, which is not yet located. If it is not, it becomes
  the smallest host ask left on the list.
- The extender is still the right shape for the parts that are guest-side, and still
  the right place for the ABI that carries whatever the host ends up providing.

## Re-checking this

```sh
cd <game>
wc -l modtopia/mappings/2.0.1.toml                  # 51: no renderer entry
grep -c "Camera::Update" pkp.exe                    # 0: no guest symbol table
grep -ao "[ -~]\{4,48\}" pkp_rt.dll | grep -i nvn    # the runtime's NVN types
ls tools/pokohex pokohex_data                       # asset extractor, not a disassembler
```
