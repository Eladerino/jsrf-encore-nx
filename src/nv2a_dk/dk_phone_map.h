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

enum { PH_MAP_HOME, PH_MAP_WHOLE, PH_MAP_CLOSE, PH_MAP_FAR, PH_MAP_WALL, PH_MAP_PICS };
        /* FAR: all of it, on the home screen; WALL: a mission's briefing, not the phone's */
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

/* The skaters' portraits, out of the menus' own file (Media\Disp\SprNorm1.dat),
 * for the page that changes skater. */
#define PH_FACES  24
#define PH_FACE   72
#define PH_FACE_SKATER 214          /* the first one's model, in the file */
typedef struct {
    uint8_t *face[PH_FACES];   /* PH_FACE square, as PhMapPic's; NULL for one that couldn't be read */
    int faces;                      /* how many are there, never 0 */
} PhFaces;
PhFaces *ph_faces_make(const uint8_t *dat, size_t dat_n, const uint8_t *bin, size_t bin_n, const char **why);
void ph_faces_free(PhFaces *c);

#ifdef __cplusplus
}
#endif
#endif
