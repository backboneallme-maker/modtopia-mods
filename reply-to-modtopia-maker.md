# Reply to the Modtopia maker — the extender mod

Thanks — the extender-mod route makes sense, and it's less to carry in the host. I
prototyped the skeleton to find out what an extender can actually do before
writing any hooks, and two loader facts shaped it. Worth knowing before you pick
an owner for it.

**1. A mod can only post in its own event namespace.** I had a consumer post
`modtopia_extender:ping` so the extender could re-announce to mods that loaded
later; the loader rejected it — `cctv_feed: a mod's own events are named
"cctv_feed:<name>" (not "modtopia_extender:ping")`. That's the right rule and I'm
not asking to relax it, but it means events are one-way: a library mod cannot be
*asked* for anything. It has to announce. Announcing on the first `FrameStart`
covers every load order, because all mod_init calls finish before frame 1. So the
handshake is "subscribe in mod_init, hear it on frame 1" — no ping, no
request/response.

**2. Linux loads mods with `RTLD_LOCAL`** (`core/src/mt_util.c`), so one mod
cannot resolve another's symbols there at all. A Windows-style `GetProcAddress`
ABI therefore doesn't port; I put the function table *in the event payload*
instead (everything is native code in one process, so a pointer can travel), with
an exported `mtx_get_api` as a Windows-only second route. If you'd rather the ABI
be symbols only, that needs either a "find another mod" call or `RTLD_GLOBAL` —
your call, but the event route works today with no loader change.

**Where it stands:** ABI 1, capabilities `0`, and no entries. I took
`render_camera` back out of the table when it turned out to be host work, rather
than ship a stub that always answers "unavailable" — capabilities are supposed to
mean "this works". What is left is the handshake and the versioning, which is the
part that has to exist whatever the host ends up providing. A harness runs the
real loader with two mods and proves a consumer gets the table; `cctv_feed` logs
`extender: … attached` when the extender is installed and a single "not loaded"
line when it isn't.

**One more thing, and it reverses part of my plan.** I went looking for the
render point before writing hooks, and it isn't where I assumed:

- The 2.0.1 mappings name no renderer at all — camera maths, `Ui::WorldToScreen`,
gameplay, weather. Hooking unnamed code is allowed (`target = "main+0x…"` with an
instruction `word`), so that isn't the blocker.
- `pkp.exe` carries no guest symbol names, and nothing in the install disassembles:
`tools/pokohex` is an asset extractor. Finding a renderer means RE on 235 MB.
- Decisive: **`pkp_rt.dll` is where NVN is implemented** — it has the runtime's
`nvn::nxrt::be::{Device, CommandBuffer, Queue, Program, …}`, `nvnBootstrap`, the
swapchain errors, and `pkp.exe` has `--no-nvn`. Hook points address guest modules
(`main`, `sdk`, `subsdk0`), so a mod can watch the game decide what to draw, but it
cannot intercept submission or bind a framebuffer.

So `render_camera` and `draw_image` both look like **host** capabilities after all,
not extender work: whichever way I come at it, the buffer and the command buffer
belong to the runtime. A mod can still plausibly own the use event (guest gameplay
data, no graphics - no NVN involved), so the host ask narrows to the two graphics
calls, with `ItemUsed` as the fallback if the interaction data turns out not to be
reachable from a hook. The ABI is still worth having for whatever the host exposes.

**What is ready to look at:** `modtopia_extender-0.1.0.pkmod`, sha256
`4f2ed85474486c7bab87948aed3999a3e4599783c0f220616f12aec701ef01ef`, 114,407 bytes;
the notes are in `modtopia_extender/RELEASE-0.1.0.md`. It loads on a stock 0.7 host
(Recompia 0.23.1, Modtopia 0.8.0) and says so in `pkp.log`, and `cctv_feed`
attaches to it over the event route two seconds into the area load. The harness
runs the real loader with two mods in both host shapes, 0 failures. The 0.11
`provide`/`find` route is harness-only — this install is older than a 0.11 host, so
I could not try it against one. Nothing in the package patches the game or carries
an entry, and `python tools/pack.py` reproduces the exact bytes.

One thing the manifest does today that you may want to change: `affects` only
takes `gameplay` or `visual`, so a library that does nothing is declared gameplay
and the 0.8.0 loader reads that as
`Link Play: every player in a session needs these gameplay mods: modtopia_extender@0.1.0`.
A `library` value (no co-op requirement, no hook rebuild) would fit an extender
better than either of the two.

**So which side should own it?** Given the above: if the renderer work is host-side,
then it's yours to size, not mine — small if the runtime already has an offscreen
target, and a real question if it doesn't — and a lot of RE on a 235 MB binary
avoided on my side. At that point the extender is the ABI plus whatever guest-side
entry comes next - the use event, if that path is hookable - and I'd rather not
spend weeks driving NVN from a mod just to find out how it ends. If
there's an offscreen path inside `pkp_rt` already, that's the answer I'm hoping for.

**And which path would you rather review?** Either a PR to the modtopia repo — the
guest-side work plus docs in your tree, where you can shape it — or a mod in the
modlist that I keep owning and you review. I'd start with the PR if you're happy to
have an extender in the repo; the modlist route means the patching lives in a mod
that's mine to break. If there's a preference on one general extender with
capability bits versus a small one per feature, that changes the ABI shape, so tell
me before I add the second capability.
