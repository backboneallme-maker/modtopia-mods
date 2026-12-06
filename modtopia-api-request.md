# Modtopia API request: a camera image on a placed screen

**Status:** open request · **API:** 0.7 · **Game:** Pokopia 2.0.1 (host Recompia 0.23.1, Modtopia 0.8.0) · **Mod:** CCTV Feed

## In one paragraph

A mod can already hold the game's own camera on a saved shot, so the world renders live through it. What it cannot do is show that picture **on a placed TV, monitor or photo frame**: the host lets a mod tint or hide the final picture (`color_matrix`, `ui_visible`), take it (`screenshot`), toast over it (`notify_image`) or draw text and shapes on it (`draw_text`, `draw_rect`, `draw_line`, 0.10) - but there is no call that draws a mod's **own image**, and none that draws into the world. Two small additions would cover it, and both can stay plain bytes — no texture formats, no image decoding, no GPU objects in the ABI.

## What works today

CCTV Feed hooks `Camera::Update` (mapped, `observe`), and while the feed is open writes the saved eye/target/up back at `camera+0x10 / +0x20 / +0x30` right before the game builds its view. In a session with the earlier **API 0.7** build of the mod: 8+ cameras updated per frame, 14 picks logged with no fallback, `F9` saved cameras, `F7` opened the feed, `F8` cycled all of them, the REC clock ran to `00:00:16`. So the camera hold is real and costs nothing.

The build that ships today is compiled against the 0.11 header but declares API 0.7 (every newer call behind `MT_HOST_HAS`), because Recompia 0.23.1 ships Modtopia core 0.8.0 / API 0.7 and refuses a 0.11 mod outright. It loads there - `mods: on cctv_feed 0.1.0`, 16 cameras a frame, picks with no fallback - and all four keys were pressed against it: `F9` saved a camera (`camera 2 saved at 13436.6 3573.6 590.0 in area 12 from camera 0x78c2cfac10 with its lens`), `F7` opened the feed (`live feed on camera 0x78c2cfac10, 1 of 2 at ...`) and closed it five seconds later (`feed closed after 00:00:05`), `F8` stepped to the next camera, and `F10` deleted the one on screen (`camera 2 deleted (was at ...)`, `CAM 2 removed (1 left)`), with `cameras.txt` losing a line each time. The four-save session above is still the earlier build, and it is where the REC clock to `00:00:16` comes from.

The catch is that this is the *game's camera*, so the picture is the entire screen. The wish behind the mod is a security monitor you can walk past — the game's own TV (item 1634; also computer 1633, wall monitor 1795/3151, photo frames 2087/2088) showing one camera's view. Today the only way to get there is to replace the whole picture, and the player is then *inside* the camera, not in front of a TV.

## Why the existing calls don't get there

- `screenshot` writes a PNG of the next frame to disk: no way to put it back into the world, and no way to read it into memory for drawing.
- `color_matrix` and `ui_visible` act on the final picture, not on objects.
- `notify_image` is a HUD toast, not world geometry.
- `draw_text`, `draw_rect` and `draw_line` (0.10) do draw over the picture, in a 1920×1080 space - but once per frame, and only in screen space. A mod's own **image**, and anything that sits on an object in the world, are still missing.
- Concretely, CCTV Feed's readout used to ride the 1 Hz `notify` toast, where any other message of the mod's wiped it mid-count; on 0.10 it is a drawn panel in the corner instead. What a screen on a television still needs is the image and the placement.
- The TV's content is one of the game's **photos**, and the album lives inside the save (`save/account/…`); `save_dir` is copy-from-only by contract, so a mod cannot swap the file the TV reads — and the game would not re-decode it per frame anyway.
- There is no host call that says which furniture the player just used, so even key-driven binding has to guess - though that one is guest-side data a hook can read, so it is not necessarily a host ask (see below).

## Proposal A — draw raw pixels (small)

The mod decodes and prepares the image itself; the host only uploads and draws it.

```c
/* API 0.8 */
typedef struct MtImage {
    uint32_t width, height;
    uint32_t stride;              /* bytes per row, >= width * 4 */
    const uint8_t *rgba;          /* sRGB, 8 bits a channel, straight (not premultiplied) */
} MtImage;

typedef struct MtDrawPlace {
    /* screen-space placement, 0..1 of the picture */
    float x, y, w, h;
    float alpha;
    /* or 1: world-space quad — centre and the two half-edge vectors, in world units */
    int world;
    float centre[3], right[3], up[3];
    int depth_test;               /* 1: hidden behind walls, like the world */
    int layer;                    /* draw order among a mod's own quads */
} MtDrawPlace;

int (*draw_image)(MtMod *mod, const MtImage *image, const MtDrawPlace *place);
```

Rules that keep it cheap: the host copies the pixels when the call returns (or the mod keeps them alive to the end of the frame), uploads at most once per image per frame, and draws after the game's 3D picture and before the game's UI (so a mod cannot paint over menus). Screen-space needs no coordinate system from the host; world-space needs only a position, which leads to the second small ask below.

This alone makes a *static* screen possible: the mod reads a PNG from its own `data_dir`, decodes it, draws it where the TV is. No host PNG codec, no texture API, no formats.

## Proposal B — render a camera into memory (medium)

To make it live, the mod needs the camera's picture as bytes, exactly like `screenshot` but into a buffer instead of a file:

```c
typedef struct MtCameraView {
    float eye[3], target[3], up[3];
    float fov, aspect, near_plane, far_plane;
} MtCameraView;

/* Renders the world (no UI, no mod draws) through view into rgba, w*h*4 bytes,
   sRGB, 8 bits a channel, rows top-down. 1 on success, or a negative MT_ERR_*:
   MT_ERR_STATE off a game thread or called again before the last one finished. */
int (*render_camera)(MtMod *mod, const MtCameraView *view, uint32_t w, uint32_t h, uint8_t *rgba);
```

Suggested limits: one call a frame, one in flight, 64×64 to 1024×1024, and the host free to render at whatever resolution it likes and point-sample into the buffer. A 320×180 capture is 230 KB; at 5-10 captures a second that is a rounding error next to the frame. A synchronous readback costs a pipeline stall, so a host may prefer to return the previous frame's capture on the next `FrameStart` — either is fine for this use.

**Why the host and not a mod.** I went looking for a place a mod could do this itself, before asking for host code. Hook points can target code with no name (`main+0x…` plus the expected instruction `word`), so the hook format is not what stands in the way — but the 2.0.1 mappings name no renderer at all (camera maths, `Ui::WorldToScreen` and gameplay only), `pkp.exe` carries no guest symbol names, and, decisively, **NVN is implemented in the runtime**: `pkp_rt.dll` holds `nvn::nxrt::be::{Obj, Device, CommandBuffer, Queue, Program, …}`, `nvnBootstrap` and the swapchain errors, with `--no-nvn` in the exe. Mods hook guest modules (`main`, `sdk`, `subsdk0`), so a mod can see the game decide what to draw but cannot intercept submission or bind a framebuffer of its own. Rendering one pass into a mod-readable buffer is therefore a host capability, not a mod one.

With A + B the mod does: hold the camera on the shot (already done), every N frames ask `render_camera` for 320×180, tint and desaturate, `draw_image` onto the TV quad, and skip the full-screen takeover. The whole thing fits in a frame handler.

## The one piece of game knowledge worth exposing

Where the TV is comes from the game's own data, which is guest-side and needs no graphics - so a mod can likely own this part, exactly as the camera hold already works. That is the plan: the options below are the fallback for when the interaction path turns out not to be reachable from a hook. For the quad to sit on the TV, the mod needs to know where the TV is. Options, cheapest first:

1. **A use event**: `"ItemUsed"` with `{ int32_t item_id; uint64_t uid; float pos[3]; float yaw; }` — fires when the player interacts with placed furniture. The mod binds the feed to that TV and puts the quad there.
2. **A lookup**: `int (*item_transform)(MtMod *mod, uint64_t uid, float pos[3], float yaw[1]);` if ids are already tracked for other reasons.
3. **A texture slot**: `int (*set_item_texture)(MtMod *mod, uint64_t uid, const MtImage *image);` if per-item materials already exist — then no geometry at all, but this is the most game-specific of the three.

This is also what turns the mod from key-driven into screen-driven: interact with the TV, watch channel 1, no extra bindings to invent.

## What I would ask for, in order

| # | Addition | Unlocks | Roughly |
|---|---|---|---|
| 1 | `draw_image` with screen + world placement | static screens, HUD-free overlays that respect the world | small |
| 2 | `render_camera` into a mod buffer | a *live* picture on the TV | medium — one extra pass plus a readback, in a layer that already owns NVN |
| 3 | `ItemUsed` event (or `item_transform`) | the TV you walked up to is the screen | small - and a mod can likely own it; the host is needed only if the item data isn't reachable |
| 4 | `load_mesh`: a mesh from a mod's `assets/`, drawn on a villager or a placed item | a model a mod ships, without a new species | large - mesh, skinning and materials in the runtime (see `model-spike.md`) |

Each is appended to `MtHost`, so old hosts answer `MT_ERR_VERSION` and old mods do not notice.

Both 1 and 2 are host work, not mod work: the runtime owns NVN, so the effort is an offscreen target and a readback rather than an API surface. Only 3 (the use event) could live in an extender, and that is the plan to try first - so the real host ask may be just 1 and 2.

Ask 4 is a different question and not part of the TV: it is what "add a Pokémon" actually needs. It still would not make a new *species* - the species tables stay the game's - but it is the only way a model a mod ships could get in at all: the game's assets are id-named blobs in a hash-keyed container, with no names or paths to drop a file over, and the mesh format has no published spec.

## Questions

- Are per-item transforms reachable from a hook through the recomp's own item tables - so a mod can own the use event - or would `ItemUsed` need new game code, making it a host ask?
- Is there an offscreen target already inside the runtime — something one pass could be drawn into and read back from — or would `render_camera` have to build one?
- Is a second world render per second (320×180, ≤10 Hz) acceptable on the mobile hosts, or would you rather have a per-frame budget the host enforces?
- World-space quads with `depth_test` need to know the game's depth buffer; is that a host concern you would rather own than expose?

Thanks — and either way, thanks for `mem_read`/`mem_write` and the mappings: the camera hold exists only because those landed.
