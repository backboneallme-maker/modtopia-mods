# Modtopia Extender (MTX): attach, and what the ABI promises

Notes for the docs, from building a working skeleton of a "script extender" mod
(the SKSE idea). The header is SDK 0.11, but both mods declare API **0.7** with
 *every* newer call behind `MT_HOST_HAS`, so the same binaries run on a 0.7 host
 (Recompia 0.23.1, Modtopia 0.8.0: the event route) and on a 0.11 one
 (`provide`/`find`). Three
 things about the loader and the runtime
shape it, all discovered by running the thing rather than reading it, and all worth
writing down before anyone builds a second extender.

A reference implementation exists and is small enough to read in one sitting: a
hookless library mod that announces itself, an ABI header with no entries yet, and
a harness that runs the real loader with two mods. It is released as
`modtopia_extender-0.1.0.pkmod` (sha256 `4f2ed854…`), built from a folder laid out
like this repo's root — `core/`, `sdk/`, and `modtopia_extender/` beside them. The
PR would put it at the root as `modtopia_extender/`. Nothing in it patches the
game yet.

## Why an extender at all

The host API stops at the picture as a whole (`color_matrix`, `ui_visible`,
`screenshot`, `notify`, `notify_image`) and at game memory (`mem_read`,
`mem_write`, `call_guest`, hooks). What it has no call for is putting a mod's own
image *into* the world, or rendering a camera into memory.

That cannot be fixed from outside the game by a normal mod, for a structural
reason: **a hook point is declared per mod**, in that mod's own `mod.toml`. A mod
cannot register a hook on behalf of another one, and `hook` looks the point up in
the calling mod's manifest. So the game-side work has to live in the mod that
declares the hooks. An extender is that mod: it owns the hooks, and lends the
result to the rest.

That reasoning covers **guest-side** work only. Graphics is not guest-side: the
NVN device, command buffers and framebuffer belong to the runtime (`pkp_rt.dll`),
and hook points address guest modules (`main`, `sdk`, `subsdk0`), so no number of
hooks lets a mod render into a buffer or draw into the world. Those stay host
capabilities; `render-camera-spike.md` has the evidence, and it is why rendering stays off this ABI altogether.

## Rule 1: a mod may only post in its own event namespace

The loader refuses a post whose event name is another mod's. The exact line, from
a mod that tried:

```
[error] [modtopia] cctv_feed: a mod's own events are named "cctv_feed:<name>" (not "modtopia_extender:ping")
```

The rule is right — it stops one mod spoofing another's events — but it has a
consequence that shapes any extender ABI:

**Events are one-way. A library mod cannot be asked for anything.** There is no
request/response, and no way for a consumer to say "hello, I am here" on the
extender's channel. The extender has to announce, and the announcement has to be
timed so every consumer hears it.

Timing that works, and why:

- Every mod's `mod_init` runs before the first frame, whatever the load order.
- A post made *inside* `mod_init` can be missed by a mod that loads after it.
- So the extender announces on its **first `FrameStart`**: by then every consumer
  has subscribed in its own `mod_init`, and nobody has missed anything.

That removes PING, and with it the whole request/response design. A consumer that
needs to know whether the extender is running just listens; the absence of the
announcement is the answer.

(A consumer *could* post `cctv_feed:want_mtx` and the extender could subscribe to
each consumer's name it knows about — that only works for a fixed, known set of
consumers, so it is not a general mechanism.)

## Rule 2: symbols do not cross mods on Linux

The loader opens a mod's library with:

- Windows: `LoadLibraryExW(path, NULL, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS)`
  (`core/src/mt_util.c`), so `GetProcAddress` on the loaded `mod.dll` works.
- Linux: `dlopen(path, RTLD_NOW | RTLD_LOCAL)` — **`RTLD_LOCAL`**, so
  `dlsym(RTLD_DEFAULT, ...)` in another mod finds nothing of it.

Every platform names the library `mod.dll` / `mod.so` (`mt_loader.c`, by platform
prefix), so a module name is not even unique across mods.

So a portable ABI cannot be "export a struct, resolve it by symbol". SDK 0.11 added
the call this needed: `provide` / `find`. A mod offers a pointer under
`"<its id>:<name>"` and another mod asks for that name when it starts — no symbol,
no event, no timing. The extender hands out a pointer to a **static** table, which
stays valid for the process.

Implemented as:

- `provide(mod, "api", &table)` in the extender's `mod_init`, which the core names
  `modtopia_extender:api`; a consumer calls `find(mod, MTX_PROVIDE_FULL)`.
- `modtopia_extender:ready` carries the same table as
  `MtxReady { size, abi_version, capabilities, const MtxApi *api, const char *version }`,
  posted on the first frame — the fallback where the host's `provide` is NULL, and
  for a consumer whose `mod_init` ran before the extender's.
- `mtx_get_api(uint32_t caller_abi)` is exported as a third route on Windows, and
  returns the same table; a caller should compare, not call twice.

If the repo would rather the ABI be symbol-only, that needs one of:

1. a loader call to find another loaded mod (by id, with `dlsym` on its handle), or
2. `RTLD_GLOBAL` on Linux — which makes every mod's symbols visible to every other
   mod, a wider change than it looks.

Until then, `provide`/`find` is the ABI on 0.11 and later, the event is the ABI
before it, and a symbol route is a per-platform bonus.

## Rule 3: capabilities, not versions

A consumer asks what works, not how new it is:

```c
enum { MTX_CAP_NONE = 0u };   /* the empty set: what this build advertises */
```

Capability bits are added one at a time, each next to the entry it announces, and
only once that entry works — so the table never carries a stub that always answers
"unavailable". ABI 1 advertises `MTX_CAP_NONE` and has no entries: attach, log the
capabilities, call nothing. The first entry to land (a guest-side one, like
`item_use`) brings its own bit and its own failure codes with it.

## What the ABI promises

1. **Append-only.** Fields are added at the end of `MtxApi` and `MtxReady`, never
   removed or reordered. A consumer checks `size` before reading a field newer than
   the ABI it was built against (`MT_HOST_HAS` does the same for `MtHost`).
2. **Major/minor.** `MTX_ABI_VERSION` is `major << 16 | minor`. A different major
   is refused (`mtx_ready_of` returns `NULL`, `mtx_get_api` returns `NULL`); the
   minor is what grew.
3. **Payload lifetime.** What the extender hands out lives as long as the process.
   What a consumer passes *in* is copied before the call returns.
4. **Threads.** Announcements are posted from the game thread, and an entry that
   arrives will be callable only from it: off it, or while a previous call is still
   in flight, it answers `MTX_ERR_STATE`.
5. **Failure is a number, not a crash.** `MTX_ERR_ARG` for bad arguments,
   `MTX_ERR_UNAVAILABLE` for a clear capability bit, `MTX_ERR_STATE` for timing.

## Attaching, in full

`mod.toml`:

```toml
[[dependencies]]
id = "modtopia_extender"
version = ">=0.1.0 <1.0.0"
required = true    # false when the mod should still work without it
```

A whole consumer mod, `mod.c`. It compiles as it stands, against the SDK and
`mtx/mtx.h`. It attaches and reports; there is nothing to call yet, and that is the
honest integration for ABI 1.

```c
/* A consumer of the Modtopia Extender: attach, then use what is there. */
#include <modtopia/modtopia.h>

#include <mtx/mtx.h>

#include <stdint.h>

MT_DECLARE_MOD()

static const MtHost* H = NULL;
static MtMod* M = NULL;
static const MtxApi* g_mtx = NULL; /* set when the announcement arrives */

static int on_mtx_ready(MtMod* mod, const MtEvent* ev, void* user) {
    (void)mod;
    (void)user;
    const MtxReady* r = mtx_ready_of(ev); /* size + ABI-major checks; NULL if not ours */
    if (!r) return MT_EVENT_CONTINUE;
    g_mtx = r->api;
    mt_logf(H, M, MT_LOG_INFO, "extender %s attached, ABI %u.%u, capabilities 0x%x",
            r->version ? r->version : "?", (unsigned)MTX_ABI_MAJOR(r->abi_version),
            (unsigned)MTX_ABI_MINOR(r->abi_version), (unsigned)r->capabilities);
    return MT_EVENT_CONTINUE;
}

MT_EXPORT int mod_init(const MtHost* host, MtMod* mod) {
    H = host;
    M = mod;
    if (!H || !MT_HOST_HAS(H, subscribe) || !H->subscribe) return MT_ERR;
    /* Announcements arrive on the first frame, after this returns: subscribing is
     * all a consumer does to hear one, in either load order. */
    if (H->subscribe(M, MTX_EVENT_READY, MT_PRIORITY_NORMAL, on_mtx_ready, NULL) != MT_OK) return MT_ERR;
    mt_logf(H, M, MT_LOG_INFO, "consumer: waiting for the extender's first-frame announcement");
    return MT_OK;
}
```

Until the announcement arrives `g_mtx` is `NULL`. With no entries in ABI 1 there is
nothing to call yet: the attach, the version check and the logged capabilities are
the whole integration. When an entry lands it appears here as a capability bit plus
a function pointer appended to the table, and the call is gated on the bit — that is
the whole pattern, and there is no handshake to get wrong.

## Reference implementation: what exists, what it proves

| Piece | State |
|---|---|
| Handshake (`provide`/`find`, `:ready` on the first frame where the host has no provide) | working, both modes exercised by the harness |
| `mtx_get_api` symbol route (Windows) | working, returns the same table |
| Entries in the table | none, deliberately. `render_camera` came out of the ABI when the runtime turned out to own NVN (`render-camera-spike.md`); entries are appended when they work, never as stubs |
| Game patches / hook points | none yet — the manifest declares no hooks, so nothing rebuilds |
| Two-mod harness | working: two code mods start, and a consumer gets the table and its capabilities |

Consumer side, as it exists in CCTV Feed: it logs
`extender: Modtopia Extender attached via modtopia_extender:api, ABI 1.0, capabilities 0x0 (none yet: …)`
when the extender is installed (or `via modtopia_extender:ready` on a host whose
`provide` field is NULL - the line says which route), and
`extender: not loaded (no modtopia_extender:api and no modtopia_extender:ready): the feed works without it`
once, about two seconds in, when it is not. That second line is what a consumer
writes when an announcement does not arrive — worth having in the docs as the
pattern.

## What to review in a PR

- Does the extender's manifest declare the hook points it actually needs, and only
  those? A declared point makes the launcher rebuild the game.
- Is every new `MtxApi` field appended, with the header copied to consumers, and
  `capabilities` bumped for the new entry?
- Does the announcement still happen on the first frame (not in `mod_init`), so
  load order stays irrelevant?
- Does anything post outside its own namespace? (The loader will say so.)
- Are the docs updated where a dev would look first: the SDK header's note, and
  this page's attach section.
