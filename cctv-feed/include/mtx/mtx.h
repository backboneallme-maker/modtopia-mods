/* SPDX-License-Identifier: MIT
 *
 * Modtopia Extender (MTX) - the consumer side. ABI 1.
 *
 * This exact file is carried twice: as modtopia_extender/include/mtx/mtx.h, and
 * vendored at cctv-feed/include/mtx/mtx.h so that mod builds on its own. Keep the
 * two identical - cctv-feed/build.sh warns when they drift - because the `size`
 * and ABI-major checks below are what make an older consumer safe rather than
 * wrong, and they can only do that if the copy is the same contract.
 *
 * A "script extender" mod, the SKSE idea: the calls a mod needs that the host API
 * does not have, where those can be built guest-side - a hook point is declared per
 * mod, so the game-side work has to live in one library mod that declares it.
 * Graphics is not in that set: the runtime owns NVN, so rendering into a buffer or
 * drawing into the world stays a host capability (see render-camera-spike.md).
 *
 * Three routes to the same table, in order of preference:
 *   - `provide` / `find` (SDK 0.11): the extender offers it as
 *     `"modtopia_extender:api"`, and a consumer asks in its own mod_init. No
 *     timing at all - the name is namespaced, so it is a lookup, not a handshake.
 *   - the `MTX_EVENT_READY` event, where the host has no `provide`/`find` (the
 *     field is NULL, or it refused the name) and for consumers already running:
 *     posted on the first frame, when every mod's mod_init has run whatever the
 *     load order. The payload may carry a pointer because every mod is native
 *     code in one process.
 *   - `mtx_get_api`, where the platform allows symbols across loaded libraries
 *     (Windows; the loader uses RTLD_LOCAL on Linux, so it does not there).
 *
 * Rules:
 *   1. Fields are only ever added at the end of MtxApi and MtxReady: check `size`
 *      before reading a field newer than the ABI you were built for.
 *   2. Match MTX_ABI_MAJOR; the minor is what grew.
 *   3. Capabilities, not versions, say whether a call does anything. This build has
 *      no entries and advertises MTX_CAP_NONE: each entry is appended with its own
 *      capability bit only once it works, so nothing in this table is ever a stub.
 */
#ifndef MTX_H
#define MTX_H

#include <modtopia/modtopia.h>

#include <stdint.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MTX_ID "modtopia_extender"
#define MTX_VERSION "0.1.0"

/* The exported symbol (Windows): takes the caller's ABI, returns the same table,
   or NULL for a major it does not speak. */
#define MTX_SYMBOL "mtx_get_api"
typedef const struct MtxApi* (*MtxGetApiFn)(uint32_t caller_abi_version);

#define MTX_ABI_VERSION 0x00010000u /* major << 16 | minor */
#define MTX_ABI_MAJOR(v) (((v) >> 16) & 0xffffu)
#define MTX_ABI_MINOR(v) ((v) & 0xffffu)

/* SDK 0.11 and later: the extender provides its table under this name, and a
   consumer asks for the full name in its own mod_init. Nothing is timed. */
#define MTX_PROVIDE "api"                 /* H->provide(M, MTX_PROVIDE, &api) */
#define MTX_PROVIDE_FULL MTX_ID ":api"    /* H->find(M, MTX_PROVIDE_FULL) */

/* Fallback where the host has no `provide`/`find` (its field is NULL): the
   extender posts READY on its first frame. Subscribe in mod_init - every mod's
   mod_init runs before the first frame, so load order does not matter. (There is
   no PING event on purpose: the loader refuses a mod posting another mod's
   namespace - "a mod's own events are named \"<id>:<name>\"" - so a consumer
   cannot post in ours.) */
#define MTX_EVENT_READY MTX_ID ":ready"

/* Results. Entries return these as they arrive; nothing in the table returns one
   yet, and the first entry to land defines what its own failures mean. */
enum {
    MTX_OK = 0,
    MTX_ERR = -1,
    MTX_ERR_STATE = -3,       /* wrong thread, or a call already in flight */
    MTX_ERR_UNAVAILABLE = -4, /* not in this build: the capability bit is clear */
    MTX_ERR_ARG = -5
};

/* Capability bits: what this build can actually do. Bits are added one at a time,
   each with the entry it announces; MTX_CAP_NONE is the empty set and is what
   every build advertises until a capability works. */
enum { MTX_CAP_NONE = 0u };

/* The table. Entries are appended after `capabilities`, each next to a new
   capability bit - none yet, which is why there is nothing after the three fields. */
typedef struct MtxApi {
    uint32_t size;         /* sizeof(MtxApi) as the extender built it */
    uint32_t abi_version;  /* MTX_ABI_VERSION */
    uint32_t capabilities; /* MTX_CAP_* bits that work */
} MtxApi;

/* The payload of MTX_EVENT_READY. `api` is valid for the life of the process. */
typedef struct MtxReady {
    uint32_t size; /* sizeof(MtxReady) as the extender built it */
    uint32_t abi_version;
    uint32_t capabilities;
    const MtxApi* api;
    const char* version; /* the extender's own version, for logs */
} MtxReady;

/* The READY payload out of an event, or NULL for another event, a short payload,
   or an ABI major this header cannot read. Use this rather than casting: it is
   the check that keeps a field added later from being read as garbage. */
static inline const MtxReady* mtx_ready_of(const MtEvent* ev) {
    if (!ev || !ev->name || !ev->data || strcmp(ev->name, MTX_EVENT_READY) != 0) return NULL;
    if (ev->size < sizeof(MtxReady)) return NULL;
    const MtxReady* r = (const MtxReady*)ev->data;
    if (r->size < sizeof(MtxReady) || r->api == NULL) return NULL;
    if (MTX_ABI_MAJOR(r->abi_version) != MTX_ABI_MAJOR(MTX_ABI_VERSION)) return NULL;
    return r;
}

#ifdef __cplusplus
}
#endif
#endif
