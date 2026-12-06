/* SPDX-License-Identifier: MIT
 *
 * CCTV Feed - the part of the mod that does not touch the game.
 *
 * Plain C99 with no game or SDK dependency: the camera shots the player has
 * saved, which one is being watched, the camera to give back when the feed
 * closes, the REC clock and the file on disk. src/mod.c is the only file that
 * talks to Modtopia and to the game.
 */
#ifndef CCTV_FEED_H
#define CCTV_FEED_H

#include <stddef.h>

/* How many camera shots one player keeps. */
#define CCTV_MAX_VIEWS 8

/* A shot: where the eye is, the point it looks at, and the up vector - the three
 * the game's own Camera::LookAt takes (x0 camera, x1 eye, x2 target, x3 up) - and
 * the lens it was taken with. fov 0 means "no lens": a camera saved before lenses
 * existed, which keeps whatever projection the game has now. */
typedef struct {
    float eye[3];
    float target[3];
    float up[3];
    float fov;    /* vertical, radians; 0: the shot has no lens of its own */
    float aspect;
    int area;     /* the game area it was saved in; 0: anywhere (a shot from an old file) */
} CctvView;

typedef enum {
    CCTV_OFF = 0,   /* the player's own camera is in charge */
    CCTV_FEED = 1   /* a saved shot is in charge */
} CctvMode;

typedef struct {
    CctvView views[CCTV_MAX_VIEWS];
    int count;
    int current;      /* which shot is on the screen, 0..count-1, or -1 */
    CctvMode mode;
    CctvView restore; /* the player's own camera before the feed opened */
    int has_restore;
    double started;   /* seconds when the feed opened, for the REC clock */
} CctvFeed;

void cctv_init(CctvFeed* f);

/* Save a shot as a camera. Returns its index, or -1 when the list is full. */
int cctv_add_view(CctvFeed* f, const CctvView* view);
int cctv_remove_view(CctvFeed* f, int index);

/* Cycling, wrapping both ways: the new current index, or -1 with no cameras. */
int cctv_next(CctvFeed* f);
int cctv_prev(CctvFeed* f);

/* Cycling for one area: the next camera saved there or anywhere (area 0), skipping
 * cameras from other areas. Stays where it is when nothing else is in reach, and
 * returns -1 with no cameras at all. */
int cctv_next_in_area(CctvFeed* f, int area);

/* Open the feed: keeps player_view to give back later and starts the clock.
 * Returns 1 when the feed is open, 0 when there is no camera to watch. */
int cctv_open(CctvFeed* f, const CctvView* player_view, double now);

/* Close the feed. When it returns 1, *restore_out holds the camera the player
 * had and the caller puts it back; 0 means there was nothing to restore. */
int cctv_close(CctvFeed* f, CctvView* restore_out);

/* The shot on the screen now, or NULL when the feed is closed. */
const CctvView* cctv_view(const CctvFeed* f);

/* The channel readout that repeats by itself. The caller supplies the time, so
 * the pace is real seconds and nothing here cares how many frames went by. */
typedef struct {
    double interval; /* seconds between repeats */
    double said_at;  /* when it was last said */
    int said;        /* 0 until it has been said once */
} CctvChannel;

void cctv_channel_init(CctvChannel* c, double interval);
/* It was just said (opened, stepped, saved, removed): the interval starts again. */
void cctv_channel_said(CctvChannel* c, double now);
/* 1 when the interval has passed since it was last said. 0 with interval 0. */
int cctv_channel_due(const CctvChannel* c, double now);

/* Seconds since the feed opened (0 when closed). */
double cctv_rec_seconds(const CctvFeed* f, double now);

/* "HH:MM:SS" of that clock. Returns 0 on success, -1 when the buffer is small. */
int cctv_timecode(char* out, size_t size, double seconds);

/* Fill in up from eye and target, the way a look-at camera does (world up is
 * +Y; a shot straight up or down falls back to +Z so the vector stays valid). */
void cctv_view_look_at(CctvView* view, const float eye[3], const float target[3]);

/* What a camera object says about the picture it makes: the four numbers the
 * mappings name (Camera.near 0x140, .far 0x144, .fov 0x148, .aspect 0x14c). Used
 * to tell the camera the world is drawn with from the UI and shadow cameras that
 * go through the same update. */
typedef struct {
    float near_plane;
    float far_plane;
    float fov;    /* vertical, radians */
    float aspect;
} CctvCameraShape;

/* 1 when those numbers look like a rendered world view: a sane field of view, a
 * sane aspect, and a depth range that can hold a world. 0 for anything else. */
int cctv_shape_plausible(const CctvCameraShape* shape);

/* Which of the cameras seen in a frame is most likely the world camera: the first
 * plausible one with the game's own 16:9 picture, or -1 when none is plausible.
 * Order matters more than the numbers: the picture's camera is updated first in
 * the frame, and a far-plane camera can look every bit as plausible without
 * drawing anything the player sees. */
int cctv_pick_camera(const CctvCameraShape* shapes, int count);

/* The cameras on disk, one line each, plain text so a player can read and edit
 * them. cctv_save returns 0 on success; cctv_load returns the shots read, or -1
 * when the file cannot be opened (a missing file is a normal first start). */
int cctv_save(const CctvFeed* f, const char* path);
int cctv_load(CctvFeed* f, const char* path);

#endif /* CCTV_FEED_H */
