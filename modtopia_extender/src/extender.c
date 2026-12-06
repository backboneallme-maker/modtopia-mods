/* SPDX-License-Identifier: MIT
 *
 * Modtopia Extender - the mod itself, against the Modtopia SDK
 * (sdk/include/modtopia/modtopia.h, API 0.11).
 *
 * This build is the ABI and the handshake, no patches and no entries: it starts,
 * says what it is, and answers other mods. There is deliberately nothing in the
 * table - render_camera came out of it once it turned out the runtime owns NVN and
 * a mod cannot render into a buffer at all (see ../render-camera-spike.md).
 * Advertising a call that can only answer "unavailable" was worse than having no
 * call: capabilities are meant to mean "this works".
 *
 * Handshake, in order: it is compiled against the SDK 0.11 header but declares API
 * 0.7 (see modtopia_api_version below), so a 0.11 host gets `provide`/`find` and
 * the table is offered as "modtopia_extender:api" in mod_init - no frame, no
 * load-order window. A 0.7 host (Recompia 0.10.3 / Modtopia 0.8.0) has no
 * `provide` field at all, so the same table is also posted as MTX_EVENT_READY on
 * the first frame: every mod's mod_init runs before that, so the post reaches all
 * of them whatever the order. Only one of the two happens, so there is never a
 * duplicate announcement.
 */
#include <modtopia/modtopia.h>

#include "mtx/mtx.h"

/* API 0.7, not MT_API_VERSION: the 0.11 calls below are behind MT_HOST_HAS, and a
 * declared 0.11 makes the loader refuse this on a 0.7 host. See cctv-feed's
 * mod.c for the same declaration and the full reasoning. */
MT_EXTERN_C MT_EXPORT const uint32_t modtopia_api_version = (uint32_t)(MT_API_VERSION_MAJOR << 16 | 7u);

#define HAS(field) (H && MT_HOST_HAS(H, field) && H->field != NULL)

static const MtHost* H = NULL;
static MtMod* M = NULL;

static int g_announced = 0;

/* Static, so the pointer in READY stays valid for the life of the process, and
 * appended to only. No entries: see the file comment. */
static MtxApi g_api = {
    (uint32_t)sizeof(MtxApi),
    MTX_ABI_VERSION,
    (uint32_t)MTX_CAP_NONE,
};

static MtxReady g_ready = {
    (uint32_t)sizeof(MtxReady),
    MTX_ABI_VERSION,
    (uint32_t)MTX_CAP_NONE,
    &g_api,
    MTX_VERSION,
};

/* The fallback announcement, for a host whose `provide` is NULL. The payload
 * points at statics, so a handler may keep what it was handed. */
static void announce(void) {
    const int rc = H->post(M, MTX_EVENT_READY, &g_ready, (uint32_t)sizeof g_ready, 0);
    if (g_announced) return;
    g_announced = 1;
    mt_logf(H, M, MT_LOG_INFO,
            "MTX %s: ABI %u.%u, capabilities 0x%x (no entries yet), announced on %s (%d) because this host takes no provided name",
            MTX_VERSION, (unsigned)MTX_ABI_MAJOR(MTX_ABI_VERSION), (unsigned)MTX_ABI_MINOR(MTX_ABI_VERSION),
            (unsigned)g_api.capabilities, MTX_EVENT_READY, rc);
}

/* The first frame is the moment every mod is guaranteed to be running. */
static int on_frame(MtMod* mod, const MtEvent* ev, void* user) {
    (void)mod;
    (void)ev;
    (void)user;
    if (!g_announced) announce();
    return MT_EVENT_CONTINUE;
}

/* The second route to the same table, for platforms that allow symbols across
 * loaded libraries (Windows). A consumer that has the pointer from the event
 * should compare, not call twice. */
MT_EXPORT const MtxApi* mtx_get_api(uint32_t caller_abi_version) {
    if (MTX_ABI_MAJOR(caller_abi_version) != MTX_ABI_MAJOR(MTX_ABI_VERSION)) return NULL;
    return &g_api;
}

MT_EXPORT int mod_init(const MtHost* host, MtMod* mod) {
    H = host;
    M = mod;
    g_announced = 0;

    if (!H) return MT_ERR;

    /* SDK 0.11 first: a provided name is a lookup the consumer does in its own
     * mod_init, so nothing is timed and no frame has to pass. */
    if (HAS(provide) && H->provide(M, MTX_PROVIDE, &g_api) == MT_OK) {
        mt_logf(H, M, MT_LOG_INFO, "MTX %s on %s, game %s: ABI %u.%u, no entries, provided as %s", MTX_VERSION,
                H->host_name ? H->host_name : "?", H->game_version ? H->game_version : "?",
                (unsigned)MTX_ABI_MAJOR(MTX_ABI_VERSION), (unsigned)MTX_ABI_MINOR(MTX_ABI_VERSION),
                MTX_PROVIDE_FULL);
        return MT_OK;
    }

    /* No provide on this host: the event is the route. */
    if (!HAS(post) || !HAS(subscribe)) {
        mt_logf(H, M, MT_LOG_ERROR, "this host has neither provide/find nor events: other mods could not reach the extender");
        return MT_ERR;
    }

    const int frame = H->subscribe(M, "FrameStart", MT_PRIORITY_NORMAL, on_frame, NULL);
    if (frame != MT_OK) {
        mt_logf(H, M, MT_LOG_ERROR, "could not subscribe to FrameStart (%d), so nothing would hear the announcement", frame);
        return frame;
    }

    mt_logf(H, M, MT_LOG_INFO, "MTX %s on %s, game %s: ABI %u.%u, no entries, event %s (no provide on this host)",
            MTX_VERSION, H->host_name ? H->host_name : "?", H->game_version ? H->game_version : "?",
            (unsigned)MTX_ABI_MAJOR(MTX_ABI_VERSION), (unsigned)MTX_ABI_MINOR(MTX_ABI_VERSION), MTX_EVENT_READY);
    return MT_OK;
}
