/* SPDX-License-Identifier: MIT
 *
 * CCTV Feed - the game side, against the Modtopia SDK (sdk/include/modtopia/
 * modtopia.h, API 0.7). Everything here is a real call: nothing is guessed.
 *
 * How it hangs together:
 *   mod.toml declares one hook point, "camera_update", at the mapped game
 *   function Camera::Update (modtopia/mappings/2.0.1.toml). At that stop the
 *   camera object is in x0; the game reads its eye, target and up floats from
 *   +0x10, +0x20 and +0x30 and rebuilds its view from them. Save those three
 *   vectors as a "camera", put them back every frame while the feed is open, and
 *   the game keeps drawing the world through it - a live view, not a still.
 *
 *   Camera::Update runs for more than one camera a frame (the picture, UI and
 *   preview passes), so the hook only notes the addresses it sees. Once a frame,
 *   at FrameStart, the held camera is checked and, if it is gone or does not look
 *   like a world view, replaced by the best candidate or - when nothing looks like
 *   one - by the frame's first. The pick is logged by address either way.
 *
 *   F9 saves the shot you are standing in as a camera; F7 opens the feed (the HUD
 *   goes, a cold colour matrix goes over the picture); F8 cycles the cameras; F10
 *   drops the one on the screen; F7 again gives your own camera back. Cameras are
 *   kept in a text file in the mod's data folder.
 */
#include <modtopia/modtopia.h>

#include "cctv_feed.h"
#include <mtx/mtx.h>

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

/* The API this build asks a host for. It is compiled against the SDK 0.11 header,
 * but every call newer than 0.7 is behind MT_HOST_HAS (the HAS() macro) and the
 * header guarantees fields are only ever appended, so declaring 0.7 here gives one
 * binary that runs on a 0.7 host (toast readout, event handshake) and on a 0.11
 * host (drawn readout, provide/find). MT_DECLARE_MOD() would declare 0.11 and make
 * the loader refuse it on anything older - which is what Recompia 0.10.3, with
 * Modtopia 0.8.0 / API 0.7, is. */
MT_EXTERN_C MT_EXPORT const uint32_t modtopia_api_version = (uint32_t)(MT_API_VERSION_MAJOR << 16 | 7u);

/* The camera object's layout (modtopia/mappings/2.0.1.toml): eye, target and up
 * are 16 bytes each and the three vectors we own are 12 bytes of each; the
 * projection is at +0x140. */
enum {
    CAM_EYE = 0x10,
    CAM_TARGET = 0x20,
    CAM_UP = 0x30,
    CAM_VEC_BYTES = 12,
    CAM_NEAR = 0x140,
    CAM_FAR = 0x144,
    CAM_FOV = 0x148,
    CAM_ASPECT = 0x14c
};

/* Where the area is in the game manager: GameMgr.stage in the mappings, +0x18. */
enum { GAMEMGR_STAGE = 0x18 };

/* The GameMgr global itself, straight from the 2.0.1 mappings, for when the name
 * does not resolve and main's base is not known either. */
enum { GAMEMGR_GLOBAL = 0x3561710 };

/* Where the area is coming from, so the log can say whether the filter is live. */
enum { AREA_NONE = 0, AREA_NAME, AREA_OFFSET, AREA_BASE, AREA_EVENT };

/* Cameras noted in one frame. The game updates more than eight a frame (the real
 * log showed the old cap of 8 hit every single frame), so leave room; past this,
 * more are ignored rather than growing a list on the game's threads. */
#define MAX_FRAME_CAMS 16

/* A cold, slightly desaturated picture for the "CCTV look" setting: r' = m[0]r +
 * m[1]g + m[2]b + m[3], then the same for g and b (MtHost.color_matrix, sRGB). */
static const float k_cctv_look[12] = {
    0.32f, 0.44f, 0.30f, 0.00f,
    0.32f, 0.46f, 0.32f, 0.00f,
    0.28f, 0.38f, 0.46f, 0.00f,
};

#define HAS(field) (H && MT_HOST_HAS(H, field) && H->field != NULL)

static const MtHost* H = NULL;
static MtMod* M = NULL;

static CctvFeed g_feed;
static uint64_t g_camera = 0;     /* the camera object the feed holds */
static CctvCameraShape g_camera_shape; /* what it looked like when it was picked */
static int g_camera_fallback = 0; /* 1: nothing looked like a world camera, this is the frame's first */
static uint64_t g_seen[MAX_FRAME_CAMS]; /* this frame's cameras, in the order they came */
static int g_seen_count = 0;

static char g_cameras_path[1024];

/* Real seconds, for the REC clock and the channel repeat: neither should run at
 * the frame rate's speed. */
static double now_seconds(void) { return (double)time(NULL); }

static int g_area = 0;          /* GameMgr.stage: the area the player is in, 0 unknown */
static uint64_t g_gamemgr = 0;  /* the address of the GameMgr pointer itself */
static int g_area_source = AREA_NONE; /* how g_gamemgr was found, or the event */
static int g_area_said = -1;    /* the area the log was last told about */

static char g_feed_key[32] = "F7";
static char g_next_key[32] = "F8";
static char g_place_key[32] = "F9";
static char g_delete_key[32] = "F10";
static int g_look_setting = 1;
static int g_dump_setting = 1;

static int g_feed_held = 0, g_next_held = 0, g_place_held = 0, g_delete_held = 0;

/* The Modtopia Extender (../modtopia_extender) when the player has it: the library
 * mod that will carry the render and draw calls this SDK lacks. Nothing in the
 * feed needs it yet; the log line is the whole point for now. */
static const MtxApi* g_mtx = NULL;
static int g_mtx_said = 0;   /* the log has said whether it is there */
static int g_mtx_waited = 0; /* frames counted before saying it is not */

/* One line to the game's log, and for what the player should notice, a short
 * message over the picture too. Plays no part in the feed itself. */
static void say(int level, const char* fmt, ...) {
    char line[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    if (H) H->log(M, level, line);
    if (level >= MT_LOG_WARN && HAS(notify)) H->notify(M, line, 4.0);
}

/* Something the player should see as well as the log: a toast, for events (a save,
 * a switch, the feed closing). The running readout is drawn instead, so the two can
 * be on the picture at the same time. */
static void announce(const char* fmt, ...) {
    char line[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    if (H) H->log(M, MT_LOG_INFO, line);
    if (HAS(notify)) H->notify(M, line, 3.0);
}

/* The readout over the picture: the channel and the feed's own clock, drawn with
 * draw_rect + draw_text (API 0.10). A drawn shape shows once, with the next
 * picture, so the frame handler asks for it again every frame the feed is open;
 * only the clock inside it moves, once a second. A host may have these fields NULL
 * (SDK: "a host may also set a field to NULL when it cannot do that thing"), so
 * without draw_text the readout falls back to the toast. */
#define READOUT_X 48.0f
#define READOUT_Y 998.0f
#define READOUT_SIZE 32.0f
#define READOUT_W 400.0f
#define READOUT_H 52.0f

static void show_readout(double now) {
    char clock[16] = "00:00:00";
    char text[64];
    cctv_timecode(clock, sizeof clock, cctv_rec_seconds(&g_feed, now));
    snprintf(text, sizeof text, "CAM %d/%d   %s", g_feed.current + 1, g_feed.count, clock);
    if (!HAS(draw_text)) {
        /* A toast is not redrawn like a shape, so once a second is enough; asking
         * every frame would also keep wiping any other message the mod sends. */
        static double said_at = -1.0;
        if (now - said_at < 1.0) return;
        said_at = now;
        if (HAS(notify)) H->notify(M, text, 1.5);
        return;
    }
    if (HAS(draw_rect)) H->draw_rect(M, READOUT_X - 16.0f, READOUT_Y - 8.0f, READOUT_W, READOUT_H, 0x000000A0u);
    H->draw_text(M, READOUT_X, READOUT_Y, READOUT_SIZE, 0xE8F4FFFFu, text);
}

/* The GameMgr global, three ways, in order of how much the host has to do: the
 * mapped name, the mapped address, then main's base plus that address. */
static void find_gamemgr(void) {
    if (HAS(resolve) && (g_gamemgr = H->resolve(M, "GameMgr")) != 0) {
        g_area_source = AREA_NAME;
        return;
    }
    if (HAS(resolve) && (g_gamemgr = H->resolve(M, "main+0x3561710")) != 0) {
        g_area_source = AREA_OFFSET;
        return;
    }
    if (HAS(module_base) && H->module_base("main") != 0) {
        g_gamemgr = H->module_base("main") + GAMEMGR_GLOBAL;
        g_area_source = AREA_BASE;
    }
}

static const char* area_source_text(void) {
    switch (g_area_source) {
        case AREA_NAME: return "the GameMgr name";
        case AREA_OFFSET: return "the mapped main+0x3561710";
        case AREA_BASE: return "main's base + 0x3561710";
        case AREA_EVENT: return "the AreaEntered event";
        default: return "nothing yet";
    }
}

/* Say where the area came from when it changes - at start, and on every move
 * between areas. That line is how the filter can be seen to be live. */
static void report_area(void) {
    if (g_area == g_area_said) return;
    g_area_said = g_area;
    if (g_area > 0) say(MT_LOG_INFO, "area filter live: area %d from %s", g_area, area_source_text());
}

/* The area the player is in, from GameMgr.stage (the mappings name the global and
 * the field). 0 when it cannot be read, and then nothing is filtered. */
static void read_area(void) {
    if (!g_gamemgr || !HAS(mem_read)) return;
    uint64_t mgr = 0;
    if (H->mem_read(g_gamemgr, &mgr, sizeof mgr) != MT_OK || !mgr) return;
    uint8_t stage = 0;
    if (H->mem_read(mgr + GAMEMGR_STAGE, &stage, 1) != MT_OK || !stage) return;
    g_area = stage;
    report_area();
}

/* Posted on an area change. The stage read above covers starting in one; this
 * covers walking or flying into another, and it is the fallback when the global
 * cannot be found at all. */
static int on_area_entered(MtMod* mod, const MtEvent* ev, void* user) {
    (void)mod;
    (void)user;
    if (!ev || !ev->data || ev->size < sizeof(MtAreaData)) return MT_EVENT_CONTINUE;
    g_area = ((const MtAreaData*)ev->data)->area;
    if (g_area_source == AREA_NONE) g_area_source = AREA_EVENT; /* the global never answered */
    report_area();
    return MT_EVENT_CONTINUE;
}

/* The extender announcing itself: it posts this on its first frame, and again
 * when we ask, which covers it having started before us. Its capabilities say
 * whether the calls exist yet, so the version is only for the line. */
static void mtx_adopt(const MtxApi* api, uint32_t abi, uint32_t caps, const char* version, const char* how);

static int on_mtx_ready(MtMod* mod, const MtEvent* ev, void* user) {
    (void)mod;
    (void)user;
    const MtxReady* r = mtx_ready_of(ev);
    if (!r) return MT_EVENT_CONTINUE;
    mtx_adopt(r->api, r->abi_version, r->capabilities, r->version, MTX_EVENT_READY);
    return MT_EVENT_CONTINUE;
}

/* The table, whichever way it arrived: `find` at start-up, or the extender's READY
 * event (a host without `provide`, or an extender whose mod_init runs after ours).
 * One line in the log says which, once. */
static void mtx_adopt(const MtxApi* api, uint32_t abi, uint32_t caps, const char* version, const char* how) {
    if (!api || api->size < sizeof(MtxApi)) return;
    if (MTX_ABI_MAJOR(abi) != MTX_ABI_MAJOR(MTX_ABI_VERSION)) return;
    g_mtx = api;
    if (g_mtx_said) return;
    g_mtx_said = 1;
    if (version)
        say(MT_LOG_INFO, "extender: Modtopia Extender %s attached via %s, ABI %u.%u, capabilities 0x%x%s", version, how,
            (unsigned)MTX_ABI_MAJOR(abi), (unsigned)MTX_ABI_MINOR(abi), (unsigned)caps,
            caps ? "" : " (none yet: no capability is implemented)");
    else
        say(MT_LOG_INFO, "extender: Modtopia Extender attached via %s, ABI %u.%u, capabilities 0x%x%s", how,
            (unsigned)MTX_ABI_MAJOR(abi), (unsigned)MTX_ABI_MINOR(abi), (unsigned)caps,
            caps ? "" : " (none yet: no capability is implemented)");
}

static void read_key(const char* name, char* out, size_t n) {
    if (!HAS(config_string)) return;
    const char* s = H->config_string(M, name);
    if (s && *s) snprintf(out, n, "%s", s);
}

static void read_config(void) {
    read_key("feed_key", g_feed_key, sizeof g_feed_key);
    read_key("next_key", g_next_key, sizeof g_next_key);
    read_key("place_key", g_place_key, sizeof g_place_key);
    read_key("delete_key", g_delete_key, sizeof g_delete_key);
    if (HAS(config_bool)) {
        g_look_setting = H->config_bool(M, "cctv_look");
        g_dump_setting = H->config_bool(M, "camera_dump");
    }
}

/* ---------------------------------------------------------------- the camera */

static int cam_read(uint64_t cam, CctvView* v) {
    if (!cam || !HAS(mem_read)) return 0;
    return H->mem_read(cam + CAM_EYE, v->eye, CAM_VEC_BYTES) == MT_OK &&
           H->mem_read(cam + CAM_TARGET, v->target, CAM_VEC_BYTES) == MT_OK &&
           H->mem_read(cam + CAM_UP, v->up, CAM_VEC_BYTES) == MT_OK;
}

static int cam_write(uint64_t cam, const CctvView* v) {
    if (!cam || !HAS(mem_write)) return 0;
    int ok = H->mem_write(cam + CAM_EYE, v->eye, CAM_VEC_BYTES) == MT_OK &&
             H->mem_write(cam + CAM_TARGET, v->target, CAM_VEC_BYTES) == MT_OK &&
             H->mem_write(cam + CAM_UP, v->up, CAM_VEC_BYTES) == MT_OK;
    /* The lens the shot was taken with: a camera saved while zoomed keeps that
     * zoom, and closing the feed puts the player's own lens back (the restore
     * view carries it). fov 0 - a shot from before lenses - leaves it alone. */
    if (v->fov > 0.0f) {
        ok = ok && H->mem_write(cam + CAM_FOV, &v->fov, 4) == MT_OK;
        if (v->aspect > 0.0f) ok = ok && H->mem_write(cam + CAM_ASPECT, &v->aspect, 4) == MT_OK;
    }
    return ok;
}

/* What the camera says about the picture it makes. The projection is four floats
 * in a row (+0x140..+0x14c per the mappings), so it is one read. A camera whose
 * bytes cannot be read comes back all zeroes, which cctv_shape_plausible refuses. */
static void cam_shape(uint64_t cam, CctvCameraShape* s) {
    memset(s, 0, sizeof *s);
    if (!cam || !HAS(mem_read)) return;
    float p[4];
    if (H->mem_read(cam + CAM_NEAR, p, sizeof p) != MT_OK) return;
    s->near_plane = p[0];
    s->far_plane = p[1];
    s->fov = p[2];
    s->aspect = p[3];
}

/* The hook: note the camera, and while the feed is open write the shot back at
 * every stop of the camera it holds, right before the game builds its view from
 * those three vectors. */
static int on_camera_update(MtHookCtx* ctx, void* user) {
    (void)user;
    if (!HAS(reg_get)) return MT_CONTINUE;
    const uint64_t cam = H->reg_get(ctx, MT_REG_X0);
    if (!cam) return MT_CONTINUE;

    int known = 0;
    for (int i = 0; i < g_seen_count; ++i)
        if (g_seen[i] == cam) known = 1;
    if (!known && g_seen_count < MAX_FRAME_CAMS) g_seen[g_seen_count++] = cam;

    if (g_feed.mode == CCTV_FEED && cam == g_camera && H->mem_write) {
        const CctvView* view = cctv_view(&g_feed);
        if (view) cam_write(cam, view);
    }
    return MT_CONTINUE; /* observe: the game carries on unchanged */
}

/* Two cameras draw the same kind of picture when their lens and depth range
 * match: the same pass seen through a second object. A shadow or far-plane camera
 * can share the aspect and the field of view and still steer nothing. */
static int same_picture(const CctvCameraShape* a, const CctvCameraShape* b) {
    return fabsf(a->aspect - b->aspect) < 0.05f &&
           fabsf(a->near_plane - b->near_plane) <= 0.1f * b->near_plane + 0.01f;
}

/* Which camera the feed holds, from the frame that just ended. The camera already
 * held is kept while it is still there and draws the same picture as the frame's
 * pick, so the pick does not flap between cameras; otherwise the pick wins, which
 * is what takes the feed back off a far-plane camera it should never have held.
 * With no plausible camera, the frame's first, flagged as the fallback. */
static void choose_camera(void) {
    if (g_seen_count == 0) return; /* loading, or no camera yet: keep what we have */

    CctvCameraShape shapes[MAX_FRAME_CAMS];
    for (int i = 0; i < g_seen_count; ++i) cam_shape(g_seen[i], &shapes[i]);

    int keep = -1;
    for (int i = 0; i < g_seen_count; ++i)
        if (g_seen[i] == g_camera) keep = i;

    const int best = cctv_pick_camera(shapes, g_seen_count);
    int pick, fallback = 0;
    /* The held camera is kept only while it is still the same kind of camera it was
     * when picked: a game camera object is freed and its address reused by other
     * passes, and holding a reused one means writing the shot into a far-plane
     * camera that draws nothing the player sees. */
    if (keep >= 0 && cctv_shape_plausible(&shapes[keep]) && same_picture(&shapes[keep], &g_camera_shape) &&
        (best < 0 || same_picture(&shapes[keep], &shapes[best])))
        pick = keep;
    else if (best >= 0) pick = best;
    else pick = keep >= 0 ? keep : 0, fallback = 1;

    if (g_seen[pick] != g_camera || fallback != g_camera_fallback) {
        g_camera = g_seen[pick];
        g_camera_shape = shapes[pick];
        g_camera_fallback = fallback;
        say(MT_LOG_INFO, "camera 0x%llx picked (fov %.3f, aspect %.3f, near %.2f, far %.1f) of %d updated this frame%s",
            (unsigned long long)g_camera, (double)shapes[pick].fov, (double)shapes[pick].aspect,
            (double)shapes[pick].near_plane, (double)shapes[pick].far_plane, g_seen_count,
            fallback ? "; nothing here looks like a rendered world view, so this is the fallback pick" : "");
    }
}

/* Every camera of the frame with the numbers the pick is made from: one line a
 * second, and at once when the world comes up, so the first run in the real game
 * says which cameras exist and which of them is the one the world is drawn with.
 * Nothing but log volume depends on it, so the camera_dump setting turns it off. */
static void dump_cameras(void) {
    static int wait = 0; /* frames until the next line */
    if (!g_dump_setting || g_seen_count == 0) {
        wait = 0; /* the next frame with a camera dumps at once */
        return;
    }
    if (wait > 0) {
        --wait;
        return;
    }
    wait = 60;

    char line[2048]; /* 16 cameras of numbers fit; the guard below stops short of the end */
    int used = snprintf(line, sizeof line, "cameras seen this frame (%d):", g_seen_count);
    for (int i = 0; i < g_seen_count && used > 0 && used < (int)sizeof line; ++i) {
        CctvCameraShape s;
        cam_shape(g_seen[i], &s);
        used += snprintf(line + used, sizeof line - (size_t)used, " 0x%llx fov %.3f aspect %.3f near %.2f far %.1f%s",
                         (unsigned long long)g_seen[i], (double)s.fov, (double)s.aspect, (double)s.near_plane,
                         (double)s.far_plane, i + 1 < g_seen_count ? " |" : "");
    }
    if (used > 0) say(MT_LOG_INFO, "%.*s", used < (int)sizeof line ? used : (int)sizeof line - 1, line);
}

/* A camera's eye as text, so the eight slots, the log and cameras.txt all say
 * where a camera stands: one decimal is enough to tell two shots apart. */
static const char* eye_text(const CctvView* v, char* out, size_t n) {
    snprintf(out, n, "%.1f %.1f %.1f", (double)v->eye[0], (double)v->eye[1], (double)v->eye[2]);
    return out;
}

/* ---------------------------------------------------------------- the picture */

static void apply_look(int on) {
    const int look = on && g_look_setting;
    if (HAS(color_matrix)) H->color_matrix(M, look ? k_cctv_look : NULL);
    if (HAS(ui_visible)) H->ui_visible(M, look ? 0 : 1);
}

/* ---------------------------------------------------------------- the feed */

/* 1 when the file now matches memory; 0 when there is nowhere to write, and the
 * change stands for this session. */
static int save_cameras(void) {
    return g_cameras_path[0] && cctv_save(&g_feed, g_cameras_path) == 0;
}

static void place_camera(void) {
    CctvView shot;
    if (!g_camera || !cam_read(g_camera, &shot)) {
        say(MT_LOG_WARN, "no camera picked yet: wait until you are in the world");
        return;
    }
    CctvCameraShape lens;
    cam_shape(g_camera, &lens);
    if (cctv_shape_plausible(&lens)) {
        shot.fov = lens.fov;
        shot.aspect = lens.aspect;
    } /* else 0: the shot keeps whatever lens the game has, as it always did */
    shot.area = g_area; /* which area it plays in: F8 only cycles this one's */
    const int index = cctv_add_view(&g_feed, &shot);
    if (index < 0) {
        say(MT_LOG_WARN, "all %d camera slots are taken", CCTV_MAX_VIEWS);
        return;
    }
    char where[64];
    if (!save_cameras())
        say(MT_LOG_WARN, "camera %d at %s saved for this session only (no writable data folder)", index + 1,
            eye_text(&shot, where, sizeof where));
    else
        say(MT_LOG_INFO, "camera %d saved at %s in area %d from camera 0x%llx%s", index + 1,
            eye_text(&shot, where, sizeof where), g_area, (unsigned long long)g_camera,
            shot.fov > 0.0f ? " with its lens" : " without a lens");
    announce("CAM %d/%d saved", index + 1, g_feed.count);
}

static void open_feed(void) {
    CctvView player_view;
    CctvView* pv = NULL;
    if (g_camera && cam_read(g_camera, &player_view)) {
        CctvCameraShape lens;
        cam_shape(g_camera, &lens);
        player_view.fov = lens.fov; /* the lens to put back when the feed closes */
        player_view.aspect = lens.aspect;
        pv = &player_view;
    }
    if (!cctv_open(&g_feed, pv, now_seconds())) {
        say(MT_LOG_WARN, "no camera saved yet: press %s to save the shot you are in", g_place_key);
        return;
    }
    apply_look(1);
    char where[64];
    say(MT_LOG_INFO, "live feed on camera 0x%llx, %d of %d at %s in area %d", (unsigned long long)g_camera,
        g_feed.current + 1, g_feed.count, eye_text(cctv_view(&g_feed), where, sizeof where), g_area);
    show_readout(now_seconds()); /* and the frame handler draws it from here on */
}

static void close_feed(void) {
    char code[16] = "00:00:00";
    cctv_timecode(code, sizeof code, cctv_rec_seconds(&g_feed, now_seconds()));
    CctvView back;
    const int restore = cctv_close(&g_feed, &back);
    if (restore) cam_write(g_camera, &back);
    apply_look(0);
    say(MT_LOG_INFO, "feed closed after %s", code);
    announce("feed off");
}

/* Drop the camera on the screen. The slots are few and a saved shot is easy to
 * get wrong, so the way out of a full list is a key rather than a file: deleting
 * the last one closes the feed. */
static void delete_current_camera(void) {
    if (g_feed.count <= 0) return;
    const int removed = g_feed.current + 1;
    char where[64];
    eye_text(&g_feed.views[g_feed.current], where, sizeof where);
    if (cctv_remove_view(&g_feed, g_feed.current) < 0) return;
    if (!save_cameras())
        say(MT_LOG_WARN, "camera %d at %s deleted for this session only (no writable data folder)", removed, where);
    else
        say(MT_LOG_INFO, "camera %d deleted (was at %s)", removed, where);
    if (g_feed.count == 0) {
        close_feed();
        say(MT_LOG_INFO, "no cameras left: the feed closed");
    } else {
        char now[64];
        say(MT_LOG_INFO, "watching camera %d of %d at %s", g_feed.current + 1, g_feed.count,
            eye_text(&g_feed.views[g_feed.current], now, sizeof now));
        announce("CAM %d removed (%d left)", removed, g_feed.count);
    }
}

/* Drop the most recently saved camera, with the feed off: F9 then F10 undoes a
 * save, so a list can be pruned without opening the feed to watch each one. */
static void delete_last_camera(void) {
    if (g_feed.count <= 0) {
        announce("no cameras saved yet");
        return;
    }
    const int removed = g_feed.count;
    cctv_remove_view(&g_feed, g_feed.count - 1);
    if (!save_cameras())
        say(MT_LOG_WARN, "camera %d deleted for this session only (no writable data folder)", removed);
    else
        say(MT_LOG_INFO, "camera %d deleted (the last one saved)", removed);
    announce(g_feed.count == 0 ? "no cameras left" : "CAM %d removed (%d left)", removed, g_feed.count);
}

/* A key going down, once: the host reports whether it is held. */
static int pressed(const char* key, int* held) {
    const int down = (HAS(key_down) && *key) ? H->key_down(M, key) : 0;
    const int once = down && !*held;
    *held = down;
    return once;
}

/* ---------------------------------------------------------------- the frame */

static int on_frame(MtMod* mod, const MtEvent* ev, void* user) {
    (void)mod;
    (void)ev;
    (void)user;
    read_area();
    choose_camera(); /* from the frame that just ended */
    dump_cameras(); /* one line a second while cameras are being updated */
    g_seen_count = 0;

    /* One line, once, on whether the extender is in the mod list: reading
     * pkp.log then answers "did it load?" without opening a second file. */
    if (!g_mtx_said && ++g_mtx_waited == 120)
        say(MT_LOG_INFO, "extender: not loaded (no %s and no %s): the feed works without it", MTX_PROVIDE_FULL,
            MTX_EVENT_READY);

    const int feed = pressed(g_feed_key, &g_feed_held);
    if (feed) {
        if (g_feed.mode == CCTV_FEED) close_feed();
        else open_feed();
    }
    const int next = pressed(g_next_key, &g_next_held);
    const int place = pressed(g_place_key, &g_place_held);
    const int del = pressed(g_delete_key, &g_delete_held);

    if (g_feed.mode == CCTV_FEED) {
        if (del) delete_current_camera(); /* may close the feed: deleting the last camera */
        if (next && g_feed.mode == CCTV_FEED) {
            const int i = cctv_next_in_area(&g_feed, g_area);
            if (i >= 0 && g_area > 0 && g_feed.views[i].area != 0 && g_feed.views[i].area != g_area)
                announce("no cameras in this area");
            else if (i >= 0) {
                char where[64];
                say(MT_LOG_INFO, "camera %d of %d at %s", i + 1, g_feed.count,
                    eye_text(&g_feed.views[i], where, sizeof where));
                /* No toast: the drawn readout already says CAM n/m. */
            }
        }
    } else {
        if (del) delete_last_camera();
        if (place) place_camera();
    }

    /* The readout, every frame the feed is open: a drawn shape shows once, with
     * the next picture, so it has to be asked for again each frame. The clock on
     * it still moves in real seconds. */
    if (g_feed.mode == CCTV_FEED) show_readout(now_seconds());
    return MT_EVENT_CONTINUE;
}

static void on_config_changed(MtMod* mod, const char* key, void* user) {
    (void)mod;
    (void)user;
    read_config();
    if (key && !strcmp(key, "cctv_look") && g_feed.mode == CCTV_FEED) apply_look(1);
}

/* ---------------------------------------------------------------- entry */

MT_EXPORT int mod_init(const MtHost* host, MtMod* mod) {
    H = host;
    M = mod;
    cctv_init(&g_feed);
    g_seen_count = 0;
    g_camera = 0;
    g_camera_fallback = 0;

    if (!H) return MT_ERR;
    if (!HAS(hook) || !HAS(reg_get) || !HAS(mem_read) || !HAS(mem_write)) {
        say(MT_LOG_ERROR, "this host has no hooks or game memory: nothing can be held");
        return MT_ERR;
    }

    const char* dir = HAS(data_dir) ? H->data_dir(M) : NULL;
    if (!dir || !*dir) dir = HAS(mod_dir) ? H->mod_dir(M) : NULL;
    if (dir && *dir) snprintf(g_cameras_path, sizeof g_cameras_path, "%s/cameras.txt", dir);
    else g_cameras_path[0] = '\0';

    read_config();

    const int hooked = H->hook(M, "camera_update", on_camera_update, NULL);
    if (hooked != MT_OK) {
        say(MT_LOG_ERROR, "the hook point camera_update is not in this game build: press Set up again in the launcher once");
        return hooked;
    }
    if (HAS(subscribe)) H->subscribe(M, "FrameStart", MT_PRIORITY_NORMAL, on_frame, NULL);
    if (HAS(subscribe)) H->subscribe(M, "AreaEntered", MT_PRIORITY_NORMAL, on_area_entered, NULL);
    /* It announces on the first frame, which is after every mod's mod_init, so
     * this hears it whichever order the two mods load in. */
    /* SDK 0.11: ask for the extender's provided table in our own mod_init. It is a
     * namespaced lookup, so it works whatever the load order, and the event below
     * stays for hosts (and extender builds) that only have the announcement. */
    if (HAS(find)) {
        const MtxApi* provided = (const MtxApi*)H->find(M, MTX_PROVIDE_FULL);
        if (provided) mtx_adopt(provided, provided->abi_version, provided->capabilities, NULL, MTX_PROVIDE_FULL);
    }
    if (HAS(subscribe)) H->subscribe(M, MTX_EVENT_READY, MT_PRIORITY_NORMAL, on_mtx_ready, NULL);
    if (HAS(on_config_changed)) H->on_config_changed(M, on_config_changed, NULL);
    /* The GameMgr global, three ways: the mapped name, the mapped address, then
     * main's base plus that address. Any of them may be the one a host can answer. */
    find_gamemgr();
    if (g_area_source == AREA_NONE)
        say(MT_LOG_INFO, "area filter: no GameMgr global (the name, main+0x3561710 and main's base all failed); every camera is listed until the game posts an area change");
    else
        say(MT_LOG_INFO, "area filter: GameMgr at 0x%llx from %s", (unsigned long long)g_gamemgr,
            area_source_text());

    if (g_cameras_path[0] && cctv_load(&g_feed, g_cameras_path) < 0)
        g_feed.count = 0; /* no file yet is a normal first start */

    say(MT_LOG_INFO,
        "CCTV Feed 0.1.0 on %s, game %s: %d camera(s) saved; %s = feed, %s = next, %s = save a camera, %s = delete",
        H->host_name ? H->host_name : "?", H->game_version ? H->game_version : "?", g_feed.count, g_feed_key, g_next_key,
        g_place_key, g_delete_key);
    return MT_OK;
}
