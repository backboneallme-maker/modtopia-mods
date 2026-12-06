/* SPDX-License-Identifier: MIT
 *
 * A local harness for CCTV Feed: the REAL Modtopia loader core (mt_loader_*,
 * mt_hook_dispatch, the real mod.toml parser, the real hook plan) driving our
 * mod.dll against a FAKE game - a little guest memory, a register file, a module
 * base and three cameras.
 *
 * It answers the questions the game would otherwise answer only after a Set up
 * again: does mod_init run, is the hook point resolved from its mapped name and
 * accepted, which camera gets picked (and does the fallback kick in when none
 * looks like a world view), does the write-back actually land in the camera's
 * eye/target/up, and does closing the feed put the player's camera back.
 *
 * Usage: harness <workdir> <mappings-dir> [camera-update-offset]
 *   <workdir>      holds mods/ (with the built mod copied in), config/, cache/, save/
 *   <mappings-dir> the game's modtopia/mappings folder (2.0.1.toml)
 *   EXPECT_EXTENDER=1 in the environment when mods/ also holds the Modtopia
 *   Extender: then two code mods start and the feed must report it attached.
 *   Without it, one mod starts and the feed must say the extender is not there.
 *   harness/run.sh runs both ways.
 */
#include <modtopia/modtopia_host.h>

#include <math.h>
#include <time.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* No draw calls in a core older than 0.10, so there the readout is the toast the
 * mod falls back to. The harness is compiled against the pinned core's own
 * headers, so this follows whichever core run.sh fetched: assert the shape that
 * host really has instead of assuming the newest one. */
#if MT_API_VERSION_MINOR >= 10
#define HARNESS_HAS_DRAW 1
#else
#define HARNESS_HAS_DRAW 0
#endif

/* ---------------------------------------------------------------- the fake game */

#define MAIN_BASE 0x7100000000ull
#define ARENA_BASE 0x10000000ull
#define ARENA_SIZE 0x4000

#define CAM_UI (ARENA_BASE + 0x1000)
#define CAM_WORLD (ARENA_BASE + 0x2000)
#define CAM_PREVIEW (ARENA_BASE + 0x3000)

/* The GameMgr global at the address the 2.0.1 mappings give (main+0x3561710): a
 * pointer to a fake manager whose byte at +0x18 is the area. */
#define GAMEMGR_GLOBAL (MAIN_BASE + 0x3561710ull)
#define GAMEMGR_OBJ (ARENA_BASE + 0x200)

enum { CAM_EYE = 0x10, CAM_TARGET = 0x20, CAM_UP = 0x30, CAM_NEAR = 0x140, CAM_FAR = 0x144, CAM_FOV = 0x148, CAM_ASPECT = 0x14c };

static uint8_t g_mem[ARENA_SIZE];
static uint64_t g_site;      /* where the plan put the camera_update stop */
static uint32_t g_site_word; /* the instruction the plan expects there */
static char g_key[16];       /* the key held this frame */
static int g_failures;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (cond) {                                                              \
            printf("  PASS  %s\n", #cond);                                       \
        } else {                                                                 \
            printf("  FAIL  %s\n", #cond);                                       \
            ++g_failures;                                                        \
        }                                                                        \
    } while (0)

static uint8_t* at(uint64_t addr) { return g_mem + (addr - ARENA_BASE); }

static void put_f32(uint64_t addr, float v) { memcpy(at(addr), &v, 4); }

/* Move the fake player to another area (GameMgr.stage). */
static void set_area(int area) { g_mem[(GAMEMGR_OBJ - ARENA_BASE) + 0x18] = (uint8_t)area; }
static float get_f32(uint64_t addr) {
    float v = 0;
    memcpy(&v, at(addr), 4);
    return v;
}

static void set_cam(uint64_t cam, float fov, float aspect, float near_plane, float far_plane, float ex, float ey, float ez,
                    float tx, float ty, float tz) {
    const float eye[3] = {ex, ey, ez}, target[3] = {tx, ty, tz}, up[3] = {0.0f, 1.0f, 0.0f};
    memcpy(at(cam + CAM_EYE), eye, sizeof eye);
    memcpy(at(cam + CAM_TARGET), target, sizeof target);
    memcpy(at(cam + CAM_UP), up, sizeof up);
    put_f32(cam + CAM_NEAR, near_plane);
    put_f32(cam + CAM_FAR, far_plane);
    put_f32(cam + CAM_FOV, fov);
    put_f32(cam + CAM_ASPECT, aspect);
}

/* ---------------------------------------------------------------- the backend */

/* The last camera the mod said it picked, read back out of its own log line, so
 * the checks below test what the mod reported, not a private variable. */
static uint64_t g_log_pick;
static int g_log_fallback;
static int g_dump_count; /* how many "cameras seen this frame" lines the mod wrote */
/* What the mod said about the Modtopia Extender: 0 nothing yet, 1 it attached,
 * 2 it said the extender is not installed. */
static int g_log_extender;

static void be_log(void* u, int level, const char* line) {
    (void)u;
    static const char* name[] = {"debug", "info", "warn", "error"};
    printf("  [%s] %s\n", name[level & 3], line);
    const char* p = strstr(line, "camera 0x");
    if (p) {
        g_log_pick = strtoull(p + 9, NULL, 16);
        g_log_fallback = strstr(line, "fallback pick") != NULL;
    }
    if (strstr(line, "cameras seen this frame")) ++g_dump_count;
    if (strstr(line, "extender: Modtopia Extender")) g_log_extender = 1;
    else if (strstr(line, "extender: not loaded")) g_log_extender = 2;
}

/* The index the core knows a setting by, from its key. */
static int setting_index(MtLoader* L, int mod, const char* key) {
    for (int i = 0, n = mt_setting_count(L, mod); i < n; ++i)
        if (!strcmp(mt_setting_info(L, mod, i)->key, key)) return i;
    return -1;
}

static int be_mem_read(void* u, uint64_t addr, void* out, size_t n) {
    (void)u;
    if (addr == GAMEMGR_GLOBAL && n == sizeof(uint64_t)) { /* the global holds a pointer */
        const uint64_t obj = GAMEMGR_OBJ;
        memcpy(out, &obj, sizeof obj);
        return MT_OK;
    }
    if (addr >= ARENA_BASE && addr + n <= ARENA_BASE + ARENA_SIZE) {
        memcpy(out, g_mem + (addr - ARENA_BASE), n);
        return MT_OK;
    }
    if (addr == g_site && n <= 16) { /* the game's instruction at the hook point */
        memset(out, 0, n);
        memcpy(out, &g_site_word, n < 4 ? n : 4);
        return MT_OK;
    }
    return MT_ERR_FAULT;
}

static int be_mem_write(void* u, uint64_t addr, const void* in, size_t n) {
    (void)u;
    if (addr >= ARENA_BASE && addr + n <= ARENA_BASE + ARENA_SIZE) {
        memcpy(g_mem + (addr - ARENA_BASE), in, n);
        return MT_OK;
    }
    return MT_ERR_FAULT;
}

static uint64_t be_module_base(void* u, const char* module) {
    (void)u;
    return module && !strcmp(module, "main") ? MAIN_BASE : 0;
}

/* One stop's registers: only x0..x30 and sp are needed here. */
typedef struct {
    uint64_t x[31];
    uint64_t sp;
    uint64_t pc;
} Ctx;

static int be_reg_get(void* u, void* host_ctx, int reg, uint64_t* out) {
    (void)u;
    const Ctx* c = (const Ctx*)host_ctx;
    if (!c || reg < 0) return MT_ERR_STATE;
    if (reg <= MT_REG_X30) { *out = c->x[reg]; return MT_OK; }
    if (reg == MT_REG_SP) { *out = c->sp; return MT_OK; }
    if (reg == MT_REG_PC) { *out = c->pc; return MT_OK; }
    if (reg == MT_REG_NZCV) { *out = 0; return MT_OK; }
    return MT_ERR_UNKNOWN;
}

static int be_hook_built_in(void* u, uint64_t addr, int kind) {
    (void)u;
    (void)kind;
    return addr == g_site; /* this "game" has the stop built in */
}

static char g_last_notify[256]; /* what the player last saw over the picture */
static int g_notify_count;

#if HARNESS_HAS_DRAW
/* What the mod drew this frame: the readout is a shape and a line of text, asked
 * for again every frame, so the harness keeps the last one and counts them. */
static char g_last_draw[256];
static int g_draw_text_count;
static int g_draw_rect_count;
static int g_bad_draw; /* a draw outside the 1920x1080 space the API names */

static int be_draw_rect(void* u, float x, float y, float w, float h, uint32_t rgba) {
    (void)u;
    (void)rgba;
    if (x < 0 || y < 0 || x + w > 1920 || y + h > 1080) ++g_bad_draw;
    ++g_draw_rect_count;
    return 0;
}

static int be_draw_text(void* u, float x, float y, float size, uint32_t rgba, const char* text) {
    (void)u;
    (void)rgba;
    if (x < 0 || y < 0 || y + size > 1080) ++g_bad_draw;
    ++g_draw_text_count;
    if (text && strcmp(g_last_draw, text) != 0) printf("  [draw] %s\n", text);
    snprintf(g_last_draw, sizeof g_last_draw, "%s", text ? text : "");
    return 0;
}
#endif

static int be_notify(void* u, const char* mod_id, const char* text, double seconds) {
    (void)u;
    (void)seconds;
    ++g_notify_count;
    snprintf(g_last_notify, sizeof g_last_notify, "%s", text ? text : "");
    printf("  [notify %s] %s\n", mod_id, text);
    return MT_OK;
}

static int be_key_down(void* u, const char* key) {
    (void)u;
    return key && !strcmp(key, g_key);
}

static int g_matrix_set = 0;

static int be_color_matrix(void* u, const float* m12) {
    (void)u;
    g_matrix_set = m12 != NULL;
    printf("  [picture] colour matrix %s\n", m12 ? "on" : "off");
    return MT_OK;
}

static int g_ui_visible = 1;

static int be_ui_visible(void* u, int visible) {
    (void)u;
    g_ui_visible = visible;
    printf("  [picture] HUD %s\n", visible ? "shown" : "hidden");
    return MT_OK;
}

/* ---------------------------------------------------------------- the game's frames */

static int g_skip_world = 0; /* 1: the game does not update the world camera this frame */

static void camera_update(MtLoader* L) {
    uint64_t cams[3];
    int n = 0;
    cams[n++] = CAM_UI;
    if (!g_skip_world) cams[n++] = CAM_WORLD;
    cams[n++] = CAM_PREVIEW;
    for (int i = 0; i < n; ++i) {
        Ctx c;
        memset(&c, 0, sizeof c);
        c.x[0] = cams[i];
        c.pc = g_site;
        mt_hook_dispatch(L, g_site, &c);
    }
}

/* One game frame: FrameStart (mt_loader_frame) then the frame's camera stops. */
static void frame(MtLoader* L) {
    mt_loader_frame(L);
    camera_update(L);
    g_key[0] = '\0';
}

static void key_frame(MtLoader* L, const char* key) {
    snprintf(g_key, sizeof g_key, "%s", key);
    frame(L);
}

#if !HARNESS_HAS_DRAW
/* The readout is a toast there, at most once a second, so give it the second. */
static void wait_for_toast(MtLoader* L, const char* needle, double seconds) {
    const double until = (double)time(NULL) + seconds;
    while ((double)time(NULL) < until) {
        if (strstr(g_last_notify, needle)) return;
        frame(L);
    }
}
#endif

/* 1 when the file has a line holding needle. */
static int file_has(const char* path, const char* needle) {
    FILE* fp = fopen(path, "rb");
    if (!fp) return 0;
    char line[256];
    int found = 0;
    while (!found && fgets(line, sizeof line, fp))
        if (strstr(line, needle)) found = 1;
    fclose(fp);
    return found;
}

/* How many cameras the mod has written to its file (-1: no file). */
static int view_lines(const char* path) {
    FILE* fp = fopen(path, "rb");
    if (!fp) return -1;
    char line[256];
    int views = 0;
    while (fgets(line, sizeof line, fp))
        if (!strncmp(line, "view", 4)) ++views; /* view and view2 */
    fclose(fp);
    return views;
}

/* ---------------------------------------------------------------- main */

int main(int argc, char** argv) {
    if (argc < 3) {
        printf("usage: %s <workdir> <mappings-dir> [camera-update-offset]\n", argv[0]);
        return 2;
    }
    const char* work = argv[1];
    const char* mappings = argv[2];
    const unsigned long long offset = argc > 3 ? strtoull(argv[3], NULL, 0) : 0x1f11e78ull;
    const int expect_extender = getenv("EXPECT_EXTENDER") != NULL;

    g_site = MAIN_BASE + offset;
    g_site_word = 0xd503237fu; /* the word the 2.0.1 mappings give Camera::Update */

    char mods_dir[1024], config_dir[1024], cache_dir[1024];
    snprintf(mods_dir, sizeof mods_dir, "%s/mods", work);
    snprintf(config_dir, sizeof config_dir, "%s/config", work);
    snprintf(cache_dir, sizeof cache_dir, "%s/cache", work);

    printf("== fake game ==\n");
    printf("  main module base 0x%llx, camera_update at 0x%llx (word 0x%08x)\n", (unsigned long long)MAIN_BASE,
           (unsigned long long)g_site, g_site_word);
    set_cam(CAM_UI, 0.0f, 1.0f, 0.1f, 1000.0f, 0, 0, 0, 0, 0, -1);           /* UI: no real fov */
    set_cam(CAM_WORLD, 0.79f, 1.7778f, 0.1f, 5000.0f, 10, 5, 20, 11, 4, 20); /* the world camera */
    set_cam(CAM_PREVIEW, 0.6f, 1.0f, 0.1f, 800.0f, 0, 30, 0, 0, 0, 0);       /* square preview */
    set_area(12);                                                             /* Palette Town */
    printf("  cameras: ui 0x%llx, world 0x%llx, preview 0x%llx\n", (unsigned long long)CAM_UI,
           (unsigned long long)CAM_WORLD, (unsigned long long)CAM_PREVIEW);

    MtBackend be;
    memset(&be, 0, sizeof be);
    be.size = sizeof be;
    be.host_name = "harness";
    be.game_version = "2.0.1";
    be.game_build_id = "76a489f3bd3642fa5e18bd83d32c98ba";
    be.platform = "windows-x64";
    be.log = be_log;
    be.mem_read = be_mem_read;
    be.mem_write = be_mem_write;
    be.module_base = be_module_base;
    be.reg_get = be_reg_get;
    be.hook_built_in = be_hook_built_in;
    be.notify = be_notify;
    be.key_down = be_key_down;
    be.color_matrix = be_color_matrix;
    be.ui_visible = be_ui_visible;
#if HARNESS_HAS_DRAW
    be.draw_rect = be_draw_rect;
    be.draw_text = be_draw_text;
#endif

    MtOptions opt;
    memset(&opt, 0, sizeof opt);
    opt.mods_dir = mods_dir;
    opt.config_dir = config_dir;
    opt.cache_dir = cache_dir;
    opt.mappings_dir = mappings;

    printf("\n== scan ==\n");
    MtLoader* L = mt_loader_new(&opt, &be);
    if (!L) {
        printf("the loader did not start\n");
        return 1;
    }
    if (mt_loader_scan(L) < 0) {
        printf("cannot read %s\n", mods_dir);
        return 1;
    }
    for (int i = 0, n = mt_loader_count(L); i < n; ++i) {
        const MtModInfo* m = mt_loader_info(L, i);
        printf("  mod %-12s v%s state=%d flags=0x%x points=%d %s%s\n", m->id, m->version, m->state, m->flags, m->hook_points,
               m->message && *m->message ? "message: " : "", m->message ? m->message : "");
    }

    const int midx = mt_loader_find(L, "cctv_feed");
    printf("\n== settings the core sees ==\n");
    for (int i = 0, n = mt_setting_count(L, midx); i < n; ++i) {
        const MtSettingInfo* si = mt_setting_info(L, midx, i);
        char value[64] = "";
        mt_setting_get_text(L, midx, i, value, sizeof value);
        printf("  %-12s = %s\n", si->key, value);
    }
    CHECK(mt_setting_count(L, midx) == 6);

    printf("\n== hook plan (from the mapped name) ==\n");
    printf("  %d point(s), hash %s\n", mt_plan_count(L), mt_plan_hash(L));
    for (int i = 0, n = mt_plan_count(L); i < n; ++i) {
        const MtPlanPoint* p = mt_plan_point(L, i);
        printf("  %s + 0x%llx kind %d word 0x%08x\n", p->module, (unsigned long long)p->offset, p->kind, p->word);
    }
    CHECK(mt_plan_count(L) == 1 && mt_plan_point(L, 0)->offset == offset);

    printf("\n== allow the code (what the launcher's Mods page does) ==\n");
    mt_loader_trust_code(L);

    printf("\n== start: mod_init runs now ==\n");
    const int started = mt_loader_start(L);
    printf("  %d code mod(s) started\n", started);
    /* Two when the extender is installed: run.sh runs this harness both ways, so
     * the mod list the feed actually sits in is a test rather than an assumption. */
    CHECK(started == (expect_extender ? 2 : 1));
    CHECK(mt_hook_active(L, g_site) == 1);

    printf("\n== frames 1-3: the pick ==\n");
    for (int i = 0; i < 3; ++i) frame(L);
    CHECK(g_log_pick == CAM_WORLD && !g_log_fallback);

    printf("\n== every camera implausible: the held camera is kept, flagged as the fallback ==\n");
    put_f32(CAM_UI + CAM_FOV, 0.0f);
    put_f32(CAM_WORLD + CAM_FOV, 0.0f);
    put_f32(CAM_PREVIEW + CAM_FOV, 0.0f);
    g_log_pick = 0;
    g_log_fallback = 0;
    frame(L);
    CHECK(g_log_pick == CAM_WORLD && g_log_fallback);

    printf("\n== the held camera stops being updated and nothing is plausible: the frame's first ==\n");
    g_skip_world = 1; /* the game updates the UI camera and the preview, not the world one */
    frame(L);        /* this frame is what the next FrameStart decides from */
    g_log_pick = 0;
    g_log_fallback = 0;
    frame(L);
    CHECK(g_log_pick == CAM_UI && g_log_fallback);

    printf("\n== shapes back: the pick returns on its own ==\n");
    put_f32(CAM_WORLD + CAM_FOV, 0.79f);
    g_skip_world = 0;
    frame(L); /* the world camera is updated again: what the next FrameStart decides from */
    g_log_pick = 0;
    g_log_fallback = 0;
    frame(L);
    CHECK(g_log_pick == CAM_WORLD && !g_log_fallback);

    printf("\n== F9 at the world camera: save camera 1 ==\n");
    key_frame(L, "F9");
    CHECK(strstr(g_last_notify, "CAM 1/1 saved") != NULL); /* the player sees the channel */

    printf("\n== move the player, F9 again: save camera 2 ==\n");
    set_cam(CAM_WORLD, 0.79f, 1.7778f, 0.1f, 5000.0f, 30, 6, 40, 31, 5, 40);
    frame(L);
    key_frame(L, "F9");

    /* the player's own view, which the feed must give back afterwards - including
     * its lens, which is 0.60 and not the 0.79 the saved camera was taken with */
    set_cam(CAM_WORLD, 0.60f, 1.7778f, 0.1f, 5000.0f, -5, 2, -8, -4, 2, -9);
    frame(L);

    printf("\n== F7: the feed opens and holds the camera it saved ==\n");
    key_frame(L, "F7");
    CHECK(g_ui_visible == 0);
    CHECK(g_matrix_set == 1);
#if HARNESS_HAS_DRAW
    CHECK(strstr(g_last_draw, "CAM 1/2") != NULL); /* the readout is drawn, not toasted */
#else
    wait_for_toast(L, "CAM 1/2", 3.0);
    CHECK(strstr(g_last_notify, "CAM 1/2") != NULL); /* a 0.7 table draws nothing: it is a toast */
#endif
    for (int i = 0; i < 2; ++i) frame(L);
    CHECK(fabsf(get_f32(CAM_WORLD + CAM_EYE) - 10.0f) < 0.01f);      /* camera 1's eye x */
    CHECK(fabsf(get_f32(CAM_WORLD + CAM_EYE + 8) - 20.0f) < 0.01f); /* and its z */
    CHECK(fabsf(get_f32(CAM_WORLD + CAM_TARGET) - 11.0f) < 0.01f);
    CHECK(fabsf(get_f32(CAM_WORLD + CAM_FOV) - 0.79f) < 0.001f); /* camera 1's own lens, not the player's */

    printf("\n== F8: next camera ==\n");
    key_frame(L, "F8");
    frame(L);
    CHECK(fabsf(get_f32(CAM_WORLD + CAM_EYE) - 30.0f) < 0.01f); /* camera 2's eye x */
#if HARNESS_HAS_DRAW
    CHECK(strstr(g_last_draw, "CAM 2/2") != NULL); /* the drawn readout follows it, with no toast */
#else
    wait_for_toast(L, "CAM 2/2", 3.0);
    CHECK(strstr(g_last_notify, "CAM 2/2") != NULL); /* the toast follows it */
#endif

    printf("\n== the area filter: cameras from another area are not stepped onto ==\n");
    set_area(5);
    frame(L); /* FrameStart reads GameMgr.stage */
    key_frame(L, "F8");
    CHECK(fabsf(get_f32(CAM_WORLD + CAM_EYE) - 30.0f) < 0.01f);      /* still camera 2: both saved in 12 */
    CHECK(strstr(g_last_notify, "no cameras in this area") != NULL);
    set_area(12);
    frame(L);

    printf("\n== the readout: %s, with a clock that moves ==\n",
           HARNESS_HAS_DRAW ? "drawn every frame" : "a toast, once a second");
    char first[256] = "", second[256] = "";
#if HARNESS_HAS_DRAW
    frame(L);
    snprintf(first, sizeof first, "%s", g_last_draw);
    const int drawn_before = g_draw_text_count;
    const double until = (double)time(NULL) + 5.0; /* real seconds, so really wait */
    while ((double)time(NULL) < until) {
        frame(L);
        if (strcmp(g_last_draw, first) != 0) {
            snprintf(second, sizeof second, "%s", g_last_draw);
            break;
        }
    }
    printf("  first:  %s\n", first);
    printf("  later:  %s\n", second);
    CHECK(strstr(first, "CAM 2/2") != NULL); /* the readout names the channel */
    CHECK(second[0] != '\0');
    CHECK(strcmp(first, second) != 0);              /* and the clock on it moves */
    CHECK(g_draw_text_count > drawn_before + 1);    /* it is asked for every frame, not once */
    CHECK(g_draw_rect_count > 0);                   /* with a panel behind it */
    CHECK(g_bad_draw == 0);                         /* and inside the 1920x1080 space */
    CHECK(g_last_notify[0] == '\0' || strstr(g_last_notify, "CAM 2/2   ") == NULL); /* the readout is not a toast any more */
#else
    wait_for_toast(L, "CAM 2/2", 5.0);
    snprintf(first, sizeof first, "%s", g_last_notify);
    const double until = (double)time(NULL) + 5.0; /* real seconds, so really wait */
    while ((double)time(NULL) < until) {
        frame(L);
        if (strstr(g_last_notify, "CAM 2/2") && strcmp(g_last_notify, first) != 0) {
            snprintf(second, sizeof second, "%s", g_last_notify);
            break;
        }
    }
    printf("  first:  %s\n", first);
    printf("  later:  %s\n", second);
    CHECK(strstr(first, "CAM 2/2") != NULL); /* the toast names the channel */
    CHECK(second[0] != '\0');
    CHECK(strcmp(first, second) != 0);       /* and the clock on it moves */
#endif

    char path[1200];
    snprintf(path, sizeof path, "%s/cctv_feed/cameras.txt", config_dir);
    printf("  %s: %d view line(s)\n", path, view_lines(path));
    CHECK(view_lines(path) == 2);
    CHECK(file_has(path, "# 1: eye 10.0")); /* the label says where each camera stands */
    CHECK(file_has(path, "# 2: eye 30.0"));
    CHECK(file_has(path, "view2"));          /* and the shot carries its lens */
    CHECK(file_has(path, "lens"));

    printf("\n== F10: delete the camera being watched ==\n");
    key_frame(L, "F10");
    frame(L);
    CHECK(view_lines(path) == 1);                              /* camera 2 is gone from the file */
    CHECK(strstr(g_last_notify, "CAM 2 removed (1 left)") != NULL);
    CHECK(!file_has(path, "# 2: eye"));                        /* and its label with it */
    CHECK(file_has(path, "# 1: eye 10.0"));                    /* the survivor is still labelled */
    CHECK(g_ui_visible == 0);                                  /* still watching: one camera left */
    CHECK(fabsf(get_f32(CAM_WORLD + CAM_EYE) - 10.0f) < 0.01f); /* camera 1 is on the screen now */

    printf("\n== F7 again: the player's own camera comes back ==\n");
    key_frame(L, "F7");
    CHECK(g_ui_visible == 1);
    CHECK(g_matrix_set == 0);
    CHECK(strstr(g_last_notify, "feed off") != NULL);
#if HARNESS_HAS_DRAW
    const int texts_at_close = g_draw_text_count;
    frame(L);
    CHECK(g_draw_text_count == texts_at_close); /* nothing is drawn once the feed is off */
#endif
    CHECK(fabsf(get_f32(CAM_WORLD + CAM_EYE) + 5.0f) < 0.01f); /* the view before the feed */
    CHECK(fabsf(get_f32(CAM_WORLD + CAM_FOV) - 0.60f) < 0.001f); /* and the player's lens */
    CHECK(view_lines(path) == 1);                              /* closing does not forget a camera */

    printf("\n== deleting the last camera closes the feed by itself ==\n");
    frame(L);           /* F7 released, so the next press is a new one */
    key_frame(L, "F7"); /* open again: one camera */
    CHECK(g_ui_visible == 0);
    key_frame(L, "F10");
    frame(L);
    CHECK(view_lines(path) == 0);
    CHECK(g_ui_visible == 1);
    CHECK(g_matrix_set == 0);
    CHECK(fabsf(get_f32(CAM_WORLD + CAM_EYE) + 5.0f) < 0.01f);
    printf("  %s: %d view line(s)\n", path, view_lines(path));

    printf("\n== F9 then F10 with the feed off: the last one saved goes ==\n");
    key_frame(L, "F9");
    CHECK(view_lines(path) == 1);
    CHECK(strstr(g_last_notify, "CAM 1/1 saved") != NULL);
    key_frame(L, "F10");
    CHECK(view_lines(path) == 0);                            /* removed without watching it */
    CHECK(strstr(g_last_notify, "no cameras left") != NULL);

    printf("\n== camera_dump off: the camera list stops, and comes back when it is on again ==\n");
    const int dump = setting_index(L, midx, "camera_dump");
    CHECK(dump >= 0);
    CHECK(mt_setting_set_number(L, midx, dump, 0) == MT_OK); /* the player turning it off */
    const int before = g_dump_count;
    for (int i = 0; i < 70; ++i) frame(L);
    CHECK(g_dump_count == before);
    CHECK(mt_setting_set_number(L, midx, dump, 1) == MT_OK);
    frame(L);
    CHECK(g_dump_count == before + 1);
    printf("  %d camera list line(s) before turning it off, none in the 70 frames it was off\n", before);

    printf("\n== the Modtopia Extender line in the log%s ==\n", expect_extender ? " (installed)" : " (not installed)");
    if (expect_extender) {
        CHECK(g_log_extender == 1); /* attached, with its ABI and capabilities */
    } else {
        CHECK(g_log_extender == 2); /* said once, about two seconds in, and the feed carries on */
    }

    printf("\n%s (%d failed check(s))\n", g_failures ? "FAILURES" : "ALL CHECKS PASSED", g_failures);
    return g_failures ? 1 : 0;
}
