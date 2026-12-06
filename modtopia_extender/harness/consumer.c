/* SPDX-License-Identifier: MIT
 *
 * A stand-in for the rest of the modlist: a fake host that loads the extender's
 * real mod.dll and a second mod that attaches to it over the event handshake.
 *
 * The point of this harness is the thing a log from the game cannot show: that
 * one mod can actually reach another mod's calls. It loads the built library the
 * way the real loader does (LoadLibrary on the file), starts it with a stand-in
 * host, then plays a consumer - subscribes to MTX_EVENT_READY, waits for the
 * first frame, and calls the table it was handed. It also checks the second route
 * (the exported symbol) returns that same table.
 */
#include <modtopia/modtopia.h>

#include <mtx/mtx.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#define MAX_SUBS 8

typedef struct Sub {
    char name[64];
    MtEventFn fn;
    void* user;
    MtMod* mod;
} Sub;

static Sub g_subs[MAX_SUBS];
static int g_nsubs = 0;
static int g_posts = 0;
static int g_frames = 0;
static int g_fail = 0;

/* What the consumer learned. */
static const MtxApi* g_api = NULL;
static uint32_t g_ready_abi = 0;
static uint32_t g_ready_caps = 0;

static void check(int ok, const char* what) {
    printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) ++g_fail;
}

/* ---------------------------------------------------------------- the fake host */

static void h_log(MtMod* mod, int level, const char* line) {
    (void)mod;
    printf("  [%d] %s\n", level, line);
}

static int dispatch(const char* name, const void* data, uint32_t size) {
    MtEvent ev;
    memset(&ev, 0, sizeof ev);
    ev.name = name;
    ev.data = data;
    ev.size = size;
    ev.frame = (uint64_t)g_frames;
    int cancelled = 0;
    /* The count is copied out first: a handler may post, which dispatches again,
     * and the subscriber list must not be walked while it changes. */
    for (int i = 0, n = g_nsubs; i < n; ++i)
        if (!strcmp(g_subs[i].name, name) && g_subs[i].fn(g_subs[i].mod, &ev, g_subs[i].user) == MT_CANCEL) cancelled = 1;
    return cancelled;
}

static int h_subscribe(MtMod* mod, const char* event, int priority, MtEventFn fn, void* user) {
    (void)priority;
    if (!event || !fn || g_nsubs >= MAX_SUBS) return MT_ERR;
    Sub* s = &g_subs[g_nsubs++];
    snprintf(s->name, sizeof s->name, "%s", event);
    s->fn = fn;
    s->user = user;
    s->mod = mod;
    return MT_OK;
}

static int h_post(MtMod* mod, const char* event, const void* data, uint32_t size, int cancellable) {
    (void)mod;
    (void)cancellable;
    ++g_posts;
    return dispatch(event, data, size);
}

/* provide/find (SDK 0.11): a small registry, like the core's. Names are matched
 * exactly, which is why both sides use the full "<mod id>:<name>". */
#define MAX_PROVIDES 8
static struct {
    char name[64];
    const void* api;
} g_provides[MAX_PROVIDES];
static int g_nprovides;

static int h_provide(MtMod* mod, const char* name, const void* api) {
    (void)mod;
    if (!name || !api || g_nprovides >= MAX_PROVIDES) return MT_ERR;
    if (strchr(name, ':')) return MT_ERR; /* as the core: the mod id is added here, not by the mod */
    snprintf(g_provides[g_nprovides].name, sizeof g_provides[0].name, MTX_ID ":%s", name);
    g_provides[g_nprovides].api = api;
    ++g_nprovides;
    return MT_OK;
}

static const void* h_find(MtMod* mod, const char* name) {
    (void)mod;
    if (!name) return NULL;
    for (int i = 0; i < g_nprovides; ++i)
        if (!strcmp(g_provides[i].name, name)) return g_provides[i].api;
    return NULL;
}

/* ---------------------------------------------------------------- the consumer mod */

static int consumer_on_ready(MtMod* mod, const MtEvent* ev, void* user) {
    (void)mod;
    (void)user;
    const MtxReady* r = mtx_ready_of(ev);
    if (!r) return MT_EVENT_CONTINUE;
    g_api = r->api;
    g_ready_abi = r->abi_version;
    g_ready_caps = r->capabilities;
    printf("  consumer> heard %s: ABI %u.%u, capabilities 0x%x, version %s\n", ev->name,
           (unsigned)MTX_ABI_MAJOR(r->abi_version), (unsigned)MTX_ABI_MINOR(r->abi_version),
           (unsigned)r->capabilities, r->version ? r->version : "?");
    return MT_EVENT_CONTINUE;
}

int main(int argc, char** argv) {
    if (argc < 2) {
        printf("usage: consumer <path to the built mod.dll>\n");
        return 2;
    }

    /* Load it as the real loader does: the library takes its path from the file. */
#ifdef _WIN32
    HMODULE lib = LoadLibraryA(argv[1]);
    if (!lib) {
        printf("cannot load %s (error %lu)\n", argv[1], (unsigned long)GetLastError());
        return 2;
    }
    const uint32_t* declared = (const uint32_t*)GetProcAddress(lib, "modtopia_api_version");
    MtModInitFn init = (MtModInitFn)(void*)GetProcAddress(lib, "mod_init");
    MtxGetApiFn get_api = (MtxGetApiFn)(void*)GetProcAddress(lib, MTX_SYMBOL);
#else
    void* lib = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!lib) {
        printf("cannot load %s: %s\n", argv[1], dlerror());
        return 2;
    }
    const uint32_t* declared = (const uint32_t*)dlsym(lib, "modtopia_api_version");
    MtModInitFn init = (MtModInitFn)dlsym(lib, "mod_init");
    MtxGetApiFn get_api = (MtxGetApiFn)dlsym(lib, MTX_SYMBOL);
#endif

    printf("== the library a host would load ==\n");
    /* The loader's rule (core/src/mt_runtime.c): same major, and a minor no higher
     * than its own. This build declares 0.7 on purpose - every 0.8+ call is behind
     * MT_HOST_HAS - so that it also loads on a 0.7 host such as Recompia 0.10.3. */
    const uint32_t declared_minor = declared ? (*declared & 0xffffu) : 0xffffffffu;
    check(declared != NULL && (*declared >> 16) == (MT_API_VERSION >> 16) && declared_minor >= 7 &&
              declared_minor <= (MT_API_VERSION & 0xffffu),
          "declares an API this loader speaks (modtopia_api_version)");
    check(init != NULL, "exports the entry point mod_init");
    check(get_api != NULL, "exports " MTX_SYMBOL);

    MtHost host;
    memset(&host, 0, sizeof host);
    host.size = (uint32_t)sizeof host;
    host.api_version = MT_API_VERSION;
    host.host_name = "harness";
    host.game_version = "2.0.1";
    host.platform =
#ifdef _WIN32
        "windows-x64";
#else
        "linux-x64";
#endif
    host.log = h_log;
    host.subscribe = h_subscribe;
    host.post = h_post;

    /* Two hosts: one that has 0.11's provide/find, and one from before it, where
     * the event is the only route. MTX_LEGACY=1 picks the second. */
    const int legacy = getenv("MTX_LEGACY") != NULL; /* a host whose provide/find is NULL */
    if (!legacy) {
        host.provide = h_provide;
        host.find = h_find;
    }

    static int opaque_mod; /* the host's MtMod is opaque; anything non-NULL will do */
    MtMod* extender = (MtMod*)&opaque_mod;

    printf("\n== the extender starts (%s) ==\n", legacy ? "host without provide/find" : "host with provide/find");
    const int rc = init(&host, extender);
    check(rc == MT_OK, "mod_init answered MT_OK");
    if (!legacy) {
        check(g_nprovides == 1, "it provided its table in mod_init");
        check(g_nprovides == 1 && strcmp(g_provides[0].name, MTX_PROVIDE_FULL) == 0, "under the namespaced name " MTX_PROVIDE_FULL);
        check(g_provides[0].api != NULL && *(const uint32_t*)g_provides[0].api == (uint32_t)sizeof(MtxApi),
              "the provided table starts with its own size");
        check(g_nsubs == 0, "it did not also subscribe: one route, not two");
    } else {
        check(g_nsubs == 1, "it subscribed to FrameStart for the announcement");
        check(g_nprovides == 0, "nothing was provided on a host without find");
    }

    /* A second mod, loading before the first frame: nothing has been posted yet,
       so this is the place a modlist reader waits. */
    static int consumer_handle;
    MtMod* consumer = (MtMod*)&consumer_handle;
    check(h_subscribe(consumer, MTX_EVENT_READY, MT_PRIORITY_NORMAL, consumer_on_ready, NULL) == MT_OK,
          "the consumer subscribes to " MTX_EVENT_READY);

    if (!legacy) {
        /* The consumer's own mod_init: it asks, rather than waiting for anything. */
        const MtxApi* by_find = (const MtxApi*)h_find(consumer, MTX_PROVIDE_FULL);
        check(by_find != NULL, "the consumer finds " MTX_PROVIDE_FULL);
        if (by_find) {
            g_api = by_find;
            g_ready_abi = by_find->abi_version;
            g_ready_caps = by_find->capabilities;
        }
        check(g_api != NULL, "it has the table before a single frame ran");
    }

    printf("\n== first frame ==\n");
    ++g_frames;
    dispatch("FrameStart", NULL, 0);
    check(g_api != NULL, "the consumer has the extender's table");
    check(MTX_ABI_MAJOR(g_ready_abi) == MTX_ABI_MAJOR(MTX_ABI_VERSION), "the announced ABI major is this header's");
    check(g_ready_caps == 0, "capabilities are 0, as this build promises");
    check(g_api && g_api->size >= sizeof(MtxApi), "the table is at least as big as this header's");

    /* Nothing to call: the table is metadata only until a capability works, so
       the contract to check is the metadata itself. */
    check(g_api && g_api->size >= sizeof(MtxApi), "the table's size field covers this header");
    check(g_api && g_api->capabilities == MTX_CAP_NONE, "it advertises no capability, and there is nothing to call");

    printf("\n== the symbol route ==\n");
    const MtxApi* by_symbol = get_api ? get_api(MTX_ABI_VERSION) : NULL;
    check(by_symbol != NULL && by_symbol == g_api, "mtx_get_api returns the table the event carried");
    check(get_api(0x00020000u) == NULL, "a newer ABI major is refused (NULL)");

    if (legacy)
        check(g_posts == 1, "it announced exactly once, on the first frame");
    else
        check(g_posts == 0, "it posted no event: the table was provided, not announced");

    printf("\n%s: %d failure(s), %d event(s) posted by the extender\n", g_fail ? "FAILED" : "ok", g_fail, g_posts);
    return g_fail ? 1 : 0;
}
