# Modtopia Extender (MTX)

A "script extender" for Modtopia, in the SKSE sense: one mod that patches the game
so *other* mods get calls the host API does not have. Modtopia's API stops at the
picture as a whole (`color_matrix`, `ui_visible`, `notify`, `notify_image`); there
is no call that puts a mod's own image into the world, and none that renders a
camera into memory.

Guest-side additions can come from a mod, because a hook point is declared per mod.
**Graphics cannot**: the NVN device, command buffers and framebuffer belong to the
runtime (`pkp_rt.dll`), and hook points address guest modules only (`main`, `sdk`,
`subsdk0`), so rendering into a buffer or drawing into the world stays a host
capability whatever an extender declares. `../render-camera-spike.md` has the
evidence.

**Status: released as 0.1.0, no game patches, no entries.** `RELEASE-0.1.0.md` has
the package (`dist/modtopia_extender-0.1.0.pkmod`, sha256 `4f2ed854…`), what was
verified in the game `pkp.log`, and what was not. The handshake and the
versioning exist so a consumer can be written and tested; `MtxApi` carries its size, ABI and
capabilities (`MTX_CAP_NONE`) and nothing else. `render_camera` was taken out when
the runtime turned out to own NVN, rather than left in as a stub. An entry - the
likely first is `item_use`, because it is guest-side - is appended with its own
capability bit once it works.

## Talking to it

Three routes, same table:

The build is compiled against the SDK 0.11 header but declares API **0.7** with every
newer call behind `MT_HOST_HAS`, so one binary loads on a 0.7 host (Recompia 0.23.1
as shipped, Modtopia 0.8.0 - route 2 only, verified in `pkp.log`) and on a 0.11 host
(route 1 first).

1. **`provide` / `find` (API 0.11 hosts), the one to try first.** The extender calls
   `host->provide(mod, "api", &table)` in its `mod_init`; the core names it
   `"modtopia_extender:api"`, and a consumer asks for that full name in its own
   `mod_init` with `host->find(mod, MTX_PROVIDE_FULL)`. Nothing is timed and no
   frame has to pass - but load order decides whether it is there *yet*, so a
   consumer that finds nothing waits for route 2.
2. **The event, where the host has no `provide`/`find`.** Subscribe to
   `modtopia_extender:ready` in
   `mod_init`; the payload is `MtxReady` and carries `api`. The extender posts it
   on the first frame, after every mod's `mod_init`, so load order does not matter.
   There is no ping: the loader refuses a mod posting another mod's namespace
   (`cctv_feed: a mod's own events are named "cctv_feed:<name>"`).
3. **The symbol, Windows only.** `const MtxApi *mtx_get_api(uint32_t caller_abi)`
   from the loaded `mod.dll` with `GetProcAddress`; compare it with what the other
   routes gave you. A different ABI major returns `NULL`.

Only one of 1 and 2 happens: a host with `provide` gets the table at start-up and
no event is posted, so a consumer never sees the same table twice.

```c
#include <mtx/mtx.h>

static const MtxApi *g_mtx;

static int on_mtx(MtMod *mod, const MtEvent *ev, void *user) {
    const MtxReady *r = mtx_ready_of(ev);        /* checks size and ABI major */
    if (!r) return MT_EVENT_CONTINUE;
    g_mtx = r->api;
    mt_logf(host, mod, MT_LOG_INFO, "extender %s, capabilities 0x%x", r->version, r->capabilities);
    return MT_EVENT_CONTINUE;
}

/* mod_init: */
H->subscribe(M, MTX_EVENT_READY, MT_PRIORITY_NORMAL, on_mtx, NULL);
```

## The ABI rules

- Fields are only added at the end of `MtxApi` and `MtxReady`; check `size` before
  reading a field newer than the ABI you were built for.
- Match `MTX_ABI_MAJOR`; the minor is what grew.
- Ask `capabilities`, never the version, whether a call will do anything.
- The extender copies any image you hand it before returning, so your buffer may
  be reused on the next line.

## Build and test

```sh
sh build.sh            # windows-x64 -> bin/windows-x64/mod.dll, package in stage/
sh harness/run.sh      # loads the built library and attaches a second mod to it
python tools/pack.py   # stage/ -> dist/modtopia_extender-0.1.0.pkmod + sha256
TARGET=linux-x64 sh build.sh
```

`tools/pack.py` writes fixed timestamps and permissions, so the same staged contents
always pack to the same bytes. The sha256 in `RELEASE-0.1.0.md` identifies that
download: a DLL rebuilt in another folder differs in 20 bytes of PE header/debug
fields, so a fresh checkout does not reproduce it exactly. `TARGET=linux-x64` builds the library on a machine with Linux libc headers;
no Linux binary is shipped in 0.1.0 (`mod.toml` lists `windows-x64` only).

`harness/run.sh` is the check that matters for a library mod: it loads the real
built library with `LoadLibrary`, starts it on a stand-in host, and plays a
consumer - subscribe, first frame, see the table, compare the symbol route. It is
not the game: it proves the link and the handshake, not that a capability draws
anything, because none of them do yet.

## Installing alongside a consumer

Copy `stage/windows-x64` to `<game>/mods/modtopia_extender/`, then put
`modtopia_extender` in `mods/modtopia.toml`'s `order` before the mods that use it.
A consumer that cannot run without it should say so in its own `mod.toml`:

```toml
[[dependencies]]
id = "modtopia_extender"
version = ">=0.1.0 <1.0.0"
required = true
```
