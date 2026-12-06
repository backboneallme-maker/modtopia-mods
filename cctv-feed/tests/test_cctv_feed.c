/* SPDX-License-Identifier: MIT
 * Tests for src/cctv_feed.c - the parts that decide what the player sees:
 * which camera is on the screen, and that their own camera comes back.
 */
#include "cctv_feed.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int failures = 0;

#define CHECK(cond)                                                       \
    do {                                                                  \
        if (!(cond)) {                                                    \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
            ++failures;                                                   \
        }                                                                 \
    } while (0)

static int near(float a, float b) { return fabsf(a - b) < 1e-3f; }

static CctvView view_at(float x) {
    CctvView v;
    memset(&v, 0, sizeof v);
    v.eye[0] = x;
    v.eye[1] = 2.0f;
    v.eye[2] = 3.0f;
    v.target[0] = x + 1.0f;
    v.target[1] = 1.0f;
    v.target[2] = 3.0f;
    v.up[1] = 1.0f;
    return v;
}

static void test_list(void) {
    CctvFeed f;
    cctv_init(&f);
    CHECK(f.count == 0 && f.current == -1 && f.mode == CCTV_OFF);

    CctvView first = view_at(0.0f);
    CHECK(cctv_add_view(&f, &first) == 0);
    for (int i = 1; i < CCTV_MAX_VIEWS; ++i) {
        CctvView v = view_at((float)i);
        CHECK(cctv_add_view(&f, &v) == i);
    }
    CHECK(f.count == CCTV_MAX_VIEWS);
    {   /* a ninth camera does not fit, and does not corrupt the list */
        CctvView v = view_at(99.0f);
        CHECK(cctv_add_view(&f, &v) == -1);
        CHECK(f.count == CCTV_MAX_VIEWS);
    }

    f.current = 0;
    CHECK(cctv_next(&f) == 1);
    CHECK(cctv_next(&f) == 2);
    f.current = CCTV_MAX_VIEWS - 1;
    CHECK(cctv_next(&f) == 0);                   /* wraps forward */
    CHECK(cctv_prev(&f) == CCTV_MAX_VIEWS - 1);  /* wraps back */

    /* taking a camera out keeps the list and the pick sane */
    f.current = 3;
    CHECK(cctv_remove_view(&f, 1) == CCTV_MAX_VIEWS - 1);
    CHECK(f.current == 2);                       /* the pick followed its entry */
    CHECK(cctv_remove_view(&f, -1) == -1);
    CHECK(cctv_remove_view(&f, CCTV_MAX_VIEWS) == -1);
}

static void test_feed(void) {
    CctvFeed empty;
    cctv_init(&empty);
    CHECK(cctv_open(&empty, NULL, 100.0) == 0);  /* nothing to watch */
    CHECK(cctv_view(&empty) == NULL);

    CctvFeed f;
    cctv_init(&f);
    CctvView cam = view_at(5.0f);
    cctv_add_view(&f, &cam);

    const CctvView player = view_at(-2.0f);
    CHECK(cctv_open(&f, &player, 100.0) == 1);
    CHECK(f.mode == CCTV_FEED);
    const CctvView* shown = cctv_view(&f);
    CHECK(shown != NULL && near(shown->eye[0], 5.0f));
    CHECK(cctv_rec_seconds(&f, 100.0) == 0.0);   /* just opened: the clock is at zero */
    CHECK(near((float)cctv_rec_seconds(&f, 161.0), 61.0f)); /* and it counts real seconds */

    char code[16];
    CHECK(cctv_timecode(code, sizeof code, cctv_rec_seconds(&f, 2065.0)) == 0);
    CHECK(strcmp(code, "00:32:45") == 0);        /* 1965 s, whatever the frame rate was */

    CctvView back;
    CHECK(cctv_close(&f, &back) == 1);
    CHECK(near(back.eye[0], -2.0f));             /* the player's camera came back */
    CHECK(cctv_rec_seconds(&f, 300.0) == 0.0);   /* closed: no clock to run */
    CHECK(f.mode == CCTV_OFF);
    CHECK(cctv_view(&f) == NULL);
    CHECK(cctv_close(&f, &back) == 0);           /* closing twice is harmless */
}

static void test_timecode(void) {
    char buf[16];
    CHECK(cctv_timecode(buf, sizeof buf, 0.0) == 0 && strcmp(buf, "00:00:00") == 0);
    CHECK(cctv_timecode(buf, sizeof buf, 61.4) == 0 && strcmp(buf, "00:01:01") == 0);
    CHECK(cctv_timecode(buf, sizeof buf, 3725.0) == 0 && strcmp(buf, "01:02:05") == 0);
    CHECK(cctv_timecode(buf, sizeof buf, -5.0) == 0 && strcmp(buf, "00:00:00") == 0);
    CHECK(cctv_timecode(buf, 4, 10.0) == -1);
}

static void test_look_at(void) {
    CctvView v;
    memset(&v, 0, sizeof v);
    const float eye[3] = {0.0f, 0.0f, 0.0f};
    const float target[3] = {0.0f, 0.0f, -1.0f};
    cctv_view_look_at(&v, eye, target);
    CHECK(near(v.up[0], 0.0f) && near(v.up[1], 1.0f) && near(v.up[2], 0.0f));

    /* straight down still yields a valid, unit up vector */
    const float down[3] = {0.0f, -1.0f, 0.0f};
    cctv_view_look_at(&v, eye, down);
    const float len = sqrtf(v.up[0] * v.up[0] + v.up[1] * v.up[1] + v.up[2] * v.up[2]);
    CHECK(near(len, 1.0f));
}

static void test_camera_pick(void) {
    /* A UI camera first (no real field of view), the world camera second: the
     * world camera wins even though it is not the first one seen. */
    CctvCameraShape shapes[3] = {
        {0.1f, 1000.0f, 0.0f, 1.0f},      /* UI: ortho, fov 0 */
        {0.1f, 5000.0f, 0.79f, 1.778f},   /* the world camera */
        {-1.0f, -1.0f, 0.0f, 0.0f},       /* not filled in */
    };
    CHECK(!cctv_shape_plausible(&shapes[0]));
    CHECK(cctv_shape_plausible(&shapes[1]));
    CHECK(!cctv_shape_plausible(&shapes[2]));
    CHECK(cctv_pick_camera(shapes, 3) == 1);

    /* nothing plausible: the caller falls back to the frame's first camera */
    CctvCameraShape none[2] = {{0.0f, 0.0f, 0.0f, 0.0f}, {-1.0f, -1.0f, 3.0f, 1.0f}};
    CHECK(cctv_pick_camera(none, 2) == -1);
    CHECK(cctv_pick_camera(NULL, 2) == -1);
    CHECK(cctv_pick_camera(shapes, 0) == -1);

    /* two plausible cameras: the one the picture is shaped like wins */
    CctvCameraShape two[2] = {
        {0.1f, 5000.0f, 0.79f, 1.0f},     /* square-ish, a shadow or preview camera */
        {0.1f, 5000.0f, 0.79f, 1.778f},   /* 16:9 */
    };
    CHECK(cctv_pick_camera(two, 2) == 1);

    /* same 16:9 shape: the earlier camera wins. A deeper far plane is not a vote:
     * the game updates the picture's camera first in the frame, and a far-plane
     * camera that merely looks wide is how the feed ended up on the wrong one. */
    CctvCameraShape depth[2] = {
        {0.1f, 200.0f, 0.79f, 1.778f},
        {0.1f, 8000.0f, 0.79f, 1.778f},
    };
    CHECK(cctv_pick_camera(depth, 2) == 0);
}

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

static int count_view_lines(const char* path) {
    FILE* fp = fopen(path, "rb");
    if (!fp) return -1;
    char line[256];
    int views = 0;
    while (fgets(line, sizeof line, fp))
        if (!strncmp(line, "view", 4)) ++views; /* view and view2 */
    fclose(fp);
    return views;
}

/* A shot's lens goes to the file and comes back; a shot without one says so and
 * keeps the game's own projection. */
static void test_lens_file(void) {
    const char* path = "cctv_feed_test_lens.txt";
    CctvFeed a;
    cctv_init(&a);
    CctvView v = {{1, 2, 3}, {4, 5, 6}, {0, 1, 0}, 0.5f, 1.25f, 12};
    cctv_add_view(&a, &v);
    CHECK(cctv_save(&a, path) == 0);
    CHECK(file_has(path, "view3"));
    CHECK(file_has(path, "lens"));
    CHECK(file_has(path, "area 12"));

    CctvFeed b;
    cctv_init(&b);
    CHECK(cctv_load(&b, path) == 1);
    CHECK(fabsf(b.views[0].fov - 0.5f) < 0.001f);
    CHECK(fabsf(b.views[0].aspect - 1.25f) < 0.001f);
    CHECK(b.views[0].area == 12);

    a.views[0].fov = 0.0f;
    a.views[0].aspect = 0.0f;
    CHECK(cctv_save(&a, path) == 0);
    CHECK(file_has(path, "no lens"));
    CctvFeed c;
    cctv_init(&c);
    CHECK(cctv_load(&c, path) == 1);
    CHECK(c.views[0].fov == 0.0f && c.views[0].aspect == 0.0f);
    remove(path);
}

/* Cycling stays inside the area the player is in: a camera saved on another
 * island is not one F8 should step onto. Area 0 (an old file) is anywhere. */
static void test_area_cycle(void) {
    CctvFeed f;
    cctv_init(&f);
    CctvView here = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, 0.0f, 0.0f, 12};
    CctvView away = here;
    away.eye[0] = 10;
    away.area = 5;
    CctvView here2 = here;
    here2.eye[0] = 20;
    CctvView anywhere = here;
    anywhere.eye[0] = 30;
    anywhere.area = 0;
    cctv_add_view(&f, &here);
    cctv_add_view(&f, &away);
    cctv_add_view(&f, &here2);
    cctv_add_view(&f, &anywhere);

    f.current = 0;
    CHECK(cctv_next_in_area(&f, 12) == 2); /* the area-5 camera is skipped */
    CHECK(cctv_next_in_area(&f, 12) == 3); /* an old shot is anywhere */
    CHECK(cctv_next_in_area(&f, 12) == 0);

    f.current = 0;                          /* no area known: filtering is off, so a
                                             * camera saved elsewhere is reachable */
    CHECK(cctv_next_in_area(&f, 0) == 1);

    f.current = 1;                          /* standing on the area-5 camera */
    CHECK(cctv_next_in_area(&f, 5) == 3);   /* an old shot plays anywhere */
    f.views[3].area = 12;                   /* now nothing else plays in area 5 */
    f.current = 1;
    CHECK(cctv_next_in_area(&f, 5) == 1);   /* stays put rather than jumping away */

    CctvFeed none;
    cctv_init(&none);
    CHECK(cctv_next_in_area(&none, 12) == -1);
}

/* The channel repeat runs on real seconds, so the frame rate cannot change its
 * pace: ten seconds is ten seconds at 30 fps or 144. */
static void test_channel_clock(void) {
    CctvChannel c;
    cctv_channel_init(&c, 10.0);
    CHECK(!cctv_channel_due(&c, 50.0)); /* nothing said yet: nothing to repeat */

    cctv_channel_said(&c, 100.0);
    CHECK(!cctv_channel_due(&c, 109.9));
    CHECK(cctv_channel_due(&c, 110.0));

    cctv_channel_said(&c, 115.0); /* a key press starts the ten seconds again */
    CHECK(!cctv_channel_due(&c, 124.9));
    CHECK(cctv_channel_due(&c, 125.0));

    cctv_channel_init(&c, 1.0); /* the on-screen timecode asks once a second */
    cctv_channel_said(&c, 0.0);
    CHECK(!cctv_channel_due(&c, 0.999));
    CHECK(cctv_channel_due(&c, 1.0));

    cctv_channel_init(&c, 0.0); /* interval 0: the repeat is off */
    cctv_channel_said(&c, 0.0);
    CHECK(!cctv_channel_due(&c, 10000.0));
}

static void test_area_file(void) {
    const char* path = "cctv_feed_test_area.txt";
    CctvFeed a;
    cctv_init(&a);
    CctvView v = {{1, 2, 3}, {4, 5, 6}, {0, 1, 0}, 0.0f, 0.0f, 7};
    cctv_add_view(&a, &v);
    CHECK(cctv_save(&a, path) == 0);
    CHECK(file_has(path, "area 7"));
    CctvFeed b;
    cctv_init(&b);
    CHECK(cctv_load(&b, path) == 1);
    CHECK(b.views[0].area == 7);

    v.area = 0;
    a.views[0] = v;
    CHECK(cctv_save(&a, path) == 0);
    CHECK(file_has(path, "area any"));
    CctvFeed c;
    cctv_init(&c);
    CHECK(cctv_load(&c, path) == 1);
    CHECK(c.views[0].area == 0);
    remove(path);
}

/* The file as it was before the slot labels - which is what is in a player's game
 * folder already - with the four cameras from a real session, CRLF and all. It
 * has to load as it is, and the next save has to relabel it without losing one. */
static void test_unlabelled_file(void) {
    const char* path = "cctv_feed_test_unlabelled.txt";
    FILE* fp = fopen(path, "wb");
    CHECK(fp != NULL);
    if (!fp) return;
    fputs("cctv-feed 1\r\n", fp);
    fputs("# one camera a line: eye x y z, target x y z, up x y z\r\n", fp);
    fputs("view 13723.521 3480.857 710.000 13714.828 3412.091 1125.390 -0.003 0.987 0.163\r\n", fp);
    fputs("view 14137.338 3501.306 865.953 14128.477 3417.679 297.135 -0.002 0.989 -0.145\r\n", fp);
    fputs("view 12536.559 3135.725 -1105.613 12548.351 3012.794 -1486.072 0.010 0.952 -0.307\r\n", fp);
    fputs("view 11326.935 2981.756 -1186.274 11114.392 2910.853 -1517.633 -0.096 0.984 -0.149\r\n", fp);
    fclose(fp);

    CctvFeed f;
    cctv_init(&f);
    CHECK(cctv_load(&f, path) == 4);
    CHECK(f.count == 4);
    CHECK(f.views[0].fov == 0.0f && f.views[0].aspect == 0.0f); /* no lens in an old file */
    CHECK(fabsf(f.views[0].eye[0] - 13723.521f) < 0.01f);
    CHECK(fabsf(f.views[1].eye[2] - 865.953f) < 0.05f);
    CHECK(fabsf(f.views[2].target[1] - 3012.794f) < 0.05f);
    CHECK(fabsf(f.views[3].eye[0] - 11326.935f) < 0.01f);

    /* the next save relabels all four, and adds no line of its own */
    CHECK(cctv_save(&f, path) == 0);
    CHECK(count_view_lines(path) == 4);
    CHECK(file_has(path, "# 1: eye 13723.5"));
    CHECK(file_has(path, "# 4: eye "));
    CHECK(file_has(path, "no lens")); /* they stay lensless rather than invented */

    CctvFeed back;
    cctv_init(&back);
    CHECK(cctv_load(&back, path) == 4);
    CHECK(fabsf(back.views[3].eye[0] - 11326.935f) < 0.01f);
    CHECK(fabsf(back.views[2].target[1] - 3012.794f) < 0.05f);
    remove(path);
}

static void test_file(void) {
    const char* path = "cctv_feed_test_save.txt";
    CctvFeed a;
    cctv_init(&a);
    CctvView v1 = view_at(1.0f), v2 = view_at(-4.5f);
    cctv_add_view(&a, &v1);
    cctv_add_view(&a, &v2);
    CHECK(cctv_save(&a, path) == 0);

    /* each line is labelled with its slot and eye, and the label does not
     * confuse the reader */
    CHECK(file_has(path, "# 1: eye "));
    CHECK(file_has(path, "# 2: eye "));

    CctvFeed b;
    cctv_init(&b);
    CHECK(cctv_load(&b, path) == 2);
    CHECK(b.count == 2 && b.current == 0);
    CHECK(near(b.views[0].eye[0], 1.0f));
    CHECK(near(b.views[1].eye[0], -4.5f));
    CHECK(near(b.views[1].target[0], -3.5f));
    remove(path);

    /* a missing file is a normal first start, not a failure to shout about */
    CHECK(cctv_load(&b, "cctv_feed_no_such_file.txt") == -1);
}

int main(void) {
    test_list();
    test_feed();
    test_timecode();
    test_look_at();
    test_camera_pick();
    test_file();
    test_unlabelled_file();
    test_lens_file();
    test_area_cycle();
    test_area_file();
    test_channel_clock();
    if (failures) {
        printf("%d check(s) failed\n", failures);
        return 1;
    }
    printf("all cctv-feed core checks passed\n");
    return 0;
}
