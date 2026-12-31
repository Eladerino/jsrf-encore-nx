/* dk_phone_map.h -- the pause screen's map, small enough for the phone.
 *
 * The game keeps a low model of each area for its pause screen and looks at
 * it through one fixed camera; only the marks on it move. So the phone draws
 * that same model once an area, with that same camera and the same light,
 * into three small pictures, and the marks go on top every frame.
 *
 * This file knows the model's file layout and nothing else: no game memory,
 * no files, no threads. The layouts, the camera's order of steps and the
 * light were read from the public decompilation Jet2Decomp (NOTICE). Every
 * offset in the file is checked before it is followed. */
#ifndef DK_PHONE_MAP_H
#define DK_PHONE_MAP_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PH_MAP_HOME_CLOSER 1.5f     /* the home screen's, against one that would all fit in the tape's place */
#define PH_MAP_PAGE_W  132          /* the MAP page: the whole area, or a part of it closer */
#define PH_MAP_PAGE_H  118
#define PH_MAP_CLOSER  2.3f

enum { PH_MAP_HOME, PH_MAP_WHOLE, PH_MAP_CLOSE, PH_MAP_FAR, PH_MAP_PAUSE, PH_MAP_WALL, PH_MAP_PICS };
        /* FAR: all of it, on the home screen; PAUSE and WALL: the Deck's pause page and a mission's briefing, not the phone's */
#define PH_MAP_PAUSE_W 444
#define PH_MAP_PAUSE_H 326
#define PH_MAP_WALL_W  800
#define PH_MAP_WALL_H  360          /* its px is NULL when there was no memory for it: the rest is whole */

/* The area's camera, from the game's three tables; angles in degrees. */
typedef struct { float target[3], pos[3], angle[3]; } PhMapCam;

typedef struct {
    int w, h;
    float zoom, ox, oy;             /* picture x = ox + zoom * view x */
    uint8_t *px;                    /* red, green, blue, cover: already times the cover */
} PhMapPic;

typedef struct {
    float m[4][3];                  /* model to view, rows as the game has them */
    float off[3];                   /* where the model puts the world's origin */
    PhMapPic pic[PH_MAP_PICS];
    int tris, textures, names;      /* for the log */
    int tex_records;                /* for the log: records in the file's texture list, and the */
    unsigned tex_w0, tex_flags0;    /* first one's width and flags words, when none was read  */
} PhMap;

/* What moves on it, in the world's own units. */
#define PH_MAP_SPOTS 96
#define PH_MAP_SOULS 32
#define PH_MAP_NAMES 16
typedef struct {
    int   here;                     /* you is known */
    float you[3], yaw;              /* yaw in radians: facing (sin, cos) on x and z */
    int   spots, souls;
    float spot[PH_MAP_SPOTS][3], soul[PH_MAP_SOULS][3];
    int   names;                    /* the places round it: which (ph_map_name), and where */
    int   name[PH_MAP_NAMES];
    float name_at[PH_MAP_NAMES][3];
} PhMarks;

/* What the map calls place n, in the game's own order of its areas; NULL
 * for one it has no name for. A '|' is where a long one can be broken. */
#define PH_MAP_PLACES 23
const char *ph_map_name(int n);

/* The map from a stage's two files (stageNN.dat, stageNN.bin) and which of
 * its models it is. NULL when it can't be read; why then says what was wrong. */
PhMap *ph_map_make(const uint8_t *dat, size_t dat_n, const uint8_t *bin, size_t bin_n,
                   unsigned model, const PhMapCam *cam, const char **why);
void ph_map_free(PhMap *m);

/* A place in the world, on one of the pictures. 0 when it is behind the camera. */
int ph_map_at(const PhMap *m, int pic, const float world[3], float *x, float *y);
/* The same for one in the model's own units, as a course's points are. */
int ph_map_on(const PhMap *m, int pic, const float model[3], float *x, float *y);

/* The whole city, as the pause screen shows it: a model for each place, out of
 * the menus' own file (Media\Disp\SprNorm1.dat), and the skaters' portraits
 * from the same. One picture of all of it, with which place each of its pixels
 * is, so that it can be coloured by where you have been without drawing it
 * again. The size is the pause page's. */
#define PH_CITY_PLACES 23
#define PH_CITY_FACES  24
#define PH_CITY_FACE   72
#define PH_CITY_MODEL  167          /* the first place's, in the file, */
#define PH_CITY_SKATER 214          /* and the first portrait's */
typedef struct {
    uint32_t have;                  /* bit n: place n is on it */
    float at[PH_CITY_PLACES][2];    /* where its name goes, 0..1 of the picture */
    uint8_t *px, *who;              /* as PhMapPic's, and for each pixel 1 + the place it is most of, 0 none */
    uint8_t *face[PH_CITY_FACES];   /* PH_CITY_FACE square, the same; NULL for one that couldn't be read */
    int tris;                       /* for the log */
} PhCity;
PhCity *ph_city_make(const uint8_t *dat, size_t dat_n, const uint8_t *bin, size_t bin_n, const PhMapCam *cam, const char **why);
void ph_city_free(PhCity *c);
/* Its picture, red green blue and an alpha of 255, for a map with these places
 * open (by bit) and you in `here` (-1 nowhere on it). */
void ph_city_paint(const PhCity *c, uint32_t open, int here, uint8_t *rgba);
/* The grid that a map of the Deck's lies on. */
void ph_map_ground(int x, int y, uint8_t rgb[3]);

#ifdef __cplusplus
}
#endif
#endif
