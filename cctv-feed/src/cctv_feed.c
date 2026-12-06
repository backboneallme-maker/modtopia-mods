/* SPDX-License-Identifier: MIT */
#include "cctv_feed.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static void copy_view(CctvView* dst, const CctvView* src) {
    *dst = *src;
}

void cctv_init(CctvFeed* f) {
    if (!f) return;
    memset(f, 0, sizeof *f);
    f->current = -1;
    f->mode = CCTV_OFF;
}

int cctv_add_view(CctvFeed* f, const CctvView* view) {
    if (!f || !view) return -1;
    if (f->count >= CCTV_MAX_VIEWS) return -1;
    copy_view(&f->views[f->count], view);
    if (f->current < 0) f->current = f->count;
    return f->count++;
}

int cctv_remove_view(CctvFeed* f, int index) {
    if (!f || index < 0 || index >= f->count) return -1;
    for (int i = index; i + 1 < f->count; ++i) f->views[i] = f->views[i + 1];
    --f->count;
    if (f->count == 0) {
        f->current = -1;
    } else if (f->current >= f->count) {
        f->current = f->count - 1;
    } else if (index < f->current) {
        --f->current;  /* the list shuffled under the current pick */
    }
    return f->count;
}

int cctv_next(CctvFeed* f) {
    if (!f || f->count <= 0) return -1;
    f->current = (f->current + 1) % f->count;
    return f->current;
}

int cctv_prev(CctvFeed* f) {
    if (!f || f->count <= 0) return -1;
    f->current = (f->current - 1 + f->count) % f->count;
    return f->current;
}

int cctv_next_in_area(CctvFeed* f, int area) {
    if (!f || f->count <= 0) return -1;
    if (area <= 0) return cctv_next(f); /* the area is not known: nothing is filtered */
    const int from = f->current < 0 ? 0 : f->current;
    for (int step = 1; step <= f->count; ++step) {
        const int i = (from + step) % f->count;
        if (f->views[i].area == 0 || f->views[i].area == area) {
            f->current = i;
            return i;
        }
    }
    return f->current < 0 ? 0 : f->current; /* nothing else in reach */
}

int cctv_open(CctvFeed* f, const CctvView* player_view, double now) {
    if (!f || f->count <= 0) return 0;
    if (f->mode == CCTV_FEED) return 1;  /* already watching: no new restore point */
    if (player_view) {
        copy_view(&f->restore, player_view);
        f->has_restore = 1;
    } else {
        f->has_restore = 0;
    }
    if (f->current < 0) f->current = 0;
    f->mode = CCTV_FEED;
    f->started = now;
    return 1;
}

int cctv_close(CctvFeed* f, CctvView* restore_out) {
    if (!f || f->mode != CCTV_FEED) return 0;
    f->mode = CCTV_OFF;
    f->started = 0.0;
    if (f->has_restore && restore_out) {
        copy_view(restore_out, &f->restore);
        return 1;
    }
    return 0;
}

const CctvView* cctv_view(const CctvFeed* f) {
    if (!f || f->mode != CCTV_FEED) return NULL;
    if (f->current < 0 || f->current >= f->count) return NULL;
    return &f->views[f->current];
}

void cctv_channel_init(CctvChannel* c, double interval) {
    if (!c) return;
    c->interval = interval;
    c->said_at = 0.0;
    c->said = 0;
}

void cctv_channel_said(CctvChannel* c, double now) {
    if (!c) return;
    c->said = 1;
    c->said_at = now;
}

int cctv_channel_due(const CctvChannel* c, double now) {
    if (!c || c->interval <= 0.0 || !c->said) return 0;
    return now - c->said_at >= c->interval;
}

double cctv_rec_seconds(const CctvFeed* f, double now) {
    if (!f || f->mode != CCTV_FEED) return 0.0;
    const double s = now - f->started;
    return s > 0.0 ? s : 0.0;
}

int cctv_timecode(char* out, size_t size, double seconds) {
    if (!out || size < 9) return -1;
    if (seconds < 0.0) seconds = 0.0;
    long total = (long)(seconds + 0.5);
    long h = total / 3600;
    long m = (total / 60) % 60;
    long s = total % 60;
    if (h > 99) h = 99;  /* a CCTV clock, not a date: 99:59:59 is the end of it */
    if (snprintf(out, size, "%02ld:%02ld:%02ld", h, m, s) < 0) return -1;
    return 0;
}

void cctv_view_look_at(CctvView* view, const float eye[3], const float target[3]) {
    if (!view) return;
    if (eye) memcpy(view->eye, eye, sizeof view->eye);
    if (target) memcpy(view->target, target, sizeof view->target);

    float fwd[3] = {
        view->target[0] - view->eye[0],
        view->target[1] - view->eye[1],
        view->target[2] - view->eye[2],
    };
    float len = sqrtf(fwd[0] * fwd[0] + fwd[1] * fwd[1] + fwd[2] * fwd[2]);
    if (len < 1e-6f) {
        view->up[0] = 0.0f;
        view->up[1] = 1.0f;
        view->up[2] = 0.0f;
        return;
    }
    fwd[0] /= len;
    fwd[1] /= len;
    fwd[2] /= len;

    /* right = fwd x worldUp, up = right x fwd */
    const float world_up[3] = {0.0f, 1.0f, 0.0f};
    float right[3] = {
        fwd[1] * world_up[2] - fwd[2] * world_up[1],
        fwd[2] * world_up[0] - fwd[0] * world_up[2],
        fwd[0] * world_up[1] - fwd[1] * world_up[0],
    };
    len = sqrtf(right[0] * right[0] + right[1] * right[1] + right[2] * right[2]);
    if (len < 1e-4f) {
        /* looking straight up or down: any perpendicular will do */
        right[0] = 0.0f;
        right[1] = 0.0f;
        right[2] = 1.0f;
    } else {
        right[0] /= len;
        right[1] /= len;
        right[2] /= len;
    }
    view->up[0] = right[1] * fwd[2] - right[2] * fwd[1];
    view->up[1] = right[2] * fwd[0] - right[0] * fwd[2];
    view->up[2] = right[0] * fwd[1] - right[1] * fwd[0];
}

int cctv_shape_plausible(const CctvCameraShape* s) {
    if (!s) return 0;
    const int fov_ok = s->fov >= 0.15f && s->fov <= 2.60f;                    /* 8 to 150 degrees */
    const int aspect_ok = s->aspect >= 0.5f && s->aspect <= 4.0f;             /* 1:2 to 4:1 */
    const int depth_ok = s->near_plane > 0.0f && s->far_plane >= 5.0f &&      /* a world, not a gizmo */
                         s->far_plane > s->near_plane;
    return fov_ok && aspect_ok && depth_ok;
}

int cctv_pick_camera(const CctvCameraShape* shapes, int count) {
    if (!shapes || count <= 0) return -1;
    const float screen_aspect = 16.0f / 9.0f;
    int first_plausible = -1;
    for (int i = 0; i < count; ++i) {
        if (!cctv_shape_plausible(&shapes[i])) continue;
        if (first_plausible < 0) first_plausible = i;
        /* the picture's own camera: wide like the screen, and first in the frame */
        if (fabsf(shapes[i].aspect - screen_aspect) <= 0.2f) return i;
    }
    return first_plausible;
}

int cctv_save(const CctvFeed* f, const char* path) {
    if (!f || !path) return -1;
    FILE* fp = fopen(path, "w");
    if (!fp) return -1;
    fprintf(fp, "cctv-feed 1\n");
    fprintf(fp, "# view3: eye x y z, target x y z, up x y z, lens fov (radians) aspect, area\n");
    fprintf(fp, "# older \"view\" (9 numbers) and \"view2\" (11) lines still load; a 0 lens\n");
    fprintf(fp, "# keeps the game's own projection and area 0 is \"any area\"\n");
    fprintf(fp, "# the label after # is the slot, its eye and where it plays\n");
    for (int i = 0; i < f->count; ++i) {
        const CctvView* v = &f->views[i];
        char area_text[16];
        if (v->area > 0) snprintf(area_text, sizeof area_text, "%d", v->area);
        else snprintf(area_text, sizeof area_text, "any");
        fprintf(fp, "view3 %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.4f %.4f %d  # %d: eye %.1f %.1f %.1f%s  area %s\n",
                (double)v->eye[0], (double)v->eye[1], (double)v->eye[2],
                (double)v->target[0], (double)v->target[1], (double)v->target[2],
                (double)v->up[0], (double)v->up[1], (double)v->up[2],
                (double)v->fov, (double)v->aspect, v->area, i + 1,
                (double)v->eye[0], (double)v->eye[1], (double)v->eye[2],
                v->fov > 0.0f ? "  lens" : "  no lens", area_text);
    }
    const int ok = ferror(fp) == 0;
    fclose(fp);
    return ok ? 0 : -1;
}

static int read_float(FILE* fp, float* out) {
    double d = 0.0;
    if (fscanf(fp, "%lf", &d) != 1) return -1;
    *out = (float)d;
    return 0;
}

int cctv_load(CctvFeed* f, const char* path) {
    if (!f || !path) return -1;
    FILE* fp = fopen(path, "r");
    if (!fp) return -1;

    char magic[16] = {0};
    int version = 0;
    if (fscanf(fp, "%15s %d", magic, &version) != 2 || strcmp(magic, "cctv-feed") != 0 || version != 1) {
        fclose(fp);
        return -1;
    }

    char word[16];
    int read = 0;
    while (read < CCTV_MAX_VIEWS && fscanf(fp, "%15s", word) == 1) {
        if (word[0] == '#') {  /* a comment line */
            int ch;
            while ((ch = fgetc(fp)) != '\n' && ch != EOF) {
            }
            continue;
        }
        const int has_area = strcmp(word, "view3") == 0;
        const int has_lens = has_area || strcmp(word, "view2") == 0;
        if (!has_lens && strcmp(word, "view") != 0) {
            int ch;
            while ((ch = fgetc(fp)) != '\n' && ch != EOF) {
            }
            continue;
        }
        CctvView v;
        memset(&v, 0, sizeof v); /* an old \"view\" line: no lens, any area */
        int bad =
            read_float(fp, &v.eye[0]) || read_float(fp, &v.eye[1]) || read_float(fp, &v.eye[2]) ||
            read_float(fp, &v.target[0]) || read_float(fp, &v.target[1]) || read_float(fp, &v.target[2]) ||
            read_float(fp, &v.up[0]) || read_float(fp, &v.up[1]) || read_float(fp, &v.up[2]);
        if (has_lens) bad = bad || read_float(fp, &v.fov) || read_float(fp, &v.aspect);
        if (has_area && fscanf(fp, "%d", &v.area) != 1) bad = 1;
        if (bad) break;
        f->views[read] = v;
        ++read;
    }
    fclose(fp);

    f->count = read;
    if (f->count > 0 && f->current < 0) f->current = 0;
    return read;
}
